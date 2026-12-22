#include "native_apu.hpp"

#include <stdexcept>

namespace golgo13::decomp {
namespace {
enum { CH_PULSE1, CH_PULSE2, CH_TRIANGLE, CH_NOISE };
static const std::uint8_t length_table[32] = {
    10, 254, 20, 2, 40, 4, 80, 6, 160, 8, 60, 10, 14, 12, 26, 14,
    12, 16, 24, 18, 48, 20, 96, 22, 192, 24, 72, 26, 16, 28, 32, 30,
};
static const std::uint16_t dmc_rate_table[16] = {
    428, 380, 340, 320, 286, 254, 226, 214, 190, 160, 142, 128, 106, 84, 72, 54,
};
static const std::uint16_t noise_period_table[16] = {
    4, 8, 16, 32, 64, 96, 128, 160, 202, 254, 380, 508, 762, 1016, 2034, 4068,
};
}

int NativeApu::sweep_target(int ch) const noexcept {
    const NativeApuPulse *p = &state_.tones.pulses[ch];
    std::uint8_t r = state_.registers[1 + 4 * ch];
    int change = p->period >> (r & 7);
    if (r & 0x08) {
        int target = p->period - change - (ch == 0 ? 1 : 0);
        return target < 0 ? 0 : target;
    }
    return p->period + change;
}

std::uint8_t NativeApu::envelope_volume(const NativeApuEnvelope* e, std::uint8_t reg) noexcept {
    return (reg & 0x10) ? (reg & 15) : e->decay;
}

void NativeApu::clock_envelope(NativeApuEnvelope* e, std::uint8_t reg) noexcept {
    if (e->start) {
        e->start = 0;
        e->decay = 15;
        e->divider = reg & 15;
    } else if (e->divider == 0) {
        e->divider = reg & 15;
        if (e->decay) e->decay--;
        else if (reg & 0x20) e->decay = 15;
    } else {
        e->divider--;
    }
}

void NativeApu::quarter_frame() {
    clock_envelope(&state_.tones.pulses[0].envelope, state_.registers[0]);
    clock_envelope(&state_.tones.pulses[1].envelope, state_.registers[4]);
    clock_envelope(&state_.tones.noise_envelope, state_.registers[12]);
    if (state_.tones.triangle_reload) state_.tones.triangle_linear = state_.registers[8] & 0x7F;
    else if (state_.tones.triangle_linear) state_.tones.triangle_linear--;
    if (!(state_.registers[8] & 0x80)) state_.tones.triangle_reload = 0;
}

void NativeApu::half_frame() {
    for (int ch = 0; ch < 2; ch++) {
        NativeApuPulse *p = &state_.tones.pulses[ch];
        std::uint8_t r = state_.registers[1 + 4 * ch];
        int target = sweep_target(ch);
        if (p->sweep_divider == 0 && (r & 0x80) && (r & 7) && p->period >= 8 && target <= 0x7FF)
            p->period = (std::uint16_t)target;
        if (p->sweep_divider == 0 || p->sweep_reload) {
            p->sweep_divider = (r >> 4) & 7;
            p->sweep_reload = 0;
        } else {
            p->sweep_divider--;
        }
    }
}

void NativeApu::restart_dmc() noexcept {
    state_.dmc.address = state_.dmc.sample_address;
    state_.dmc.bytes_remaining = state_.dmc.sample_length;
}

void NativeApu::write_length(int ch, std::uint8_t value) noexcept {
    if (state_.lengths[ch].enabled) {
        state_.lengths[ch].reload_value = length_table[value >> 3];
        state_.lengths[ch].reload = 1;
    }
}

void NativeApu::clock_lengths() noexcept {
    if (state_.frame.half) {
        for (int ch = 0; ch < 4; ch++) {
            NativeApuLengthCounter *l = &state_.lengths[ch];
            /* A length write on a half-frame clock only takes if the counter
             * was already 0. */
            if (l->reload && l->count == 0) l->count = l->reload_value;
            else l->reload = 0;
            if (!l->enabled) l->count = 0;
            if (l->count && !l->halt && !l->reload) l->count--;
        }
    } else {
        for (int ch = 0; ch < 4; ch++) {
            NativeApuLengthCounter *l = &state_.lengths[ch];
            if (l->reload) l->count = l->reload_value;
            l->reload = 0;
        }
    }
}

std::array<std::uint8_t, 5> NativeApu::channel_levels() const noexcept {
    std::array<std::uint8_t,5> out{};
    /* The duty waveforms in output order from the step a $4003/$4007 write
     * resets to; bit 7 - step set = high (nesdev wiki, APU NativeApuPulse). */
    static const std::uint8_t duty[4] = {0x40, 0x60, 0x78, 0x9F};
    for (int ch = 0; ch < 2; ch++) {
        const NativeApuPulse *p = &state_.tones.pulses[ch];
        std::uint8_t r = state_.registers[4 * ch];
        bool high = (duty[r >> 6] >> (7 - p->step)) & 1;
        out[ch] = (std::uint8_t)((high && state_.lengths[ch].count && p->period >= 8 && sweep_target(ch) <= 0x7FF)
                                ? envelope_volume(&p->envelope, r) : 0);
    }
    out[2] = state_.tones.triangle_output;
    out[3] = (std::uint8_t)((state_.lengths[CH_NOISE].count && !(state_.tones.noise_lfsr & 1)) ? envelope_volume(&state_.tones.noise_envelope, state_.registers[12]) : 0);
    out[4] = state_.dmc.level;
    return out;
}

void NativeApu::tone_cycle() {
    /* Timers: the pulse channels' count APU cycles, the others CPU cycles. */
    if (!state_.frame.put_phase) {
        for (int ch = 0; ch < 2; ch++) {
            NativeApuPulse *p = &state_.tones.pulses[ch];
            if (p->timer == 0) {
                p->timer = p->period;
                p->step = (p->step + 1) & 7;
            } else {
                p->timer--;
            }
        }
    }
    if (state_.tones.noise_timer == 0) {
        state_.tones.noise_timer = (std::uint16_t)(state_.tones.noise_period - 1);
        unsigned tap = (state_.registers[14] & 0x80) ? 6 : 1;
        unsigned fb = (state_.tones.noise_lfsr ^ (state_.tones.noise_lfsr >> tap)) & 1;
        state_.tones.noise_lfsr = (std::uint16_t)((state_.tones.noise_lfsr >> 1) | (fb << 14));
    } else {
        state_.tones.noise_timer--;
    }
    if (state_.tones.triangle_timer == 0) {
        state_.tones.triangle_timer = state_.tones.triangle_period;
        if (state_.lengths[CH_TRIANGLE].count && state_.tones.triangle_linear) state_.tones.triangle_step = (state_.tones.triangle_step + 1) & 31;
    } else {
        state_.tones.triangle_timer--;
    }
    /* Periods 0 and 1 step at ultrasonic rates that the output stages filter
     * to a constant; hold the last level rather than alias it. */
    if (state_.tones.triangle_period >= 2) state_.tones.triangle_output = (std::uint8_t)(state_.tones.triangle_step < 16 ? 15 - state_.tones.triangle_step : state_.tones.triangle_step - 16);

}

void NativeApu::write_register(NativeApuRegister reg, std::uint8_t value) {
    const auto addr = static_cast<std::uint16_t>(reg);
    if (addr < 0x4000 || addr > 0x4017) throw std::invalid_argument("unknown native APU register");
    if (addr <= 0x400F) state_.registers[addr & 15] = value;
    switch (addr) {
    case 0x4002:
    case 0x4006: {
        NativeApuPulse *p = &state_.tones.pulses[(addr - 0x4002) / 4];
        p->period = (std::uint16_t)((p->period & 0x700) | value);
        break;
    }
    case 0x4001:
    case 0x4005:
        state_.tones.pulses[(addr - 0x4001) / 4].sweep_reload = 1;
        break;
    case 0x4003:
    case 0x4007: {
        int ch = (addr - 0x4003) / 4;
        NativeApuPulse *p = &state_.tones.pulses[ch];
        write_length(ch, value);
        p->period = (std::uint16_t)((p->period & 0xFF) | ((value & 7) << 8));
        p->step = 0;
        p->envelope.start = 1;
        break;
    }
    case 0x4008:
        break;
    case 0x400A:
        state_.tones.triangle_period = (std::uint16_t)((state_.tones.triangle_period & 0x700) | value);
        break;
    case 0x400B:
        write_length(CH_TRIANGLE, value);
        state_.tones.triangle_period = (std::uint16_t)((state_.tones.triangle_period & 0xFF) | ((value & 7) << 8));
        state_.tones.triangle_reload = 1;
        break;
    case 0x400E:
        state_.tones.noise_period = noise_period_table[value & 15];
        break;
    case 0x400F:
        write_length(CH_NOISE, value);
        state_.tones.noise_envelope.start = 1;
        break;
    case 0x4010:
        state_.dmc.irq_enabled = (value & 0x80) != 0;
        state_.dmc.loop = (value & 0x40) != 0;
        state_.dmc.rate = dmc_rate_table[value & 15];
        if (!state_.dmc.irq_enabled) state_.dmc.irq = 0;
        break;
    case 0x4011:
        state_.dmc.level = value & 0x7F;
        break;
    case 0x4012:
        state_.dmc.sample_address = (std::uint16_t)(0xC000 | (value << 6));
        break;
    case 0x4013:
        state_.dmc.sample_length = (std::uint16_t)((value << 4) | 1);
        break;
    case 0x4014:
        state_.oam_dma.pending = 1;
        state_.oam_dma.first = 1;
        state_.oam_dma.index = 0;
        state_.oam_dma.page = value;
        break;
    case 0x4015:
        state_.dmc.enabled = (value & 0x10) != 0;
        for (int ch = 0; ch < 4; ch++) {
            state_.lengths[ch].enabled = (value >> ch) & 1;
            if (!state_.lengths[ch].enabled) state_.lengths[ch].count = 0;
        }
        /* The DMC acts on bit 4 1.5 or 2 APU cycles later. */
        state_.dmc.enable_delay = state_.frame.put_phase ? 3 : 4;
        if (state_.dmc.enabled && state_.dmc.bytes_remaining == 0) {
            restart_dmc();
            if (state_.dmc.silent) state_.dmc.start_delay = 2;
        }
        state_.dmc.irq = 0;
        /* Explicit abort: disabling on the cycle a sample DMA is about to
         * start lets that DMA run, and the disable lands later. */
        if (!state_.dmc.enabled &&
            ((state_.dmc.timer == 2 && !state_.frame.put_phase) || (state_.dmc.timer == state_.dmc.rate && state_.frame.put_phase)))
            state_.dmc.enable_delay = state_.frame.put_phase ? 5 : 6;
        /* Implicit abort: enabling just before the output unit needs a new
         * byte schedules a one-cycle DMA that is cancelled again. */
        if (state_.dmc.enabled && ((state_.dmc.timer == 10 && !state_.frame.put_phase) || (state_.dmc.timer == 8 && state_.frame.put_phase)))
            state_.dmc.abort_armed = 1;
        break;
    case 0x4016:
        state_.controllers.strobe = value & 1;
        if (!state_.controllers.strobe) state_.controllers.latched = 0;
        break;
    case 0x4017:
        state_.frame.five_step = (value & 0x80) != 0;
        state_.frame.irq_inhibit = (value & 0x40) != 0;
        if (state_.frame.five_step) state_.frame.half = state_.frame.quarter = 1;
        if (state_.frame.irq_inhibit) state_.frame.irq = state_.frame.irq_output = 0;
        state_.frame.reset_delay = state_.frame.put_phase ? 3 : 4;
        break;
    default:
        break;
    }
}

std::uint8_t NativeApu::read_status(std::uint8_t internal_bus) noexcept {
    std::uint8_t v = internal_bus & 0x20;
    v |= state_.dmc.irq ? 0x80 : 0;
    v |= state_.frame.irq ? 0x40 : 0;
    /* Bit 4 follows the write immediately even though the DMC stops later. */
    v |= (state_.dmc.bytes_remaining != 0 && state_.dmc.enabled) ? 0x10 : 0;
    for (int ch = 0; ch < 4; ch++) v |= state_.lengths[ch].count ? (1 << ch) : 0;
    state_.frame.clear_irq = 1;
    return v;
}

std::uint8_t NativeApu::read_controller_bit(unsigned port) {
    if (port > 1) throw std::invalid_argument("unknown controller port");
    std::uint8_t bit = (state_.controllers.shift[port] & 0x80) ? 1 : 0;
    /* The shift happens on the next APU cycles; a second consecutive read
     * postpones it. */
    state_.controllers.shift_delay[port] = 2;
    state_.controllers.latched = 0;
    return bit;
}

void NativeApu::clock_cpu_cycle() {
    if (state_.controllers.strobe | state_.controllers.shift_delay[0] | state_.controllers.shift_delay[1]) {
        for (int port = 0; port < 2; port++) {
            if (state_.controllers.strobe) state_.controllers.shift_delay[port] = 0;
            else if (state_.controllers.shift_delay[port] && --state_.controllers.shift_delay[port] == 0)
                state_.controllers.shift[port] = (std::uint8_t)(state_.controllers.shift[port] << 1 | 1);
        }
    }

    if (!state_.frame.put_phase) {
        if (state_.controllers.strobe) {
            if (!state_.controllers.latched) {
                state_.controllers.latched = 1;
                state_.controllers.shift[0] = state_.controllers.serial_buttons[0];
                state_.controllers.shift[1] = state_.controllers.serial_buttons[1];
            }
        } else {
            state_.controllers.latched = 0;
        }

        state_.dmc.timer -= 2;
        if (state_.dmc.timer == 0) {
            state_.dmc.timer = state_.dmc.rate;
            if (!state_.dmc.output_silent) {
                if (state_.dmc.shifter & 1) {
                    if (state_.dmc.level <= 125) state_.dmc.level += 2;
                } else if (state_.dmc.level >= 2) {
                    state_.dmc.level -= 2;
                }
            }
            state_.dmc.shifter >>= 1;
            if (--state_.dmc.bits == 0) {
                /* Output cycle ends. The output unit takes the sample buffer
                 * if a DMA has filled it, and is silent otherwise. */
                state_.dmc.bits = 8;
                state_.dmc.output_silent = !state_.dmc.have_buffer;
                if (state_.dmc.have_buffer) {
                    state_.dmc.shifter = state_.dmc.buffer;
                    state_.dmc.have_buffer = 0;
                }
                /* When the next DMA is scheduled (measured timing; dmc_silent
                 * is this model's view of an empty buffer for $4015). */
                if (state_.dmc.bytes_remaining > 0 || state_.dmc.abort_armed) {
                    if (!state_.dmc.dma_pending && state_.dmc.dma_cooldown != 2) {
                        state_.dmc.dma_pending = 1;
                        state_.dmc.dma_halt = 1;
                    }
                    if (state_.dmc.abort_armed) {
                        state_.dmc.implicit_abort = 1;
                        state_.dmc.abort_armed = 0;
                    }
                    state_.dmc.silent = 0;
                } else {
                    state_.dmc.silent = 1;
                }
            }
        }
        if (state_.dmc.dma_cooldown > 0) state_.dmc.dma_cooldown -= 2;
    } else {
        if (state_.frame.clear_irq) state_.frame.clear_irq = state_.frame.irq = state_.frame.irq_output = 0;
        if (state_.dmc.start_delay > 0 && --state_.dmc.start_delay == 0 && !state_.dmc.dma_pending) {
            state_.dmc.dma_pending = 1;
            state_.dmc.dma_halt = 1;
            state_.dmc.silent = 0;
        }
    }
    if (state_.dmc.enable_delay > 0 && --state_.dmc.enable_delay == 0) {
        state_.dmc.playing = state_.dmc.enabled;
        if (!state_.dmc.playing) state_.dmc.bytes_remaining = 0;
    }

    /* Frame counter. A $4017 write resets it 3-4 cycles later. */
    if (!(state_.frame.reset_delay & 0x80)) {
        state_.frame.reset_delay--;
        if (state_.frame.reset_delay & 0x80) state_.frame.counter = 0;
    }
    state_.frame.counter++;
    unsigned counter = state_.frame.counter;

    switch (counter) {
    case 7457: state_.frame.quarter = 1; break;
    case 14913: state_.frame.quarter = state_.frame.half = 1; break;
    case 22371: state_.frame.quarter = 1; break;
    default:
        if (state_.frame.five_step) {
            if (counter == 37281) state_.frame.quarter = state_.frame.half = 1;
            else if (counter == 37282) state_.frame.counter = 0;
        } else if (counter == 29828) {
            state_.frame.irq = 1;
        } else if (counter == 29829) {
            state_.frame.quarter = state_.frame.half = 1;
            state_.frame.irq = 1;
            if (!state_.frame.irq_inhibit) state_.frame.irq_output = 1;
        } else if (counter == 29830) {
            /* The flag is visible for these cycles even with IRQs inhibited. */
            state_.frame.irq = !state_.frame.irq_inhibit;
            if (!state_.frame.irq_inhibit) state_.frame.irq_output = 1;
            state_.frame.counter = 0;
        }
        break;
    }

    if (state_.frame.quarter) {
        state_.frame.quarter = 0;
        quarter_frame();
    }
    if (state_.frame.half) half_frame();
    if (state_.frame.half | state_.lengths[0].reload | state_.lengths[1].reload | state_.lengths[2].reload | state_.lengths[3].reload)
        clock_lengths();
    state_.frame.half = 0;

    state_.lengths[CH_PULSE1].halt = (state_.registers[0] & 0x20) != 0;
    state_.lengths[CH_PULSE2].halt = (state_.registers[4] & 0x20) != 0;
    state_.lengths[CH_TRIANGLE].halt = (state_.registers[8] & 0x80) != 0;
    state_.lengths[CH_NOISE].halt = (state_.registers[12] & 0x20) != 0;

    tone_cycle();
    state_.frame.put_phase = !state_.frame.put_phase;
}

bool NativeApu::dma_wants_cycle(bool cpu_reading) const noexcept {
    return cpu_reading && ((state_.dmc.dma_pending && (state_.dmc.playing || state_.dmc.implicit_abort)) || state_.oam_dma.pending);
}

void NativeApu::halt_dma(NativeDmaBus& bus) {
    bus.repeat_cpu_read();
}

void NativeApu::oam_get(NativeDmaBus& bus) {
    state_.oam_dma.aligned = 1;
    state_.oam_dma.value = bus.read_memory((std::uint16_t)(state_.oam_dma.page << 8 | state_.oam_dma.index));
}

void NativeApu::oam_put(NativeDmaBus& bus) {
    if (!state_.oam_dma.aligned) {
        halt_dma(bus);
        return;
    }
    bus.write_oam(state_.oam_dma.value);
    if (++state_.oam_dma.index == 0) {
        state_.oam_dma.pending = 0;
        state_.oam_dma.aligned = 0;
    }
}

void NativeApu::dmc_get(NativeDmaBus& bus) {
    state_.dmc.buffer = bus.read_memory(state_.dmc.address);
    state_.dmc.have_buffer = 1;
    if (++state_.dmc.address == 0) state_.dmc.address = 0x8000;
    if (state_.dmc.bytes_remaining > 0) state_.dmc.bytes_remaining--;
    if (state_.dmc.bytes_remaining == 0) {
        if (!state_.dmc.loop) {
            state_.dmc.playing = 0;
            if (state_.dmc.irq_enabled) state_.dmc.irq = 1;
        } else {
            restart_dmc();
        }
    }
    state_.dmc.dma_pending = 0;
    state_.oam_dma.aligned = 0;
    state_.dmc.dma_cooldown = 2;
}

void NativeApu::dma_cycle(NativeDmaBus& bus) {
    // The machine clocks the put/get phase and schedules any stolen CPU
    // cycles. This core does not insert artificial extra scanlines.
    bool put = state_.frame.put_phase != 0;
    if (state_.oam_dma.pending && state_.oam_dma.first) {
        state_.oam_dma.first = 0;
        if (!put) state_.oam_dma.halt = 1;
    }
    bool dmc = state_.dmc.dma_pending, oam = state_.oam_dma.pending;
    if (put) {
        if (dmc && oam) {
            if (state_.dmc.dma_halt && state_.oam_dma.halt) halt_dma(bus);
            else if (state_.oam_dma.halt) halt_dma(bus); /* the sample DMA's put cycle */
            else oam_put(bus);
        } else if (dmc) {
            halt_dma(bus);
        } else if (state_.oam_dma.halt) {
            halt_dma(bus);
        } else {
            oam_put(bus);
        }
    } else {
        if (dmc && oam) {
            if (state_.dmc.dma_halt && state_.oam_dma.halt) halt_dma(bus);
            else if (state_.dmc.dma_halt) oam_get(bus);
            else dmc_get(bus);
        } else if (dmc) {
            if (state_.dmc.dma_halt) halt_dma(bus);
            else dmc_get(bus);
        } else if (state_.oam_dma.halt) {
            halt_dma(bus);
        } else {
            oam_get(bus);
        }
        state_.dmc.dma_halt = 0;
        state_.oam_dma.halt = 0;
    }
}

void NativeApu::dma_end_of_cycle() noexcept {
    /* The implicit abort's DMA only runs on the cycle right after it is
     * scheduled; a write cycle there cancels it. */
    if (state_.dmc.dma_pending && state_.dmc.implicit_abort) state_.dmc.implicit_abort = 0;
}

bool NativeApu::restore(const NativeApuState& s) noexcept {
    if ((s.frame.reset_delay > 4 && s.frame.reset_delay != 0xFF) ||
        s.dmc.level > 127 || s.dmc.bits == 0 || s.dmc.bits > 8 || s.dmc.timer > 1022 ||
        s.dmc.enable_delay > 6 || s.dmc.start_delay > 2 || s.dmc.dma_cooldown > 2 ||
        s.dmc.sample_address < 0xC000 || (s.dmc.sample_address & 63) != 0 || s.dmc.address < 0x8000 ||
        s.dmc.sample_length > 4081 || (s.dmc.sample_length & 15) != 1 || s.dmc.bytes_remaining > 4081 ||
        s.tones.triangle_period > 0x7FF || s.tones.triangle_timer > 0x7FF || s.tones.triangle_step > 31 ||
        s.tones.triangle_linear > 127 || s.tones.triangle_output > 15 || s.tones.noise_lfsr > 0x7FFF ||
        s.tones.noise_period == 0 || s.tones.noise_period > 4068) return false;
    bool rate_known = false;
    for (const auto rate : dmc_rate_table) if (s.dmc.rate == rate) rate_known = true;
    if (!rate_known) return false;
    const auto valid_envelope = [](const NativeApuEnvelope& e) { return e.divider <= 15 && e.decay <= 15; };
    for (const auto& p : s.tones.pulses)
        if (p.period > 0x7FF || p.timer > 0x7FF || p.step > 7 || p.sweep_divider > 7 || !valid_envelope(p.envelope)) return false;
    if (!valid_envelope(s.tones.noise_envelope)) return false;
    for (auto delay : s.controllers.shift_delay) if (delay > 2) return false;
    state_ = s;
    return true;
}

void NativeApu::set_held_buttons(std::uint8_t one, std::uint8_t two) noexcept {
    const auto serial = [](std::uint8_t bits) {
        std::uint8_t result = 0;
        for (unsigned i = 0; i < 8; ++i) { result = static_cast<std::uint8_t>((result << 1) | (bits & 1)); bits >>= 1; }
        return result;
    };
    state_.controllers.serial_buttons = {serial(one), serial(two)};
}

bool NativeApu::sample_irq(bool cartridge_irq) noexcept {
    const bool line = state_.frame.irq_output || state_.dmc.irq || cartridge_irq;
    if (state_.frame.irq && !state_.frame.irq_inhibit) state_.frame.irq_output = true;
    return line;
}

float NativeApu::dac_level() const noexcept {
    const auto levels = channel_levels();
    const unsigned pulse = levels[0] + levels[1];
    const unsigned tnd = 3 * levels[2] + 2 * levels[3] + levels[4];
    const float p = pulse ? static_cast<float>(95.52 / (8128.0 / pulse + 100)) : 0;
    const float n = tnd ? static_cast<float>(163.67 / (24329.0 / tnd + 100)) : 0;
    return p + n;
}

} // namespace golgo13::decomp
