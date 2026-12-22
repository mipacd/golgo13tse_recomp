#pragma once
#include "boot.hpp"
#include <cstdint>
#include <optional>

namespace golgo13::decomp::detail {

// Retain the CPU base; mirror only after effective 16-bit indexed addition.
// Stack-dependent data needs incoming CPU stack context, which these semantic
// readers do not own. Peripheral reads cannot be sampled speculatively.
class CpuDataSource {
public:
    explicit CpuDataSource(std::uint16_t address) noexcept : address_(address) {}
    std::optional<std::uint8_t> read(BootBus& bus, std::uint8_t offset) const {
        const auto effective = static_cast<std::uint16_t>(address_ + offset);
        if (effective >= 0x2000 && effective < 0x6000) return std::nullopt;
        const auto storage = static_cast<std::uint16_t>(effective < 0x2000 ? effective & 0x7FF : effective);
        if (storage >= 0x100 && storage < 0x200) return std::nullopt;
        return bus.read(storage);
    }
private:
    std::uint16_t address_;
};
} // namespace golgo13::decomp::detail
