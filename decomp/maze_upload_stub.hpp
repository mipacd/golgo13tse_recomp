#pragma once
#include <array>
#include <cstdint>
namespace golgo13::decomp {
// Original six-byte upload descriptor. Native drawing interprets these fields
// as data; it never executes the RAM code image.
struct MazePpuUploadStub {
    std::uint8_t call_opcode=0;
    std::uint16_t uploader=0,stream=0;
    std::uint8_t return_opcode=0;
    bool supported() const noexcept {return call_opcode==0x20 && uploader==0xC100 && return_opcode==0x60;}
    std::array<std::uint8_t,6> bytes() const noexcept {
        return {call_opcode,static_cast<std::uint8_t>(uploader),static_cast<std::uint8_t>(uploader>>8),
            static_cast<std::uint8_t>(stream),static_cast<std::uint8_t>(stream>>8),return_opcode};
    }
};
}
