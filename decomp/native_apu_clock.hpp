#pragma once

#include "native_apu.hpp"
#include "native_ppu.hpp"

namespace golgo13::decomp {

struct NativeApuClockState {
    bool sampled_irq = false;
    std::uint64_t cpu_cycles = 0;
};

// Attach to NativePpu to advance the stock APU during ordinary ticks and
// handler-internal ticks. The machine separately schedules DMA bus cycles.
class NativeApuClock final : public NativeCpuClockServices {
public:
    explicit NativeApuClock(NativeApu& apu) noexcept : apu_(apu) {}
    const NativeApuClockState& state() const noexcept { return state_; }
    NativeApuClockState snapshot() const noexcept { return state_; }
    void restore(NativeApuClockState state) noexcept { state_ = state; }
    void sample_irq() override { state_.sampled_irq = apu_.sample_irq(); }
    void clock_cpu_devices() override { apu_.clock_cpu_cycle(); ++state_.cpu_cycles; }
private:
    NativeApu& apu_;
    NativeApuClockState state_{};
};

} // namespace golgo13::decomp
