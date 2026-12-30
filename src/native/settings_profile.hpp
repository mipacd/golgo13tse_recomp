#pragma once
#include "input_profile.hpp"
#include "remaster_menu.hpp"
#include "shader_selection.hpp"

namespace golgo13::native {
struct NativeSettings {
    InputProfile input{};
    golgo::host::AutosaveMode autosave=golgo::host::AutosaveMode::Off;
    bool decensor=false;
    golgo::host::CheatSettings cheats{};
    golgo::host::Difficulty difficulty=golgo::host::Difficulty::Normal;
    bool vibration=false;
    golgo::host::AudioChannels audio_channels=golgo::host::AudioChannels::Mono;
    bool maze_turn_audio=false;
    bool health_bar=false;
    bool remember_maze_walls=true;
    golgo::host::MazeMapDisplay maze_map=golgo::host::MazeMapDisplay::Overlay;
    bool overworld_map=true;
    bool screen_fill=true;
    golgo::host::FrameRate framerate=golgo::host::FrameRate::Default;
    golgo::host::DisplayMode window_mode=golgo::host::DisplayMode::Windowed;
    bool maze_3d=false;
    golgo::host::MazeRenderResolution maze_resolution=golgo::host::MazeRenderResolution::Standard480;
    golgo::host::AspectRatio aspect=golgo::host::AspectRatio::Native;
    golgo::host::AudioRendering audio_rendering=golgo::host::AudioRendering::Nes;
    std::vector<std::string> shaders;
    bool vsync=false;
};
// The settings envelope keeps the existing input-profile encoding and accepts
// legacy input-only and v1 through v18 envelopes. Absent shaders default empty.
// Older Match Refresh profiles retain their formerly implicit VSync.
// Aspect defaults Native;
// absent audio rendering defaults to the original PSG.
// Window mode defaults to Windowed;
// framerate defaults to Default.
// Fill Screen/overworld map default On;
// maze map defaults to Overlay;
// wall memory defaults On,
// other absent optional features to Off, and absent difficulty to Normal.
// It is separate from game saves; the external IPS is never serialized.
bool write_native_settings(std::ostream&,const std::string& platform,const NativeSettings&);
bool read_native_settings(std::istream&,const std::string& platform,NativeSettings&,std::string& error);
} // namespace golgo13::native
