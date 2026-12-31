#pragma once
#include <array>
#include <cstdint>
#include <string>

namespace golgo13::native {
using StartupErrorPixels=std::array<std::uint32_t,480*272>;
// Uses the authored UI font, independent of cartridge data and the game host.
void draw_startup_error(StartupErrorPixels&,const std::string&,bool controller);
// Owns a minimal SDL window until a fresh dismiss button is pressed. Returns
// false on video failure, leaving SDL_GetError available to the fatal logger.
bool show_startup_error(const std::string&,const char* driver=nullptr,bool fullscreen=false);
}
