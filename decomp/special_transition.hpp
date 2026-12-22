#pragma once

#include "boot.hpp"
#include "sprite_motion.hpp"

#include <array>
#include <cstdint>

namespace golgo13::decomp {

class AudioSequenceManager;

// $DC48/$DE15/$DED0 temporarily reuse OAM $025C-$02DF and palette $0140.
// Keep this state separate from ordinary player and encounter sprites.
struct SpecialTransitionState {
    std::array<SpriteRecord, 33> visual_sprites{};
    std::array<std::uint8_t, 16> background_palette{};
    std::uint16_t template_address = 0; // zero-page $02/$03
    std::uint8_t base_y = 0;             // zero-page $04
    std::uint8_t base_x = 0;             // zero-page $05
    std::uint8_t work_00 = 0;            // zero-page $00 on $DE15 early frames
    std::uint8_t exit_sprite_latch = 0;  // $0139, stops the $DED0 extra sprite
};

struct SpecialTransitionResult {
    std::uint8_t timer = 0;
    bool enter_bank_two = false;
    bool return_to_setup = false;
    // $DC77/$DC87/$DDE1 establish X on every animation path; phase $0C
    // returns directly to RTI, so no audio scan overwrites this register.
    std::uint8_t cpu_x_after = 0;
};

class SpecialTransitionManager {
public:
    const SpecialTransitionState& state() const noexcept { return state_; }
    void restore(const SpecialTransitionState& state) noexcept { state_ = state; }
    void import_legacy_state(BootBus& bus);
    void export_legacy_state(BootBus& bus) const;

    // Fixed bank $DC48: advance the ordinary special-room transition.
    SpecialTransitionResult advance_fade(BootBus& bus, std::uint8_t timer,
        const SpriteRecord& player, std::uint8_t frame_counter,
        AudioSequenceManager& audio);
    // Fixed bank $DE15: advance the alternate special-room formation.
    SpecialTransitionResult advance_formation(BootBus& bus, std::uint8_t timer,
        std::uint8_t frame_counter, AudioSequenceManager& audio);
    // Fixed bank $DED0: room $77's exit animation and phase-zero return.
    SpecialTransitionResult advance_exit(BootBus& bus, std::uint8_t timer,
        const SpriteRecord& player, std::uint8_t frame_counter,
        AudioSequenceManager& audio);

private:
    void hide_visual_sprites(BootBus& bus);
    void draw_template(BootBus& bus, std::uint8_t timer,
                       const SpriteRecord& player);
    void update_palette(BootBus& bus, std::uint8_t frame_counter);
    SpecialTransitionState state_{};
};

} // namespace golgo13::decomp
