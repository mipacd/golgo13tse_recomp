#pragma once

#include <cstdint>
#include <optional>

namespace golgo13::decomp {

// Addresses identify original handler behavior independently of the raw
// low-six-bit type that selected the word at $8E36.
enum class MazeAttackHandler : std::uint16_t {
    Miss = 0x8E90,
    MatchAim = 0x8E92,
    Hit = 0x8E9C,
    MatchAimBelowTop = 0x8EA8,
    MatchAimAtGraphicZero = 0x8EB4,
    MatchAimAlternate = 0x8EBE
};

inline std::optional<MazeAttackHandler> classify_maze_attack(std::uint16_t address) {
    switch (address) {
    case 0x8E90: case 0x8E92: case 0x8E9C:
    case 0x8EA8: case 0x8EB4: case 0x8EBE:
        return static_cast<MazeAttackHandler>(address);
    default: return std::nullopt;
    }
}

} // namespace golgo13::decomp
