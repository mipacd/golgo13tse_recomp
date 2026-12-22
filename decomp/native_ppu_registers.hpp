#pragma once

#include <cstdint>
#include <optional>

namespace golgo13::decomp {

class NativeMemoryBus;
class NativePpuMemory;

enum class NativePpuRegister : std::uint8_t {
    Control, Mask, Status, OamAddress, OamData, Scroll, Address, Data
};
enum class NativePpuScanline : std::uint8_t { Blanking, Visible, PreRender };

// The timing owner supplies the access context; mask bits alone cannot
// establish whether the beam is rendering or in vblank. Visible OAM reads
// consume its actual evaluation/fetch latch, not a guessed primary address.
struct NativePpuAccess {
    NativePpuScanline scanline;
    std::uint8_t oam_fetch_byte;
    static NativePpuAccess blanking() noexcept { return {NativePpuScanline::Blanking,0}; }
    static NativePpuAccess visible(std::uint8_t oam) noexcept { return {NativePpuScanline::Visible,oam}; }
    static NativePpuAccess prerender() noexcept { return {NativePpuScanline::PreRender,0}; }
};

struct NativePpuRegisterState {
    std::uint8_t control=0,mask=0,status=0,oam_address=0;
    std::uint16_t address=0,temporary_address=0; // 15-bit v and t
    std::uint8_t fine_x=0,read_buffer=0,io_latch=0;
    bool second_write=false; // Shared $2005/$2006 write toggle.
};

struct NativePpuRead {
    std::uint8_t value=0;
    // Bits actively refreshed by this read. The clock owns decay deadlines.
    std::uint8_t refreshed_bits=0;
};

// Completed register effects, separate from the dot/half-dot scheduler.
// No elapsed time, raster fetches, write pipelines or CPU interrupt delivery
// are invented here. The timing owner must settle those before using this
// interface; subcycle races require its own staged access path.
class NativePpuRegisters {
public:
    const NativePpuRegisterState& state() const noexcept { return state_; }
    NativePpuRegisterState snapshot() const noexcept { return state_; }
    bool restore(const NativePpuRegisterState& state) noexcept;
    static std::optional<NativePpuRegister> decode(std::uint16_t cpu_address) noexcept;

    NativePpuRead read_settled(const NativeMemoryBus& cartridge, const NativePpuMemory& memory,
                              NativePpuRegister reg, NativePpuAccess access);
    // Every completed CPU write drives all eight PPU I/O-bus bits, even a
    // write to read-only status. Register/data effects follow that drive.
    void write_settled(const NativeMemoryBus& cartridge, NativePpuMemory& memory,
                       NativePpuRegister reg, std::uint8_t value, NativePpuAccess access);

    // Explicit clock/render hooks. They do not schedule an event themselves.
    void set_vblank(bool enabled) noexcept;
    void set_sprite_zero_hit(bool enabled) noexcept;
    void set_sprite_overflow(bool enabled) noexcept;
    // Internal evaluator/DMA address stepping does not drive CPU I/O bits.
    void set_oam_address(std::uint8_t address) noexcept { state_.oam_address = address; }
    void set_video_address(std::uint16_t address) noexcept { state_.address = address & 0x7FFF; }
    void set_read_buffer(std::uint8_t value) noexcept { state_.read_buffer = value; }
    void drive_io_latch(std::uint8_t value) noexcept { state_.io_latch = value; }
    void set_control_byte(std::uint8_t value) noexcept { state_.control = value; }
    void set_mask_byte(std::uint8_t value) noexcept { state_.mask = value; }
    void set_temporary_address(std::uint16_t value) noexcept { state_.temporary_address = value & 0x7FFF; }
    void set_fine_x(std::uint8_t value) noexcept { state_.fine_x = value & 7; }
    void set_second_write(bool value) noexcept { state_.second_write = value; }
    bool nmi_asserted() const noexcept;
    void decay_io_bits(std::uint8_t bits) noexcept;
    void increment_horizontal() noexcept;
    void increment_vertical() noexcept;
    void reload_horizontal() noexcept;
    void reload_vertical() noexcept;

private:
    NativePpuRegisterState state_{};
    bool rendering(NativePpuAccess access) const noexcept;
    void advance_data_address(NativePpuAccess access) noexcept;
};

} // namespace golgo13::decomp
