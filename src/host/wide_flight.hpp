#pragma once
#include <cstdint>

namespace golgo::host {
void enable_wide_flight(bool enabled);
void reset_wide_flight();
void begin_wide_flight_frame();
bool wide_flight_picture();
int wide_player_world_x();
void capture_wide_flight_row(unsigned y,int camera,int margin,int width,std::uint16_t* pixels);
}
