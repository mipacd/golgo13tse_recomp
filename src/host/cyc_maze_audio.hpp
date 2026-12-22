#pragma once
#include <cstdint>
namespace golgo::host {
void initialize_maze_audio_trace();
void shutdown_maze_audio_trace();
void set_maze_audio_correction(bool enabled);
void reset_maze_audio_correction();
std::uint64_t maze_audio_corrected_restarts();
}
