#pragma once

#include "room_parameters.hpp"
#include <array>
#include <cstdint>
#include <optional>
#include <vector>

namespace golgo13::decomp {

// Pure immutable room graphics data. No bus, mapper, PPU or platform is needed
// to query a column; compatibility addresses belong only to the game bridge.
class RoomTileAssets {
public:
    struct Reference {
        std::uint8_t packed = 0;
        std::uint8_t graphic() const noexcept { return packed & 63; }
        std::uint8_t palette() const noexcept { return packed >> 6; }
    };
    struct Quad { std::array<std::uint8_t, 4> tiles{}; }; // TL, TR, BL, BR
    struct ScrollBand { std::uint16_t tiles = 0, attributes = 0; };
    struct StripFamily {
        std::uint16_t compatibility_base = 0;
        std::vector<Reference> references; // 256 descriptors, eight references each
    };
    struct TileSet {
        std::uint16_t compatibility_base = 0;
        std::vector<Quad> graphics; // 64 four-tile records
    };
    struct Column {
        std::array<Reference, 15> references{};
        std::array<std::uint8_t, 30> left{}, right{};
    };
    explicit RoomTileAssets(const std::vector<std::uint8_t>& program);
    std::optional<std::uint8_t> descriptor(std::uint8_t packed_page, std::uint8_t fine_scroll) const noexcept;
    const StripFamily* strips(std::uint8_t family) const noexcept;
    const TileSet* tiles(std::uint8_t family) const noexcept;
    const ScrollBand* scroll_band(std::uint8_t fine_scroll) const noexcept;
    // Resolve a live compatibility pointer only within decoded immutable
    // strip data. Unknown/RAM-backed sources retain the checked reader.
    std::optional<Reference> reference(std::uint16_t base, std::uint8_t offset) const noexcept;
    // Zero-based 16-pixel columns within the parameter-page extent. Scripted
    // transitions/camera limits are separate; this is not a passability test.
    // Columns past the supplied extent return unknown instead of wrapping.
    std::optional<Column> column(const RoomParameterBlock& parameters, unsigned parameter_words,
        std::uint8_t layout_family, std::uint8_t tile_family, unsigned index) const noexcept;
private:
    std::array<std::array<std::uint8_t, 16>, 256> descriptors_{};
    std::array<StripFamily, 8> strips_{};
    std::array<TileSet, 13> tiles_{};
    std::array<ScrollBand, 16> bands_{};
    bool valid_ = false;
};
}
