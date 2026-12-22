#pragma once

#include <array>
#include <cstdint>

namespace golgo13::decomp {

// $0160-$017F: at most sixteen parameter words, copied in descending byte
// order. Short records retain the previous tail. Tile lookup interprets
// pairs as packed row offsets; other room dispatch codes share this storage.
struct RoomParameterBlock {
    static constexpr std::uint16_t ram_address = 0x0160;
    std::array<std::uint8_t, 32> bytes{};
};

} // namespace golgo13::decomp
