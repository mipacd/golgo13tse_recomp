#pragma once
#include <array>
#include <cstdint>
#include <memory>
#include <vector>
namespace golgo::host {
enum class AudioRendering { Nes, Ym2612, Opl3 };
inline const char* audio_rendering_label(AudioRendering mode) {return mode==AudioRendering::Ym2612 ? "YM2612" : mode==AudioRendering::Opl3 ? "OPL3" : "NES / ORIGINAL";}
struct MusicVoice {bool active=false;std::uint8_t volume=0,remaining=0;std::uint16_t period=0,stream=0;};
class FmMusicRenderer {
public:
 FmMusicRenderer();~FmMusicRenderer();
 void configure(AudioRendering mode,unsigned sample_rate);
 void reset();
 void cue(std::uint8_t command);
 void voices(const std::array<MusicVoice,4>& voices,double cpu_hz);
 std::int16_t sample();
 std::uint64_t generated() const;
 std::vector<std::uint8_t> serialize() const;
 bool restore(const std::uint8_t* data,std::size_t length);
private:
 struct Impl;std::unique_ptr<Impl> impl_;
};
}
