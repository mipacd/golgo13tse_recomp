#pragma once

#include <cstdint>

namespace golgo13::decomp {

// $C081 dispatches using the full PRG shadow after reapplying its mapper
// bits. These are engine routes, not room-code or visible-mode enums.
// In the annotated FCEUX corpus, Opening also carries assassination help
// and aiming ($0500=$2F/$39), with retained phase $04. Encounter covers
// bank-three cutscene work; neither name alone identifies a visible scene.
enum class InterruptRoute : std::uint8_t {
    Room = 0, Pause = 1, PanZoom = 2, Encounter = 3,
    Maze = 4, Opening = 5, Objects = 6
};

struct NativeInterruptResult {
    InterruptRoute route = InterruptRoute::Room;
    std::uint8_t cpu_x = 0; // Live X at RTI, or at reset's idle-loop entry.
    bool stage_completed = false; // One completed update's semantic event.
};

} // namespace golgo13::decomp
