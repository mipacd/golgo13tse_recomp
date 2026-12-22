#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace golgo13::native {

// Compatibility decoding lives at the sound-driver boundary. The mixer itself
// owns named voices and advances between audio events, never CPU instructions.
enum class PsgRegister : std::uint8_t {
    PulseOneControl=0, PulseOneSweep, PulseOneTimerLow, PulseOneLength,
    PulseTwoControl, PulseTwoSweep, PulseTwoTimerLow, PulseTwoLength,
    TriangleControl, Unused09, TriangleTimerLow, TriangleLength,
    NoiseControl, Unused0D, NoisePeriod, NoiseLength,
    DmcControl, DirectDac, DmcAddress, DmcLength, Unused14, Enable, Unused16, FrameCounter
};
struct PsgEnvelope {
    std::uint8_t divider=0,level=0;
    bool restart=false;
};
struct PsgPulse {
    std::uint16_t period=0;
    std::uint32_t remaining=2;
    std::uint8_t phase=0,sweep_divider=0;
    bool sweep_reload=false;
    PsgEnvelope envelope;
};
struct PsgTriangle {
    std::uint16_t period=0;
    std::uint32_t remaining=1;
    std::uint8_t phase=0,linear=0,held_level=15;
    bool reload=false;
};
struct PsgNoise {
    std::uint32_t remaining=1;
    std::uint16_t shift=1;
    PsgEnvelope envelope;
};
struct PsgFilterHistory {
    float high90_input=0,high90_output=0;
    float high440_input=0,high440_output=0,low_output=0;
};
// Value snapshot for future game save services. Serialize fields explicitly;
// object padding, pointers and backend handles are never part of a save.
struct PsgState {
    unsigned sample_rate=44100;
    std::array<std::uint8_t,24> registers{};
    std::array<std::uint8_t,4> lengths{};
    std::array<PsgPulse,2> pulses{};
    PsgTriangle triangle;
    PsgNoise noise;
    std::uint8_t enabled=0,direct_dac=0,sequence_event=0;
    std::uint32_t sequence_position=0,sample_fraction=0;
    bool five_step=false,irq_inhibit=true,frame_irq=false;
    PsgFilterHistory filter;
    std::uint64_t samples=0,oscillator_ticks=0,event_iterations=0;
};

class PsgAudio {
public:
    explicit PsgAudio(unsigned sample_rate=44100);
    void reset();
    void configure(unsigned sample_rate);
    void write(PsgRegister reg,std::uint8_t value);
    std::uint8_t read_status(std::uint8_t open_bus=0) noexcept;
    void render(std::int16_t* output,std::size_t samples);
    // Alternate presentation mixer; mask bits select pulse 1/2, triangle and
    // noise. Every oscillator still advances. Use a separate PSG instance so
    // its coupling-filter history cannot affect canonical game continuation.
    void render_masked(std::int16_t* output,std::size_t samples,std::uint8_t mask);
    const PsgState& state() const noexcept {return state_;}
    PsgState snapshot() const noexcept {return state_;}
    bool restore(const PsgState& value) noexcept;

private:
    PsgState state_;
    // Derived voice gains/duty levels change at register or sequencer events,
    // not at every waveform edge. Rebuilt after reset/restore, never saved.
    std::array<std::array<std::uint8_t,8>,2> pulse_levels_{};
    std::array<bool,2> pulse_audible_{};
    std::uint8_t noise_volume_=0;
    bool triangle_running_=false;
    float high90_=0,high440_=0,low_=0;
    void refresh_voice_levels() noexcept;
    void coefficients() noexcept;
    int sweep_target(unsigned channel) const noexcept;
    unsigned pulse_level(unsigned channel) const noexcept;
    unsigned noise_level() const noexcept;
    template<bool Masked> float level(std::uint8_t mask) const noexcept;
    template<bool Masked> float integrate(unsigned ticks,std::uint8_t mask);
    template<bool Masked> void render_output(std::int16_t*,std::size_t,std::uint8_t);
    void quarter_frame() noexcept;
    void half_frame() noexcept;
    void sequence_event() noexcept;
    std::int16_t filter(float value) noexcept;
};

} // namespace golgo13::native
