#include "psg_audio.hpp"
#include <algorithm>
#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <vector>

using namespace golgo13::native;
namespace {
void require(bool value,const char* why) {if(!value)throw std::runtime_error(why);}
double rms(const std::vector<std::int16_t>& samples,std::size_t start=0) {
    double sum=0;for(auto i=start;i<samples.size();++i)sum+=double(samples[i])*samples[i];
    return std::sqrt(sum/(samples.size()-start));
}
void pulse(PsgAudio& sound,unsigned channel=0) {
    sound.write(PsgRegister::Enable,1u<<channel);
    const auto base=channel*4;
    sound.write(static_cast<PsgRegister>(base),0xBF); // 50%, constant volume, held length
    sound.write(static_cast<PsgRegister>(base+1),0);
    sound.write(static_cast<PsgRegister>(base+2),253); // approximately 440 Hz
    sound.write(static_cast<PsgRegister>(base+3),0xF8);
}
void fresh_continuation(PsgAudio& sound) {
    const auto saved=sound.snapshot();
    std::vector<std::int16_t> expected(2000),actual(2000);
    sound.render(expected.data(),expected.size());
    PsgAudio restored;
    require(restored.restore(saved),"fresh PSG instance rejected snapshot");
    restored.render(actual.data(),actual.size());
    require(expected==actual,"fresh PSG restore lost derived voice levels");
}
void checks() {
    // Compare the clock schedule to the direct rational expression, including
    // restored fractions and nonstandard rates. Chunking must not round time.
    for(unsigned rate=8000;rate<=192000;rate+=997) {
        PsgAudio clock(rate);
        auto state=clock.snapshot();state.sample_fraction=rate*3-1;
        require(clock.restore(state),"clock fraction restore failed");
        std::array<std::int16_t,257> chunk{};
        std::uint64_t total=state.sample_fraction;
        for(unsigned count:{1u,17u,257u,3u}){
            clock.render(chunk.data(),count);total+=std::uint64_t(count)*5369318;
            require(clock.state().oscillator_ticks==total/(rate*3) &&
                clock.state().sample_fraction==total%(rate*3),"chunked rational clock changed");
        }
    }
    PsgAudio sound;
    std::vector<std::int16_t> samples(44100);
    sound.render(samples.data(),samples.size());
    require(rms(samples)==0,"silent reset produced a click");
    require(sound.state().event_iterations<50000,"silent synthesis iterates at CPU frequency");
    for(unsigned rate:{8000u,44100u,48000u,96000u,192000u}) {
        PsgAudio tone(rate);pulse(tone);samples.resize(rate);
        tone.render(samples.data(),samples.size());
        require(rms(samples,rate/2)>300,"pulse voice disappeared");
        unsigned crossings=0;
        for(unsigned i=rate/2+1;i<rate;++i)if(samples[i-1]<=0 && samples[i]>0)++crossings;
        require(crossings>=219 && crossings<=222,"pulse frequency depends on sample rate");
        require(tone.state().oscillator_ticks==1789772,"oscillator rational clock drifted");
    }
    for(unsigned channel=0;channel<2;++channel) {
        sound.reset();pulse(sound,channel);samples.resize(44100);
        sound.render(samples.data(),samples.size());
        const auto first=rms(samples,22050);
        sound.render(samples.data(),samples.size());
        require(std::abs(rms(samples,22050)-first)<first*.02,"held pulse fades over time");
        const auto saved=sound.snapshot();
        std::vector<std::int16_t> resumed(2000),expected(2000);
        sound.render(expected.data(),expected.size());
        require(sound.restore(saved),"valid PSG snapshot rejected");
        sound.render(resumed.data(),resumed.size());
        require(expected==resumed,"PSG snapshot continuation changed samples");
        auto invalid=saved;invalid.noise.shift=0;
        require(!sound.restore(invalid),"invalid noise snapshot accepted");
        require(sound.state().samples==saved.samples+2000,"rejected snapshot changed state");
        fresh_continuation(sound);
        sound.write(PsgRegister::Enable,0);sound.render(samples.data(),samples.size());
        require(rms(samples,22050)==0,"disabled pulse remains audible");
    }
    sound.reset();sound.write(PsgRegister::Enable,4);
    sound.write(PsgRegister::TriangleControl,0xFF);
    sound.write(PsgRegister::TriangleTimerLow,253);
    sound.write(PsgRegister::TriangleLength,0xF8);
    sound.render(samples.data(),samples.size());
    require(rms(samples,22050)>300,"triangle voice silent");
    fresh_continuation(sound);
    for(unsigned mode:{0u,128u}) {
        sound.reset();sound.write(PsgRegister::Enable,8);
        sound.write(PsgRegister::NoiseControl,0x3F);
        sound.write(PsgRegister::NoisePeriod,mode|7);
        sound.write(PsgRegister::NoiseLength,0xF8);
        sound.render(samples.data(),samples.size());
        require(rms(samples,22050)>300,"noise voice silent");
        fresh_continuation(sound);
    }
    sound.reset();sound.write(PsgRegister::Enable,1);
    sound.write(PsgRegister::PulseOneLength,0x18); // length two, no halt
    sound.render(samples.data(),2000);
    require(!(sound.read_status()&1),"length counter failed to expire");
    bool rejected=false;
    try {sound.write(PsgRegister::Enable,16);}catch(const std::invalid_argument&){rejected=true;}
    require(rejected && sound.state().enabled==1,"unsupported DMC request mutated state");
    // Alternate effects output must advance exactly the same waveform owners
    // while leaving the original unmasked path sample-for-sample unchanged.
    for(unsigned mask=0;mask<16;++mask) {
        PsgAudio canonical; pulse(canonical);
        canonical.write(PsgRegister::Enable,13);
        canonical.write(PsgRegister::TriangleControl,255);
        canonical.write(PsgRegister::TriangleTimerLow,126);
        canonical.write(PsgRegister::TriangleLength,248);
        canonical.write(PsgRegister::NoiseControl,63);
        canonical.write(PsgRegister::NoisePeriod,7);
        canonical.write(PsgRegister::NoiseLength,248);
        auto state=canonical.snapshot();state.filter={};
        require(canonical.restore(state),"Mask fixture restore failed");
        PsgAudio alternate;require(alternate.restore(state),"Effects clone rejected");
        std::vector<std::int16_t> original(4000),effects(4000);
        canonical.render(original.data(),original.size());alternate.render_masked(effects.data(),effects.size(),mask);
        if(mask==15)require(original==effects,"Full effects mask changed original samples");
        if(mask==0)require(rms(effects)==0,"Empty effects mask leaked music");
        const auto& a=canonical.state();const auto& b=alternate.state();
        require(a.oscillator_ticks==b.oscillator_ticks && a.event_iterations==b.event_iterations && a.samples==b.samples &&
            a.sample_fraction==b.sample_fraction && a.sequence_position==b.sequence_position && a.sequence_event==b.sequence_event &&
            a.pulses[0].phase==b.pulses[0].phase && a.pulses[0].remaining==b.pulses[0].remaining &&
            a.triangle.phase==b.triangle.phase && a.triangle.remaining==b.triangle.remaining &&
            a.noise.shift==b.noise.shift && a.noise.remaining==b.noise.remaining,"Effects mask changed oscillator scheduling");
    }
}
}
int main() {
    try {checks();std::cout<<"Native PSG pitch, voices, sustain, timing and snapshot checks passed\n";}
    catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
}
