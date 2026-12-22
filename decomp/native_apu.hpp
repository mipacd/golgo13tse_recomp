#pragma once

#include <array>
#include <cstdint>

namespace golgo13::decomp {

struct NativeApuLengthCounter {
    std::uint8_t count = 0, reload_value = 0;
    bool halt = false, reload = false, enabled = false;
};
struct NativeApuEnvelope {
    bool start = false;
    std::uint8_t divider = 0, decay = 0;
};
struct NativeApuPulse {
    std::uint16_t period = 0, timer = 0;
    std::uint8_t step = 0, sweep_divider = 0;
    bool sweep_reload = false;
    NativeApuEnvelope envelope{};
};
struct NativeApuFrameState {
    bool put_phase = true, five_step = false, irq_inhibit = false;
    std::uint8_t reset_delay = 0xFF;
    std::uint16_t counter = 0;
    bool quarter = false, half = false;
    bool irq = false, clear_irq = false, irq_output = false;
};
struct NativeApuDmcState {
    bool irq_enabled = false, loop = false, irq = false;
    std::uint16_t rate = 428, timer = 1022;
    std::uint8_t level = 0;
    std::uint16_t sample_address = 0xC000, sample_length = 1, bytes_remaining = 0, address = 0xC000;
    std::uint8_t buffer = 0, bits = 8, shifter = 0;
    bool silent = true, have_buffer = false, output_silent = true;
    bool playing = false, enabled = false;
    std::uint8_t enable_delay = 0, start_delay = 0, dma_cooldown = 0;
    bool implicit_abort = false, abort_armed = false, dma_pending = false, dma_halt = false;
};
struct NativeOamDmaState {
    bool pending = false, first = false, halt = false, aligned = false;
    std::uint8_t page = 0, index = 0, value = 0;
};
struct NativeApuControllerState {
    bool strobe = false, latched = false;
    // Internal serial bytes use A at bit 7. Public held input uses A at
    // bit 0, matching InputFrame and the settled controller-port interface.
    std::array<std::uint8_t, 2> shift{}, shift_delay{}, serial_buttons{};
};
struct NativeApuToneState {
    std::array<NativeApuPulse, 2> pulses{};
    std::uint16_t triangle_period = 0, triangle_timer = 0;
    std::uint8_t triangle_step = 0, triangle_linear = 0, triangle_output = 15;
    bool triangle_reload = false;
    std::uint16_t noise_period = 4, noise_timer = 0, noise_lfsr = 1;
    NativeApuEnvelope noise_envelope{};
};
// Native device state, not the layout of FCEUX's section-five members.
// PSG/ENCH fixtures seed controlled phases; they do not import the other
// saved audio members. See fceux_snapshot_schema.md for the complete census.
struct NativeApuState {
    NativeApuFrameState frame{};
    std::array<NativeApuLengthCounter, 4> lengths{};
    std::array<std::uint8_t, 16> registers{}; // Physical $4000-$400F latches.
    NativeApuDmcState dmc{};
    NativeOamDmaState oam_dma{};
    NativeApuControllerState controllers{};
    NativeApuToneState tones{};
};

enum class NativeApuRegister : std::uint16_t {
    PulseOneControl=0x4000, PulseOneSweep, PulseOneTimerLow, PulseOneLength,
    PulseTwoControl, PulseTwoSweep, PulseTwoTimerLow, PulseTwoLength,
    TriangleControl, Unused4009, TriangleTimerLow, TriangleLength,
    NoiseControl, Unused400D, NoisePeriod, NoiseLength,
    DmcControl, DmcLevel, DmcAddress, DmcLength, OamDma, Status, ControllerStrobe, FrameCounter
};

// DMA performs real bus operations supplied by the machine. Repeating a
// halted CPU read must retain its I/O side effects; it is not a peek.
class NativeDmaBus {
public:
    virtual ~NativeDmaBus() = default;
    virtual std::uint8_t repeat_cpu_read() = 0;
    virtual std::uint8_t read_memory(std::uint16_t address) = 0;
    virtual void write_oam(std::uint8_t value) = 0;
};

// Stock NTSC 2A03. Owns frame/length/tone/DMC/controller/DMA state; emits
// raw channel/DAC levels. Audio resampling, filters, presentation and CPU
// stall scheduling belong to the host. No alternate sound chip is used.
class NativeApu {
public:
    const NativeApuState& state() const noexcept { return state_; }
    NativeApuState snapshot() const noexcept { return state_; }
    bool restore(const NativeApuState& state) noexcept;
    void power_on() noexcept { state_ = {}; }
    void write_register(NativeApuRegister reg, std::uint8_t value);
    std::uint8_t read_status(std::uint8_t internal_bus) noexcept;
    void set_held_buttons(std::uint8_t player_one, std::uint8_t player_two) noexcept;
    std::uint8_t read_controller_bit(unsigned port);
    void clock_cpu_cycle();
    bool sample_irq(bool cartridge_irq = false) noexcept;
    bool irq_asserted() const noexcept { return state_.frame.irq_output || state_.dmc.irq; }
    std::array<std::uint8_t, 5> channel_levels() const noexcept;
    float dac_level() const noexcept;
    bool dma_wants_cycle(bool cpu_reading) const noexcept;
    void dma_cycle(NativeDmaBus& bus);
    void dma_end_of_cycle() noexcept;

private:
    NativeApuState state_{};
    int sweep_target(int channel) const noexcept;
    static std::uint8_t envelope_volume(const NativeApuEnvelope* envelope, std::uint8_t reg) noexcept;
    static void clock_envelope(NativeApuEnvelope* envelope, std::uint8_t reg) noexcept;
    void quarter_frame();
    void half_frame();
    void tone_cycle();
    void restart_dmc() noexcept;
    void write_length(int channel, std::uint8_t value) noexcept;
    void clock_lengths() noexcept;
    void halt_dma(NativeDmaBus& bus);
    void oam_get(NativeDmaBus& bus);
    void oam_put(NativeDmaBus& bus);
    void dmc_get(NativeDmaBus& bus);
};

} // namespace golgo13::decomp
