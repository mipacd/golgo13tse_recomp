#include "gameplay.hpp"

#include "frame_flow.hpp"
#include "ppu_stream.hpp"
#include "scene_effect_assets.hpp"

namespace golgo13::decomp {

void advance_gameplay_clock(BootBus& bus) {
    SceneController controller;
    controller.import_legacy_state(bus);
    controller.advance_clock(bus);
}

void initialize_gameplay_scene(BootBus& bus) {
    SceneController controller;
    controller.import_legacy_state(bus);
    // This legacy entry point starts at $CBA3, after phase 0 has selected bank 0.
    controller.initialize_scene(bus);
}

PhaseZeroResult advance_gameplay_phase_zero(BootBus& bus, GameplayCall& calls) {
    SceneController controller;
    controller.import_legacy_state(bus);
    return controller.advance_phase_zero(bus, calls);
}

void advance_gameplay_phase_one(BootBus& bus, GameplayCall& calls) {
    SceneController controller;
    controller.import_legacy_state(bus);
    controller.advance_phase_one(bus, calls);
}

SceneEffectResult update_phase_two_scene_event(BootBus& bus, GameplayCall& calls,
                                               const RoomState& room) {
    SceneEffectManager effects;
    effects.import_legacy_state(bus);
    const auto result = effects.lookup_event(bus, room);
    if (result == SceneEffectResult::CompleteScene) complete_phase_two_scene(bus, calls);
    return result;
}

SceneEffectResult update_phase_two_scene_event(BootBus& bus, GameplayCall& calls) {
    RoomManager rooms;
    rooms.synchronize_scene_event_position(bus);
    return update_phase_two_scene_event(bus, calls, rooms.state());
}

void prepare_scene_effect_drawing(BootBus& bus) {
    set_ppu_mask(bus, static_cast<std::uint8_t>(bus.read(0x00FE) & 0xE7));
    set_ppu_control(bus, static_cast<std::uint8_t>(bus.read(0x00FF) | 0x02));
    bus.write(0x00FD, 0);

    // $DA77: clear the effect nametable region and its last 64 attribute
    // bytes. Preserve the ROM's PPUADDR sequence, including its repeated $28.
    bus.read(0x2002);
    set_ppu_control(bus, static_cast<std::uint8_t>(bus.read(0x00FF) & 0xFB));
    bus.write(0x2006, 0x28);
    bus.write(0x2006, 0x28);
    for (unsigned i = 0; i < 0x400; ++i)
        bus.write(0x2007, 0x6B);
    bus.write(0x2006, 0x2B);
    bus.write(0x2006, 0xC0);
    for (unsigned i = 0; i < 0x40; ++i)
        bus.write(0x2007, 0xFF);
    restore_ppu_scroll(bus);

    const auto* assets = bus.scene_effect_assets();
    for (std::uint16_t i = 0; i < 8; ++i)
        bus.write(static_cast<std::uint16_t>(0x0005 + i),
                  assets && assets->supports_drawing_setup() ? assets->compatibility_stub()[i] :
                  bus.read(static_cast<std::uint16_t>(0xDA45 + i)));
    // This routine writes the mapper directly and leaves the $FB bank shadow
    // untouched; the helper has the same five MMC1 serial writes.
    write_mmc1_prg_bank(bus, 3);
}

bool execute_scene_effect_drawing(BootBus& bus) {
    PpuCommandStreamParser parser;
    return parser.upload_unchecked(bus, 0x0008, PpuStreamSourcePolicy::RejectStackRam);
}

void initialize_scene_effect_sprites(BootBus& bus) {
    for (std::uint16_t address = 0x0150; address <= 0x0153; ++address)
        bus.write(address, 0x0F);
    for (std::uint16_t offset = 0; offset < 256; offset += 4) {
        const auto attribute = static_cast<std::uint16_t>(0x0202 + offset);
        bus.write(attribute, static_cast<std::uint8_t>(bus.read(attribute) | 0x20));
    }
    if (const auto* assets = bus.scene_effect_assets()) {
        unsigned destination = 0x0280;
        for (const auto& sprite : assets->sprites()) {
            bus.write(destination++, sprite.y); bus.write(destination++, sprite.tile);
            bus.write(destination++, sprite.attributes); bus.write(destination++, sprite.x);
        }
    } else {
        for (std::uint16_t offset = 0; offset < 0x30; ++offset)
            bus.write(static_cast<std::uint16_t>(0x0280 + offset),
                      bus.read(static_cast<std::uint16_t>(0xDAD7 + offset)));
    }
}

void load_room_palette(BootBus& bus) {
    SceneController controller;
    controller.import_legacy_state(bus);
    controller.rooms().load_palette(bus);
}

void complete_phase_two_scene(BootBus& bus, GameplayCall& calls) {
    SceneController controller;
    controller.import_legacy_state(bus);
    controller.complete_phase_two(bus, calls);
}

bool try_start_phase_three_encounter(BootBus& bus) {
    SceneController controller;
    controller.import_legacy_state(bus);
    return controller.try_start_phase_three_encounter(bus);
}

RoomPhaseResult advance_gameplay_room_phase(BootBus& bus, GameplayCall& calls) {
    SceneController controller;
    controller.import_legacy_state(bus);
    return controller.advance_room_phase(bus, calls);
}

void advance_gameplay_shared_tail(BootBus& bus, GameplayCall& calls) {
    SceneController controller;
    controller.import_legacy_state(bus);
    controller.advance_fixed_shared_tail(bus, calls);
}

void begin_phase_seven_encounter(BootBus& bus) {
    SceneController controller;
    controller.import_legacy_state(bus);
    controller.begin_phase_seven_encounter(bus);
}

SceneEffectResult advance_phase_two_scene_effect(BootBus& bus, GameplayCall& calls) {
    SceneEffectManager effects;
    effects.import_legacy_state(bus);
    const auto result = effects.advance(bus, bus.read(0x0010));
    if (result == SceneEffectResult::CompleteScene) complete_phase_two_scene(bus, calls);
    return result;
}

} // namespace golgo13::decomp
