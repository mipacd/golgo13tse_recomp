#pragma once

#include "boot.hpp"

namespace golgo13::decomp::detail {

// Only the buffered read/address operations needed by drawing preflight.
// Memory comes from a stable adapter view, never from production $2007.
// A suppressed VRAM or CHR/mirroring write invalidates that view: subsequent
// readback must use the existing proof for unknown tiles instead.
class PpuReadbackPreview {
public:
    std::optional<std::uint8_t> peek(const BootBus& source, std::uint16_t address) const {
        return memory_known_ ? source.peek_ppu_memory(address & 0x3FFF) : std::nullopt;
    }
    std::uint8_t read(BootBus& source, std::uint16_t reg, std::uint8_t fallback = 0) {
        if (reg == 0x2002) { high_next_ = true; return 0; }
        if (reg != 0x2007) return 0;
        const auto result = buffer_;
        buffer_ = address_known_ ? peek(source, address_) : std::nullopt;
        address_ = static_cast<std::uint16_t>((address_ + increment_) & 0x3FFF);
        return result.value_or(fallback);
    }
    void write(std::uint16_t address, std::uint8_t value) {
        if (address >= 0x8000 && address < 0xE000) memory_known_ = false;
        if (address < 0x2000 || address >= 0x4000) return;
        switch (address & 7) {
        case 0: increment_ = (value & 4) != 0 ? 32 : 1; break;
        case 5: high_next_ = !high_next_; high_known_ = false; break;
        case 6:
            if (high_next_) { high_ = value & 0x3F; high_known_ = true; }
            else {
                address_ = static_cast<std::uint16_t>((high_ << 8) | value);
                address_known_ = high_known_;
            }
            high_next_ = !high_next_;
            break;
        case 7:
            memory_known_ = false;
            address_ = static_cast<std::uint16_t>((address_ + increment_) & 0x3FFF);
            break;
        default: break;
        }
    }
private:
    std::optional<std::uint8_t> buffer_;
    std::uint16_t address_ = 0;
    std::uint8_t high_ = 0, increment_ = 1;
    bool high_next_ = true, memory_known_ = true;
    bool address_known_ = false, high_known_ = false;
};

} // namespace golgo13::decomp::detail
