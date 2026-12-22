#pragma once
#include <cstdint>

namespace golgo::host {
void enable_wide_projectiles(bool enabled);
void reset_wide_projectiles();
void begin_wide_projectile_frame();
void capture_wide_projectile_row(unsigned y, int camera, int left_margin,
                                 int width, std::uint16_t* pixels);
}
