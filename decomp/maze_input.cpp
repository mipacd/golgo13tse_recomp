#include "maze_room.hpp"
#include "gameplay_vitals.hpp"
#include "sprite_motion.hpp"

namespace golgo13::decomp {

bool MazeRoomManager::try_advance_grenade_input(
    BootBus& bus, std::uint8_t newly_pressed) {
    if (state_.animation_busy != 0 || (newly_pressed & 1) == 0)
        return false;
    const auto actions = state_.objects[0].action_flags;
    if ((actions & 0x40) != 0)
        return false; // Attack setup has priority; the idle entry handles it.
    if ((actions & 0x20) == 0 || state_.remaining_grenade_charges == 0)
        return true;

    // $8D99 executes TAX once. The back edge at $8DA6 targets $8D9A,
    // leaving X fixed even though A subtracts one record width.
    const auto record = static_cast<std::uint8_t>(state_.active_object_count & 15);
    auto& flags = record == 0 ? state_.object_page_action_flags :
        state_.objects[record - 1].action_flags;
    if ((flags & 0x20) == 0)
        return record == 1; // Other offsets cycle; reject before any writes.
    flags = static_cast<std::uint8_t>(flags | 0x80);
    bus.write(static_cast<std::uint16_t>(0x0309 + 16 * record), flags);
    --state_.remaining_grenade_charges;
    bus.write(0x051F, state_.remaining_grenade_charges);
    bus.gameplay_event(GameplayEvent::Grenade);

    // $9FF7 prepares a zero-filled command for the now-empty icon.
    // Count three is its early-return case; lower values choose one
    // of the three low PPU-address bytes at $9FE9.
    const std::uint8_t icon = static_cast<std::uint8_t>(
        state_.remaining_grenade_charges & 3);
    if (icon == 3)
        return true;
    build_grenade_stream(bus, bus.read(static_cast<std::uint16_t>(
        0x9FE9 + icon)));
    state_.stage = 1;
    bus.write(0x0502, 1);
    for (const std::size_t index :
         std::array<std::size_t, 4>{3, 4, 8, 9}) {
        state_.ppu_work_stream[index] = 0;
        bus.write(static_cast<std::uint16_t>(0x054A + index), 0);
    }
    return true;
}

bool MazeRoomManager::try_advance_idle_input(
    BootBus& bus, std::uint8_t newly_pressed,
    SpriteMotionManager& sprites, GameplayVitalsManager& vitals) {
    if (state_.animation_busy != 0)
        return false; // The full try_advance_input entry handles $8DB5.

    if ((newly_pressed & 1) == 0) {
        // $8D4C-$8D71. This branch runs every idle frame without a new A.
        const auto& ammo = sprites.state();
        if (ammo.ammo_high == 0) {
            if ((newly_pressed & 4) != 0 && ammo.ammo_low < 10) {
                vitals.spend_low_health_for_maze_ammo(bus); // DEC $38
                sprites.add_maze_ammo_low(bus); // INC $3A
            }
        } else if (ammo.ammo_high != 1 || ammo.ammo_low >= 0x91) {
            sprites.clamp_maze_ammo(bus); // $0191 and above -> $0190
        }
        return true;
    }

    // $8D2F leaves A=1, so four shifts select only record one.
    const std::uint8_t actions = state_.objects[0].action_flags;

    if ((actions & 0x40) != 0) {
        // The first ASL at $8D44 gives bit $40 priority over grenade bit
        // $20. Zero ammunition returns without starting the animation.
        const auto& ammo = sprites.state();
        if ((ammo.ammo_low | ammo.ammo_high) == 0)
            return true;
        ++state_.animation_busy;
        bus.write(0x006F, state_.animation_busy);
        // $8D7A-$8D84 copies this literal in descending OAM index order.
        for (int i = 7; i >= 0; --i) {
            const auto index = static_cast<std::size_t>(i);
            const auto value = bus.read(static_cast<std::uint16_t>(0x8D86 + i));
            state_.attack_setup_oam[index] = value;
            bus.write(static_cast<std::uint16_t>(0x0204 + i), value);
        }
        return true;
    }
    return try_advance_grenade_input(bus, newly_pressed);
}

} // namespace golgo13::decomp
