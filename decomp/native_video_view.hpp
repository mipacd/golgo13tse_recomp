#pragma once

#include <array>
#include <cstdint>

namespace golgo13::decomp {
class NativeMemoryBus;
class NativePpuMemory;

// Borrowed immutable character pages. Mapping is selected once; the owner
// must outlive the view. These pointers are never serialized as game state.
class NativeCharacterPages {
    friend class NativeMemoryBus;
    NativeCharacterPages(std::array<const std::uint8_t*,2> pages,std::array<std::uint8_t,2> banks)
        :pages_(pages),banks_(banks) {}
    std::array<const std::uint8_t*,2> pages_;
    std::array<std::uint8_t,2> banks_;
public:
    std::uint8_t read(std::uint16_t offset) const noexcept {return pages_[(offset>>12)&1][offset&0xFFF];}
    std::uint16_t tile_id(std::uint16_t offset) const noexcept {
        return static_cast<std::uint16_t>(banks_[(offset>>12)&1]*256+(offset&0xFFF)/16);
    }
};

// Read-only access for a completed display band. It pins the current mapping,
// not copies of physical storage. Reacquire after mapper changes; do not write
// video storage concurrently with rendering. No hardware/CPU clock is involved.
class NativeVideoReadView {
    friend class NativePpuMemory;
    NativeVideoReadView(NativeCharacterPages characters,std::array<const std::uint8_t*,4> tables)
        : characters_(characters),tables_(tables) {}
    NativeCharacterPages characters_;
    std::array<const std::uint8_t*,4> tables_;
public:
    std::uint8_t pattern(std::uint16_t offset) const noexcept {return characters_.read(offset);}
    std::uint16_t tile_id(std::uint16_t offset) const noexcept {return characters_.tile_id(offset);}
    std::uint8_t tile(unsigned table,unsigned x,unsigned y) const noexcept {return tables_[table&3][(y&31)*32+(x&31)];}
    std::uint8_t attribute(unsigned table,unsigned x,unsigned y) const noexcept {return tables_[table&3][960+((y&31)/4)*8+(x&31)/4];}
};
} // namespace golgo13::decomp
