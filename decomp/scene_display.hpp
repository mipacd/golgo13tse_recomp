#pragma once

#include <cstdint>

namespace golgo13::decomp {

enum class BackgroundSource : std::uint8_t { Scroll, VideoAddress };

// Logical rows in the original 256x240 image. A band consumes the completed
// scene's tiles/palette/OAM, without scheduling instructions or PPU dots.
// VideoAddress starts its source at the band's first row; Scroll retains the
// full-screen scroll origin. This compatibility descriptor can later carry
// decoded asset coordinates when the remaining register bridge is retired.
struct BackgroundBand {
    std::uint16_t first_row=0,end_row=240;
    BackgroundSource source=BackgroundSource::Scroll;
};

struct MazeDisplayLayout {
    static constexpr std::uint16_t compass_top=192;
    static constexpr std::uint16_t lower_padding_top=230;
    static constexpr std::uint16_t bottom_padding_top=234;
    static constexpr std::uint16_t image_bottom=240;
};

struct SpriteRasterLayout {
    // Row-level representation of fixed opening and pause raster delays.
    // OAM Y precedes the sprite by one row. Transparent leading rows do not
    // trigger the hit; a known marker supplies its first opaque row separately.
    static constexpr std::uint16_t after_sprite_delay(std::uint8_t y,unsigned rows,
                                                     unsigned marker_row=0) noexcept {
        const unsigned end=unsigned(y)+1+marker_row+rows;
        return static_cast<std::uint16_t>(end<240 ? end : 240);
    }
};

struct PauseDisplayLayout {
    // The pause handler changes CHR1 through serial MMC1 stores after the hit
    // and again after its delay. Their settling rows are part of the visible
    // split: the original Y=$3E marker yields sky [0,64), portrait [64,168),
    // then text. Switching at the hit/delay alone exposes wrong-bank tiles.
    static constexpr std::uint16_t sky_end(std::uint8_t marker_y) noexcept {
        return SpriteRasterLayout::after_sprite_delay(marker_y,1);
    }
    static constexpr std::uint16_t portrait_end(std::uint8_t marker_y) noexcept {
        return SpriteRasterLayout::after_sprite_delay(marker_y,105);
    }
};

} // namespace golgo13::decomp
