#pragma once

#include <cstdint>
#include "screen_layout.hpp"

namespace golgo::host {
// Host preference, deliberately separate from machine save-state data.
void initialize_edge_capture();
void begin_screen_frame();
void set_screen_fill(bool enabled);
bool screen_fill_enabled();
void set_aspect_ratio(AspectRatio aspect);
AspectRatio aspect_ratio();
ScreenLayout current_screen_layout();
const std::uint32_t* present_screen(const std::uint32_t* original, int& width, int height);
}
