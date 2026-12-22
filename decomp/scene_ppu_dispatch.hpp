#pragma once

#include "boot.hpp"
#include <cstdint>
#include <optional>

namespace golgo13::decomp {

enum class ScenePpuHandler : std::uint16_t {
    BeginCapture = 0x8094, Capture = 0x809F, DrawFrame = 0x812B,
    DrawText = 0x819C, Wait = 0x81E1, ClearRowZero = 0x81FC,
    ClearRowOne = 0x8201, ClearRowTwo = 0x8206, ClearRowThree = 0x820B,
    RestoreAttributes = 0x821C, RestoreTiles = 0x825D
};

struct ScenePpuDispatch {
    std::uint8_t raw_state = 0;
    ScenePpuHandler handler = ScenePpuHandler::BeginCapture;

    static std::optional<ScenePpuDispatch> read(BootBus& bus, std::uint8_t state) {
        // $8084 ASL wraps before TAY. INY cannot wrap here: the low-byte
        // index is even, so the high-byte read uses the following odd byte.
        const auto offset = static_cast<std::uint8_t>(state << 1);
        const auto address = static_cast<std::uint16_t>(0x82C8 + offset);
        const auto low = bus.read(address);
        const auto high = bus.read(static_cast<std::uint16_t>(address + 1));
        const auto target = static_cast<std::uint16_t>(low | (high << 8));
        switch (target) {
        case 0x8094: case 0x809F: case 0x812B: case 0x819C: case 0x81E1:
        case 0x81FC: case 0x8201: case 0x8206: case 0x820B: case 0x821C: case 0x825D:
            return ScenePpuDispatch{state, static_cast<ScenePpuHandler>(target)};
        default:
            return std::nullopt;
        }
    }
};

} // namespace golgo13::decomp
