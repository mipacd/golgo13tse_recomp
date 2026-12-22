#include "native_ppu_registers.hpp"
#include "native_ppu_memory.hpp"

#include <stdexcept>

namespace golgo13::decomp {

bool NativePpuRegisters::restore(const NativePpuRegisterState& state) noexcept {
    if (state.address>0x7FFF || state.temporary_address>0x7FFF ||
        state.fine_x>7 || (state.status&0x1F)!=0) return false;
    state_=state;
    return true;
}

std::optional<NativePpuRegister> NativePpuRegisters::decode(std::uint16_t cpu_address) noexcept {
    if (cpu_address<0x2000 || cpu_address>=0x4000) return std::nullopt;
    return static_cast<NativePpuRegister>(cpu_address&7);
}

bool NativePpuRegisters::rendering(NativePpuAccess access) const noexcept {
    return access.scanline!=NativePpuScanline::Blanking && (state_.mask&0x18)!=0;
}

void NativePpuRegisters::set_vblank(bool enabled) noexcept {
    state_.status=static_cast<std::uint8_t>((state_.status&0x7F)|(enabled ? 0x80 : 0));
}
void NativePpuRegisters::set_sprite_zero_hit(bool enabled) noexcept {
    state_.status=static_cast<std::uint8_t>((state_.status&0xBF)|(enabled ? 0x40 : 0));
}
void NativePpuRegisters::set_sprite_overflow(bool enabled) noexcept {
    state_.status=static_cast<std::uint8_t>((state_.status&0xDF)|(enabled ? 0x20 : 0));
}
bool NativePpuRegisters::nmi_asserted() const noexcept {
    return (state_.control&state_.status&0x80)!=0;
}
void NativePpuRegisters::decay_io_bits(std::uint8_t bits) noexcept {
    state_.io_latch&=static_cast<std::uint8_t>(~bits);
}

void NativePpuRegisters::increment_horizontal() noexcept {
    if ((state_.address&31)==31) state_.address=static_cast<std::uint16_t>((state_.address&0x7FE0)^0x0400);
    else ++state_.address;
    state_.address&=0x7FFF;
}
void NativePpuRegisters::increment_vertical() noexcept {
    if ((state_.address&0x7000)!=0x7000) state_.address+=0x1000;
    else {
        state_.address&=0x0FFF;
        unsigned row=(state_.address>>5)&31;
        if (row==29) { row=0; state_.address^=0x0800; }
        else if (row==31) row=0;
        else ++row;
        state_.address=static_cast<std::uint16_t>((state_.address&0x7C1F)|(row<<5));
    }
    state_.address&=0x7FFF;
}
void NativePpuRegisters::reload_horizontal() noexcept {
    state_.address=static_cast<std::uint16_t>((state_.address&0x7BE0)|(state_.temporary_address&0x041F));
}
void NativePpuRegisters::reload_vertical() noexcept {
    state_.address=static_cast<std::uint16_t>((state_.address&0x041F)|(state_.temporary_address&0x7BE0));
}
void NativePpuRegisters::advance_data_address(NativePpuAccess access) noexcept {
    if (rendering(access)) { increment_horizontal(); increment_vertical(); }
    else state_.address=static_cast<std::uint16_t>((state_.address+((state_.control&4)!=0 ? 32 : 1))&0x7FFF);
}

NativePpuRead NativePpuRegisters::read_settled(const NativeMemoryBus& cartridge,
    const NativePpuMemory& memory, NativePpuRegister reg, NativePpuAccess access) {
    if (static_cast<unsigned>(reg)>7) throw std::invalid_argument("unknown native PPU register");
    switch (reg) {
    case NativePpuRegister::Status:
        state_.io_latch=static_cast<std::uint8_t>((state_.status&0xE0)|(state_.io_latch&0x1F));
        set_vblank(false); state_.second_write=false;
        return {state_.io_latch,0xE0};
    case NativePpuRegister::OamData:
        state_.io_latch=rendering(access) && access.scanline==NativePpuScanline::Visible ?
            access.oam_fetch_byte : memory.read_oam(state_.oam_address);
        return {state_.io_latch,0xFF};
    case NativePpuRegister::Data: {
        const auto address=static_cast<std::uint16_t>(state_.address&0x3FFF);
        auto value=state_.read_buffer;
        if (address>=0x3F00) {
            value=static_cast<std::uint8_t>((memory.read(cartridge,address)&((state_.mask&1)!=0 ? 0x30 : 0x3F))|
                (state_.io_latch&0xC0));
            state_.read_buffer=memory.read(cartridge,static_cast<std::uint16_t>(address-0x1000));
        } else state_.read_buffer=memory.read(cartridge,address);
        advance_data_address(access); state_.io_latch=value;
        return {value,0xFF};
    }
    default: return {state_.io_latch,0};
    }
}

void NativePpuRegisters::write_settled(const NativeMemoryBus& cartridge, NativePpuMemory& memory,
    NativePpuRegister reg, std::uint8_t value, NativePpuAccess access) {
    if (static_cast<unsigned>(reg)>7) throw std::invalid_argument("unknown native PPU register");
    state_.io_latch=value;
    switch (reg) {
    case NativePpuRegister::Control:
        state_.control=value;
        state_.temporary_address=static_cast<std::uint16_t>((state_.temporary_address&0x73FF)|((value&3)<<10));
        break;
    case NativePpuRegister::Mask: state_.mask=value; break;
    case NativePpuRegister::OamAddress: state_.oam_address=value; break;
    case NativePpuRegister::OamData:
        if (rendering(access)) state_.oam_address=static_cast<std::uint8_t>((state_.oam_address+4)&0xFC);
        else memory.write_oam(state_.oam_address++,value);
        break;
    case NativePpuRegister::Scroll:
        if (!state_.second_write) {
            state_.fine_x=value&7;
            state_.temporary_address=static_cast<std::uint16_t>((state_.temporary_address&0x7FE0)|(value>>3));
        } else state_.temporary_address=static_cast<std::uint16_t>((state_.temporary_address&0x0C1F)|
            ((value&0xF8)<<2)|((value&7)<<12));
        state_.second_write=!state_.second_write;
        break;
    case NativePpuRegister::Address:
        if (!state_.second_write) state_.temporary_address=static_cast<std::uint16_t>(
            (state_.temporary_address&0xFF)|((value&0x3F)<<8));
        else {
            state_.temporary_address=static_cast<std::uint16_t>((state_.temporary_address&0x7F00)|value);
            state_.address=state_.temporary_address;
        }
        state_.second_write=!state_.second_write;
        break;
    case NativePpuRegister::Data:
        memory.write(cartridge,state_.address,value); advance_data_address(access); break;
    case NativePpuRegister::Status: break;
    }
}

} // namespace golgo13::decomp
