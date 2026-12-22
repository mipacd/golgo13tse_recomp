#pragma once

#include "boot.hpp"
#include "sprite_motion.hpp"

#include <array>
#include <cstdint>

namespace golgo13::decomp {

// Fixed-bank $C929 renders one of two four-sprite HUD groups each frame.
// The first counter occupies $38/$39; the second is the ammunition pair
// already owned by SpriteMotionManager.
struct HudState {
    std::uint16_t primary_count = 0;
    std::array<SpriteRecord, 8> sprites{}; // OAM $02E0-$02FF
};

class HudManager {
public:
    const HudState& state() const noexcept { return state_; }
    HudState snapshot() const noexcept { return state_; }
    void restore(const HudState& state) noexcept { state_ = state; }

    void import_legacy_state(BootBus& bus);
    void export_legacy_state(BootBus& bus) const;
    void advance(BootBus& bus, std::uint8_t phase,
                 std::uint8_t frame_counter, std::uint16_t ammunition);
    // Bank-four $90D9: hide each digit whose current tile is $FE.
    void hide_blank_maze_digits(BootBus& bus);

private:
    HudState state_{};
};

} // namespace golgo13::decomp
