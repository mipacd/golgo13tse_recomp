#pragma once

#include "native_apu.hpp"
#include "native_memory_bus.hpp"
#include "native_ppu.hpp"

namespace golgo13::decomp {

enum class NativeCycleKind : std::uint8_t { Read, Write, Fetch, Idle };
enum class NativeCyclePhase : std::uint8_t { Ready, Access, Finish };

struct NativeMachineState {
    std::uint64_t cpu_cycles = 0, apu_cycles = 0;
    std::uint64_t mapper_write_cycle = 0;
    std::uint32_t dma_stalls = 0;
    std::uint16_t cpu_address = 0;
    std::uint8_t data_bus = 0, internal_bus = 0;
    bool data_driven = false, sampled_irq = false;
    NativeCycleKind kind = NativeCycleKind::Read;
    NativeCyclePhase phase = NativeCyclePhase::Ready;
};

struct NativeMachineSnapshot {
    NativeMachineState machine{};
    NativeMemoryState memory{};
    NativePpuSnapshot ppu{};
    NativeApuState apu{};
};

// Optional, non-owning observation of physical bus activity. This does not
// replace accesses or choose execution targets; exclude it from save data.
class NativeBusObserver {
public:
    virtual ~NativeBusObserver() = default;
    virtual void bus_access(std::uint16_t address, std::uint8_t value, bool write) = 0;
    virtual void cycle_end(const NativeMachineState& state, std::uint8_t tick,
                           bool instruction_done) = 0;
};

// NTSC MMC1 machine devices and individual CPU bus cycles. The translated
// instruction scheduler must supply every fetch/dummy/read/write cycle.
// This is deliberately distinct from BootBus's abstract semantic accesses;
// it neither interprets opcodes nor assigns timing to manager field imports.
class NativeMachine final : private NativeBusDevices, private NativeDmaBus,
                            private NativeCpuClockServices {
public:
    explicit NativeMachine(std::shared_ptr<const NativeCartridgeImage> image,
                           std::uint8_t alignment = 0);
    NativeMachine(const NativeMachine&) = delete;
    NativeMachine& operator=(const NativeMachine&) = delete;
    NativeMachine(NativeMachine&&) = delete;
    NativeMachine& operator=(NativeMachine&&) = delete;

    void power_on(std::uint8_t alignment = 0);
    const NativeMachineState& state() const noexcept { return state_; }
    const NativeMemoryBus& memory() const noexcept { return memory_; }
    const NativePpu& ppu() const noexcept { return ppu_; }
    const NativeApu& apu() const noexcept { return apu_; }
    void set_held_buttons(std::uint8_t player_one, std::uint8_t player_two) noexcept;
    bool take_nmi_edge() noexcept { return ppu_.take_nmi_edge(); }
    void set_bus_observer(NativeBusObserver* observer) noexcept { observer_ = observer; }

    // begin finishes the preceding cycle and services RDY/DMA stalls.
    // Access occurs at tick zero, before its PPU/APU events. PPU handlers
    // may consume internal ticks; finish clocks the next remaining tick.
    void begin_cycle(std::uint16_t address, NativeCycleKind kind);
    std::uint8_t read_cycle_data();
    void write_cycle_data(std::uint8_t value);
    void finish_cycle(bool instruction_done = false);
    // Power-on's first CPU cycle has no read or write and cannot admit DMA.
    void idle_cycle(std::uint16_t address = 0);
    std::uint8_t read_cycle(std::uint16_t address, NativeCycleKind kind = NativeCycleKind::Read);
    void write_cycle(std::uint16_t address, std::uint8_t value);

    NativeMachineSnapshot snapshot() const;
    // Validate every owner before committing; immutable assets and service
    // bindings remain live. Encode fields explicitly for persistent saves.
    bool restore(const NativeMachineSnapshot& snapshot);

private:
    NativeMemoryBus memory_;
    NativePpu ppu_;
    NativeApu apu_;
    NativeMachineState state_{};
    NativeBusObserver* observer_ = nullptr;
    std::uint8_t bus_read(std::uint16_t address);
    std::uint8_t read_bus_value(std::uint16_t address);
    void bus_write(std::uint16_t address, std::uint8_t value);
    void finish_bus_cycle(bool instruction_done = false);
    void sync_external_bus() noexcept;

    std::uint8_t repeat_cpu_read() override;
    std::uint8_t read_memory(std::uint16_t address) override;
    void write_oam(std::uint8_t value) override;
    void sample_irq() override;
    void clock_cpu_devices() override;

    // memory_ is exposed const: its semantic I/O interface is not used to
    // schedule CPU cycles. Reject accidental use rather than losing time.
    std::uint8_t read_io(NativeMemoryBus&, std::uint16_t, std::uint8_t) override;
    void write_io(NativeMemoryBus&, NativeIoWrite) override;
    std::optional<std::uint8_t> peek_ppu_memory(const NativeMemoryBus&, std::uint16_t) const override;
    void wait_for_vblank(NativeMemoryBus&) override;
    void wait_for_sprite_zero_hit(NativeMemoryBus&) override;
    void elapse_cpu_cycles(NativeMemoryBus&, std::uint16_t) override;
};

} // namespace golgo13::decomp
