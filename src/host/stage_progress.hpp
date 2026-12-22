#pragma once

#include <cstdint>

namespace golgo::host {
// A read-only observation at the playable backend boundary. The variant is
// a progression/music selector, NOT an act number. $D379 increments it only
// when the completed scene's ROM descriptor has bit 7 set.
struct StageProgress {
    std::uint8_t phase = 0;
    std::uint8_t scene_step = 0;
    std::uint8_t program_bank = 0;
    std::uint8_t scene_flags = 0;
    std::uint8_t variant = 0;
    std::uint8_t player_tile = 0;
    std::uint8_t player_x = 0;
    std::uint8_t scene_work_a = 0;
    std::uint8_t scene_work_b = 0;
};

// Distinguishes $D379's successful progression from setup ($FE5E), retry
// selection ($E6B5), same-stage scenes and an ordinary room/mode change.
inline bool completed_stage(const StageProgress& before, const StageProgress& after) {
    return before.program_bank == 0 && before.phase == 7 && before.scene_step >= 8 &&
           (before.scene_flags & 0x80) != 0 &&
           after.program_bank == 0 && after.phase == 7 && after.scene_step == before.scene_step &&
           after.variant == static_cast<std::uint8_t>(before.variant + 1) &&
           after.player_tile == 0xA1 && after.player_x == 0x10 &&
           after.scene_work_a == 0 && after.scene_work_b == 0;
}
} // namespace golgo::host
