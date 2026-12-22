#include "psg_audio.hpp"
#include "noise_sequence.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace golgo13::native {
namespace {
constexpr std::array<std::uint8_t,32> length_table{{
    10,254,20,2,40,4,80,6,160,8,60,10,14,12,26,14,
    12,16,24,18,48,20,96,22,192,24,72,26,16,28,32,30}};
constexpr std::array<unsigned,5> four_events{{7457,14913,22371,29829,29830}};
constexpr std::array<unsigned,5> five_events{{7457,14913,22371,37281,37282}};
constexpr auto pulse_mix=[] {
    std::array<float,31> table{};
    for(unsigned i=1;i<table.size();++i)table[i]=95.52f/(8128.f/i+100.f);
    return table;
}();
constexpr auto tnd_mix=[] {
    std::array<float,203> table{};
    for(unsigned i=1;i<table.size();++i)table[i]=163.67f/(24329.f/i+100.f);
    return table;
}();

unsigned volume(const PsgEnvelope& envelope,std::uint8_t control) noexcept {
    return (control&16) ? control&15 : envelope.level;
}
void envelope_tick(PsgEnvelope& envelope,std::uint8_t control) noexcept {
    if(envelope.restart){envelope.restart=false;envelope.level=15;envelope.divider=control&15;}
    else if(envelope.divider)--envelope.divider;
    else {
        envelope.divider=control&15;
        if(envelope.level)--envelope.level;
        else if(control&32)envelope.level=15;
    }
}
// Returns the number of edges crossed. Quiet oscillators advance in one batch
// so a disabled timer with period zero cannot cause CPU-frequency work.
unsigned advance_timer(unsigned ticks,unsigned period,std::uint32_t& remaining) noexcept {
    if(ticks<remaining){remaining-=ticks;return 0;}
    ticks-=remaining;
    // Audible voices normally stop exactly at their next edge. Avoid a
    // variable integer divide in that common case, especially on SH-4.
    if(ticks<period){remaining=period-ticks;return 1;}
    // Disabled zero-period voices still keep phase. Their one/two-tick
    // timers can be batched without calling the target's division helper.
    const auto extra=period==1 ? ticks : period==2 ? ticks>>1 : ticks/period;
    remaining=period-(ticks-extra*period);
    return extra+1;
}
bool valid_envelope(const PsgEnvelope& value) noexcept {
    return value.divider<=15 && value.level<=15;
}
}

PsgAudio::PsgAudio(unsigned rate) {configure(rate);reset();}
void PsgAudio::coefficients() noexcept {
    constexpr float pi=3.14159265358979323846f;
    const float dt=1.f/state_.sample_rate;
    const float rc90=1.f/(2.f*pi*90.f),rc440=1.f/(2.f*pi*440.f),rc14k=1.f/(2.f*pi*14000.f);
    high90_=rc90/(rc90+dt);high440_=rc440/(rc440+dt);low_=dt/(rc14k+dt);
}
void PsgAudio::configure(unsigned rate) {
    if(rate<8000 || rate>192000)throw std::invalid_argument("PSG sample rate must be 8000..192000 Hz");
    state_.sample_rate=rate;state_.sample_fraction=0;coefficients();
}
void PsgAudio::reset() {
    const auto rate=state_.sample_rate;
    state_=PsgState{};state_.sample_rate=rate;coefficients();
    refresh_voice_levels();
    // An idle triangle holds its DAC. Prime the coupling filter at that DC
    // level so starting a silent game does not generate a synthetic click.
    state_.filter.high90_input=level<false>(15);
}

