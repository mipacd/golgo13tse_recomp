#pragma once

#include "boot.hpp"
#include <array>
#include "retained_byte_indices.hpp"

namespace golgo13::decomp {

// $8DF3 can reach beyond the 32 cached palette colors. Retain only bytes
// actually written there, including zero values, for a resumable snapshot.
// The largest address is $0443 + $FF = $0542 on the clear branch.
class EncounterPaletteSpill {
public:
    // Restore retained storage without issuing game/bus writes.
    bool retain(std::uint16_t address,std::uint8_t value) noexcept {
        if(address<0x0460 || address>0x0542)return false;
        values_[address-0x0460]=value;written_.insert(address-0x0460);return true;
    }
    // Offsets are relative to $0440, in the inclusive range 32..258.
    std::uint8_t read(BootBus& bus, std::uint16_t offset) const;
    void write(BootBus& bus, std::uint16_t offset, std::uint8_t value);
    void synchronize(BootBus& bus);
    void export_legacy_state(BootBus& bus) const;
    template<class Visitor> void for_each_byte(Visitor&& visitor) const {
        written_.for_each([&](unsigned i){visitor(static_cast<std::uint16_t>(0x0460+i),values_[i]);});
    }
private:
    std::array<std::uint8_t, 0xE3> values_{}; // $0460-$0542
    RetainedByteIndices<0xE3> written_{};
};

} // namespace golgo13::decomp
