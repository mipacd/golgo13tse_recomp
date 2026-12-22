#include "encounter_script_dispatch.hpp"
#include <array>

namespace golgo13::decomp {

std::optional<EncounterScriptDispatch> EncounterScriptDispatch::read(
    BootBus& bus, std::uint8_t raw_state) {
    constexpr std::array<EncounterScriptDispatch,7> handlers{{
        {EncounterScriptHandler::Idle,0x8A3A},
        {EncounterScriptHandler::WaitForAdvance,0x8969},
        {EncounterScriptHandler::WaitForRecord,0x8A21},
        {EncounterScriptHandler::RestartPrompt,0x89DE},
        {EncounterScriptHandler::TimedCompletion,0x8C7E},
        {EncounterScriptHandler::PairedAnimation,0x8D5C},
        {EncounterScriptHandler::PaletteCompletion,0x8DF3}
    }};
    const auto index = static_cast<std::uint8_t>(raw_state & 15);
    if (index >= handlers.size()) return std::nullopt;
    const auto entry = static_cast<std::uint16_t>(0x8CFE + 2*index);
    const auto address = static_cast<std::uint16_t>(bus.read(entry) | (bus.read(entry+1) << 8));
    if (address != handlers[index].cpu_address) return std::nullopt;
    return handlers[index];
}

} // namespace golgo13::decomp
