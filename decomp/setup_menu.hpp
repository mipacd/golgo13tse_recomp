#pragma once

#include "boot.hpp"
#include "sprite_motion.hpp"

#include <array>
#include <cstdint>
#include <optional>

namespace golgo13::decomp {

// Phase-zero selector one owns two cursor sprites at $02D8-$02DF.
struct SetupMenuState {
    std::array<SpriteRecord, 2> cursors{};
};

struct SetupMenuResult {
    std::uint8_t choice = 0;
    bool confirmed = false;
};

class SetupMenuManager {
public:
    const SetupMenuState& state() const noexcept { return state_; }
    void restore(const SetupMenuState& state) noexcept { state_ = state; }
    void import_legacy_state(BootBus& bus);
    void export_legacy_state(BootBus& bus) const;

    // Fixed-bank $FDAA-$FE35, entered by phase-zero selector one.
    SetupMenuResult advance(BootBus& bus, std::uint8_t choice,
                            std::uint8_t held_buttons,
                            std::uint8_t pressed_buttons,
                            std::uint8_t frame_counter);

    // $FE8C contains terminated (room choice, sound variant) pairs.
    // A missing choice retains the previous PhaseState variant.
    std::optional<std::uint8_t> sound_variant_for_choice(
        BootBus& bus, std::uint8_t choice) const;

private:
    void update_cursors(BootBus& bus, std::uint8_t choice);
    SetupMenuState state_{};
};

} // namespace golgo13::decomp