void PsgAudio::write(PsgRegister reg,std::uint8_t value) {
    const unsigned index=static_cast<unsigned>(reg);
    if(index>=state_.registers.size())throw std::invalid_argument("Unknown PSG register");
    // Golgo's verified driver always disables DMC, including all reset paths.
    // Do not silently accept another cartridge's sample playback request.
    if(reg==PsgRegister::Enable && (value&16))throw std::invalid_argument("Golgo's native PSG driver does not use DMC playback");
    state_.registers[index]=value;
    if(index<8) {
        auto& pulse=state_.pulses[index/4];
        switch(index&3) {
        case 1:pulse.sweep_reload=true;break;
        case 2:pulse.period=static_cast<std::uint16_t>((pulse.period&0x700)|value);break;
        case 3:
            pulse.period=static_cast<std::uint16_t>((pulse.period&255)|((value&7)<<8));
            pulse.phase=0;pulse.envelope.restart=true;
            if(state_.enabled&(1u<<(index/4)))state_.lengths[index/4]=length_table[value>>3];
            break;
        default:break;
        }
    } else switch(reg) {
    case PsgRegister::TriangleTimerLow:
        state_.triangle.period=static_cast<std::uint16_t>((state_.triangle.period&0x700)|value);break;
    case PsgRegister::TriangleLength:
        state_.triangle.period=static_cast<std::uint16_t>((state_.triangle.period&255)|((value&7)<<8));
        state_.triangle.reload=true;
        if(state_.enabled&4)state_.lengths[2]=length_table[value>>3];
        break;
    case PsgRegister::NoiseLength:
        state_.noise.envelope.restart=true;
        if(state_.enabled&8)state_.lengths[3]=length_table[value>>3];
        break;
    case PsgRegister::DirectDac:state_.direct_dac=value&127;break;
    case PsgRegister::Enable:
        state_.enabled=value&15;
        for(unsigned i=0;i<4;++i)if(!(state_.enabled&(1u<<i)))state_.lengths[i]=0;
        break;
    case PsgRegister::FrameCounter:
        state_.five_step=(value&128)!=0;state_.irq_inhibit=(value&64)!=0;
        if(state_.irq_inhibit)state_.frame_irq=false;
        state_.sequence_position=0;state_.sequence_event=0;
        if(state_.five_step){quarter_frame();half_frame();}
        break;
    default:break;
    }
    refresh_voice_levels();
}

std::uint8_t PsgAudio::read_status(std::uint8_t open_bus) noexcept {
    std::uint8_t value=static_cast<std::uint8_t>((open_bus&32)|(state_.frame_irq ? 64 : 0));
    for(unsigned i=0;i<4;++i)if(state_.lengths[i])value|=1u<<i;
    state_.frame_irq=false;
    return value;
}
int PsgAudio::sweep_target(unsigned channel) const noexcept {
    const int period=state_.pulses[channel].period;
    const auto sweep=state_.registers[channel*4+1];
    const int delta=period>>(sweep&7);
    return (sweep&8) ? std::max(0,period-delta-(channel==0 ? 1 : 0)) : period+delta;
}
void PsgAudio::refresh_voice_levels() noexcept {
    constexpr std::array<std::uint8_t,4> duty{{0x40,0x60,0x78,0x9F}};
    for(unsigned channel=0;channel<2;++channel) {
        const auto& pulse=state_.pulses[channel];
        const auto control=state_.registers[channel*4];
        const auto gain=state_.lengths[channel] && pulse.period>=8 && sweep_target(channel)<=2047 ?
            volume(pulse.envelope,control) : 0;
        pulse_audible_[channel]=gain!=0;
        for(unsigned phase=0;phase<8;++phase)
            pulse_levels_[channel][phase]=(duty[control>>6]&(1u<<(7-phase))) ? gain : 0;
    }
    noise_volume_=state_.lengths[3] ? volume(state_.noise.envelope,state_.registers[12]) : 0;
    triangle_running_=state_.lengths[2] && state_.triangle.linear;
}
unsigned PsgAudio::pulse_level(unsigned channel) const noexcept {
    return pulse_levels_[channel][state_.pulses[channel].phase];
}
unsigned PsgAudio::noise_level() const noexcept {
    return !(state_.noise.shift&1) ? noise_volume_ : 0;
}
template<bool Masked> float PsgAudio::level(std::uint8_t mask) const noexcept {
    if constexpr(Masked) {
        return pulse_mix[((mask&1) ? pulse_level(0) : 0)+((mask&2) ? pulse_level(1) : 0)]+
            tnd_mix[3*((mask&4) ? state_.triangle.held_level : 0)+2*((mask&8) ? noise_level() : 0)+state_.direct_dac];
    }
    return pulse_mix[pulse_level(0)+pulse_level(1)]+
        tnd_mix[3*state_.triangle.held_level+2*noise_level()+state_.direct_dac];
}
void PsgAudio::quarter_frame() noexcept {
    envelope_tick(state_.pulses[0].envelope,state_.registers[0]);
    envelope_tick(state_.pulses[1].envelope,state_.registers[4]);
    envelope_tick(state_.noise.envelope,state_.registers[12]);
    auto& triangle=state_.triangle;
    if(triangle.reload)triangle.linear=state_.registers[8]&127;
    else if(triangle.linear)--triangle.linear;
    if(!(state_.registers[8]&128))triangle.reload=false;
    refresh_voice_levels();
}
void PsgAudio::half_frame() noexcept {
    for(unsigned i=0;i<4;++i) {
        const bool halt=(state_.registers[i*4]&(i==2 ? 128 : 32))!=0;
        if(state_.lengths[i] && !halt)--state_.lengths[i];
    }
    for(unsigned i=0;i<2;++i) {
        auto& pulse=state_.pulses[i];const auto sweep=state_.registers[i*4+1];
        const auto target=sweep_target(i);
        if(!pulse.sweep_divider && (sweep&128) && (sweep&7) && pulse.period>=8 && target<=2047)
            pulse.period=static_cast<std::uint16_t>(target);
        if(!pulse.sweep_divider || pulse.sweep_reload){pulse.sweep_divider=(sweep>>4)&7;pulse.sweep_reload=false;}
        else --pulse.sweep_divider;
    }
    refresh_voice_levels();
}
void PsgAudio::sequence_event() noexcept {
    const auto event=state_.sequence_event;
    if(event<4){quarter_frame();if(event==1 || event==3)half_frame();}
    if(!state_.five_step && event==3 && !state_.irq_inhibit)state_.frame_irq=true;
    if(event==4) {state_.sequence_event=0;state_.sequence_position=0;}
    else ++state_.sequence_event;
}

