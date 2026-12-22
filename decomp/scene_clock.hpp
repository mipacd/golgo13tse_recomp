#pragma once

#include <cstdint>

namespace golgo13::decomp {

struct BootBus;

// The fixed-bank gameplay clock. These are wrapping NES counters, not wall time.
struct GameplayClockState {
    std::uint8_t frame = 0;
    std::uint8_t second = 0;
    std::uint8_t minute = 0;
};

class GameplayClock {
public:
    const GameplayClockState& state() const noexcept { return state_; }
    void restore(const GameplayClockState& state) noexcept { state_ = state; }

    // Pure rules for scene logic and portable snapshots.
    void advance() noexcept;
    void align_even_frame() noexcept { state_.frame &= 0xFE; }

    // Only this bridge knows the original clock RAM addresses. The narrow
    // methods preserve the ROM's write order around phase-one PPU work.
    void import_legacy_state(BootBus& bus);
    void export_legacy_state(BootBus& bus) const;
    void synchronize_frame(BootBus& bus);
    void advance(BootBus& bus);
    // Bank-four $8039 increments only the frame byte, not $11/$12.
    void advance_frame_only(BootBus& bus);
    void align_even_frame(BootBus& bus);

private:
    GameplayClockState state_{};
};

} // namespace golgo13::decomp
