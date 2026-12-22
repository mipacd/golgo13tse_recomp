#include "setup_menu.hpp"

#include "frame_flow.hpp"

namespace golgo13::decomp {

std::optional<std::uint8_t> SetupMenuManager::sound_variant_for_choice(
    BootBus& bus, std::uint8_t choice) const {
    // $FE8C-$FEA6: the fixed-bank selector's room/sound pairs. Preserve
    // its first-match and $FF termination behavior.
    for (std::uint16_t address = 0xFE8C; address < 0xFF00; address += 2) {
        const std::uint8_t candidate = bus.read(address);
        if (candidate == 0xFF)
            break;
        if (candidate == choice)
            return bus.read(static_cast<std::uint16_t>(address + 1));
    }
    return std::nullopt;
}

void SetupMenuManager::import_legacy_state(BootBus& bus) {
    for (std::uint16_t i = 0; i < state_.cursors.size(); ++i) {
        const std::uint16_t address = static_cast<std::uint16_t>(0x02D8 + i * 4);
        state_.cursors[i] = {bus.read(address),
            bus.read(static_cast<std::uint16_t>(address + 1)),
            bus.read(static_cast<std::uint16_t>(address + 2)),
            bus.read(static_cast<std::uint16_t>(address + 3))};
    }
}

void SetupMenuManager::export_legacy_state(BootBus& bus) const {
    for (std::uint16_t i = 0; i < state_.cursors.size(); ++i) {
        const std::uint16_t address = static_cast<std::uint16_t>(0x02D8 + i * 4);
        const SpriteRecord& cursor = state_.cursors[i];
        bus.write(address, cursor.y);
        bus.write(static_cast<std::uint16_t>(address + 1), cursor.tile);
        bus.write(static_cast<std::uint16_t>(address + 2), cursor.attributes);
        bus.write(static_cast<std::uint16_t>(address + 3), cursor.x);
    }
}

void SetupMenuManager::update_cursors(BootBus& bus, std::uint8_t choice) {
    // $FDF1: the two cursor tiles use the low and high choice nibbles.
    state_.cursors[0] = {0x70,
        bus.read(static_cast<std::uint16_t>(0xFE7C + (choice & 0x0F))), 0, 0x80};
    state_.cursors[1] = {0x70,
        bus.read(static_cast<std::uint16_t>(0xFE7C + (choice >> 4))), 0, 0x78};
    // $FDF7-$FE21 publishes both tiles before Y, attributes and X.
    bus.write(0x02D9, state_.cursors[0].tile);
    bus.write(0x02DD, state_.cursors[1].tile);
    bus.write(0x02D8, 0x70);
    bus.write(0x02DC, 0x70);
    bus.write(0x02DA, 0);
    bus.write(0x02DE, 0);
    bus.write(0x02DB, 0x80);
    bus.write(0x02DF, 0x78);
}

SetupMenuResult SetupMenuManager::advance(BootBus& bus, std::uint8_t choice,
    std::uint8_t held_buttons, std::uint8_t pressed_buttons,
    std::uint8_t frame_counter) {
    set_ppu_mask(bus, 0x10);
    set_ppu_control(bus, 0xB0);
    bus.read(0x2002);
    bus.write(0x2006, 0x3F);
    bus.write(0x2006, 0x10);
    for (std::uint16_t i = 0; i < 16; ++i)
        bus.write(0x2007, bus.read(static_cast<std::uint16_t>(0xFE6C + i)));
    // $C285 resets the PPU address latch. Its first write uses the incoming
    // CPU Y register; no PPUDATA access occurs before the final $0000 address.
    for (unsigned i = 0; i < 4; ++i)
        bus.write(0x2006, 0);
    restore_ppu_scroll(bus);

    if ((frame_counter & 7) == 0 && (held_buttons & 0x30) != 0) {
        // $FE8C is a list of (choice, sound variant) pairs. $FEA7 and
        // $FEC1 take the next or previous pair's choice byte.
        for (std::uint16_t offset = 0; offset < 0x1A; offset += 2) {
            if (bus.read(static_cast<std::uint16_t>(0xFE8C + offset)) != choice)
                continue;
            if ((held_buttons & 0x30) != 0x10 && offset == 0)
                break; // $FED2 returns without storing at the first pair.
            const std::uint16_t target = static_cast<std::uint16_t>(
                (held_buttons & 0x30) == 0x10 ? 0xFE8E + offset :
                offset == 0 ? 0xFE8C : 0xFE8A + offset);
            const std::uint8_t next = bus.read(target);
            if (next != 0xFF) {
                choice = next;
                bus.write(0x0107, choice);
            }
            break;
        }
    }
    update_cursors(bus, choice);
    return {choice, (pressed_buttons & 1) != 0};
}

} // namespace golgo13::decomp
