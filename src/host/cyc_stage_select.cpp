#include "stage_select.hpp"
#include "cyc_core.h"
#include "cyc_mod.h"
#include "mod_function_hooks.h"
#include "mod_savestate.h"
#include <cstdio>
#include <cstdlib>

namespace golgo::host {
namespace {
constexpr const char* hook_id = "golgo.stage-select.boot";
constexpr const char* scene_hook_id = "golgo.stage-select.scene";
ActLaunchRequest request;

// Even the brief reset-to-boot interval is saveable. Preferences such as
// cheats remain host settings; this pending machine action is serialized.
int save_request(std::uint8_t* out, int capacity) {
    if (capacity < 1) return -1;
    out[0] = request.serialized();
    return 1;
}
int validate_request(const std::uint8_t* data, int length) {
    return length == 0 || (length == 1 && data && data[0] <= acts.size()*2);
}
int load_request(const std::uint8_t* data, int length) {
    if (!validate_request(data,length)) return 0;
    request.restore(length == 1 ? data[0] : 0);
    nes_mod_set_function_hook_enabled(hook_id,request.pending().has_value() && !request.preparing_scene());
    nes_mod_set_function_hook_enabled(scene_hook_id,request.preparing_scene());
    return 1;
}

int finish_boot(std::uint16_t) {
    const auto act = request.pending();
    if (!act) return 0;
    // $C074 follows the ROM's RAM clear and initial health/ammo setup.
    // Select the original hidden menu's ApplyChoice state, then let the next
    // NMI map bank zero and run $FD61 -> $FE38 -> $CBA3 normally. No CPU jumps,
    // synthetic stack frames, asset copies or hand-built room state are needed.
    cyc_mod_poke(0x14, 0);   // Gameplay setup phase.
    cyc_mod_poke(0xFB, 0);   // NMI dispatcher will write this mapper shadow.
    cyc_mod_poke(0x106, 2);  // ApplyChoice; $FE38 applies room/music/ammunition.
    cyc_mod_poke(0x107, acts[*act].opening_room);
    request.prepare_scene();
    nes_mod_set_function_hook_enabled(scene_hook_id, true);
    nes_mod_set_function_hook_enabled(hook_id, false);
    return 0; // Keep the original LDA #1 / STA $3C and main loop.
}
int prepare_scene(std::uint16_t) {
    const auto index = request.pending();
    if (!index || !request.preparing_scene()) return 0;
    const auto& act = acts[*index];
    // The hidden selector does not contain all act starts. Supply the true
    // entry's scroll/variant after $FE38, before the original $CBA3 consumes
    // them. All room, CHR, palette and scroll loading remains in the ROM.
    cyc_mod_poke(0x2A,act.packed_scroll);
    cyc_mod_poke(0x2B,act.spawn);
    cyc_mod_poke(0x100,act.sound_variant);
    request.clear();
    nes_mod_set_function_hook_enabled(scene_hook_id,false);
    return 0;
}
struct RegisterBoot {
    RegisterBoot() {
        if (!nes_mod_register_function_entry_plugin(hook_id, 0xC074, finish_boot) ||
            !nes_mod_register_function_entry_plugin(scene_hook_id, 0xCBA3, prepare_scene) ||
            !nes_mod_register_savestate_hook(hook_id,save_request,load_request) ||
            !nes_mod_register_savestate_validator(hook_id,validate_request)) {
            std::fprintf(stderr, "Cannot register stage-select boot hook\n");
            std::abort();
        }
    }
} register_boot;

bool matches(std::uint16_t address, const std::uint8_t* expected, std::size_t length) {
    for (std::size_t i = 0; i < length; ++i) {
        std::uint8_t byte = 0;
        if (!cyc_debug_peek(static_cast<std::uint16_t>(address+i), &byte) || byte != expected[i]) return false;
    }
    return true;
}
}

bool stage_select_supported() {
    static constexpr std::uint8_t boot[] = {0xA9,0x01,0x85,0x3C,0xEA,0xEA,0xA9,0x01,0x85,0x2F,0x4C,0x78,0xC0};
    static constexpr std::uint8_t apply[] = {0xAD,0x07,0x01,0x85,0x29,0xD0,0x05,0xA9,0x00,0x4C,0x46,0xFE,0xA9,0x32,0x85,0x3A};
    if (!matches(0xC074, boot, sizeof(boot)) || !matches(0xFE38, apply, sizeof(apply))) return false;
    static constexpr std::uint8_t checkpoints[][2] = {{0,0},{2,1},{8,3},{0xA,5},{0xE,5},{0x12,6},
        {0x1A,7},{0x1E,8},{0x32,0xC},{0x38,0xD},{0x3B,0xD},{0x40,0xD},{0x49,0xF}};
    for (unsigned i = 0; i < acts.size(); ++i) {
        const auto& pair = checkpoints[i];
        if (!matches(static_cast<std::uint16_t>(0xFE8C+i*2), pair, 2)) return false;
        const auto& act = acts[i];
        const unsigned family = act.opening_room < 0x12 ? 0 : act.opening_room < 0x30 ? 1 : act.opening_room < 0x40 ? 2 : 3;
        std::uint8_t low = 0, high = 0;
        if (!cyc_debug_peek(static_cast<std::uint16_t>(0xD883+family*2), &low) ||
            !cyc_debug_peek(static_cast<std::uint16_t>(0xD884+family*2), &high)) return false;
        const auto list = static_cast<std::uint16_t>(low | high << 8);
        bool found = false;
        for (unsigned offset = 0; offset < 256; offset += 2) {
            std::uint8_t room = 0, event = 0;
            if (!cyc_debug_peek(static_cast<std::uint16_t>(list+offset), &room)) return false;
            if (room == 0xFF) break;
            if (!cyc_debug_peek(static_cast<std::uint16_t>(list+offset+1), &event)) return false;
            if (room == act.opening_room && event == ((i+1) << 4 | act.packed_scroll >> 4)) found = true;
        }
        if (!found) return false; // Every menu label must reach its own ROM title event.
    }
    const std::uint8_t end = 0xFF;
    return matches(0xFEA6, &end, 1);
}

bool start_act(unsigned index, bool (*restart)(char*, std::size_t), std::string& error) {
    if (index >= acts.size()) { error = "INVALID ACT"; return false; }
    if (!restart) { error = "RESTART SERVICE UNAVAILABLE"; return false; }
    if (!stage_select_supported()) { error = "UNSUPPORTED ROM STAGE TABLE OR BOOT CODE"; return false; }
    // Arm before resetting. Reset only powers on the machine; execution resumes
    // on the next host frame, so the request cannot fire inside this call.
    request.request(index);
    nes_mod_set_function_hook_enabled(hook_id, true);
    char detail[256]{};
    if (!restart(detail, sizeof(detail))) {
        request.clear();
        nes_mod_set_function_hook_enabled(hook_id, false);
        nes_mod_set_function_hook_enabled(scene_hook_id, false);
        error = detail[0] ? detail : "MACHINE RESTART FAILED";
        return false;
    }
    return true;
}
} // namespace golgo::host
