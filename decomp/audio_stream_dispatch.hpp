#pragma once

#include <cstdint>
#include <optional>

namespace golgo13::decomp {

// Native destinations of $A464's indirect JMP. These are routines, not
// meanings attached to a control-byte nibble or to a particular table.
enum class AudioStreamHandler : std::uint16_t {
    Duration = 0xA1BE,
    Envelope = 0xA1CE,
    DirectTimer = 0xA1EA,
    DutyOrPitch = 0xA1FF,
    Attenuation = 0xA22E,
    FlowDispatch = 0xA237,
    Jump = 0xA24E,
    BeginRepeat = 0xA269,
    Repeat = 0xA284,
    Call = 0xA2A8,
    Return = 0xA2F4,
    Sweep = 0xA321,
    Stop = 0xA32C
};

struct AudioStreamDispatch {
    std::uint16_t cpu_address = 0;
    AudioStreamHandler handler = AudioStreamHandler::Stop;

    // The caller has already executed the inline return-word/table stores.
    // Preserve that exact address separately from its semantic classification.
    static std::optional<AudioStreamDispatch> from_address(std::uint16_t target) noexcept {
        switch (target) {
        case 0xA1BE: case 0xA1CE: case 0xA1EA: case 0xA1FF:
        case 0xA22E: case 0xA237: case 0xA24E: case 0xA269:
        case 0xA284: case 0xA2A8: case 0xA2F4: case 0xA321: case 0xA32C:
            return AudioStreamDispatch{target, static_cast<AudioStreamHandler>(target)};
        default: return std::nullopt;
        }
    }
};

} // namespace golgo13::decomp
