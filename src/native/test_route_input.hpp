#pragma once

// Development/test navigation only. It reads completed typed scene state and
// returns ordinary NES input; it never changes game state or skips a scene.
#include "pan_zoom.hpp"
#include "scene_controller.hpp"
#include <cstdlib>
#include <utility>

namespace golgo13::native::test {
struct PanZoomAimMemory {
    unsigned room = 256;
    std::array<std::uint8_t, 32> boss_extents{};
};
inline std::uint8_t aim_pan_zoom(const decomp::PanZoomState& state, unsigned tick,
                              bool scan_full_panorama = false, bool wait_for_aim = false,
                              PanZoomAimMemory* memory = nullptr) {
    if (memory) {
        if (memory->room != state.room) { memory->room = state.room; memory->boss_extents = {}; }
        for (unsigned i=0; i<state.object_count && i<state.objects.size(); ++i) {
            const auto& object = state.objects[i];
            if (object.packed_extent) memory->boss_extents[object.type & 31] = object.packed_extent;
        }
    }
    const decomp::PanZoomObject* selected = nullptr;
    int distance = 100000;
    const int aim_x = state.sprites[14].x + (wait_for_aim ? 6 : 8);
    const int aim_y = state.sprites[14].y + (wait_for_aim ? 6 : 8);
    const auto remembered_boss = [&](const decomp::PanZoomObject& object) {
        const auto type = object.type & 31;
        return memory && state.room == 0x69 && (object.type & 0x40) && type >= 17 && type <= 23 &&
            (type != 17 || (state.special_variant & 0x80)) &&
            object.hits_remaining && memory->boss_extents[type];
    };
    const auto delta = [&](const decomp::PanZoomObject& object) {
        if (remembered_boss(object)) {
            // Aim at the last observed weak-point bounds even while its
            // animation hides the image. Derive its position from world
            // coordinates; failed projection retains stale screen bytes.
            const auto extent = object.packed_extent ? object.packed_extent : memory->boss_extents[object.type & 31];
            const int dx = (int(object.world_x_page_flags & 3) * 256 + object.world_x_offset +
                2 * (extent & 15) - int(state.camera.coarse) * 256 - state.camera.fine - aim_x + 1536) % 1024 - 512;
            return std::pair<int,int>{dx, int(object.world_y) + 2 * (extent >> 4) - state.camera.vertical - aim_y};
        }
        return std::pair<int,int>{int(object.screen_x) + 2 * (object.packed_extent & 15) - aim_x,
                                 int(object.screen_y) + 2 * (object.packed_extent >> 4) - aim_y};
    };
    for (unsigned i = 0; i < state.object_count && i < state.objects.size(); ++i) {
        const auto& object = state.objects[i];
        if (wait_for_aim && state.room == 0x69 &&
            (((object.type & 31) == 17 && !(state.special_variant & 0x80)) ||
             ((object.type & 31) == 18 && object.action_state != 4))) continue;
        if (!remembered_boss(object) && ((object.type & 0xc0) != 0xc0 || !object.packed_extent ||
            (!object.hits_remaining && (object.type & 31) != 3))) continue;
        const auto [dx, dy] = delta(object);
        if (std::abs(dx) + std::abs(dy) < distance) {
            distance = std::abs(dx) + std::abs(dy);
            selected = &object;
        }
    }
    unsigned input = wait_for_aim ? 0 : (tick % 6 < 3 ? 1 : 0);
    if (selected) {
        const auto [dx, dy] = delta(*selected);
        if (wait_for_aim && (selected->type & 0x80) && selected->packed_extent &&
            std::abs(dx) <= 4 && std::abs(dy) <= 4 && state.shot.state == 0)
            input |= 1;
        if (dx > 4) input |= 0x80; else if (dx < -4) input |= 0x40;
        if (dy > 4) input |= 0x20; else if (dy < -4) input |= 0x10;
    } else {
        // Short reversals suit Act 1's fixed fixture but can repeatedly miss
        // dormant targets elsewhere in the four-page panorama. The broader
        // route sweep circles it instead, retaining normal camera wrapping.
        input |= scan_full_panorama ? 0x80 : ((tick / 128) & 1 ? 0x40 : 0x80);
        input |= (tick / 512) & 1 ? 0x10 : 0x20;
    }
    return static_cast<std::uint8_t>(input);
}

inline std::uint8_t campaign_input(const decomp::SceneController& scene, unsigned tick,
                                   bool aimed = true, bool wait_for_aim = false,
                                   PanZoomAimMemory* memory = nullptr) {
    const auto bank = scene.opening().state().prg_bank_shadow;
    if (bank == 5) {
        if ((tick & 7) != 0) return 0;
        // These two ending tableau states explicitly wait for NES B / A.
        if (wait_for_aim && scene.opening().state().frame_index == 0x48) return 2;
        if (wait_for_aim && scene.opening().state().frame_index == 0x49) return 1;
        return 8;
    }
    if (bank == 3) return (tick & 7) == 0 ?
        ((scene.encounters().state().script_state & 15) == 3 ? 2 : 1) : 0;
    if (bank == 4) return tick % 180 < 120 ? 16 : tick % 180 < 132 ? 128 : 0;
    const unsigned fire = tick % 6 < 3 ? 1 : 0;
    if (bank == 2) return aimed ? aim_pan_zoom(scene.pan_zoom().state(), tick, true, wait_for_aim, memory) :
        static_cast<std::uint8_t>(fire | (tick % 720 < 360 ? 128 : 64));
    if (scene.phase() == decomp::GameplayPhase::RoomCode0)
        return static_cast<std::uint8_t>(128 | fire |
            (tick % 240 < 16 ? 16 : tick % 80 < 5 ? 2 : 0));
    return static_cast<std::uint8_t>(128 | fire);
}
} // namespace golgo13::native::test
