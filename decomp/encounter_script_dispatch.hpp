#pragma once

#include "boot.hpp"
#include <optional>

namespace golgo13::decomp {

enum class EncounterScriptHandler : std::uint8_t {
    Idle, WaitForAdvance, WaitForRecord, RestartPrompt,
    TimedCompletion, PairedAnimation, PaletteCompletion
};

// $88A6: validate the selected ROM word when dispatch is actually reached.
// A retained raw state does not imply that its handler runs this frame.
struct EncounterScriptDispatch {
    EncounterScriptHandler handler;
    std::uint16_t cpu_address;
    static std::optional<EncounterScriptDispatch> read(BootBus& bus, std::uint8_t raw_state);
};

} // namespace golgo13::decomp
