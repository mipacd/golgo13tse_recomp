#pragma once
#include "overworld_map.hpp"
namespace golgo::host {
OverworldMap& overworld_map();
void observe_overworld_frame(bool restart);
}