template<bool Masked> float PsgAudio::integrate(unsigned ticks,std::uint8_t mask) {
    // At validated output rates (8..192 kHz), one sample spans 9..224
    // oscillator ticks. Signed conversion uses SH-4's native FLOAT path;
    // converting an unconstrained unsigned value can call a helper instead.
    assert(ticks && ticks<=224);
    float area=0;
    unsigned left=ticks;
    std::array<unsigned,2> quiet_pulse_ticks{};
    unsigned quiet_noise_ticks=0,quiet_triangle_ticks=0;
    const auto triangle_can_wait=[&]{
        const auto& t=state_.triangle;
        return !triangle_running_ && (t.period<2 ||
            t.held_level==(t.phase<16 ? 15-t.phase : t.phase-16));
    };
    bool quiet_triangle=triangle_can_wait();
    // Quiet phases cannot affect the mixer or its next audible edge. Advance
    // them once per sample/sequencer interval, preserving their exact timers
    // and phases before envelopes/lengths can make them audible again.
    const auto commit_quiet=[&]{
        for(unsigned i=0;i<2;++i)if(quiet_pulse_ticks[i]){
            auto& p=state_.pulses[i];
            p.phase=static_cast<std::uint8_t>((p.phase+
                advance_timer(quiet_pulse_ticks[i],2u*(p.period+1),p.remaining))&7);
            quiet_pulse_ticks[i]=0;
        }
        if(quiet_triangle_ticks){
            auto& t=state_.triangle;
            advance_timer(quiet_triangle_ticks,t.period+1,t.remaining);
            quiet_triangle_ticks=0;
        }
        if(quiet_noise_ticks){
            auto& n=state_.noise;
            n.shift=advance_noise_sequence(n.shift,(state_.registers[14]&128)!=0,
                advance_noise_timer(quiet_noise_ticks,state_.registers[14]&15,n.remaining));
            quiet_noise_ticks=0;
        }
    };
    while(left) {
        const auto& schedule=state_.five_step ? five_events : four_events;
        unsigned next=std::min<unsigned>(left,schedule[state_.sequence_event]-state_.sequence_position);
        for(unsigned i=0;i<2;++i) {
            const auto& pulse=state_.pulses[i];
            if(pulse_audible_[i])
                next=std::min<unsigned>(next,pulse.remaining);
        }
        auto& triangle=state_.triangle;
        const bool triangle_running=triangle_running_;
        if(triangle_running && triangle.period>=2)next=std::min<unsigned>(next,triangle.remaining);
        if(noise_volume_)next=std::min<unsigned>(next,state_.noise.remaining);
        area+=level<Masked>(mask)*static_cast<int>(next);
        for(unsigned i=0;i<2;++i) {
            if(!pulse_audible_[i]){quiet_pulse_ticks[i]+=next;continue;}
            auto& pulse=state_.pulses[i];
            const auto edges=advance_timer(next,2u*(pulse.period+1),pulse.remaining);
            pulse.phase=static_cast<std::uint8_t>((pulse.phase+edges)&7);
        }
        if(quiet_triangle)quiet_triangle_ticks+=next;
        else {
            const auto triangle_edges=advance_timer(next,triangle.period+1,triangle.remaining);
            if(triangle_running)triangle.phase=static_cast<std::uint8_t>((triangle.phase+triangle_edges)&31);
            if(triangle.period>=2)triangle.held_level=triangle.phase<16 ? 15-triangle.phase : triangle.phase-16;
        }
        auto& noise=state_.noise;
        if(!noise_volume_)quiet_noise_ticks+=next;
        else {
            const auto noise_edges=advance_noise_timer(next,state_.registers[14]&15,noise.remaining);
            noise.shift=advance_noise_sequence(noise.shift,(state_.registers[14]&128)!=0,noise_edges);
        }
        state_.sequence_position+=next;
        if(state_.sequence_position==schedule[state_.sequence_event]){
            commit_quiet();sequence_event();quiet_triangle=triangle_can_wait();
        }
        left-=next;++state_.event_iterations;
    }
    commit_quiet();
    state_.oscillator_ticks+=ticks;
    return area/static_cast<int>(ticks);
}
std::int16_t PsgAudio::filter(float input) noexcept {
    auto& f=state_.filter;
    const float a=high90_*(f.high90_output+input-f.high90_input);
    f.high90_input=input;f.high90_output=a;
    const float b=high440_*(f.high440_output+a-f.high440_input);
    f.high440_input=a;f.high440_output=b;
    f.low_output+=low_*(b-f.low_output);
    return static_cast<std::int16_t>(std::clamp(f.low_output*30000.f,-32768.f,32767.f));
}
template<bool Masked> void PsgAudio::render_output(std::int16_t* output,std::size_t count,std::uint8_t mask) {
    if(!output && count)throw std::invalid_argument("Missing PSG output buffer");
    // Exact rational oscillator frequency (21477272/12 Hz). Sample generation
    // visits waveform/frame-sequencer edges, not every oscillator clock.
    const unsigned divisor=state_.sample_rate*3;
    // Split the fixed increment once per buffer. The saved fraction is below
    // divisor, so adding the remainder can cross at most one sample boundary.
    // This keeps the exact clock while avoiding a software divide per sample
    // on CPUs such as SH-4.
    const unsigned whole_ticks=5369318/divisor;
    const unsigned remainder=5369318%divisor;
    for(std::size_t i=0;i<count;++i) {
        state_.sample_fraction+=remainder;
        unsigned ticks=whole_ticks;
        if(state_.sample_fraction>=divisor){state_.sample_fraction-=divisor;++ticks;}
        output[i]=filter(integrate<Masked>(ticks,mask));++state_.samples;
    }
}
void PsgAudio::render(std::int16_t* output,std::size_t count) {render_output<false>(output,count,15);}
void PsgAudio::render_masked(std::int16_t* output,std::size_t count,std::uint8_t mask) {
    if(mask>15)throw std::invalid_argument("Invalid PSG channel mask");
    if(mask==15)render(output,count);
    else render_output<true>(output,count,mask);
}
bool PsgAudio::restore(const PsgState& value) noexcept {
    if(value.sample_rate<8000 || value.sample_rate>192000 || value.enabled>15 || value.direct_dac>127 ||
        value.sample_fraction>=value.sample_rate*3 || value.sequence_event>4)return false;
    if((value.registers[21]&31)!=value.enabled || (value.registers[17]&127)!=value.direct_dac)return false;
    const auto& schedule=value.five_step ? five_events : four_events;
    if(value.sequence_position>=schedule[value.sequence_event] ||
        (value.sequence_event && value.sequence_position<schedule[value.sequence_event-1]))return false;
    for(unsigned i=0;i<2;++i) {
        const auto& p=value.pulses[i];
        if(p.period>2047 || !p.remaining || p.remaining>4096 || p.phase>7 || p.sweep_divider>7 || !valid_envelope(p.envelope))return false;
    }
    const auto& t=value.triangle;
    if(t.period>2047 || !t.remaining || t.remaining>2048 || t.phase>31 || t.linear>127 || t.held_level>15 ||
        !value.noise.remaining || value.noise.remaining>4068 || !value.noise.shift || value.noise.shift>32767 ||
        !valid_envelope(value.noise.envelope))return false;
    for(unsigned i=0;i<4;++i)if(!(value.enabled&(1u<<i)) && value.lengths[i])return false;
    const auto& f=value.filter;
    if(!std::isfinite(f.high90_input) || !std::isfinite(f.high90_output) || !std::isfinite(f.high440_input) ||
        !std::isfinite(f.high440_output) || !std::isfinite(f.low_output))return false;
    if(std::abs(f.high90_input)>8 || std::abs(f.high90_output)>8 || std::abs(f.high440_input)>8 ||
        std::abs(f.high440_output)>8 || std::abs(f.low_output)>8)return false;
    state_=value;coefficients();refresh_voice_levels();return true;
}

} // namespace golgo13::native
