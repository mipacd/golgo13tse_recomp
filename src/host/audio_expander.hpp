#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace golgo::host {
enum class AudioChannels { Mono, Stereo, Surround51, Surround71 };
inline int audio_channel_count(AudioChannels layout) {
    return layout==AudioChannels::Mono ? 1 : layout==AudioChannels::Stereo ? 2 : layout==AudioChannels::Surround51 ? 6 : 8;
}
inline const char* audio_channel_label(AudioChannels layout) {
    return layout==AudioChannels::Mono ? "MONO" : layout==AudioChannels::Stereo ? "STEREO" : layout==AudioChannels::Surround51 ? "5.1" : "7.1";
}
// Output-only expansion of the original mono mix. No emulated APU state,
// clocks, platform APIs or game-address dependencies. Surround is synthesized
// ambience; this does not claim separate positional sources from a mono ROM.
class AudioExpander {
public:
    void configure(int sample_rate,int channels) {
        rate_=std::max(8000,sample_rate);
        channels_=(channels==2 || channels==6 || channels==8) ? channels : 1;
        history_.assign(static_cast<std::size_t>(rate_/10+1),0.0f);
        constexpr std::array<unsigned,4> delay_ms{13,23,31,43};
        for(std::size_t i=0;i<delay_ms.size();++i)
            offsets_[i]=static_cast<std::uint64_t>(rate_)*delay_ms[i]/1000;
        bass_coefficient_=1.0f-std::exp(-2.0f*pi*120.0f/rate_);
        ambience_coefficient_=1.0f-std::exp(-2.0f*pi*180.0f/rate_);
        reset();
    }
    void reset() {
        std::fill(history_.begin(),history_.end(),0.0f);
        cursor_=0; bass_=0; ambience_low_=0;
    }
    int channels() const { return channels_; }
    const std::int16_t* process(const std::int16_t* mono,std::size_t frames,std::size_t& samples) {
        samples=frames*channels_;
        if (channels_==1) return mono; // Original PCM remains bit exact.
        if (history_.empty()) configure(rate_,channels_);
        output_.resize(samples);
        for (std::size_t i=0;i<frames;++i) {
            const float dry=mono[i];
            ambience_low_+=ambience_coefficient_*(dry-ambience_low_);
            history_[cursor_]=dry-ambience_low_;
            const float a=delay(offsets_[0]),b=delay(offsets_[1]);
            auto* out=output_.data()+i*channels_;
            const float side=(a-b)*0.04f;
            out[0]=pcm(dry*0.80f+side); out[1]=pcm(dry*0.80f-side);
            if (channels_>=6) {
                bass_+=bass_coefficient_*(dry-bass_);
                out[2]=pcm(dry*0.50f); // Center retains a clear direct signal.
                out[3]=pcm(bass_*0.30f); // Low-pass bass, never a full-range copy.
                out[4]=pcm(a*0.22f); out[5]=pcm(b*0.22f);
                if (channels_==8) { out[6]=pcm(delay(offsets_[2])*0.22f); out[7]=pcm(delay(offsets_[3])*0.22f); }
            }
            if(++cursor_==history_.size())cursor_=0;
        }
        return output_.data();
    }
private:
    // SH-4 has a single-precision FPU. Avoid software double arithmetic in
    // this optional presentation stage; the original mono path is untouched.
    static constexpr float pi=3.14159265358979323846f;
    static std::int16_t pcm(float value) {
        return static_cast<std::int16_t>(std::lround(std::clamp(value,-32768.0f,32767.0f)));
    }
    float delay(std::size_t offset) const {
        // All taps fit within the history, so one wrap is sufficient.
        const auto index=cursor_>=offset ? cursor_-offset : history_.size()-(offset-cursor_);
        return history_[index];
    }
    int rate_=48000,channels_=1;
    std::size_t cursor_=0;
    std::array<std::size_t,4> offsets_{};
    float bass_=0,ambience_low_=0,bass_coefficient_=0,ambience_coefficient_=0;
    std::vector<float> history_;
    std::vector<std::int16_t> output_;
};
}
