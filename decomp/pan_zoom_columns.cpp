#include "room_palette.hpp"
#include "cpu_data_source.hpp"
#include "maze_preview_bus.hpp"
#include "banked_preview_bus.hpp"
#include "frame_flow.hpp"
#include "room_tile_assets.hpp"
#include "panorama_assets.hpp"

#include <cassert>

namespace golgo13::decomp {
namespace {
std::uint16_t lookup_word(BootBus& bus, std::uint16_t address) {
    return static_cast<std::uint16_t>(bus.read(address) | (bus.read(address + 1) << 8));
}
}

bool RoomPaletteManager::prepare_pan_zoom_tile_lookup(BootBus& bus,
    std::uint16_t stream, std::uint8_t coarse, std::uint8_t fine,
    std::uint8_t palette_high) {
    if(bus.execution_contract()==ExecutionContract::ExclusiveUpdate) {
        if(!prepare_pan_zoom_tile_lookup_unchecked(bus,stream,coarse,fine,palette_high))return false;
        import_legacy_state(bus);return true;
    }
    detail::MazePreviewBus memory(bus); auto preview = *this;
    if (!preview.prepare_pan_zoom_tile_lookup_unchecked(memory, stream, coarse,
            fine, palette_high) || !memory.valid()) return false;
    const bool result = prepare_pan_zoom_tile_lookup_unchecked(bus, stream, coarse, fine, palette_high);
    assert(result);
    if (result) import_legacy_state(bus);
    return result;
}

bool RoomPaletteManager::decode_pan_zoom_tile_rows(BootBus& bus,
    std::uint8_t palette_low, std::uint8_t incoming_prg_bank) {
    if(bus.execution_contract()==ExecutionContract::ExclusiveUpdate) {
        if(!decode_pan_zoom_tile_rows_unchecked(bus,palette_low))return false;
        import_legacy_state(bus);return true;
    }
    detail::BankedPreviewBus memory(bus, incoming_prg_bank); auto preview = *this;
    if (!preview.decode_pan_zoom_tile_rows_unchecked(memory, palette_low) || !memory.valid()) return false;
    const bool result = decode_pan_zoom_tile_rows_unchecked(bus, palette_low);
    assert(result);
    if (result) import_legacy_state(bus);
    return result;
}

bool RoomPaletteManager::try_merge_scroll_band_attributes(BootBus& bus, std::uint8_t fine_scroll) {
    if(bus.execution_contract()==ExecutionContract::ExclusiveUpdate) {
        if(!merge_scroll_band_attributes_unchecked(bus,fine_scroll,true))return false;
        import_legacy_state(bus);return true;
    }
    detail::MazePreviewBus memory(bus); auto preview = *this;
    if (!preview.merge_scroll_band_attributes_unchecked(memory, fine_scroll, true) || !memory.valid()) return false;
    const bool result = merge_scroll_band_attributes_unchecked(bus, fine_scroll, true);
    assert(result);
    if (result) import_legacy_state(bus);
    return result;
}

bool RoomPaletteManager::decode_pan_zoom_tile_rows_unchecked(BootBus& bus, std::uint8_t family) {
    return decode_column_rows_unchecked(bus, family, ColumnDecoder::PanZoom);
}

bool RoomPaletteManager::prepare_pan_zoom_tile_lookup_unchecked(BootBus& bus,
    std::uint16_t stream, std::uint8_t coarse, std::uint8_t fine,
    std::uint8_t palette_high) {
    // $C711 chooses a pair directly in the room's 128-byte column list.
    const auto page = static_cast<std::uint8_t>(coarse + (state_.pending_tile_upload == 1 ? 0 : 1));
    const auto offset = static_cast<std::uint8_t>(((page & 3) << 5) | ((fine & 0xF0) >> 3));
    bus.write(0, static_cast<std::uint8_t>((page & 3) << 5));
    const auto* assets = bus.panorama_assets(2);
    for (unsigned i = 0; i < 2; ++i) {
        const auto owned = assets ? assets->stream_byte(stream, static_cast<std::uint8_t>(offset + i)) : std::nullopt;
        const auto value = owned ? owned : detail::CpuDataSource(stream).read(bus,
            static_cast<std::uint8_t>(offset + i));
        if (!value) return false;
        state_.tile_lookup.packed_row_offsets[i] = *value;
        bus.write(i, state_.tile_lookup.packed_row_offsets[i]);
    }
    const auto* family = assets ? assets->strips(palette_high) : nullptr;
    const auto base = family ? family->compatibility_base : lookup_word(bus, static_cast<std::uint16_t>(
        0xC75B+static_cast<std::uint8_t>(palette_high << 1)));
    // The ROM seeds both low bytes before either high byte.
    for (unsigned i = 0; i < 2; ++i) bus.write(0x20+2*i, static_cast<std::uint8_t>(base));
    for (unsigned i = 0; i < 2; ++i) bus.write(0x21+2*i, static_cast<std::uint8_t>(base >> 8));
    for (unsigned i = 0; i < 2; ++i) {
        const auto packed = state_.tile_lookup.packed_row_offsets[i];
        auto high = static_cast<std::uint8_t>((base >> 8) + (packed >> 5));
        bus.write(0x21+2*i, high);
        const unsigned low = (base & 0xFF) + static_cast<std::uint8_t>(packed << 3);
        bus.write(0x20+2*i, static_cast<std::uint8_t>(low));
        if (low > 255) { ++high; bus.write(0x21+2*i, high); }
        state_.tile_lookup.tile_lookup_addresses[i] = static_cast<std::uint16_t>(
            (high << 8) | static_cast<std::uint8_t>(low));
    }
    state_.cpu_x_known = true; state_.cpu_x_after = 2;
    return true;
}

bool RoomPaletteManager::merge_scroll_band_attributes_unchecked(
    BootBus& bus, std::uint8_t fine_scroll, bool checked_sources) {
    // $D042-$D080: the first strip contributes seven tile references and
    // the second contributes eight. Each reference carries two palette
    // bits above its six-bit tile index. Two references share one byte;
    // the last attribute receives only the fifteenth reference.
    const auto palette_bits = [this, &bus, checked_sources](std::uint16_t tile) -> std::optional<std::uint8_t> {
        const std::uint16_t strip = tile < 7 ? 0 : 1;
        const std::uint16_t index = tile < 7 ? tile : tile - 7;
        const auto binding = static_cast<std::uint16_t>(0x20 + 2 * strip);
        const auto address = checked_sources ? lookup_word(bus, binding) :
            state_.tile_lookup.tile_lookup_addresses[strip];
        const auto* assets = bus.room_tile_assets(0);
        const auto* panorama = bus.panorama_assets(2);
        const auto owned = assets ? assets->reference(address, static_cast<std::uint8_t>(index)) :
            panorama ? panorama->reference(address, static_cast<std::uint8_t>(index)) : std::nullopt;
        const auto value = owned ? std::optional<std::uint8_t>(owned->packed) : checked_sources ? detail::CpuDataSource(address).read(bus,
            static_cast<std::uint8_t>(index)) :
            std::optional<std::uint8_t>(bus.read(static_cast<std::uint16_t>(address + index)));
        if (!value) return std::nullopt;
        return static_cast<std::uint8_t>(*value >> 6);
    };
    std::array<std::uint8_t, 8> patches{};
    for (std::uint16_t attribute = 0; attribute < patches.size(); ++attribute) {
        const auto low = palette_bits(static_cast<std::uint16_t>(attribute * 2));
        if (!low) return false;
        std::uint8_t patch = *low;
        bus.write(attribute, patch);
        if (attribute < 7) {
            const auto high = palette_bits(static_cast<std::uint16_t>(attribute * 2 + 1));
            if (!high) return false;
            patch = static_cast<std::uint8_t>(patch | (*high << 4));
            bus.write(attribute, patch);
        }
        patches[attribute] = patch;
    }

    // $D081-$D0AA: bit $10 selects the other 16-pixel half of each
    // attribute byte. ASL twice moves the patch from bits 0-1/4-5 to
    // bits 2-3/6-7; the existing opposite half is retained.
    const bool upper_half = (fine_scroll & 0x10) != 0;
    for (std::uint16_t attribute = 0; attribute < patches.size(); ++attribute) {
        std::uint8_t patch = patches[attribute];
        if (upper_half) {
            patch = static_cast<std::uint8_t>(patch << 1);
            bus.write(attribute, patch);
            patch = static_cast<std::uint8_t>(patch << 1);
            bus.write(attribute, patch);
        }
        state_.attributes[attribute] = static_cast<std::uint8_t>(
            (state_.attributes[attribute] & (upper_half ? 0x33 : 0xCC)) | patch);
        bus.write(static_cast<std::uint16_t>(0x00E0 + attribute),
                  state_.attributes[attribute]);
    }
    // $D0AA returns after the eight-attribute loop with X=$08.
    state_.cpu_x_known = true;
    state_.cpu_x_after = 8;
    return true;
}

} // namespace golgo13::decomp

