#include "native_ppu_data_port.hpp"
#include "native_ppu_fetch.hpp"
#include "native_ppu_memory.hpp"

#include <stdexcept>

namespace golgo13::decomp {

bool NativePpuDataPort::settled(const NativePpuDataPortState& s) noexcept {
    const auto& r = s.read_latches;
    const auto& w = s.write_latches;
    return !(s.read_request || s.write_request || r[0] || r[2] || r[4] ||
        w[0] || w[2] || w[4] || s.read_buffer_strobe || s.read_address_enable ||
        s.write_address_enable || s.data_to_pattern || s.write_increment_latch) &&
        r[1] && r[3] && w[1] && w[3];
}

bool NativePpuDataPort::restore(const NativePpuDataPortState& state) noexcept {
    if (state.resting && !settled(state)) return false;
    state_ = state;
    return true;
}

NativePpuRead NativePpuDataPort::sample_read(const NativeMemoryBus& cartridge,
    const NativePpuMemory& memory, NativePpuRegisters& registers,
    const NativePpuVideoBus& bus, bool grayscale) {
    auto value = registers.state().read_buffer;
    if (bus.state().pins >= 0x3F00) {
        // Selection is by external pins, but the palette entry uses v.
        const auto address = static_cast<std::uint16_t>(0x3F00 | (registers.state().address & 31));
        value = static_cast<std::uint8_t>((memory.read(cartridge, address) & (grayscale ? 0x30 : 0x3F)) |
                                        (registers.state().io_latch & 0xC0));
    }
    registers.drive_io_latch(value);
    return {value, 0xFF};
}

void NativePpuDataPort::begin_write(NativePpuRegisters& registers, std::uint8_t value) noexcept {
    registers.drive_io_latch(value);
    state_.write_data = value;
}

void NativePpuDataPort::request_read() noexcept {
    state_.read_request = true;
    state_.resting = false;
}

void NativePpuDataPort::request_write() noexcept {
    state_.write_request = true;
    state_.resting = false;
}

void NativePpuDataPort::clock_dot(NativePpuRegisters& registers, NativePpuVideoBus& bus,
    unsigned dot, bool blanked) {
    if (dot > 340) throw std::invalid_argument("invalid PPU data-port dot");
    state_.blanked = blanked;
    const bool read_phase = (dot & 1) == 0;
    state_.palette_enabled = bus.state().pins >= 0x3F00 && blanked;
    if (state_.resting) {
        bus.set_signals(!blanked && read_phase, !blanked && !read_phase);
        return;
    }
    auto& r = state_.read_latches;
    auto& w = state_.write_latches;
    r[0] = state_.read_request;
    r[2] = !r[1];
    r[4] = !r[3];
    state_.read_buffer_strobe = r[4] && !r[2];
    state_.read_address_enable = !r[4] && r[2];
    w[0] = state_.write_request;
    w[2] = !w[1];
    w[4] = !w[3];
    state_.write_address_enable = !w[4] && w[2];
    state_.write_increment_latch = state_.data_to_pattern;
    const bool read = state_.read_buffer_strobe || (!blanked && read_phase);
    const bool address = state_.read_address_enable || state_.write_address_enable || (!blanked && !read_phase);
    bus.set_signals(read, address);
    if ((state_.read_address_enable || state_.write_address_enable) && !read) {
        bus.drive(registers.state().address);
        bus.latch_address();
    }
}

void NativePpuDataPort::clock_dot_end(const NativeMemoryBus& cartridge,
    const NativePpuMemory& memory, NativePpuRegisters& registers, NativePpuVideoBus& bus) {
    if (state_.read_buffer_strobe) {
        registers.set_read_buffer(bus.fetch(cartridge, memory));
        if (bus.state().address_enabled) bus.latch_address();
    }
}

void NativePpuDataPort::clock_half_dot(const NativeMemoryBus& cartridge, NativePpuMemory& memory,
    NativePpuRegisters& registers, NativePpuVideoBus& bus, NativePpuAddressCopy copy) {
    if (copy.landed && (copy.old_address > 0x7FFF || copy.new_address > 0x7FFF))
        throw std::invalid_argument("invalid delayed PPU address copy");
    if (state_.resting) {
        bus.set_signals(bus.state().read_enabled, false);
        bus.set_write_enabled(false);
        return;
    }
    if (state_.write_increment_latch || state_.read_buffer_strobe) {
        if (!state_.blanked) {
            if (copy.landed) registers.set_video_address(copy.old_address & copy.new_address);
            else registers.increment_vertical();
        } else registers.set_video_address(static_cast<std::uint16_t>(
            registers.state().address + ((registers.state().control & 4) != 0 ? 32 : 1)));
    }
    bus.set_signals(bus.state().read_enabled, state_.read_address_enable || state_.write_address_enable);
    if (state_.read_buffer_strobe) {
        registers.set_read_buffer(bus.fetch(cartridge, memory));
        if (bus.state().address_enabled) bus.latch_address();
    }
    auto& r = state_.read_latches;
    auto& w = state_.write_latches;
    r[1] = !r[0];
    r[3] = !r[2];
    if (!r[3]) state_.read_request = false;
    w[1] = !w[0];
    w[3] = !w[2];
    if (!w[3]) state_.write_request = false;
    state_.data_to_pattern = w[1] && !w[3];
    bus.set_write_enabled(!state_.palette_enabled && state_.data_to_pattern);
    if (state_.data_to_pattern) bus.store(cartridge, memory, state_.write_data);
    state_.resting = settled(state_);
}

} // namespace golgo13::decomp
