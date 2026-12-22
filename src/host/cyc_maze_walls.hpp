#pragma once
#include "destroyed_maze_walls.hpp"
namespace golgo::host {
void set_remember_maze_walls(bool enabled);
bool remember_maze_walls_enabled();
bool remember_maze_walls_preference();
const DestroyedMazeWalls& destroyed_maze_walls();
void observe_destroyed_maze_walls();
void clear_destroyed_maze_walls();
}
