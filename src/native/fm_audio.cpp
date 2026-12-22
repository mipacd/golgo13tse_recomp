#include "audio_presentation.hpp"
#include "audio_sequence.hpp"
#include "native_memory_bus.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <stdexcept>

namespace golgo13::native {
namespace {
using golgo::host::AudioRendering;
constexpr double oscillator_hz=5369318.0/3.0;
std::uint32_t checksum(const std::uint8_t* bytes,std::size_t count) {
    std::uint32_t hash=2166136261u;
    for(std::size_t i=0;i<count;++i)hash=(hash^bytes[i])*16777619u;
    return hash;
}
struct Writer {
    std::vector<std::uint8_t> bytes;
    void integer(std::uint64_t value,unsigned count) {
        for(unsigned i=0;i<count;++i)bytes.push_back(static_cast<std::uint8_t>(value>>(8*i)));
    }
    void real(float value) {
        static_assert(sizeof(float)==4 && std::numeric_limits<float>::is_iec559);
        std::uint32_t bits;std::memcpy(&bits,&value,4);integer(bits,4);
    }
};
struct Reader {
    const std::vector<std::uint8_t>& bytes;std::size_t at=0;
    std::uint64_t integer(unsigned count) {
        if(at>bytes.size() || count>bytes.size()-at)throw std::runtime_error("TRUNCATED FM STATE");
        std::uint64_t value=0;
        for(unsigned i=0;i<count;++i)value|=std::uint64_t(bytes[at++])<<(i*8);
        return value;
    }
    float real() {
        const auto bits=static_cast<std::uint32_t>(integer(4));float value;std::memcpy(&value,&bits,4);
        if(!std::isfinite(value) || std::abs(value)>8)throw std::runtime_error("INVALID FM EFFECT FILTER");
        return value;
    }
};
std::uint8_t infer_cue(const decomp::AudioSnapshot& driver,const decomp::NativeCartridgeImage& assets) {
    // Old PSG-only saves carry live stream owners but no music-cue ID. Use the
    // nearest matching pair of pulse streams in the immutable descriptor table.
    // This is cold-start context recovery, never an observation of live RAM.
    const auto& program=assets.program_data();
    const auto byte=[&](unsigned address){return program[5*16384+(address&16383)];};
    const auto word=[&](unsigned address){return byte(address)|(unsigned(byte(address+1))<<8);};
    unsigned best=~0u;std::uint8_t cue=0;
    for(unsigned command=1;command<=0x45;++command) {
        const auto descriptor=word(0xA5A6+2*(command-1));unsigned score=0,matched=0;
        for(unsigned record=0;record<8;++record) {
            const auto voice=byte(descriptor+record*3);if(voice>=8)break;
            if(voice>=2 || !(driver.voices[voice].active&1))continue;
            const auto start=word(descriptor+record*3+1);
            score+=static_cast<std::uint16_t>(driver.voices[voice].stream_pointer-start);++matched;
        }
        if(matched==2 && score<best){best=score;cue=static_cast<std::uint8_t>(command);}
    }
    return cue;
}
class FmPresentation final : public AudioPresentation {
public:
    FmPresentation(AudioRendering mode,unsigned rate):mode_(mode),rate_(rate) {synth_.configure(mode,rate);}
    AudioRendering mode() const noexcept override {return mode_;}
    void command_started(decomp::AudioCommandEvent event) noexcept override {
        if(!event.command) {
            cue_=0;low_effects_=0;effects_=0;synth_.reset();synth_.cue(0);return;
        }
        if(event.voices&3) {
            cue_=event.command;synth_.cue(cue_);
            low_effects_&=static_cast<std::uint8_t>(~event.voices);
        } else low_effects_|=event.voices&12;
    }
    void tick_completed(const decomp::AudioSnapshot& driver) noexcept override {++ticks_;update_voices(driver);}
    void render(const PsgState& canonical,std::int16_t* output,std::size_t count) override {
        auto effects_state=canonical;effects_state.filter=filter_;
        if(!effects_psg_.restore(effects_state))throw std::logic_error("Invalid canonical PSG for FM effects");
        effects_psg_.render_masked(output,count,effects_);filter_=effects_psg_.state().filter;
        for(std::size_t i=0;i<count;++i)
            output[i]=static_cast<std::int16_t>(std::clamp(int(output[i])+int(synth_.sample()),-32768,32767));
        generated_+=count;
    }
    std::shared_ptr<const AudioPresentationState> snapshot() const override {
        auto state=std::make_shared<AudioPresentationState>();state->mode=mode_;
        Writer writer;writer.integer(0x314D464E,4); // NFM1
        writer.integer(static_cast<unsigned>(mode_),1);writer.integer(low_effects_,1);
        writer.integer(effects_,1);writer.integer(cue_,1);writer.integer(rate_,4);
        for(float value:{filter_.high90_input,filter_.high90_output,filter_.high440_input,filter_.high440_output,filter_.low_output})writer.real(value);
        writer.integer(generated_,8);writer.integer(ticks_,8);
        const auto chip=synth_.serialize();writer.integer(chip.size(),4);
        writer.bytes.insert(writer.bytes.end(),chip.begin(),chip.end());
        writer.integer(checksum(writer.bytes.data(),writer.bytes.size()),4);
        state->bytes=std::move(writer.bytes);
        if(!state->valid())throw std::runtime_error("FM STATE TOO LARGE");
        return state;
    }
    bool initialize(const decomp::AudioSnapshot& driver,const decomp::NativeCartridgeImage& assets,
                    const AudioPresentationState* state,std::string& error) {
        try {
            if(!state){cue_=infer_cue(driver,assets);synth_.cue(cue_);update_voices(driver);return true;}
            if(!state->valid())throw std::runtime_error("INVALID FM STATE");
            const auto& bytes=state->bytes;Reader reader{bytes};
            if(reader.integer(4)!=0x314D464E)throw std::runtime_error("INVALID FM STATE HEADER");
            const auto saved_mode=reader.integer(1);low_effects_=static_cast<std::uint8_t>(reader.integer(1));
            effects_=static_cast<std::uint8_t>(reader.integer(1));cue_=static_cast<std::uint8_t>(reader.integer(1));
            const auto rate=reader.integer(4);
            if(saved_mode!=static_cast<unsigned>(state->mode) || low_effects_&~12 || effects_>15 ||
                rate<8000 || rate>192000)throw std::runtime_error("INVALID FM STATE CONTEXT");
            filter_.high90_input=reader.real();filter_.high90_output=reader.real();
            filter_.high440_input=reader.real();filter_.high440_output=reader.real();filter_.low_output=reader.real();
            generated_=reader.integer(8);ticks_=reader.integer(8);
            const auto chip_size=reader.integer(4);
            if(chip_size>bytes.size()-reader.at || bytes.size()-reader.at-chip_size!=4)throw std::runtime_error("INVALID FM CHIP SIZE");
            const auto chip_start=reader.at;reader.at+=chip_size;
            if(reader.integer(4)!=checksum(bytes.data(),bytes.size()-4))throw std::runtime_error("FM STATE CHECKSUM FAILED");
            // Require the chip header to agree with the wrapper before allowing
            // its preference-aware restore to accept another synthesis mode.
            if(chip_size<20)throw std::runtime_error("INVALID FM CHIP HEADER");
            std::vector<std::uint8_t> chip(bytes.begin()+chip_start,bytes.begin()+chip_start+chip_size);Reader header{chip};
            if(header.integer(4)!=0x334D4647 || header.integer(4)!=saved_mode || header.integer(4)!=rate)
                throw std::runtime_error("FM CHIP CONTEXT MISMATCH");
            header.integer(4);
            if(header.integer(4)!=cue_)throw std::runtime_error("FM CHIP CUE MISMATCH");
            if(!synth_.restore(chip.data(),chip.size()))throw std::runtime_error("FM CHIP RESTORE REJECTED");
            if(mode_!=state->mode || rate_!=rate){filter_={};update_voices(driver);}
            return true;
        } catch(const std::runtime_error& failure){error=failure.what();return false;}
    }
private:
    void update_voices(const decomp::AudioSnapshot& driver) noexcept {
        std::array<golgo::host::MusicVoice,4> voices{};effects_=0;
        for(unsigned ch=0;ch<4;++ch) {
            const auto& voice=driver.voices[ch];
            voices[ch]={(voice.active&1)!=0,static_cast<std::uint8_t>(voice.channel_control&15),voice.duration,
                static_cast<std::uint16_t>(voice.timer_low|((voice.timer_high&7)<<8)),voice.stream_pointer};
            if(driver.voices[ch+4].active&1)effects_|=1u<<ch;
            if(low_effects_&(1u<<ch)) {
                if(voice.active&1){effects_|=1u<<ch;voices[ch].active=false;}
                else low_effects_&=static_cast<std::uint8_t>(~(1u<<ch));
            }
        }
        synth_.voices(voices,oscillator_hz);
    }
    AudioRendering mode_;unsigned rate_;
    golgo::host::FmMusicRenderer synth_;
    PsgAudio effects_psg_;
    PsgFilterHistory filter_{};
    std::uint8_t cue_=0,low_effects_=0,effects_=0;
    std::uint64_t generated_=0,ticks_=0;
};
}
std::unique_ptr<AudioPresentation> make_fm_presentation(AudioRendering mode,unsigned rate,
    const decomp::AudioSnapshot& driver,const decomp::NativeCartridgeImage& assets,
    const AudioPresentationState* state,std::string& error) {
    error.clear();
    if((mode!=AudioRendering::Ym2612 && mode!=AudioRendering::Opl3) || rate<8000 || rate>192000){error="INVALID FM CONFIGURATION";return {};}
    auto presentation=std::make_unique<FmPresentation>(mode,rate);
    if(!presentation->initialize(driver,assets,state,error))return {};
    return presentation;
}
} // namespace golgo13::native
