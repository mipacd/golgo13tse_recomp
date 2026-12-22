#pragma once

#include <cstdint>

namespace golgo13::decomp {

class NativeMemoryBus;
class NativePpuMemory;
class NativePpuRegisters;

// External PPU address/data pins and the octal address latch. This bus is
// shared with sprite fetching and the CPU data-port pipeline. Palette RAM
// is internal to the PPU and does not answer these external fetches.
struct NativePpuVideoBusState {
    std::uint16_t pins = 0;
    std::uint8_t address_latch = 0;
    bool read_enabled = false;
    bool address_enabled = false;
    bool write_enabled = false;
};

class NativePpuVideoBus {
public:
    const NativePpuVideoBusState& state() const noexcept { return state_; }
    NativePpuVideoBusState snapshot() const noexcept { return state_; }
    bool restore(const NativePpuVideoBusState& state) noexcept;
    void drive(std::uint16_t address) noexcept;
    void set_signals(bool read_enabled, bool address_enabled) noexcept;
    void set_write_enabled(bool enabled) noexcept { state_.write_enabled = enabled; }
    void latch_address() noexcept;
    std::uint8_t fetch(const NativeMemoryBus& cartridge, const NativePpuMemory& memory);
    void store(const NativeMemoryBus& cartridge, NativePpuMemory& memory, std::uint8_t value);

private:
    NativePpuVideoBusState state_{};
};

struct NativePpuFetchState {
    // PAR is shared with sprite loading; preserve it between fetch owners.
    std::uint16_t pattern_address = 0;
    std::uint8_t fetched_byte = 0;
    std::uint8_t pending_commits = 0;
    std::uint8_t low_plane = 0, high_plane = 0;
    std::uint8_t attribute = 0, attribute_latch = 0;
    std::uint16_t pattern_low = 0, pattern_high = 0;
    std::uint16_t attribute_low = 0, attribute_high = 0;
};

struct NativePpuSpriteFetch {
    std::uint8_t tile = 0, attributes = 0;
    std::uint16_t row = 0;
};

struct NativePpuBackgroundPixel {
    std::uint8_t color = 0, palette = 0;
    bool opaque() const noexcept { return color != 0; }
    std::uint8_t palette_address() const noexcept {
        return static_cast<std::uint8_t>((palette << 2) | color);
    }
};

// Fetch/pixel datapath, driven by an external dot/half-dot timing owner.
// This is not a frame scheduler. In particular, the caller supplies actual
// ALE/RD signals, settled control/scroll state and sprite loading context.
class NativePpuFetchPipeline {
public:
    const NativePpuFetchState& state() const noexcept { return state_; }
    NativePpuFetchState snapshot() const noexcept { return state_; }
    bool restore(const NativePpuFetchState& state) noexcept;

    // Invoke only when the clock enables a fetch. Dots 257..320 select the
    // dummy nametable path used by sprite loading; 337..340/0 select tail
    // fetches. The clock decides when sprite loading invokes that path.
    void fetch_dot(const NativeMemoryBus& cartridge, const NativePpuMemory& memory,
                   const NativePpuRegisters& registers, NativePpuVideoBus& bus,
                   unsigned dot, bool pre_render, NativePpuSpriteFetch sprite);
    // Pixel sampling precedes this half-dot shift. Commits follow the shift
    // even if rendering was disabled between the fetch and its commit.
    void half_dot(NativePpuRegisters& registers, const NativePpuVideoBus& bus,
                  unsigned dot, bool render_line, bool rendering,
                  NativePpuSpriteFetch sprite);
    NativePpuBackgroundPixel pixel(unsigned fine_x, unsigned dot,
                                   bool show_background, bool show_left) const;
    // Shared PAR selection also used by sprite pattern loading. The clock
    // supplies its current dot; sprite visibility/range checks belong to
    // sprite output loading, not this address selector.
    void select_pattern_context(const NativePpuRegisters& registers,
                                unsigned dot, NativePpuSpriteFetch sprite) noexcept;
    std::uint16_t select_pattern_plane(const NativePpuRegisters& registers,
        unsigned dot, NativePpuSpriteFetch sprite, bool high_plane) noexcept;

private:
    NativePpuFetchState state_{};
};

} // namespace golgo13::decomp
