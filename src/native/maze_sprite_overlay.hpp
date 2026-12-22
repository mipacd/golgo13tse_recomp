#pragma once
#include "maze_room.hpp"
#include "tile_frame.hpp"
#include <array>
#include <vector>

namespace golgo13::native {
struct MazeSpritePolicy {
    std::array<bool,64> suppressed{},grenades{};
};
struct MazeOverlayTile {
    TileQuad quad;
    // ARGB; zero means transparent. Native black sprite details stay opaque.
    std::array<std::uint32_t,4> colors{};
};
struct MazeOverlayRectangle {
    unsigned x=0,y=0,width=0,height=0;
    std::uint32_t color=0;
};
struct MazeSpriteOverlay {
    std::vector<MazeOverlayTile> tiles;
    std::vector<MazeOverlayRectangle> counters;
};
MazeSpritePolicy maze_sprite_policy(const decomp::MazeRoomState& state) noexcept;
// Presentation commands only. No scene rasterization, hardware globals or
// framebuffer readback. Actor layers must have been requested on TileFrame.
MazeSpriteOverlay maze_sprite_overlay(const TileFrame& frame,
    const std::vector<std::uint8_t>& characters,const MazeSpritePolicy& policy);
}
