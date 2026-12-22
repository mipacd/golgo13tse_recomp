#pragma once

#include "boot.hpp"

#include <array>
#include <cstdint>
#include <optional>

namespace golgo13::decomp {

class EncounterManager;

enum class RoomPaletteBaseResult : std::uint8_t { Complete, Scroll, Unsupported };

// $CF13's two independently selected tile strips. These bytes occupy
// temporary zero-page locations while the directional PPU rebuild runs.
struct RoomTileLookupState {
    std::array<std::uint8_t, 2> packed_row_offsets{}; // $00/$01
    std::array<std::uint16_t, 2> descriptor_table_addresses{}; // $02-$05
    std::array<std::uint8_t, 2> row_descriptors{}; // $06/$07
    std::array<std::uint16_t, 2> tile_lookup_addresses{}; // $20-$23
};

// Working state for fixed-bank $CCE9's cached nametable update. The two
// 30-byte rows and eight attribute bytes overlap general zero-page scratch,
// so this manager owns them only while the room palette path is active.
struct RoomPaletteState {
    // CPU X is live across $CCE9 -> $C196 -> $E939. These fields record
    // exits established by translated helpers; they are not mapped to RAM.
    bool cpu_x_known = false;
    std::uint8_t cpu_x_after = 0;
    std::uint8_t pending_tile_upload = 0; // $0015
    std::uint8_t row_address_low = 0;     // $001C
    std::uint8_t row_address_high = 0;    // $001D
    std::uint8_t attribute_address_low = 0;  // $001E, advanced eight times
    std::uint8_t attribute_address_high = 0; // $001F
    std::array<std::uint8_t, 30> row_a{}; // $0060-$007D
    std::array<std::uint8_t, 30> row_b{}; // $0080-$009D
    std::array<std::uint8_t, 8> attributes{}; // $00E0-$00E7
    RoomTileLookupState tile_lookup{};
};

class RoomPaletteManager {
public:
    const RoomPaletteState& state() const noexcept { return state_; }
    void restore(const RoomPaletteState& state) noexcept { state_ = state; }
    void import_legacy_state(BootBus& bus);
    void export_legacy_state(BootBus& bus) const;
    void increment_tile_upload_marker(BootBus& bus, std::uint8_t count);
    // $CE7E: select the tile-row and attribute PPU addresses for the
    // current 16-pixel scroll band from the fixed-bank ROM table.
    void select_scroll_band_addresses(BootBus& bus, std::uint8_t fine_scroll);
    // $CEDA: read one attribute from each of eight PPU rows into the
    // typed cache, preserving the dummy read and seven skipped bytes.
    void capture_scroll_band_attributes(BootBus& bus);
    // $CF13: resolve the two tile-strip lookup addresses from room data,
    // fine scroll and the room's decoded lookup-family selector.
    void prepare_tile_lookup(BootBus& bus, std::uint8_t coarse_scroll,
                             std::uint8_t fine_scroll,
                             std::uint8_t palette_option_high);
    // $CFC2-$D027: expand 15 tile references through the selected bank-two
    // graphics table into the two cached 30-tile rows. The selector comes
    // from the room record, not a fresh RAM lookup.
    void decode_tile_rows(BootBus& bus, std::uint8_t palette_option_low);
    // Atomic $CF13/$CFC2 entries. The decoder's physical mapping is
    // independent of the logical $FB shadow restored by $D022.
    bool try_prepare_tile_lookup(BootBus& bus, std::uint8_t coarse_scroll,
        std::uint8_t fine_scroll, std::uint8_t palette_option_high);
    bool try_decode_tile_rows(BootBus& bus, std::uint8_t palette_option_low,
        std::uint8_t incoming_prg_bank = 0);
    // Bank-two variants $C711/$C77C: direct column descriptors and their
    // distinct tile table. The row and attribute caches retain their layout.
    // Atomic actual-read validation admits RAM, mirrors and 16-bit wrap;
    // unsafe stack/peripheral sources return false without owner/bus changes.
    bool prepare_pan_zoom_tile_lookup(BootBus& bus, std::uint16_t stream,
                                      std::uint8_t coarse, std::uint8_t fine,
                                      std::uint8_t palette_high);
    bool decode_pan_zoom_tile_rows(BootBus& bus, std::uint8_t palette_low,
                                  std::uint8_t incoming_prg_bank = 2);
    // Checked $D042; import the owner after preceding cache/source changes.
    bool try_merge_scroll_band_attributes(BootBus& bus, std::uint8_t fine_scroll);
    void upload_pending_pan_zoom_tiles(BootBus& bus);
    // $D042-$D0AA: merge the palette bits of those references into the
    // eight captured attribute bytes for the selected fine-scroll half.
    void merge_scroll_band_attributes(BootBus& bus, std::uint8_t fine_scroll);

    // $CCE9 through $CD4F. Unknown bank-three targets propagate Unsupported
    // to the enclosing transaction; Scroll requests the directional tail.
    RoomPaletteBaseResult advance_base(BootBus& bus, EncounterManager& transition,
                                std::uint8_t palette_hold,
                                std::uint8_t fine_scroll,
                                std::uint8_t vertical_scroll,
                                std::uint8_t held_buttons,
                                std::uint8_t scene_selector,
                                std::uint8_t room_code,
                                std::optional<std::uint8_t> incoming_cpu_x = std::nullopt);

private:
    enum class ColumnDecoder { Room, PanZoom };
    bool decode_column_rows_unchecked(BootBus& bus, std::uint8_t palette_low,
        ColumnDecoder route);
    bool prepare_tile_lookup_unchecked(BootBus& bus, std::uint8_t coarse_scroll,
        std::uint8_t fine_scroll, std::uint8_t palette_option_high, bool checked_sources);
    bool prepare_pan_zoom_tile_lookup_unchecked(BootBus& bus, std::uint16_t stream,
        std::uint8_t coarse, std::uint8_t fine, std::uint8_t palette_high);
    bool decode_pan_zoom_tile_rows_unchecked(BootBus& bus, std::uint8_t palette_low);
    bool merge_scroll_band_attributes_unchecked(BootBus& bus,
        std::uint8_t fine_scroll, bool checked_sources);
    void decode_tile_rows_from_table(BootBus& bus, std::uint8_t selector,
                                     std::uint16_t pointer_table);
    void upload_cached_tiles(BootBus& bus); // $CD74-$CDDF
    RoomPaletteState state_{};
};

} // namespace golgo13::decomp
