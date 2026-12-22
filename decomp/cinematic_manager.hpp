#pragma once

#include "boot.hpp"

#include <array>
#include <cstdint>

namespace golgo13::decomp {

// Fixed-bank $E8D3 palette step shared by phase-six visuals and death fade.
void apply_fixed_bank_palette_fade(BootBus& bus, std::uint8_t step);

// Phase-six $DF44 reuses $29 after the pending room has been consumed.
// Among the 79 named bank-zero descriptors, $25/$26 select code three. The CDL
// marks $25's data and this routine's code, but no annotated capture names
// their visible scene. See fceux_room_record_provenance.md; keep phase six
// distinct from the captured bank-five assassination route.
// $38 is also displayed by the HUD and is synchronized through the scene
// controller's legacy bridge after each cinematic update.
struct CinematicState {
    std::uint8_t sequence_frame = 0; // $0029
    std::uint8_t screen_position = 0; // $0038
    std::uint8_t palette_step = 0;    // $013D
    std::uint8_t color_selector = 0;  // $0157
    std::array<std::uint8_t, 15> opening_oam_tiles{}; // $0205 + 4*i
};

class CinematicManager {
public:
    const CinematicState& state() const noexcept { return state_; }
    void restore(const CinematicState& state) noexcept { state_ = state; }
    void clear_scene_palette_step() noexcept { state_.palette_step = 0; }
    void mirror_scene_palette_step(BootBus& bus) const;
    void import_legacy_state(BootBus& bus);
    void export_legacy_state(BootBus& bus) const;

    // Fixed bank $DF44 with its $E018/$E042/$E05E/$E079 helpers.
    void advance_phase_six(BootBus& bus, std::uint8_t frame_counter);

private:
    void update_palette(BootBus& bus);
    CinematicState state_{};
};

} // namespace golgo13::decomp
