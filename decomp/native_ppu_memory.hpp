#pragma once

#include <array>
#include <cstdint>
#include "native_video_view.hpp"

namespace golgo13::decomp {

class NativeMemoryBus;

// Physical video storage, independent of CPU shadows, DMA source RAM,
// scroll/address latches and the cartridge's mapper registers.
struct NativePpuMemoryState {
    std::array<std::uint8_t, 2048> nametables{};
    std::array<std::uint8_t, 32> palette{};
    std::array<std::uint8_t, 256> oam{};
};

// Cartridge-specific 2C02 memory boundary for the native host. Accesses
// describe completed memory transfers; no CPU/PPU clocks are advanced.
// The register/timing device owns $2007 buffering, scroll latches, DMA
// timing and OAM evaluation. Rendering reads use the same cartridge map.
class NativePpuMemory {
public:
    const NativePpuMemoryState& state() const noexcept { return state_; }
    NativePpuMemoryState snapshot() const noexcept { return state_; }
    // Validate before replacing storage. No mapper/device access occurs.
    // Encode fields explicitly in a versioned save, not raw object bytes.
    bool restore(const NativePpuMemoryState& state) noexcept;
    NativeVideoReadView read_view(const NativeMemoryBus& cartridge) const noexcept;

    // PPU addresses wrap on the 14-bit external bus. CHR-ROM writes are
    // ignored by this cartridge; reads consult actual MMC1 state, not $F9/$FA.
    std::uint8_t read(const NativeMemoryBus& cartridge, std::uint16_t address) const;
    void write(const NativeMemoryBus& cartridge, std::uint16_t address, std::uint8_t value);

    // Primary OAM transfers only. The caller supplies the actual OAM bus
    // address and owns address increment/evaluation behavior. Attribute
    // bits 2..4 are absent from physical OAM storage.
    std::uint8_t read_oam(std::uint8_t address) const noexcept;
    void write_oam(std::uint8_t address, std::uint8_t value) noexcept;
    // Internal palette corruption updates physical slots, including the
    // retained upper alias slots unreachable through normal bus decoding.
    void write_palette_storage(std::uint8_t offset, std::uint8_t value) noexcept {
        state_.palette[offset & 31] = value & 63;
    }

private:
    NativePpuMemoryState state_{};
    static unsigned palette_offset(std::uint16_t address) noexcept;
};

} // namespace golgo13::decomp
