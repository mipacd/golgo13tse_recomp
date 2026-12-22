#pragma once

#include "boot.hpp"
#include <array>

namespace golgo13::decomp {

// Stage three reuses $60-$68: initially a template pointer and RAM PPU
// packet, then two border cursors and tile values. Keep the shared bytes
// together so snapshots preserve both interpretations.
struct EncounterDrawingState {
    std::uint16_t leading_cursor = 0;  // $60/$61; template pointer before borders.
    std::uint16_t trailing_cursor = 0; // $62/$63.
    std::array<std::uint8_t,5> strip_packet{}; // $64-$68: high, low, control, value, end.
    std::array<std::uint8_t,6> border_attributes{}; // $50-$55, input from capture.
    bool retained = false;
    std::uint8_t& leading_tile() noexcept { return strip_packet[0]; }
    std::uint8_t& trailing_tile() noexcept { return strip_packet[1]; }
    void import_legacy_state(BootBus& bus);
    void export_legacy_state(BootBus& bus) const;
};

} // namespace golgo13::decomp
