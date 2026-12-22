#pragma once

#include <cstdint>
#include <optional>

namespace golgo13::decomp {

// A native code entry, independent of the raw $0500 table index. Some of
// these addresses occur only in adjacent instruction bytes, not in the
// four intentional $8041 table words.
enum class PauseFrameHandler : std::uint16_t {
    SaveAndBlank = 0x8049,
    InitializeAndPoll = 0x8054,
    Live = 0x805D,
    Resume = 0x80A5,
    Blank = 0x804F,
    CheckStart = 0x80D1,
    CountdownAndAudio = 0x80DC,
    SamplePeripheral = 0x80FD,
    ClearNametable = 0x812B,
    Idle = 0x8146,
    SaveVideo = 0x85A0,
    RestoreVideo = 0x85AC,
    IdleAlternate = 0x85B8,
    AudioTick = 0xC0E6,
    StoreEntryHighMask = 0xC203,
    ClearPalette = 0xC24E,
    PollControllers = 0xC2D9,
    WriteMapperControl = 0xC554,
    WriteChrBankOne = 0xC580,
};

struct PauseFrameDispatch {
    std::uint16_t cpu_address = 0;
    PauseFrameHandler handler = PauseFrameHandler::Idle;

    static std::optional<PauseFrameDispatch> from_address(std::uint16_t target) noexcept {
        switch (target) {
        case 0x8049: case 0x8054: case 0x805D: case 0x80A5:
        case 0x804F: case 0x80D1: case 0x80DC: case 0x80FD:
        case 0x812B: case 0x8146: case 0x85A0: case 0x85AC: case 0x85B8:
        case 0xC0E6: case 0xC203: case 0xC24E: case 0xC2D9:
        case 0xC554: case 0xC580:
            return PauseFrameDispatch{target, static_cast<PauseFrameHandler>(target)};
        default:
            return std::nullopt;
        }
    }
};

} // namespace golgo13::decomp
