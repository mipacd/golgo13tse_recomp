#pragma once

#include "boot.hpp"

#include <cstdint>

namespace golgo13::decomp {

class AudioSequenceManager;
class OpeningEngineManager;
class SpriteMotionManager;

// Fixed-bank $E883 reuses bytes that other phases interpret differently.
// Health $0038/$0039 is also shared with bank-four maze ammunition exchange;
// fade and alert fields retain their fixed-bank gameplay meanings.
struct GameplayVitalsState {
    // Captures show only high=0, but ROM damage/normalization also handles
    // high!=0. Preserve both bytes and each route's low-only/full-word rules.
    std::uint16_t health = 0;       // $0038/$0039, low byte first
    std::uint8_t fade_step = 0;     // $013D
    std::uint8_t alert_active = 0;  // $0117
};

class GameplayVitalsManager {
public:
    const GameplayVitalsState& state() const noexcept { return state_; }
    void restore(const GameplayVitalsState& state) noexcept { state_ = state; }
    void import_legacy_state(BootBus& bus);
    void export_legacy_state(BootBus& bus) const;
    void seed_protected_health(BootBus& bus);
    void begin_scene() noexcept {
        state_.fade_step = 0;
        state_.alert_active = 0;
    }
    // Fixed-bank $E85E: restore health and halve ammunition for retry.
    void prepare_retry(BootBus& bus, SpriteMotionManager& sprites,
                       std::uint8_t pending_room);
    // Bank-four $8D5D: exchange one low health byte for maze ammunition.
    void spend_low_health_for_maze_ammo(BootBus& bus);
    // Bank-four $A4FB: health pickup writes only the low health byte.
    void restore_maze_health_low(BootBus& bus);
    void add_maze_health_low(BootBus& bus, std::uint8_t amount);
    void damage_maze_health(BootBus& bus, std::uint8_t amount);
    // Bank-two $8419: store low-byte subtraction, clamp a borrow to zero,
    // and leave the high health byte untouched.
    void damage_pan_zoom_health(BootBus& bus, std::uint8_t amount);
    // Bank-one $AE43: low-byte pickup, including the pre-clamp sum write.
    void add_pan_zoom_health(BootBus& bus, std::uint8_t amount);
    // $88C1: any nonzero high byte rebases health to $00C8, high first.
    bool normalize_pan_zoom_health(BootBus& bus);
    void clear_pan_zoom_death_fade(BootBus& bus);
    // $81A2: a nonzero high byte or low >= $C9 clears both bytes and
    // requests frame $1F. Low-byte zero alone does not take this branch.
    bool finish_maze_health_check(BootBus& bus);
    // $E883/$E916: alert sounds, death palette, periodic health decrement,
    // and bank-five death handoff. Returns true on the handoff tick.
    bool advance(BootBus& bus, std::uint8_t seconds, std::uint8_t minutes,
                 std::uint8_t active_room, AudioSequenceManager& audio,
                 OpeningEngineManager& opening);

private:
    GameplayVitalsState state_{};
};

} // namespace golgo13::decomp
