#include "scene_effects.hpp"

#include "gameplay.hpp"
#include "frame_flow.hpp"
#include "ppu_stream.hpp"
#include "scene_effect_assets.hpp"

#include <array>
#include <bitset>
#include <optional>

namespace golgo13::decomp {
namespace {

struct SceneEventMatch {
    bool found;
    std::uint8_t packed;
    bool unsupported = false;
};

std::optional<std::uint8_t> read_event_byte(BootBus& bus, std::uint16_t address) {
    // The cycle proof needs stable data. CPU-stack bytes and peripherals
    // cannot be treated as immutable list input during a native call.
    const auto physical = static_cast<std::uint16_t>(address & 0x7FF);
    if ((address >= 0x2000 && address < 0x6000) ||
        (address < 0x2000 && physical >= 0x100 && physical < 0x200))
        return std::nullopt;
    return bus.read(address);
}

// Both $D7CF and $D832 scan sorted pairs of (room, packed effect). Within a
// room, the packed byte's low nibble is compared with coarse scroll $18.
SceneEventMatch find_scene_event(BootBus& bus, std::uint16_t pointer_table,
                                 const RoomState& room_state) {
    if (const auto* assets = bus.scene_effect_assets()) {
        const auto family = pointer_table == 0xD883 ? SceneEffectFamily::Primary : SceneEffectFamily::Secondary;
        if (const auto* list = assets->events(family, room_state.event_class)) {
            bus.write(0, static_cast<std::uint8_t>(list->compatibility_address));
            bus.write(1, static_cast<std::uint8_t>(list->compatibility_address >> 8));
            for (const auto& event : list->entries) {
                if (event.room > room_state.active_room) break;
                if (event.room != room_state.active_room) continue;
                bus.write(2, event.packed);
                if (event.scroll() == room_state.coarse_scroll) return {true, event.packed};
                if (event.scroll() > room_state.coarse_scroll) break;
            }
            return {false, 0};
        }
    }
    const std::uint8_t index = static_cast<std::uint8_t>(room_state.event_class << 1);
    const std::uint16_t list = static_cast<std::uint16_t>(
        bus.read(static_cast<std::uint16_t>(pointer_table + index)) |
        (bus.read(static_cast<std::uint16_t>(pointer_table + index + 1)) << 8));
    bus.write(0x0000, static_cast<std::uint8_t>(list));
    bus.write(0x0001, static_cast<std::uint8_t>(list >> 8));
    const std::uint8_t room = room_state.active_room;
    const std::uint8_t scroll = room_state.coarse_scroll;
    std::uint8_t offset = 0;
    // Only $02 is changed inside this loop. With ordinary RAM/ROM reads,
    // (byte-sized Y, $02) therefore identifies the complete mutable state.
    std::array<std::bitset<256>, 128> seen{};
    auto scratch = bus.read(0x0002);
    for (;;) {
        auto& states = seen[offset >> 1];
        if (states.test(scratch)) return {false, 0, true};
        states.set(scratch);
        const auto room_byte = read_event_byte(bus, static_cast<std::uint16_t>(list + offset));
        if (!room_byte) return {false, 0, true};
        const std::uint8_t candidate = *room_byte;
        if (candidate == 0xFF || candidate > room)
            break;
        if (candidate == room) {
            const auto packed_byte = read_event_byte(bus, static_cast<std::uint16_t>(
                list + static_cast<std::uint8_t>(offset + 1)));
            if (!packed_byte) return {false, 0, true};
            const std::uint8_t packed = *packed_byte;
            bus.write(0x0002, packed);
            scratch = packed;
            const std::uint8_t position = packed & 0x0F;
            if (position == scroll)
                return {true, packed};
            if (position > scroll)
                break;
        }
        offset = static_cast<std::uint8_t>(offset + 2);
    }
    return {false, 0};
}

} // namespace

void SceneEffectManager::import_legacy_state(BootBus& bus) {
    state_ = {bus.read(0x0405), bus.read(0x0438), bus.read(0x0439), bus.read(0x043A)};
}

void SceneEffectManager::export_legacy_state(BootBus& bus) const {
    bus.write(0x0405, state_.effect_id);
    bus.write(0x0438, state_.stage);
    bus.write(0x0439, state_.schedule_offset);
    bus.write(0x043A, state_.delay);
}

void SceneEffectManager::set_effect_id(BootBus& bus, std::uint8_t value) {
    state_.effect_id = value;
    bus.write(0x0405, value);
}
void SceneEffectManager::set_stage(BootBus& bus, std::uint8_t value) {
    state_.stage = value;
    bus.write(0x0438, value);
}
void SceneEffectManager::set_schedule_offset(BootBus& bus, std::uint8_t value) {
    state_.schedule_offset = value;
    bus.write(0x0439, value);
}
void SceneEffectManager::set_delay(BootBus& bus, std::uint8_t value) {
    state_.delay = value;
    bus.write(0x043A, value);
}

SceneEffectResult SceneEffectManager::lookup_event(BootBus& bus, const RoomState& room) {
    const std::uint8_t stage = state_.stage;
    if (stage == 0) {
        const SceneEventMatch match = find_scene_event(bus, 0xD88B, room);
        if (match.unsupported) return SceneEffectResult::Unsupported;
        if (!match.found) {
            set_effect_id(bus, 0);
            set_stage(bus, 0x80);
            return SceneEffectResult::Continue;
        }
        write_mmc1_chr_bank_one(bus, 0x0D); // $D86D writes directly to $DFFF.
        set_effect_id(bus, static_cast<std::uint8_t>(match.packed >> 4));
        return SceneEffectResult::Continue;
    }
    if (stage != 0x80)
        return SceneEffectResult::Continue;

    const SceneEventMatch match = find_scene_event(bus, 0xD883, room);
    if (match.unsupported) return SceneEffectResult::Unsupported;
    if (!match.found) {
        set_effect_id(bus, 0);
        set_stage(bus, 0);
        return SceneEffectResult::CompleteScene;
    }
    const std::uint8_t effect = static_cast<std::uint8_t>(match.packed >> 4);
    set_effect_id(bus, effect);
    bus.write(0x050E, effect); // $D805 STA followed by $D808 DEC.
    bus.write(0x050E, static_cast<std::uint8_t>(effect - 1));
    write_mmc1_chr_bank_one(bus, 0x0D);
    write_mmc1_chr_bank_zero(bus, 0x1F); // $D80E uses direct MMC1 writes.
    return SceneEffectResult::Continue;
}

SceneEffectResult SceneEffectManager::advance(BootBus& bus, std::uint8_t frame_counter) {
    const std::uint8_t effect = state_.effect_id;
    if (effect == 0)
        return SceneEffectResult::Continue;
    const std::uint8_t stage = state_.stage;
    const auto* assets = bus.scene_effect_assets();
    const bool owned_setup = assets && assets->supports_drawing_setup();
    if ((stage == 0 || stage == 0x80) && !owned_setup) {
        // $DA24 copies JSR $C100, two inline data bytes, RTS. Validate only
        // executable bytes; the selected stream replaces its inline word.
        if (bus.read(0xDA45) != 0x20 || bus.read(0xDA46) != 0 ||
            bus.read(0xDA47) != 0xC1 || bus.read(0xDA4A) != 0x60)
            return SceneEffectResult::Unsupported;
        // The primary route then uploads a second inline stream at $D8FE.
        if (stage == 0x80 && (bus.read(0xD8FB) != 0x20 || bus.read(0xD8FC) != 0 ||
                              bus.read(0xD8FD) != 0xC1))
            return SceneEffectResult::Unsupported;
    }
    if ((stage & 0x80) != 0) {
        // Primary effect. The high bit distinguishes it from the shorter
        // secondary effect; the low seven bits are its animation stage.
        const std::uint8_t step = stage & 0x7F;
        if (step == 0) {
            prepare_scene_effect_drawing(bus);
            const std::uint8_t index = static_cast<std::uint8_t>(effect << 1);
            const auto* drawing = owned_setup ? assets->drawing(SceneEffectFamily::Primary, effect) : nullptr;
            if (drawing) {
                bus.write(8, static_cast<std::uint8_t>(drawing->compatibility_address));
                bus.write(9, static_cast<std::uint8_t>(drawing->compatibility_address >> 8));
                upload_scene_effect_drawing(bus, *drawing, 8);
            } else {
                bus.write(0x0008, bus.read(static_cast<std::uint16_t>(0x830E + index)));
                bus.write(0x0009, bus.read(static_cast<std::uint16_t>(0x830F + index)));
                if (!execute_scene_effect_drawing(bus)) return SceneEffectResult::Unsupported;
            }
            // $D8FB calls $C100 with an inline word $DAAF at $D8FE. Its
            // return skips those two data bytes and executes JSR $DA4B at
            // $D900. A linear disassembly mistakes $AF $DA $20 for LAX.
            if (owned_setup && assets->overlay()) {
                upload_scene_effect_drawing(bus, *assets->overlay(), 0xD8FE);
            } else {
                PpuCommandStreamParser overlay;
                if (!overlay.upload_unchecked(bus, 0xD8FE, PpuStreamSourcePolicy::RejectStackRam))
                    return SceneEffectResult::Unsupported;
            }
            initialize_scene_effect_sprites(bus);
            bus.write(0x014F, 0x0F);
            set_schedule_offset(bus, 0x24);
            set_delay(bus, 0x28);
            set_stage(bus, static_cast<std::uint8_t>(stage + 1));
            return SceneEffectResult::Continue;
        }
        if (step == 1) {
            upload_palette(bus);
            restore_ppu_scroll(bus);
            const std::uint8_t mask = static_cast<std::uint8_t>(bus.read(0x00FE) | 0x18);
            bus.write(0x00FE, mask);
            bus.write(0x2001, mask);
            set_stage(bus, static_cast<std::uint8_t>(stage + 1));
            return SceneEffectResult::Continue;
        }
        const std::uint8_t countdown = static_cast<std::uint8_t>(state_.delay - 1);
        set_delay(bus, countdown);
        if (countdown != 0)
            return SceneEffectResult::Continue;
        auto schedule_offset = state_.schedule_offset;
        for (unsigned field = 0; field < 4; ++field) {
            schedule_offset = static_cast<std::uint8_t>(schedule_offset - 1);
            set_schedule_offset(bus, schedule_offset); // Four original DEC stores.
        }
        if (schedule_offset != 0) {
            // $DAB6 is a nine-step, four-byte fade schedule. The 6502 reads
            // each group backward: delay, then three palette entries.
            auto cursor = schedule_offset;
            const auto fade_byte = [&](std::uint8_t position) {
                return assets ? assets->fade_byte(position) : bus.read(static_cast<std::uint16_t>(0xDAB6 + position));
            };
            set_delay(bus, fade_byte(cursor));
            --cursor;
            bus.write(0x0151, fade_byte(cursor));
            --cursor;
            bus.write(0x0152, fade_byte(cursor));
            --cursor;
            bus.write(0x014F, fade_byte(cursor));
            upload_palette(bus);
            restore_ppu_scroll(bus);
            return SceneEffectResult::Continue;
        }
        set_ppu_mask(bus, static_cast<std::uint8_t>(bus.read(0x00FE) & 0xE7));
        set_ppu_control(bus, static_cast<std::uint8_t>(bus.read(0x00FF) & 0xFD));
        for (std::uint16_t i = 0; i < 256; i += 4)
            bus.write(static_cast<std::uint16_t>(0x0202 + i),
                      static_cast<std::uint8_t>(bus.read(static_cast<std::uint16_t>(0x0202 + i)) & 0xDF));
        for (std::uint16_t i = 0; i < 0x30; i += 4)
            bus.write(static_cast<std::uint16_t>(0x0280 + i), 0xF0);
        set_stage(bus, 0);
        return SceneEffectResult::CompleteScene;
    }

    // Secondary effects use the same RAM drawing stub, but hold their
    // palette for $96 even-clock ticks before returning to primary lookup.
    if (stage == 0) {
        prepare_scene_effect_drawing(bus);
        const std::uint8_t index = static_cast<std::uint8_t>(effect << 1);
        const auto* drawing = owned_setup ? assets->drawing(SceneEffectFamily::Secondary, effect) : nullptr;
        if (drawing) {
            bus.write(8, static_cast<std::uint8_t>(drawing->compatibility_address));
            bus.write(9, static_cast<std::uint8_t>(drawing->compatibility_address >> 8));
            upload_scene_effect_drawing(bus, *drawing, 8);
        } else {
            bus.write(0x0008, bus.read(static_cast<std::uint16_t>(0x832A + index)));
            bus.write(0x0009, bus.read(static_cast<std::uint16_t>(0x832B + index)));
            if (!execute_scene_effect_drawing(bus)) return SceneEffectResult::Unsupported;
        }
        bus.write(0x014F, 0x20);
        set_delay(bus, 0x96);
        set_stage(bus, 1);
        return SceneEffectResult::Continue;
    }
    if (stage == 1) {
        upload_palette(bus);
        restore_ppu_scroll(bus);
        set_ppu_mask(bus, static_cast<std::uint8_t>(bus.read(0x00FE) | 0x08));
        set_stage(bus, 2);
        return SceneEffectResult::Continue;
    }
    if ((frame_counter & 1) != 0)
        return SceneEffectResult::Continue;
    const std::uint8_t countdown = static_cast<std::uint8_t>(state_.delay - 1);
    set_delay(bus, countdown);
    if (countdown != 0)
        return SceneEffectResult::Continue;
    set_ppu_mask(bus, static_cast<std::uint8_t>(bus.read(0x00FE) & 0xE7));
    set_ppu_control(bus, static_cast<std::uint8_t>(bus.read(0x00FF) & 0xFD));
    set_stage(bus, 0x80);
    set_effect_id(bus, 0);
    return SceneEffectResult::Continue;
}

} // namespace golgo13::decomp
