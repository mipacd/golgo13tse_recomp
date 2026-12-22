#pragma once
#include "maze_room.hpp"
#include "maze_world.hpp"
#include "maze_visual_assets.hpp"
#include "maze_scene.hpp"
#include <array>

namespace golgo13::native {
// Complete value input to a GPU maze renderer. No bus, emulator global,
// program-pointer lookup or platform handle is needed to sample this scene.
golgo::host::MazeSceneInput maze_scene_input(bool active,const decomp::MazeWorld& world,
    const decomp::MazeVisualAssets& visuals,const decomp::MazeRoomState& state,
    const std::array<std::uint16_t,32>& colors,std::uint8_t mask,bool remember_walls) noexcept;
}
