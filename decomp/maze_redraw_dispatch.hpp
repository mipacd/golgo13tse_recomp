#pragma once

#include "boot.hpp"
#include <cstdint>
#include <optional>

namespace golgo13::decomp {

enum class MazeRedrawHandler : std::uint16_t {
    Idle = 0x82B3,
    RebuildView = 0x82B4,
    TurnAndReturn = 0x82EE,
    ReturnToRoom = 0x82FE,
    ReturnAndResume = 0x8305,
    Resume = 0x8308
};

// $828A resolves a word using byte(2 * $7C). The request is retained;
// neither the original table slot nor its high-bit alias identifies code.
struct MazeRedrawDispatch {
    std::uint8_t request = 0;
    std::uint8_t entry_x = 0;
    MazeRedrawHandler handler = MazeRedrawHandler::Idle;

    static std::optional<MazeRedrawDispatch> read(BootBus& bus, std::uint8_t request) {
        const auto offset = static_cast<std::uint8_t>(request << 1);
        const auto address = static_cast<std::uint16_t>(0x82A1 + offset);
        const auto low = bus.read(address);
        const auto high = bus.read(static_cast<std::uint16_t>(address + 1));
        const auto target = static_cast<std::uint16_t>(low | (high << 8));
        switch (target) {
        case 0x82B3: case 0x82B4: case 0x82EE:
        case 0x82FE: case 0x8305: case 0x8308:
            return MazeRedrawDispatch{request, offset, static_cast<MazeRedrawHandler>(target)};
        default:
            return std::nullopt;
        }
    }
};

} // namespace golgo13::decomp
