#pragma once

#include "native_ppu_registers.hpp"

#include <array>
#include <cstdint>

namespace golgo13::decomp {

class NativePpuVideoBus;

struct NativePpuDataPortState {
    bool read_request = false, write_request = false;
    std::array<bool, 5> read_latches{}, write_latches{};
    bool blanked = false, palette_enabled = false;
    bool read_buffer_strobe = false;
    bool read_address_enable = false, write_address_enable = false;
    bool write_increment_latch = false, data_to_pattern = false;
    std::uint8_t write_data = 0;
    // Cached fast-path decision is updated at half dots and invalidated by
    // requests. False is valid even for settled latches (e.g. after reload).
    bool resting = false;
};

// A delayed $2006 copy landing on this dot changes how the vertical
// increment sees v. The register-timing owner supplies the actual pair.
struct NativePpuAddressCopy {
    bool landed = false;
    std::uint16_t old_address = 0, new_address = 0;
};

// Timed $2007 signal chain. The CPU-access owner samples/latches at the
// beginning of an access and requests its strobe after the original seven
// master ticks. Dot/half-dot methods are driven by the PPU clock; they must
// not be combined with the settled register owner's immediate $2007 path.
class NativePpuDataPort {
public:
    const NativePpuDataPortState& state() const noexcept { return state_; }
    NativePpuDataPortState snapshot() const noexcept { return state_; }
    bool restore(const NativePpuDataPortState& state) noexcept;
    bool resting() const noexcept { return state_.resting; }
    bool is_settled() const noexcept { return settled(state_); }

    NativePpuRead sample_read(const NativeMemoryBus& cartridge, const NativePpuMemory& memory,
        NativePpuRegisters& registers, const NativePpuVideoBus& bus, bool grayscale);
    void begin_write(NativePpuRegisters& registers, std::uint8_t value) noexcept;
    void request_read() noexcept;
    void request_write() noexcept;

    void clock_dot(NativePpuRegisters& registers, NativePpuVideoBus& bus,
                   unsigned dot, bool blanked);
    void clock_dot_end(const NativeMemoryBus& cartridge, const NativePpuMemory& memory,
                      NativePpuRegisters& registers, NativePpuVideoBus& bus);
    void clock_half_dot(const NativeMemoryBus& cartridge, NativePpuMemory& memory,
        NativePpuRegisters& registers, NativePpuVideoBus& bus,
        NativePpuAddressCopy address_copy = {});

private:
    NativePpuDataPortState state_{};
    static bool settled(const NativePpuDataPortState& state) noexcept;
};

} // namespace golgo13::decomp
