#pragma once

#include "boot.hpp"
#include <array>
#include "retained_byte_indices.hpp"

namespace golgo13::decomp {

// Capture $809F writes $0440,Y with byte-sized Y. The first 72 bytes have
// named tile/attribute owners; retain actual writes beyond those buffers.
class EncounterCaptureSpill {
public:
    // Restore retained storage without issuing game/bus writes.
    bool retain(std::uint16_t address,std::uint8_t value) noexcept {
        if(address<0x0488 || address>0x053F)return false;
        values_[address-0x0488]=value;written_.insert(address-0x0488);return true;
    }
    // Offsets are relative to $0440. Attribute restoration can read through
    // offset 319 ($0480 + $FF); capture writes only offsets 72..255.
    std::uint8_t read(BootBus& bus, std::uint16_t offset) const;
    void write(BootBus& bus, std::uint8_t offset, std::uint8_t value);
    void synchronize(BootBus& bus);
    void export_legacy_state(BootBus& bus) const;
    template<class Visitor> void for_each_byte(Visitor&& visitor) const {
        written_.for_each([&](unsigned i){visitor(static_cast<std::uint16_t>(0x0488+i),values_[i]);});
    }
private:
    std::array<std::uint8_t, 184> values_{}; // $0488-$053F
    RetainedByteIndices<184> written_{};
};

} // namespace golgo13::decomp
