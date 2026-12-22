#pragma once
#include <array>
#include <cstdint>
#include "../../decomp/audio_playback.hpp"
namespace golgo::host {
// Suppress redundant pulse retriggers caused by repeated turn-time stop-SFX
// commands. Changes of pitch, sweep, duty, and newly enabled notes pass through.
class MazeTurnAudio {
public:
 void reset() { voices_={}; }
 std::uint8_t control(unsigned channel,std::array<std::uint8_t,4> regs,bool active,bool stop_restore,bool enabled,
                      std::uint16_t stream=0,std::uint8_t remaining=0) {
  if(channel>=voices_.size())return regs[0];
  return golgo13::decomp::filter_pulse_restart(voices_[channel],{regs,stream,remaining,active},enabled && stop_restore);
 }
private:
 std::array<golgo13::decomp::PulseRestartHistory,2> voices_{};
};
}
