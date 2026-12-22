#include "room_palette.hpp"
#include "banked_preview_bus.hpp"
#include "maze_preview_bus.hpp"
#include "cpu_data_source.hpp"
#include "frame_flow.hpp"
#include "room_tile_assets.hpp"
#include "panorama_assets.hpp"

#include <cassert>

namespace golgo13::decomp {
namespace {
std::uint16_t column_word(BootBus& bus, std::uint16_t address) {
    const auto low = bus.read(address);
    return static_cast<std::uint16_t>(low | (bus.read(address + 1) << 8));
}
}

bool RoomPaletteManager::try_prepare_tile_lookup(BootBus& bus, std::uint8_t coarse,
    std::uint8_t fine, std::uint8_t family) {
    // $CF13 never changes mapping; the current bus supplies its ROM view.
    detail::MazePreviewBus memory(bus); auto preview = *this;
    if (!preview.prepare_tile_lookup_unchecked(memory, coarse, fine, family, true) || !memory.valid())
        return false;
    const bool result = prepare_tile_lookup_unchecked(bus, coarse, fine, family, true);
    assert(result);
    if (result) import_legacy_state(bus);
    return result;
}

bool RoomPaletteManager::try_decode_tile_rows(BootBus& bus, std::uint8_t family,
    std::uint8_t incoming_prg_bank) {
    detail::BankedPreviewBus memory(bus, incoming_prg_bank); auto preview = *this;
    if (!preview.decode_column_rows_unchecked(memory, family, ColumnDecoder::Room) || !memory.valid())
        return false;
    const bool result = decode_column_rows_unchecked(bus, family, ColumnDecoder::Room);
    assert(result);
    if (result) import_legacy_state(bus);
    return result;
}

bool RoomPaletteManager::prepare_tile_lookup_unchecked(BootBus& bus,
    std::uint8_t coarse_scroll, std::uint8_t fine_scroll,
    std::uint8_t palette_option_high, bool checked_sources) {
    // $CF13-$CF27: the upload marker picks one of two adjacent pairs in
    // $0160. Each byte packs a page offset and a 16-byte block offset.
    std::uint8_t pair = static_cast<std::uint8_t>(coarse_scroll << 1);
    if (state_.pending_tile_upload != 1)
        pair = static_cast<std::uint8_t>(pair + 2);
    for (std::uint16_t strip = 0; strip < 2; ++strip) {
        const auto address = static_cast<std::uint16_t>(0x0160 + pair + strip);
        // $0160-$017F is the explicitly owned room-parameter buffer.
        // Beyond it, saved CPU-stack data requires unavailable frame context.
        if (checked_sources && address >= 0x0180 && address < 0x0200) return false;
        const auto packed = bus.read(address);
        state_.tile_lookup.packed_row_offsets[strip] = packed;
        bus.write(strip, packed);
    }

    // $CF29 initializes both pointers before either $CF84 adjustment.
    bus.write(0x0002, 0xB5); bus.write(0x0004, 0xB5);
    bus.write(0x0003, 0x84); bus.write(0x0005, 0x84);
    for (std::uint16_t strip = 0; strip < 2; ++strip) {
        const auto packed = state_.tile_lookup.packed_row_offsets[strip];
        auto high = static_cast<std::uint8_t>(0x84 + (packed >> 4));
        bus.write(static_cast<std::uint16_t>(0x0003 + 2 * strip), high);
        const auto low_sum = static_cast<std::uint16_t>(0xB5 + ((packed & 15) << 4));
        bus.write(static_cast<std::uint16_t>(0x0002 + 2 * strip), static_cast<std::uint8_t>(low_sum));
        if (low_sum > 0xFF) {
            ++high;
            bus.write(static_cast<std::uint16_t>(0x0003 + 2 * strip), high);
        }
        state_.tile_lookup.descriptor_table_addresses[strip] = static_cast<std::uint16_t>(
            (high << 8) | static_cast<std::uint8_t>(low_sum));
    }
    const auto fine_band = static_cast<std::uint8_t>(fine_scroll >> 4);
    const auto* assets = bus.room_tile_assets(0);
    for (std::uint16_t strip = 0; strip < 2; ++strip) {
        const auto owned = assets ? assets->descriptor(state_.tile_lookup.packed_row_offsets[strip], fine_scroll) : std::nullopt;
        const auto descriptor = owned ? *owned : bus.read(static_cast<std::uint16_t>(
            state_.tile_lookup.descriptor_table_addresses[strip] + fine_band));
        state_.tile_lookup.row_descriptors[strip] = descriptor;
        bus.write(static_cast<std::uint16_t>(0x0006 + strip), descriptor);
    }

    // $CF5E installs both base pointers, then $CFA3 adjusts high before
    // low. Preserve the separate carry write used by zero-page snapshots.
    const auto family_index = static_cast<std::uint8_t>(palette_option_high << 1);
    const auto* family = assets ? assets->strips(palette_option_high) : nullptr;
    const auto base_low = family ? static_cast<std::uint8_t>(family->compatibility_base) : bus.read(static_cast<std::uint16_t>(0xCF74 + family_index));
    const auto base_high = family ? static_cast<std::uint8_t>(family->compatibility_base >> 8) : bus.read(static_cast<std::uint16_t>(0xCF75 + family_index));
    bus.write(0x0020, base_low); bus.write(0x0022, base_low);
    bus.write(0x0021, base_high); bus.write(0x0023, base_high);
    for (std::uint16_t strip = 0; strip < 2; ++strip) {
        const auto descriptor = state_.tile_lookup.row_descriptors[strip];
        auto high = static_cast<std::uint8_t>(base_high + (descriptor >> 5));
        bus.write(static_cast<std::uint16_t>(0x0021 + 2 * strip), high);
        const auto low_sum = static_cast<std::uint16_t>(base_low + ((descriptor & 0x1F) << 3));
        bus.write(static_cast<std::uint16_t>(0x0020 + 2 * strip), static_cast<std::uint8_t>(low_sum));
        if (low_sum > 0xFF) {
            ++high;
            bus.write(static_cast<std::uint16_t>(0x0021 + 2 * strip), high);
        }
        state_.tile_lookup.tile_lookup_addresses[strip] = static_cast<std::uint16_t>(
            (high << 8) | static_cast<std::uint8_t>(low_sum));
    }
    state_.cpu_x_known = true; state_.cpu_x_after = 2;
    return true;
}

bool RoomPaletteManager::decode_column_rows_unchecked(BootBus& bus, std::uint8_t palette_low,
    ColumnDecoder route) {
    // $CFC2/$C77C: consume live strip pointers before publishing each
    // shifted reference. RAM aliases see the earlier scratch stores.
    std::array<std::uint8_t, 15> references{};
    const auto* source_assets = bus.room_tile_assets(0);
    const auto* panorama = bus.panorama_assets(2);
    for (unsigned tile = 0; tile < references.size(); ++tile) {
        const auto binding = static_cast<std::uint16_t>(tile < 7 ? 0x20 : 0x22);
        const auto index = static_cast<std::uint8_t>(tile < 7 ? tile : tile - 7);
        const auto address = column_word(bus, binding);
        const auto reference = source_assets ? source_assets->reference(address, index) :
            panorama ? panorama->reference(address, index) : std::nullopt;
        const auto value = reference ? std::optional<std::uint8_t>(reference->packed) : detail::CpuDataSource(address).read(bus, index);
        if (!value) return false;
        references[tile] = static_cast<std::uint8_t>(*value << 2);
        bus.write(static_cast<std::uint16_t>(tile), references[tile]);
    }

    const auto return_bank = route == ColumnDecoder::Room ? bus.read(0xFB) : std::uint8_t{2};
    const auto pointer_table = static_cast<std::uint16_t>(route == ColumnDecoder::Room ? 0xD028 : 0xC7DC);
    bus.write(0xFB, 2); write_mmc1_prg_bank(bus, 2);
    const auto selector = static_cast<std::uint8_t>(palette_low << 1);
    const auto* assets = route == ColumnDecoder::Room ? bus.room_tile_assets(2) : nullptr;
    const auto* mapped_panorama = route == ColumnDecoder::PanZoom ? bus.panorama_assets(2) : nullptr;
    const auto* set = assets ? assets->tiles(palette_low) : mapped_panorama ? mapped_panorama->tiles(palette_low) : nullptr;
    const auto low = set ? static_cast<std::uint8_t>(set->compatibility_base) : bus.read(static_cast<std::uint16_t>(pointer_table + selector));
    bus.write(0xF6, low);
    const auto high = set ? static_cast<std::uint8_t>(set->compatibility_base >> 8) : bus.read(static_cast<std::uint16_t>(pointer_table + 1 + selector));
    bus.write(0xF7, high);
    for (unsigned tile = 0; tile < references.size(); ++tile) {
        auto offset = references[tile];
        for (unsigned component = 0; component < 4; ++component, ++offset) {
            const auto address = column_word(bus, 0xF6);
            const auto value = set && !set->graphics.empty() && address == set->compatibility_base ?
                std::optional<std::uint8_t>(set->graphics[offset / 4].tiles[offset % 4]) :
                detail::CpuDataSource(address).read(bus, offset);
            if (!value) return false;
            const auto row = 2 * tile + component / 2;
            auto& cache = (component & 1) == 0 ? state_.row_a : state_.row_b;
            cache[row] = *value;
            bus.write(static_cast<std::uint16_t>(((component & 1) == 0 ? 0x60 : 0x80) + row), *value);
        }
    }
    bus.write(0xFB, return_bank); write_mmc1_prg_bank(bus, return_bank);
    state_.cpu_x_known = true; state_.cpu_x_after = 0x1E;
    return true;
}

} // namespace golgo13::decomp
