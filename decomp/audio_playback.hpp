#pragma once
#include <array>
#include <cstdint>

namespace golgo13::decomp {
enum class AudioSceneActivity : std::uint8_t { Ordinary, MazeViewRefresh };
// Native continuation state, separate from the ROM's eight voice records.
struct PulseRestartHistory {
    std::array<std::uint8_t,4> registers{};
    std::uint16_t stream=0;
    std::uint8_t remaining=0;
    bool active=false,valid=false;
    bool operator==(const PulseRestartHistory& other) const noexcept {
        return registers==other.registers && stream==other.stream && remaining==other.remaining &&
            active==other.active && valid==other.valid;
    }
};
struct PulseRestartObservation {
    std::array<std::uint8_t,4> registers{};
    std::uint16_t stream=0;
    std::uint8_t remaining=0;
    bool active=false;
};
// Bit $20 is the sound driver's pending timer/sweep restart, not an APU
// control bit. Pitch/sweep/duty changes and true repeated notes must pass.
inline std::uint8_t filter_pulse_restart(PulseRestartHistory& history,
    const PulseRestartObservation& note,bool suppress_restoration) noexcept {
    const bool restart=(note.registers[0]&0x20)!=0;
    const bool new_note=note.stream!=history.stream || (note.remaining && note.remaining>=history.remaining);
    const bool redundant=!new_note && history.active && note.active && history.valid &&
        history.registers[1]==note.registers[1] && history.registers[2]==note.registers[2] &&
        history.registers[3]==note.registers[3] && ((history.registers[0]^note.registers[0])&0xC0)==0;
    const auto result=static_cast<std::uint8_t>(note.registers[0]&~(suppress_restoration && restart && redundant ? 0x20 : 0));
    if(restart){history.registers=note.registers;history.valid=true;}
    history.active=note.active;history.stream=note.stream;history.remaining=note.remaining;
    return result;
}
} // namespace golgo13::decomp
