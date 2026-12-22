#pragma once

#include "boot.hpp"
#include <cstdint>
#include <optional>

namespace golgo13::decomp {

enum class OpeningPaletteHandler : std::uint8_t {
    Finish, FadeAccentIn, FadeAccentOut, FadeTitleOut, FadeThree,
    FadeSix, FadeThreeReversed, Layout, LayoutReversed, FadeGroupIn,
    FadeGroupOut, ClearPalette, ClearDisplay, RotateAndClearDisplay,
    AccentLookup, WaitTick, SceneHandoff
};

// $8AE1 selects a target word, not a behavior attached to the slot number.
// Preserve the raw selector: ASL wraps the offset and retains its bit 7 in
// carry for the accidental ROL entry. X starts at the doubled byte offset.
struct OpeningPaletteDispatch {
    std::uint8_t raw_kind = 0;
    std::uint8_t entry_x = 0;
    std::uint16_t cpu_address = 0;
    OpeningPaletteHandler handler = OpeningPaletteHandler::Finish;

    static std::optional<OpeningPaletteDispatch> read(BootBus& bus, std::uint8_t kind) {
        const auto offset = static_cast<std::uint8_t>(kind << 1);
        const auto entry = static_cast<std::uint16_t>(0x8AF3 + offset);
        const auto target = static_cast<std::uint16_t>(bus.read(entry) | (bus.read(entry + 1) << 8));
        OpeningPaletteHandler handler;
        switch (target) {
        case 0x8B09: handler = OpeningPaletteHandler::Finish; break;
        case 0x8B12: handler = OpeningPaletteHandler::FadeAccentIn; break;
        case 0x8B29: handler = OpeningPaletteHandler::FadeAccentOut; break;
        case 0x8B3F: handler = OpeningPaletteHandler::FadeTitleOut; break;
        case 0x8B67: handler = OpeningPaletteHandler::FadeThree; break;
        case 0x8B92: handler = OpeningPaletteHandler::FadeSix; break;
        case 0x8BCF: handler = OpeningPaletteHandler::FadeThreeReversed; break;
        case 0x8BF0: handler = OpeningPaletteHandler::Layout; break;
        case 0x8C48: handler = OpeningPaletteHandler::LayoutReversed; break;
        case 0x8C61: handler = OpeningPaletteHandler::FadeGroupIn; break;
        case 0x8C8E: handler = OpeningPaletteHandler::FadeGroupOut; break;
        case 0x895B: handler = OpeningPaletteHandler::ClearPalette; break;
        case 0x858B: handler = OpeningPaletteHandler::ClearDisplay; break;
        case 0x8589: handler = OpeningPaletteHandler::RotateAndClearDisplay; break;
        case 0x8B33: handler = OpeningPaletteHandler::AccentLookup; break;
        case 0x8CBB: handler = OpeningPaletteHandler::WaitTick; break;
        case 0x9004: handler = OpeningPaletteHandler::SceneHandoff; break;
        default: return std::nullopt;
        }
        return OpeningPaletteDispatch{kind, offset, target, handler};
    }
};

} // namespace golgo13::decomp
