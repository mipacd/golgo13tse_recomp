#pragma once
#include "tile_frame.hpp"

namespace golgo13::dreamcast {
// Each 8x8 tile sits inside a 16x16 cell with four replicated border texels
// on every side. Sampling just outside an edge cannot pick up another tile.
inline constexpr unsigned tile_atlas_size=512,tile_atlas_tiles=1024,tile_atlas_pages=8;
inline constexpr unsigned tile_atlas_cell=16,tile_atlas_border=4;
inline unsigned tile_atlas_page(unsigned tile) noexcept {return tile/tile_atlas_tiles;}
struct TileAtlasCoordinates {float u0,v0,u1,v1;};
// Exact source texel boundaries can interpolate a few float ULPs below the
// intended value,
// particularly with the 2.5x horizontal scale. Bias toward the interior of the
// selected texel, reversing U's direction for a flipped sprite. This is 1/1024
// of a texel, not a half-texel inset: the source span and scale stay unchanged.
inline TileAtlasCoordinates tile_atlas_coordinates(const native::TileQuad& quad) noexcept {
    constexpr float bias=1.f/1024.f;
    const unsigned tile_x=(quad.tile%32)*tile_atlas_cell+tile_atlas_border;
    const unsigned tile_y=((quad.tile%tile_atlas_tiles)/32)*tile_atlas_cell+tile_atlas_border;
    const float direction=quad.flip_x ? -1.f : 1.f;
    const float first=quad.flip_x ? 8-quad.source_x : quad.source_x;
    const float start=tile_x+first+direction*bias;
    return {start/tile_atlas_size,(tile_y+quad.source_y+bias)/tile_atlas_size,
        (start+direction*quad.width)/tile_atlas_size,(tile_y+quad.source_y+quad.height+bias)/tile_atlas_size};
}
} // namespace golgo13::dreamcast
