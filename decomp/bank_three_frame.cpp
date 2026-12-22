#include "bank_three_frame.hpp"

#include "encounter.hpp"
#include "encounter_manager.hpp"
#include "frame_flow.hpp"

#include <initializer_list>

namespace golgo13::decomp {

void EncounterManager::initialize_capture(BootBus& bus) {
    // $91B1: source nametable $2000 and destination nametable $2800.
    bus.write(0x0058, 0);
    bus.write(0x005A, 0);
    bus.write(0x0059, 0x20);
    bus.write(0x005B, 0x28);
    const std::uint8_t control = static_cast<std::uint8_t>(bus.read(0x00FF) & 0xFB);
    bus.write(0x2000, control);
    bus.write(0x00FF, control);

    // $91C8-$91EB: scroll bit 3 changes the row alignment before division.
    // Keep the 6502's eight-bit wrap when adding $10 to the scroll byte.
    const std::uint8_t scroll = state_.first_scroll_shadow;
    const std::uint8_t adjusted = (scroll & 0x08) != 0
        ? static_cast<std::uint8_t>(scroll + 0x10) : scroll;
    const std::uint8_t tile_offset = static_cast<std::uint8_t>((adjusted >> 3) & 0xFE);
    bus.write(0x0414, tile_offset);
    state_.saved_scroll=tile_offset;
    bus.write(0x0413, tile_offset);
    state_.capture_column=static_cast<std::uint8_t>((0x20 - tile_offset) & 0x1E);
    bus.write(0x0413, state_.capture_column);

    bus.write(0x040C, 0);
    bus.write(0x0415, 0);
    bus.write(0x0411, 0x10);
    state_.capture_half_step=0; state_.stage_countdown=0x10;
    ++state_.frame_stage;
    bus.write(0x0410, state_.frame_stage);
    import_legacy_state(bus); // Reconcile the shared capture/script pointer aliases.
}

void EncounterManager::advance_tile_capture(BootBus& bus) {
    if (state_.capture_half_step == 0) {
        // $9204-$9251: one buffered PPUDATA read is required before the
        // 64 tile bytes. Each 32-tile row wraps Y independently.
        bus.write(0x0056, 0x60);
        bus.write(0x0057, 0);
        std::uint8_t column = state_.capture_column;
        bus.write(0x0001, 2);
        bus.read(0x2002);
        bus.write(0x2006, bus.read(0x0059));
        bus.write(0x2006, bus.read(0x0058));
        bus.read(0x2007); // PPU read buffer dummy.
        for (std::uint8_t row = 0; row < 2; ++row) {
            bus.write(0x0000, 0x20);
            for (std::uint8_t tile = 0; tile < 32; ++tile) {
                const std::uint8_t value = bus.read(0x2007);
                bus.write(static_cast<std::uint16_t>(0x0060 + row * 32 + column), value);
                column = static_cast<std::uint8_t>((column + 1) & 0x1F);
                bus.write(0x0000, static_cast<std::uint8_t>(bus.read(0x0000) - 1));
            }
            if (row == 0)
                bus.write(0x0056, 0x80);
        }
        ++state_.capture_half_step;
        bus.write(0x0415, state_.capture_half_step);
        import_legacy_state(bus);
        return;
    }

    // $9254-$92B6: the final countdown tick advances stage without drawing.
    transfer_sprites_to_oam(bus);
    if (state_.stage_countdown == 1) {
        bus.write(0x0411, 0);
        bus.write(0x0410, 2);
        state_.stage_countdown=0; state_.frame_stage=2;
        import_legacy_state(bus);
        return;
    }
    bus.read(0x2002);
    bus.write(0x2006, bus.read(0x005B));
    bus.write(0x2006, bus.read(0x005A));
    for (std::uint16_t tile = 0; tile < 64; ++tile)
        bus.write(0x2007, bus.read(static_cast<std::uint16_t>(0x0060 + tile)));

    // Both nametable cursors advance by $40, including an eight-bit carry.
    for (std::uint16_t low_address : {0x0058, 0x005A}) {
        const std::uint8_t low = bus.read(low_address);
        const std::uint16_t sum = static_cast<std::uint16_t>(low + 0x40);
        bus.write(low_address, static_cast<std::uint8_t>(sum));
        bus.write(static_cast<std::uint16_t>(low_address + 1),
                  static_cast<std::uint8_t>(bus.read(static_cast<std::uint16_t>(low_address + 1)) + (sum >> 8)));
    }
    const std::uint8_t remaining = static_cast<std::uint8_t>(state_.stage_countdown - 1);
    bus.write(0x0411, remaining);
    state_.stage_countdown=remaining;
    import_legacy_state(bus);
    if (remaining == 0) {
        bus.write(0x0410, 2);
        return;
    }
    bus.write(0x0415, 0);
    if (remaining == 1)
        bus.write(0x0413, 0);
}

void EncounterManager::advance_attribute_transform(BootBus& bus) {
    const std::uint8_t offset = state_.saved_scroll;
    if (state_.stage_countdown == 0) {
        // $909C-$90D1: rotate each of eight rows by a scroll-derived column.
        bus.write(0x0002, 0x60);
        bus.write(0x0003, 0);
        bus.write(0x0001, 8);
        std::uint8_t output = 0;
        // The first read uses the unmasked LSR/LSR result. Only subsequent
        // INY/TYA/AND instructions wrap the column, including later rows.
        std::uint8_t column = static_cast<std::uint8_t>(offset >> 2);
        for (std::uint8_t row = 0; row < 8; ++row) {
            bus.write(0x0000, 8);
            for (std::uint8_t tile = 0; tile < 8; ++tile) {
                bus.write(static_cast<std::uint16_t>(0x00A0 + output++),
                          bus.read(static_cast<std::uint16_t>(bus.read(0x0002) + column)));
                column = static_cast<std::uint8_t>((column + 1) & 7);
                bus.write(0x0000, static_cast<std::uint8_t>(bus.read(0x0000) - 1));
            }
            bus.write(0x0002, static_cast<std::uint8_t>(bus.read(0x0002) + 8));
            bus.write(0x0003, 0); // $90CD stores the unchanged pointer high byte.
            bus.write(0x0001, static_cast<std::uint8_t>(bus.read(0x0001) - 1));
        }

        if ((offset & 2) != 0) {
            // $90DD-$913A: when shifted by a half-attribute cell, repack
            // two neighboring two-bit quadrants into each destination byte.
            bus.write(0x0002, 0xA0);
            bus.write(0x0003, 0);
            bus.write(0x0004, 0x60);
            bus.write(0x0005, 0);
            bus.write(0x0001, 8);
            for (std::uint8_t row = 0; row < 8; ++row) {
                bus.write(0x0000, 8);
                for (std::uint8_t column = 0; column < 8; ++column) {
                    const std::uint16_t source = static_cast<std::uint16_t>(bus.read(0x0002) + column);
                    const std::uint8_t left = bus.read(source);
                    const auto destination=static_cast<std::uint16_t>(bus.read(0x0004) + column);
                    bus.write(destination,static_cast<std::uint8_t>((left >> 2) & 0x33));
                    const std::uint8_t right = bus.read(static_cast<std::uint16_t>(
                        bus.read(0x0002) + ((column + 1) & 7)));
                    bus.write(destination,
                              static_cast<std::uint8_t>(bus.read(destination) |
                                                        ((right << 2) & 0xCC)));
                    bus.write(0x0000, static_cast<std::uint8_t>(bus.read(0x0000) - 1));
                }
                bus.write(0x0002, static_cast<std::uint8_t>(bus.read(0x0002) + 8));
                bus.write(0x0003, 0);
                bus.write(0x0004, static_cast<std::uint8_t>(bus.read(0x0004) + 8));
                bus.write(0x0005, 0);
                bus.write(0x0001, static_cast<std::uint8_t>(bus.read(0x0001) - 1));
            }
        }
        ++state_.stage_countdown;
        bus.write(0x0411, state_.stage_countdown);
        import_legacy_state(bus);
        return;
    }

    // $9142-$91AD: choose the transformed or simply rotated buffer and
    // upload it to the last 64 bytes of the $2800 nametable attribute area.
    const std::uint8_t source = (offset & 2) != 0 ? 0x60 : 0xA0;
    bus.write(0x0002, source);
    bus.write(0x0003, 0);
    bus.write(0x0000, 0x40);
    bus.read(0x2002);
    bus.write(0x2006, 0x2B);
    bus.write(0x2006, 0xC0);
    for (std::uint16_t i = 0; i < 64; ++i) {
        bus.write(0x2007, bus.read(static_cast<std::uint16_t>(source + i)));
        bus.write(0x0000, static_cast<std::uint8_t>(bus.read(0x0000) - 1));
    }
    const std::uint8_t old_scroll = state_.first_scroll_shadow;
    bus.write(0x0414, old_scroll);
    bus.write(0x00FD, (old_scroll & 8) != 0
        ? static_cast<std::uint8_t>(old_scroll | 0xF0)
        : static_cast<std::uint8_t>(old_scroll & 0x0F));
    for (std::uint16_t i = 0; i < 6; ++i)
        bus.write(static_cast<std::uint16_t>(0x0050 + i),
                  bus.read(static_cast<std::uint16_t>(source + 0x19 + i)));
    const std::uint8_t control = static_cast<std::uint8_t>(bus.read(0x00FF) | 2);
    bus.write(0x2000, control);
    bus.write(0x00FF, control);
    bus.write(0x0411, 0x0B);
    bus.write(0x0410, 3);
    state_.saved_scroll=old_scroll;
    state_.first_scroll_shadow=(old_scroll & 8)!=0 ? static_cast<std::uint8_t>(old_scroll | 0xF0) :
        static_cast<std::uint8_t>(old_scroll & 0x0F);
    state_.stage_countdown=0x0B; state_.frame_stage=3;
    import_legacy_state(bus);
}

void advance_bank_three_encounter_draw(BootBus& bus) {
    EncounterManager manager;
    manager.import_legacy_state(bus);
    manager.advance_encounter_draw(bus);
}

void advance_bank_three_active_ppu(BootBus& bus) {
    EncounterManager manager;
    manager.import_legacy_state(bus);
    manager.advance_active_ppu(bus);
}

void initialize_bank_three_capture(BootBus& bus) {
    EncounterManager manager; manager.import_legacy_state(bus); manager.initialize_capture(bus);
}
void advance_bank_three_tile_capture(BootBus& bus) {
    EncounterManager manager; manager.import_legacy_state(bus); manager.advance_tile_capture(bus);
}
void advance_bank_three_tile_transform(BootBus& bus) {
    EncounterManager manager; manager.import_legacy_state(bus); manager.advance_attribute_transform(bus);
}
void advance_bank_three_frame(BootBus& bus, GameplayCall& calls) {
    SceneController controller;
    controller.import_legacy_state(bus);
    controller.advance_bank_three_frame_unchecked(bus, calls);
}

} // namespace golgo13::decomp
