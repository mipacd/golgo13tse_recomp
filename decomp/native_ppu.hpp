#pragma once

#include "native_ppu_data_port.hpp"
#include "native_ppu_fetch.hpp"
#include "native_ppu_memory.hpp"
#include "native_ppu_sprites.hpp"

#include <array>
#include <cstdint>
#include <limits>

namespace golgo13::decomp {

struct NativePpuLine {
    std::uint16_t address = 0;
    std::uint8_t fine_x = 0, control = 0, mask = 0;
};

struct NativePpuFrame {
    std::array<std::uint16_t, 256 * 240> indices{}; // Six-bit color plus three emphasis bits.
    std::array<std::uint8_t, 256 * 240> background_opaque{};
    std::array<NativePpuLine, 240> lines{};
};

enum class NativePpuDotPath : std::uint8_t { Unknown, Blank, General };

struct NativePpuClockState {
    std::uint16_t dot = 0, scanline = 0;
    std::uint8_t alignment = 0, cpu_tick = 0;
    std::uint64_t master_ticks = 0, completed_frames = 0;
    bool odd_frame = true, skipped_dot = false;
    bool sampled_nmi = false, pending_nmi = false;
    NativePpuDotPath dot_path = NativePpuDotPath::Unknown;
    bool show_background = false, show_sprites = false;
    bool show_left_background = false, show_left_sprites = false;
    bool evaluate_background = false, evaluate_sprites = false;
    bool instant_background = false, instant_sprites = false;
    bool grayscale = false;
    std::uint8_t emphasis = 0, rendering_dots = 0;
    std::uint8_t mask_value = 0, mask_delay = 0, mask_oam_delay = 0, mask_color_delay = 0;
    bool mask_was_rendering = false;
    std::uint8_t scroll_value = 0, scroll_delay = 0, address_delay = 0;
    NativePpuAddressCopy address_copy{};
    bool late_sprite_zero = false, late_overflow = false;
    bool hit_pending_first = false, hit_pending_second = false;
    bool vset = false, vset_first = false, vset_second = false;
    bool vblank_pending = false, status_read_pending = false;
    bool palette_disabled = false, palette_address_left = false;
    std::array<std::uint8_t, 4> color_pipeline{};
    std::uint64_t io_decay_clock = 0;
    std::array<std::uint64_t, 8> io_deadlines{};
    std::uint64_t io_next_deadline = std::numeric_limits<std::uint64_t>::max();
};

struct NativePpuSnapshot {
    NativePpuClockState clock{};
    NativePpuRegisterState registers{};
    NativePpuMemoryState memory{};
    NativePpuVideoBusState bus{};
    NativePpuFetchState fetch{};
    NativePpuSpriteState sprites{};
    NativePpuDataPortState data_port{};
    NativePpuFrame frame{};
};

// Shared machine events at their CPU tick positions. These services also
// run during the ticks consumed inside a PPU register handler. The binding
// is non-owning and is deliberately excluded from serialized device state.
class NativeCpuClockServices {
public:
    virtual ~NativeCpuClockServices() = default;
    virtual void sample_irq() = 0;        // Tick seven, before the PPU event.
    virtual void clock_cpu_devices() = 0; // Tick zero, after the PPU event.
};

// Complete NTSC PPU clock/register owner for this MMC1 cartridge. CPU
// instruction scheduling, APU, DMA, host input and presentation remain
// outside this device. A tick samples NMI before a coincident PPU event.
class NativePpu {
public:
    explicit NativePpu(std::uint8_t alignment = 0) { power_on(alignment); }
    void power_on(std::uint8_t alignment = 0);
    // Cold machine tick zero: no initial PPU dot, an alignment-two half
    // dot, then the first APU clock. Call once immediately after power_on.
    void prime_power_on_cycle(const NativeMemoryBus& cartridge);
    const NativePpuClockState& clock() const noexcept { return clock_; }
    const NativePpuRegisters& registers() const noexcept { return registers_; }
    const NativePpuMemory& memory() const noexcept { return memory_; }
    const NativePpuVideoBus& video_bus() const noexcept { return bus_; }
    const NativePpuFetchPipeline& fetch() const noexcept { return fetch_; }
    const NativePpuSpritePipeline& sprites() const noexcept { return sprites_; }
    const NativePpuDataPort& data_port() const noexcept { return data_; }
    const NativePpuFrame& frame() const noexcept { return frame_; }
    NativePpuSnapshot snapshot() const noexcept;
    bool restore(const NativePpuSnapshot& state) noexcept;

    void run_master_ticks(const NativeMemoryBus& cartridge, std::uint32_t count);
    void set_cpu_clock_services(NativeCpuClockServices* services) noexcept { cpu_services_ = services; }
    // These are the register handler's own ticks, not an entire CPU bus
    // cycle. The host schedules the CPU's remaining ticks/instruction work.
    std::uint8_t read_register(const NativeMemoryBus& cartridge, NativePpuRegister reg);
    void write_register(const NativeMemoryBus& cartridge, NativePpuRegister reg,
                        std::uint8_t value, std::uint8_t previous_cpu_data);
    bool nmi_asserted() const noexcept { return registers_.nmi_asserted(); }
    bool take_nmi_edge() noexcept {
        const bool edge = clock_.pending_nmi; clock_.pending_nmi = false; return edge;
    }

private:
    NativeCpuClockServices* cpu_services_ = nullptr;
    NativePpuClockState clock_{};
    NativePpuRegisters registers_{};
    NativePpuMemory memory_{};
    NativePpuVideoBus bus_{};
    NativePpuFetchPipeline fetch_{};
    NativePpuSpritePipeline sprites_{};
    NativePpuDataPort data_{};
    NativePpuFrame frame_{};
    bool rendering() const noexcept { return clock_.show_background || clock_.show_sprites; }
    bool evaluating() const noexcept { return clock_.evaluate_background || clock_.evaluate_sprites; }
    bool render_line() const noexcept { return clock_.scanline < 240 || clock_.scanline == 261; }
    bool blank_eligible() const noexcept;
    void dot(const NativeMemoryBus& cartridge);
    void half_dot(const NativeMemoryBus& cartridge);
    void advance_position();
    void status_half_dot() noexcept;
    void update_mask_byte() noexcept;
    void apply_scroll_byte(std::uint8_t value) noexcept;
    void increment_vertical() noexcept;
    void compute_pixel(const NativeMemoryBus& cartridge);
    void corrupt_palette(std::uint8_t color);
    void refresh_io(std::uint8_t bits) noexcept;
    void next_io_deadline() noexcept;
    void decay_io() noexcept;
};

} // namespace golgo13::decomp
