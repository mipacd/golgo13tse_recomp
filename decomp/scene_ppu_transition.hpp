#pragma once

#include "boot.hpp"

#include <cstdint>

namespace golgo13::decomp {

// PRG bank three, $8081: the scene PPU transition dispatches on $0421.
// Uses the byte-wrapped actual word; zero means an unclassified target.
// Callers map PRG bank three first.
std::uint16_t scene_ppu_state_target(BootBus& bus);

// PRG bank three, $8261-$827B: position the transition's nametable cursor
// from coarse scroll $19. Called by state zero at $8094.
void initialize_scene_ppu_cursor(BootBus& bus);

} // namespace golgo13::decomp
