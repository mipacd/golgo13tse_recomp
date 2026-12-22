#pragma once

#include "native_ppu_fetch.hpp"

#include <array>
#include <cstdint>

namespace golgo13::decomp {

// Effective clock signals, which may differ during a delayed $2001 write.
// NTSC cartridge: visible lines 0..239, pre-render line 261, dots 0..340.
struct NativePpuSpriteTiming {
    unsigned dot = 0, scanline = 0;
    bool evaluation_enabled = false;
    bool instant_rendering = false;
    bool rendering = false;
    bool skipped_dot = false;
};

struct NativePpuSpriteUnit {
    std::uint8_t low_plane = 0, high_plane = 0, attributes = 0, x = 0;
};

struct NativePpuSpriteState {
    std::array<std::uint8_t, 32> secondary_oam{};
    std::uint8_t secondary_address = 0, reset_countdown = 0;
    bool secondary_full = false;
    std::uint8_t evaluation_byte = 0;
    bool evaluation_wrapped = false, ninth_sprite = false, odd_disable = false;
    std::uint16_t row = 0;
    std::uint8_t buffer_input = 0, buffer = 0, cpu_read_latch = 0;
    std::array<NativePpuSpriteUnit, 8> units{};
    std::uint8_t loading_tile = 0, loading_attributes = 0;
    bool next_has_sprite_zero = false, current_has_sprite_zero = false;
    bool corruption_disabled = false, corruption_disabled_now = false;
    bool corruption_pending = false, corruption_reenabled = false;
    std::uint8_t corruption_row = 0;
    bool can_sprite_zero_hit = false;
};

struct NativePpuComposedPixel {
    std::uint8_t color = 0, palette = 0;
    // Candidate slot, even when its priority leaves the background visible.
    std::uint8_t sprite_slot = 8;
    bool request_sprite_zero_hit = false;
    std::uint8_t palette_address() const noexcept {
        return static_cast<std::uint8_t>((palette << 2) | color);
    }
};

// Native 2C02 sprite datapath. The clock owns scanline advancement, delayed
// mask signals and hit/status publication. No CPU interpreter or scheduler
// is hidden in these methods. Primary OAM and CPU-visible registers remain
// in their existing owners; this class owns internal sprite working state.
class NativePpuSpritePipeline {
public:
    const NativePpuSpriteState& state() const noexcept { return state_; }
    NativePpuSpriteState snapshot() const noexcept { return state_; }
    bool restore(const NativePpuSpriteState& state) noexcept;
    NativePpuSpriteFetch fetch_context() const noexcept {
        return {state_.loading_tile, state_.loading_attributes, state_.row};
    }
    std::uint8_t oam_read_latch() const noexcept { return state_.cpu_read_latch; }

    // Dot start precedes evaluation. The half-dot captures the next buffer
    // value only while evaluation or rendering is enabled.
    void begin_dot() noexcept;
    void evaluate_dot(const NativeMemoryBus& cartridge, NativePpuMemory& memory,
        NativePpuRegisters& registers, NativePpuFetchPipeline& fetch,
        NativePpuVideoBus& bus, NativePpuSpriteTiming timing);
    void half_dot(bool evaluation_enabled, bool rendering) noexcept;
    void shift_output(bool rendering, bool skipped_dot) noexcept;

    // The clock calls these at the corresponding immediate/delayed mask
    // events and alignment-dependent restart. They do not advance time.
    void note_rendering_disabled(bool immediate) noexcept;
    void note_corruption_suppressed_on_restart() noexcept { state_.corruption_reenabled = true; }
    void arm_sprite_zero_hit() noexcept { state_.can_sprite_zero_hit = true; }
    NativePpuComposedPixel compose_pixel(NativePpuBackgroundPixel background,
        unsigned dot, bool show_background, bool show_sprites,
        bool show_left_sprites, bool skipped_dot);

private:
    NativePpuSpriteState state_{};
    void increment_secondary() noexcept;
    void record_corruption(bool with_index) noexcept;
    void corrupt_oam(NativePpuMemory& memory) noexcept;
    void clear_secondary(NativePpuSpriteTiming timing) noexcept;
    void evaluate_objects(NativePpuMemory& memory, NativePpuRegisters& registers,
                          NativePpuSpriteTiming timing) noexcept;
    void load_units(const NativeMemoryBus& cartridge, const NativePpuMemory& memory,
        NativePpuRegisters& registers, NativePpuFetchPipeline& fetch,
        NativePpuVideoBus& bus, NativePpuSpriteTiming timing);
};

} // namespace golgo13::decomp
