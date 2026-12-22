#pragma once

#include <array>
#include <cstdint>

namespace golgo13::decomp {

struct NativeControllerPortState {
    std::uint8_t held_buttons = 0;
    std::uint8_t shift_register = 0;
};

struct NativeControllerPortsState {
    std::array<NativeControllerPortState, 2> pads{};
    bool strobe = false;
};

// Two standard NES pads at the semantic I/O boundary. Buttons use the same
// A/B/Select/Start/Up/Down/Left/Right bit order as InputFrame (bits 0..7).
// Each read represents a completed, settled serial access. A hardware host
// still owns APU-phase timing, DMA retries and platform controller polling.
class NativeControllerPorts {
public:
    const NativeControllerPortsState& state() const noexcept { return state_; }
    NativeControllerPortsState snapshot() const noexcept { return state_; }
    void restore(const NativeControllerPortsState& state) noexcept { state_ = state; }

    // Called by the host after remapping/autofire policy. Changing buttons
    // while strobe is low does not replace an in-progress latched poll.
    void set_held_buttons(std::uint8_t player_one, std::uint8_t player_two) noexcept;
    // Route writes to $4016 here. Writes to $4017 belong to the APU.
    void write_strobe(std::uint8_t value) noexcept;
    // D0 is the pad; D1-D4 are separate injected peripheral pins. Upper bits
    // come from the CPU data latch. Reads of one pad never clock the other.
    std::uint8_t read_player_one(std::uint8_t cpu_open_bus,
                                  std::uint8_t peripheral_pins = 0) noexcept;
    std::uint8_t read_player_two(std::uint8_t cpu_open_bus,
                                  std::uint8_t peripheral_pins = 0) noexcept;

private:
    NativeControllerPortsState state_{};
    void latch_buttons() noexcept;
    std::uint8_t read_pad(unsigned port, std::uint8_t cpu_open_bus,
                          std::uint8_t peripheral_pins) noexcept;
};

} // namespace golgo13::decomp
