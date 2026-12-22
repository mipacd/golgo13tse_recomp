#pragma once

#include <cstdint>

namespace golgo13::decomp {

// High nibble of room-record byte 2. These are engine dispatch codes, not
// names for the five visible gameplay modes. FCEUX snapshots associate
// codes 0/1/2 with ground/flying/underwater bank-zero action; pan/zoom and
// maze run bank-two/four routes instead. Preserve values 5-15: the ROM adds
// three to the nibble without validating it.
// Code3 has no visually classified capture. Sampled cutscenes retain Code4;
// these observations do not make this enum a complete scene classification.
// Among the 79 named descriptors, Code3 occurs only at $25/$26. Access to $25
// does not identify its visible presentation (fceux_room_record_provenance.md).
// See fceux_decomp_priorities.md for the verified 22-capture mode census.
enum class RoomDispatchCode : std::uint8_t {
    Code0 = 0, Code1 = 1, Code2 = 2, Code3 = 3, Code4 = 4
};

constexpr RoomDispatchCode room_dispatch_code(std::uint8_t nibble) noexcept {
    return static_cast<RoomDispatchCode>(nibble & 0x0F);
}

constexpr std::uint8_t room_dispatch_value(RoomDispatchCode code) noexcept {
    return static_cast<std::uint8_t>(code);
}

} // namespace golgo13::decomp
