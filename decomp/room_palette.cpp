#include "room_palette.hpp"

#include "encounter_manager.hpp"
#include "frame_flow.hpp"
#include "room_tile_assets.hpp"

namespace golgo13::decomp {

namespace {
std::uint16_t read_scratch_word(BootBus& bus, std::uint16_t address) {
    return static_cast<std::uint16_t>(bus.read(address) |
        (bus.read(static_cast<std::uint16_t>(address + 1)) << 8));
}

void write_scratch_word(BootBus& bus, std::uint16_t address,
                        std::uint16_t value) {
    bus.write(address, static_cast<std::uint8_t>(value));
    bus.write(static_cast<std::uint16_t>(address + 1),
              static_cast<std::uint8_t>(value >> 8));
}
} // namespace

void RoomPaletteManager::import_legacy_state(BootBus& bus) {
    state_.pending_tile_upload = bus.read(0x0015);
    state_.row_address_low = bus.read(0x001C);
    state_.row_address_high = bus.read(0x001D);
    state_.attribute_address_low = bus.read(0x001E);
    state_.attribute_address_high = bus.read(0x001F);
    for (std::uint16_t i = 0; i < state_.row_a.size(); ++i) {
        state_.row_a[i] = bus.read(static_cast<std::uint16_t>(0x0060 + i));
        state_.row_b[i] = bus.read(static_cast<std::uint16_t>(0x0080 + i));
    }
    for (std::uint16_t i = 0; i < state_.attributes.size(); ++i)
        state_.attributes[i] = bus.read(static_cast<std::uint16_t>(0x00E0 + i));
    for (std::uint16_t strip = 0; strip < 2; ++strip) {
        state_.tile_lookup.packed_row_offsets[strip] = bus.read(strip);
        state_.tile_lookup.descriptor_table_addresses[strip] =
            read_scratch_word(bus, static_cast<std::uint16_t>(0x0002 + 2 * strip));
        state_.tile_lookup.row_descriptors[strip] =
            bus.read(static_cast<std::uint16_t>(0x0006 + strip));
        state_.tile_lookup.tile_lookup_addresses[strip] =
            read_scratch_word(bus, static_cast<std::uint16_t>(0x0020 + 2 * strip));
    }
}

void RoomPaletteManager::export_legacy_state(BootBus& bus) const {
    bus.write(0x0015, state_.pending_tile_upload);
    bus.write(0x001C, state_.row_address_low);
    bus.write(0x001D, state_.row_address_high);
    bus.write(0x001E, state_.attribute_address_low);
    bus.write(0x001F, state_.attribute_address_high);
    for (std::uint16_t i = 0; i < state_.row_a.size(); ++i) {
        bus.write(static_cast<std::uint16_t>(0x0060 + i), state_.row_a[i]);
        bus.write(static_cast<std::uint16_t>(0x0080 + i), state_.row_b[i]);
    }
    for (std::uint16_t i = 0; i < state_.attributes.size(); ++i)
        bus.write(static_cast<std::uint16_t>(0x00E0 + i), state_.attributes[i]);
    for (std::uint16_t strip = 0; strip < 2; ++strip) {
        bus.write(strip, state_.tile_lookup.packed_row_offsets[strip]);
        write_scratch_word(bus, static_cast<std::uint16_t>(0x0002 + 2 * strip),
                           state_.tile_lookup.descriptor_table_addresses[strip]);
        bus.write(static_cast<std::uint16_t>(0x0006 + strip),
                  state_.tile_lookup.row_descriptors[strip]);
        write_scratch_word(bus, static_cast<std::uint16_t>(0x0020 + 2 * strip),
                           state_.tile_lookup.tile_lookup_addresses[strip]);
    }
}

void RoomPaletteManager::increment_tile_upload_marker(
    BootBus& bus, std::uint8_t count) {
    for (std::uint8_t i = 0; i < count; ++i) {
        state_.pending_tile_upload = static_cast<std::uint8_t>(
            state_.pending_tile_upload + 1);
        bus.write(0x0015, state_.pending_tile_upload);
    }
}

void RoomPaletteManager::select_scroll_band_addresses(
    BootBus& bus, std::uint8_t fine_scroll) {
    // $CE7E-$CE99: the high scroll nibble indexes 16 four-byte records.
    // Each record supplies the row address ($1C/$1D), followed by the
    // attribute address ($1E/$1F). Native assets own the decoded table.
    const std::uint16_t record = static_cast<std::uint16_t>(
        0xCE9A + ((fine_scroll & 0xF0) >> 2));
    const auto* assets = bus.room_tile_assets(0);
    const auto* band = assets ? assets->scroll_band(fine_scroll) : nullptr;
    state_.row_address_low = band ? static_cast<std::uint8_t>(band->tiles) : bus.read(record);
    bus.write(0x001C, state_.row_address_low);
    state_.row_address_high = band ? static_cast<std::uint8_t>(band->tiles >> 8) : bus.read(static_cast<std::uint16_t>(record + 1));
    bus.write(0x001D, state_.row_address_high);
    state_.attribute_address_low = band ? static_cast<std::uint8_t>(band->attributes) : bus.read(static_cast<std::uint16_t>(record + 2));
    bus.write(0x001E, state_.attribute_address_low);
    state_.attribute_address_high = band ? static_cast<std::uint8_t>(band->attributes >> 8) : bus.read(static_cast<std::uint16_t>(record + 3));
    bus.write(0x001F, state_.attribute_address_high);
}

void RoomPaletteManager::capture_scroll_band_attributes(BootBus& bus) {
    set_ppu_control(bus, static_cast<std::uint8_t>(bus.read(0x00FF) & ~4u));
    bus.read(0x2002); // Reset the PPU address latch.
    bus.write(0x2006, state_.attribute_address_high);
    bus.write(0x2006, state_.attribute_address_low);
    bus.read(0x2007); // Buffered PPUDATA read; discard it.
    for (std::uint16_t row = 0; row < state_.attributes.size(); ++row) {
        state_.attributes[row] = bus.read(0x2007);
        bus.write(static_cast<std::uint16_t>(0x00E0 + row),
                  state_.attributes[row]);
        for (unsigned skipped = 0; skipped < 7; ++skipped)
            bus.read(0x2007);
    }
}

void RoomPaletteManager::prepare_tile_lookup(BootBus& bus,
    std::uint8_t coarse, std::uint8_t fine, std::uint8_t family) {
    prepare_tile_lookup_unchecked(bus, coarse, fine, family, false);
}

void RoomPaletteManager::decode_tile_rows(BootBus& bus,
                                          std::uint8_t palette_option_low) {
    decode_tile_rows_from_table(bus, palette_option_low, 0xD028);
}

void RoomPaletteManager::decode_tile_rows_from_table(BootBus& bus,
    std::uint8_t palette_option_low, std::uint16_t pointer_table) {
    // $CFC2-$CFE1: seven references come from the first strip and eight
    // from the second. Two high flag bits are dropped; the remaining six
    // bits index a four-byte record in the bank-two tile table.
    std::array<std::uint8_t, 15> tile_offsets{};
    for (std::uint16_t tile = 0; tile < tile_offsets.size(); ++tile) {
        const std::uint16_t strip = tile < 7 ? 0 : 1;
        const std::uint16_t index = tile < 7 ? tile : tile - 7;
        const std::uint16_t address = static_cast<std::uint16_t>(
            state_.tile_lookup.tile_lookup_addresses[strip] + index);
        tile_offsets[tile] = static_cast<std::uint8_t>(
            (bus.read(address) & 0x3F) << 2);
        bus.write(tile, tile_offsets[tile]);
    }

    // $CFE2-$CFFA: preserve the caller's PRG bank and map bank two only
    // while the tile data is read. $D028 is in the fixed ROM bank.
    const std::uint8_t saved_bank = bus.read(0x00FB);
    bus.write(0x00FB, 2);
    write_mmc1_prg_bank(bus, 2);
    const std::uint8_t selector_index = static_cast<std::uint8_t>(
        palette_option_low << 1);
    const std::uint16_t table = static_cast<std::uint16_t>(
        bus.read(static_cast<std::uint16_t>(pointer_table + selector_index)) |
        (bus.read(static_cast<std::uint16_t>(pointer_table + 1 + selector_index)) << 8));
    bus.write(0x00F6, static_cast<std::uint8_t>(table));
    bus.write(0x00F7, static_cast<std::uint8_t>(table >> 8));

    // $CFFF-$D020: each reference provides two consecutive tiles for
    // each row. The original uses ($F6),Y and advances X by two.
    for (std::uint16_t tile = 0; tile < tile_offsets.size(); ++tile) {
        const std::uint8_t offset = tile_offsets[tile];
        const std::uint16_t row = static_cast<std::uint16_t>(tile * 2);
        state_.row_a[row] = bus.read(static_cast<std::uint16_t>(table + offset));
        bus.write(static_cast<std::uint16_t>(0x0060 + row), state_.row_a[row]);
        state_.row_b[row] = bus.read(static_cast<std::uint16_t>(table + offset + 1));
        bus.write(static_cast<std::uint16_t>(0x0080 + row), state_.row_b[row]);
        state_.row_a[row + 1] = bus.read(static_cast<std::uint16_t>(table + offset + 2));
        bus.write(static_cast<std::uint16_t>(0x0061 + row), state_.row_a[row + 1]);
        state_.row_b[row + 1] = bus.read(static_cast<std::uint16_t>(table + offset + 3));
        bus.write(static_cast<std::uint16_t>(0x0081 + row), state_.row_b[row + 1]);
    }

    bus.write(0x00FB, saved_bank);
    write_mmc1_prg_bank(bus, saved_bank);
}

void RoomPaletteManager::upload_pending_pan_zoom_tiles(BootBus& bus) {
    upload_cached_tiles(bus);
    state_.pending_tile_upload = 0;
    bus.write(0x15, 0);
}

void RoomPaletteManager::merge_scroll_band_attributes(
    BootBus& bus, std::uint8_t fine_scroll) {
    merge_scroll_band_attributes_unchecked(bus, fine_scroll, false);
}

void RoomPaletteManager::upload_cached_tiles(BootBus& bus) {
    // $CD74 disables rendering and increments the PPU address by 32 while
    // writing two 30-tile rows. The PPUCTRL shadow is restored before the
    // eight attribute writes, each of which advances $1E by eight.
    bus.write(0x2001, 0);
    set_ppu_control(bus, static_cast<std::uint8_t>(bus.read(0x00FF) | 4));
    bus.read(0x2002);
    bus.write(0x2006, state_.row_address_high);
    bus.write(0x2006, state_.row_address_low);
    for (std::uint8_t tile : state_.row_a)
        bus.write(0x2007, tile);
    bus.read(0x2002);
    bus.write(0x2006, state_.row_address_high);
    bus.write(0x2006, static_cast<std::uint8_t>(state_.row_address_low + 1));
    for (std::uint8_t tile : state_.row_b)
        bus.write(0x2007, tile);
    set_ppu_control(bus, static_cast<std::uint8_t>(bus.read(0x00FF) & ~4u));
    for (std::uint8_t value : state_.attributes) {
        bus.read(0x2002);
        bus.write(0x2006, state_.attribute_address_high);
        bus.write(0x2006, state_.attribute_address_low);
        bus.write(0x2007, value);
        state_.attribute_address_low = static_cast<std::uint8_t>(
            state_.attribute_address_low + 8);
        bus.write(0x001E, state_.attribute_address_low);
    }
    bus.write(0x2001, bus.read(0x00FE));
    // $CDDF exits with X=$08 after uploading the attribute cache.
    state_.cpu_x_known = true;
    state_.cpu_x_after = 8;
}

RoomPaletteBaseResult RoomPaletteManager::advance_base(BootBus& bus, EncounterManager& transition,
    std::uint8_t palette_hold, std::uint8_t fine_scroll,
    std::uint8_t vertical_scroll, std::uint8_t held_buttons,
    std::uint8_t scene_selector, std::uint8_t room_code,
    std::optional<std::uint8_t> incoming_cpu_x) {
    state_.cpu_x_known = false;
    if (palette_hold != 0) {
        upload_palette(bus); // $CCED calls $C25E and returns immediately.
        state_.cpu_x_known = true;
        state_.cpu_x_after = 0x20;
        return RoomPaletteBaseResult::Complete;
    }
    bool bank_three_called = false;
    if (state_.pending_tile_upload != 0) {
        upload_cached_tiles(bus);
        state_.pending_tile_upload = 0;
        bus.write(0x0015, 0);
    } else if (bus.read(0x0421) < 4) {
        bus.write(0x2001, 0);
        upload_palette(bus);
        state_.cpu_x_known = true;
        state_.cpu_x_after = 0x20;
        bus.write(0x2001, bus.read(0x00FE));
    } else {
        // $CD16-$CD29: the bank-three $8081 PPU state machine runs with
        // its mapper bank active, then $C196 restores scroll before bank 0.
        bus.write(0x00FB, 3);
        write_mmc1_prg_bank(bus, 3);
        if (!transition.advance_scene_ppu_transition(bus))
            return RoomPaletteBaseResult::Unsupported;
        bank_three_called = true;
        restore_ppu_scroll(bus);
        bus.write(0x00FB, 0);
        write_mmc1_prg_bank(bus, 0);
        import_legacy_state(bus); // $8081 can alter shared transition RAM.
        fine_scroll = bus.read(0x0019);
        vertical_scroll = bus.read(0x001A);
    }
    bus.write(0x00FD, fine_scroll);
    bus.write(0x00FC, vertical_scroll);
    restore_ppu_scroll(bus);
    // $CD35 checks these bytes after the optional $8081 call. Pull them
    // into local inputs if that native handler changed them.
    if (bank_three_called) {
        held_buttons = bus.read(0x010B);
        room_code = bus.read(0x0013);
        scene_selector = bus.read(0x0036);
    }
    const std::uint8_t directional = held_buttons & 0xC0;
    const std::uint8_t script = scene_selector & 0x0F;
    const bool can_enter_scroll = directional != 0 &&
        (room_code != 0 || script == 1 || script == 3 || script == 4);
    if (!can_enter_scroll) {
        // All eleven selected bank-three $8081 handlers, their $827C strip
        // helper, and $9362 replay never write X. Mapper and scroll
        // restoration also preserve it. Carry a known incoming register
        // through this branch for $EA7A's inherited attack-pose selector.
        if (bank_three_called && incoming_cpu_x) {
            state_.cpu_x_known = true;
            state_.cpu_x_after = *incoming_cpu_x;
        }
        return RoomPaletteBaseResult::Complete;
    }
    // $CD50 clears the tile-upload marker before $CDE0 decides whether
    // this input actually moved the scroll or only adjusted the player.
    state_.pending_tile_upload = 0;
    bus.write(0x0015, 0);
    return RoomPaletteBaseResult::Scroll;
}

} // namespace golgo13::decomp
