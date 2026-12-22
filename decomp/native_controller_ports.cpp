#include "native_controller_ports.hpp"

namespace golgo13::decomp {

void NativeControllerPorts::latch_buttons() noexcept {
    for (auto& pad : state_.pads) pad.shift_register = pad.held_buttons;
}

void NativeControllerPorts::set_held_buttons(std::uint8_t player_one,
    std::uint8_t player_two) noexcept {
    state_.pads[0].held_buttons = player_one;
    state_.pads[1].held_buttons = player_two;
    if (state_.strobe) latch_buttons();
}

void NativeControllerPorts::write_strobe(std::uint8_t value) noexcept {
    const bool next_strobe = (value & 1) != 0;
    if (state_.strobe || next_strobe) latch_buttons();
    state_.strobe = next_strobe;
}

std::uint8_t NativeControllerPorts::read_pad(unsigned port, std::uint8_t cpu_open_bus,
    std::uint8_t peripheral_pins) noexcept {
    auto& pad = state_.pads[port];
    const auto bit = static_cast<std::uint8_t>((state_.strobe ? pad.held_buttons : pad.shift_register) & 1);
    if (!state_.strobe)
        pad.shift_register = static_cast<std::uint8_t>((pad.shift_register >> 1) | 0x80);
    return static_cast<std::uint8_t>((cpu_open_bus & 0xE0) | (peripheral_pins & 0x1E) | bit);
}

std::uint8_t NativeControllerPorts::read_player_one(std::uint8_t cpu_open_bus,
    std::uint8_t peripheral_pins) noexcept {
    return read_pad(0, cpu_open_bus, peripheral_pins);
}

std::uint8_t NativeControllerPorts::read_player_two(std::uint8_t cpu_open_bus,
    std::uint8_t peripheral_pins) noexcept {
    return read_pad(1, cpu_open_bus, peripheral_pins);
}

} // namespace golgo13::decomp
