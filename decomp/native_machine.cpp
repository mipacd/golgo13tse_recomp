#include "native_machine.hpp"

#include <stdexcept>
#include <utility>

namespace golgo13::decomp {

NativeMachine::NativeMachine(std::shared_ptr<const NativeCartridgeImage> image,
                             std::uint8_t alignment)
    : memory_(std::move(image), *this) {
    ppu_.set_cpu_clock_services(this);
    power_on(alignment);
}

void NativeMachine::power_on(std::uint8_t alignment) {
    if (alignment > 3) throw std::invalid_argument("invalid NTSC alignment");
    state_ = {};
    memory_.state_ = {};
    for (unsigned i = 0; i < memory_.state_.cpu_ram.size(); ++i)
        memory_.state_.cpu_ram[i] = ((i & 2) == 0) != ((i & 31) >= 16) ? 0xF0 : 0x0F;
    ppu_.power_on(alignment);
    apu_.power_on();
    ppu_.prime_power_on_cycle(memory_);
}

void NativeMachine::set_held_buttons(std::uint8_t one, std::uint8_t two) noexcept {
    apu_.set_held_buttons(one, two);
}

void NativeMachine::sync_external_bus() noexcept { memory_.state_.open_bus = state_.data_bus; }
void NativeMachine::sample_irq() { state_.sampled_irq = apu_.sample_irq(); }
void NativeMachine::clock_cpu_devices() { apu_.clock_cpu_cycle(); ++state_.apu_cycles; }
std::uint8_t NativeMachine::repeat_cpu_read() { return bus_read(state_.cpu_address); }
std::uint8_t NativeMachine::read_memory(std::uint16_t address) { return bus_read(address); }
void NativeMachine::write_oam(std::uint8_t value) { bus_write(0x2004, value); }

std::uint8_t NativeMachine::bus_read(std::uint16_t address) {
    const auto value = read_bus_value(address);
    if (observer_) observer_->bus_access(address, value, false);
    return value;
}

std::uint8_t NativeMachine::read_bus_value(std::uint16_t address) {
    state_.data_driven = false;
    if (address >= 0x2000 && address < 0x4000) {
        state_.data_bus = ppu_.read_register(memory_, static_cast<NativePpuRegister>(address & 7));
        state_.data_driven = true;
    } else if (const auto value = memory_.read_storage(address)) {
        state_.data_bus = *value;
        state_.data_driven = true;
    }
    sync_external_bus();
    // The CPU holds its own address throughout DMA. Readable 2A03 register
    // decode combines that address with the physical access's low bits.
    if (state_.cpu_address >= 0x4000 && state_.cpu_address <= 0x401F &&
        (address < 0x2000 || address >= 0x4000)) {
        const auto reg = address & 31;
        if (reg == 0x15) {
            state_.internal_bus = apu_.read_status(state_.internal_bus);
            return state_.internal_bus; // Does not drive the external latch.
        }
        if (reg == 0x16 || reg == 0x17) {
            const auto value = static_cast<std::uint8_t>((state_.data_bus & 0xE0) |
                apu_.read_controller_bit(reg - 0x16));
            // Controller shifting still happens when OAM's driven bus masks
            // the result. This early return also retains the internal latch.
            if (apu_.state().oam_dma.pending && state_.data_driven) return state_.data_bus;
            state_.data_bus = value;
        }
    }
    state_.internal_bus = state_.data_bus;
    sync_external_bus();
    return state_.data_bus;
}

void NativeMachine::bus_write(std::uint16_t address, std::uint8_t value) {
    if (observer_) observer_->bus_access(address, value, true);
    if (address >= 0x2000 && address < 0x4000)
        ppu_.write_register(memory_, static_cast<NativePpuRegister>(address & 7), value, state_.data_bus);
    else if (address >= 0x4000 && address <= 0x4017)
        apu_.write_register(static_cast<NativeApuRegister>(address), value);
    else if (address >= 0x8000) {
        // MMC1 accepts at most one write per two CPU cycles. An ignored
        // RMW write still drives both CPU data latches. Power-on timestamp
        // zero matches the original mapper (including its cycle-one case).
        if (state_.cpu_cycles != state_.mapper_write_cycle + 1) {
            state_.mapper_write_cycle = state_.cpu_cycles;
            memory_.write_storage(address, value);
        }
    } else memory_.write_storage(address, value);
    state_.data_bus = state_.internal_bus = value;
    sync_external_bus();
}

void NativeMachine::finish_bus_cycle(bool instruction_done) {
    apu_.dma_end_of_cycle();
    if (observer_) observer_->cycle_end(state_, ppu_.clock().cpu_tick, instruction_done);
    ++state_.cpu_cycles;
    ppu_.run_master_ticks(memory_, 1);
}

void NativeMachine::begin_cycle(std::uint16_t address, NativeCycleKind kind) {
    if (state_.phase != NativeCyclePhase::Ready || static_cast<unsigned>(kind) > 3)
        throw std::logic_error("CPU cycle already active or invalid kind");
    state_.cpu_address = address; state_.kind = kind; state_.dma_stalls = 0;
    for (;;) {
        const auto tick = ppu_.clock().cpu_tick;
        // Ready always retains at least one tick from the preceding cycle.
        ppu_.run_master_ticks(memory_, tick == 0 ? 12 : 12 - tick);
        if (!apu_.dma_wants_cycle(kind == NativeCycleKind::Read || kind == NativeCycleKind::Fetch)) break;
        apu_.dma_cycle(*this);
        finish_bus_cycle();
        ++state_.dma_stalls;
    }
    state_.phase = NativeCyclePhase::Access;
}

std::uint8_t NativeMachine::read_cycle_data() {
    if (state_.phase != NativeCyclePhase::Access ||
        (state_.kind != NativeCycleKind::Read && state_.kind != NativeCycleKind::Fetch))
        throw std::logic_error("CPU cycle is not a pending read");
    const auto value = bus_read(state_.cpu_address);
    state_.phase = NativeCyclePhase::Finish;
    return value;
}

void NativeMachine::write_cycle_data(std::uint8_t value) {
    if (state_.phase != NativeCyclePhase::Access || state_.kind != NativeCycleKind::Write)
        throw std::logic_error("CPU cycle is not a pending write");
    bus_write(state_.cpu_address, value);
    state_.phase = NativeCyclePhase::Finish;
}

void NativeMachine::finish_cycle(bool instruction_done) {
    if (state_.phase != NativeCyclePhase::Finish &&
        !(state_.phase == NativeCyclePhase::Access && state_.kind == NativeCycleKind::Idle))
        throw std::logic_error("CPU access not completed");
    finish_bus_cycle(instruction_done);
    state_.phase = NativeCyclePhase::Ready;
}

std::uint8_t NativeMachine::read_cycle(std::uint16_t address, NativeCycleKind kind) {
    if (kind != NativeCycleKind::Read && kind != NativeCycleKind::Fetch)
        throw std::invalid_argument("read cycle requires read or fetch kind");
    begin_cycle(address, kind);
    const auto value = read_cycle_data(); finish_cycle(); return value;
}

void NativeMachine::write_cycle(std::uint16_t address, std::uint8_t value) {
    begin_cycle(address, NativeCycleKind::Write); write_cycle_data(value); finish_cycle();
}

void NativeMachine::idle_cycle(std::uint16_t address) {
    begin_cycle(address, NativeCycleKind::Idle); finish_cycle();
}

NativeMachineSnapshot NativeMachine::snapshot() const {
    return {state_, memory_.snapshot(), ppu_.snapshot(), apu_.snapshot()};
}

bool NativeMachine::restore(const NativeMachineSnapshot& s) {
    const auto& m = s.machine;
    if (static_cast<unsigned>(m.kind) > 3 || static_cast<unsigned>(m.phase) > 2 ||
        m.mapper_write_cycle > m.cpu_cycles || s.memory.open_bus != m.data_bus ||
        (m.phase == NativeCyclePhase::Access && s.ppu.clock.cpu_tick != 0) ||
        (m.phase == NativeCyclePhase::Ready && (s.ppu.clock.cpu_tick == 0 || s.ppu.clock.cpu_tick > 8)) ||
        (m.phase == NativeCyclePhase::Finish && s.ppu.clock.cpu_tick > 7)) return false;
    NativeMemoryBus memory(memory_.image_, *this);
    auto ppu = std::make_unique<NativePpu>();
    NativeApu apu;
    if (!memory.restore(s.memory) || !ppu->restore(s.ppu) || !apu.restore(s.apu)) return false;
    // Validation above has no external device calls or mutations.
    memory_.state_ = memory.state_;
    ppu_ = *ppu; ppu_.set_cpu_clock_services(this);
    apu_ = apu; state_ = m;
    return true;
}

std::optional<std::uint8_t> NativeMachine::peek_ppu_memory(const NativeMemoryBus& bus,
                                                        std::uint16_t address) const {
    if (address >= 0x4000) return std::nullopt;
    return ppu_.memory().read(bus, address);
}
std::uint8_t NativeMachine::read_io(NativeMemoryBus&, std::uint16_t, std::uint8_t) {
    throw std::logic_error("use NativeMachine CPU cycles");
}
void NativeMachine::write_io(NativeMemoryBus&, NativeIoWrite) { throw std::logic_error("use NativeMachine CPU cycles"); }
void NativeMachine::wait_for_vblank(NativeMemoryBus&) { throw std::logic_error("CPU polling schedule required"); }
void NativeMachine::wait_for_sprite_zero_hit(NativeMemoryBus&) { throw std::logic_error("CPU polling schedule required"); }
void NativeMachine::elapse_cpu_cycles(NativeMemoryBus&, std::uint16_t) { throw std::logic_error("CPU bus schedule required"); }

} // namespace golgo13::decomp
