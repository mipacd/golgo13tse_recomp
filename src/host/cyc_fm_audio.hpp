#pragma once
#include "fm_music.hpp"
namespace golgo::host {
void set_audio_rendering(AudioRendering mode);
AudioRendering audio_rendering();
void configure_fm_audio(unsigned rate);
void observe_fm_audio(unsigned pc,unsigned address,unsigned value);
void initialize_fm_audio();
void shutdown_fm_audio();
std::uint64_t fm_generated_samples();
unsigned fm_peak();
std::uint64_t fm_driver_ticks();
}
