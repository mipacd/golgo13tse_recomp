#pragma once

#include "room_dispatch.hpp"

#include <cstdint>

namespace golgo13::decomp {

struct BootBus;

// Decoded six-byte record in PRG bank zero. These fields are ROM data, not
// mutable room state. The caller must have bank zero mapped at $8000.
// CHR fields are initialization inputs: maze, assassination and pause saves
// retain this record's address/options with different current CHR shadows.
// See fceux_room_record_provenance.md; a retained record is not a mode enum.
// The CPU's lookup also interprets adjacent bytes at raw indices 79..255;
// room_parameters.md distinguishes that behavior from identified room data.
struct RoomRecord {
    std::uint16_t parameter_address = 0;
    RoomDispatchCode dispatch_code = RoomDispatchCode::Code0;
    std::uint8_t parameter_words = 0;
    std::uint8_t option_high = 0; // $0111; meaning not yet classified
    std::uint8_t option_low = 0;  // $0112; meaning not yet classified
    std::uint8_t chr_bank_zero = 0;
    std::uint8_t chr_bank_one = 0;
};

RoomRecord read_room_record(BootBus& bus, std::uint16_t address);

} // namespace golgo13::decomp
