#pragma once
#include <cstdint>
namespace golgo13::native {
// Authored portable 5x7 UI glyph, seven rows with five low bits per row.
const std::uint8_t* ui_glyph(char c);
}
