#include "native_ppu_memory.hpp"
#include "native_memory_bus.hpp"

namespace golgo13::decomp {

NativeVideoReadView NativePpuMemory::read_view(const NativeMemoryBus& cartridge) const noexcept {
    std::array<const std::uint8_t*,4> pages{};
    for(unsigned table=0;table<pages.size();++table)
        pages[table]=state_.nametables.data()+*cartridge.nametable_offset(static_cast<std::uint16_t>(0x2000+table*1024));
    return NativeVideoReadView(cartridge.character_pages(),pages);
}

unsigned NativePpuMemory::palette_offset(std::uint16_t address) noexcept {
    const unsigned offset = address & 0x1F;
    // $3F10/$3F14/$3F18/$3F1C share the four background entries.
    return (offset & 3) == 0 ? offset & 0x0F : offset;
}

std::uint8_t NativePpuMemory::read(const NativeMemoryBus& cartridge,
                                  std::uint16_t address) const {
    address &= 0x3FFF;
    if (address < 0x2000) return cartridge.read_character(address).value();
    if (address < 0x3F00) return state_.nametables[cartridge.nametable_offset(address).value()];
    return state_.palette[palette_offset(address)];
}

void NativePpuMemory::write(const NativeMemoryBus& cartridge, std::uint16_t address,
                           std::uint8_t value) {
    address &= 0x3FFF;
    if (address >= 0x3F00)
        state_.palette[palette_offset(address)] = value & 0x3F;
    else if (address >= 0x2000)
        state_.nametables[cartridge.nametable_offset(address).value()] = value;
    // The extracted cartridge contains immutable CHR ROM, not pattern RAM.
}

std::uint8_t NativePpuMemory::read_oam(std::uint8_t address) const noexcept {
    return state_.oam[address];
}

void NativePpuMemory::write_oam(std::uint8_t address, std::uint8_t value) noexcept {
    state_.oam[address] = (address & 3) == 2 ? value & 0xE3 : value;
}

bool NativePpuMemory::restore(const NativePpuMemoryState& state) noexcept {
    // Retain even the four unaddressable upper alias slots. FCEUX captures
    // contain nonzero retained bytes there; reads/writes use the decoded
    // lower entry, while snapshots preserve the complete supplied array.
    for (const auto color : state.palette)
        if (color > 0x3F) return false;
    for (unsigned i = 2; i < state.oam.size(); i += 4)
        if ((state.oam[i] & 0x1C) != 0) return false;
    state_ = state;
    return true;
}

} // namespace golgo13::decomp
