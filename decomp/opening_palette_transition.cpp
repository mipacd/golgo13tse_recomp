#include "opening_engine.hpp"
#include "audio_sequence.hpp"
#include <cassert>

namespace golgo13::decomp {
namespace {
constexpr std::uint16_t wait_address = 0x052C;
constexpr std::uint16_t palette_address = 0x0140;
}

bool OpeningEngineManager::supports_transition_dispatch(BootBus& bus) const {
    return OpeningPaletteDispatch::read(bus, state_.transition_kind).has_value();
}

std::optional<std::uint8_t> OpeningEngineManager::try_advance_palette_transition(
    BootBus& bus, AudioSequenceManager& audio) {
    const auto dispatch = OpeningPaletteDispatch::read(bus, state_.transition_kind);
    if (!dispatch) return std::nullopt;
    return advance_selected_palette_transition(bus, audio, *dispatch);
}

std::uint8_t OpeningEngineManager::advance_transition_dispatch(
    BootBus& bus, AudioSequenceManager& audio) {
    const auto dispatch = OpeningPaletteDispatch::read(bus, state_.transition_kind);
    assert(dispatch); // All private callers validate before committing effects.
    return advance_selected_palette_transition(bus, audio, *dispatch);
}

std::uint8_t OpeningEngineManager::advance_selected_palette_transition(
    BootBus& bus, AudioSequenceManager& audio, const OpeningPaletteDispatch& dispatch) {
    using Handler = OpeningPaletteHandler;
    const auto handler = dispatch.handler;
    std::uint8_t cpu_x = dispatch.entry_x;
    bus.write(0, static_cast<std::uint8_t>(dispatch.cpu_address));
    bus.write(1, static_cast<std::uint8_t>(dispatch.cpu_address >> 8));
    const auto store_color = [&](unsigned slot, std::uint8_t value) {
        state_.transition_palette[slot] = value;
        bus.write(static_cast<std::uint16_t>(palette_address + slot), value);
    };
    switch (handler) {
    case Handler::Finish:
        finish_transition(bus);
        return cpu_x;
    case Handler::ClearPalette:
        clear_transition_palette(bus);
        return 0xFF;
    case Handler::ClearDisplay:
    case Handler::RotateAndClearDisplay:
        clear_transition_display(bus, handler == Handler::RotateAndClearDisplay);
        return 0;
    case Handler::AccentLookup:
        // The indirect jump retains A=$8B. TAX selects $8B3B+$8B.
        store_color(15, bus.read(0x8BC6));
        return 0x8B;
    case Handler::SceneHandoff:
        finish_scene_ram_program_handoff(bus, audio, 0x90);
        return 0xFF;
    case Handler::WaitTick:
        ++state_.transition_wait;
        bus.write(wait_address, state_.transition_wait);
        return cpu_x;
    default:
        break;
    }

    // $8CBB increments the byte before taking its upper six bits. It does
    // not change X: completion through $8B09 preserves the dispatch index.
    ++state_.transition_wait;
    bus.write(wait_address, state_.transition_wait);
    const auto step = static_cast<std::uint8_t>(state_.transition_wait >> 2);
    switch (handler) {
    case Handler::FadeAccentIn:
    case Handler::FadeAccentOut: {
        const bool fade_in = handler == Handler::FadeAccentIn;
        if (step >= (fade_in ? 5 : 4)) {
            finish_transition(bus);
            return cpu_x;
        }
        cpu_x = step;
        store_color(15, bus.read(static_cast<std::uint16_t>((fade_in ? 0x8B24 : 0x8B3B) + cpu_x)));
        return cpu_x;
    }
    case Handler::FadeTitleOut:
        if (step >= 4) {
            clear_transition_palette(bus);
            finish_transition(bus);
            return 0xFF;
        }
        cpu_x = step;
        store_color(15, bus.read(static_cast<std::uint16_t>(0x8B3B + cpu_x)));
        store_color(18, bus.read(static_cast<std::uint16_t>(0x8B5F + cpu_x)));
        {
            const auto color = bus.read(static_cast<std::uint16_t>(0x8B63 + cpu_x));
            store_color(16, color);
            store_color(19, color);
        }
        return cpu_x;
    case Handler::FadeThree:
    case Handler::FadeSix: {
        const bool paired = handler == Handler::FadeSix;
        if (step >= (paired ? 4 : 3)) {
            finish_transition(bus);
            if (!paired) clear_transition_palette(bus);
            return paired ? cpu_x : 0xFF;
        }
        bus.write(0, step); // $8B74/$8B9C retain the multiplication operand.
        cpu_x = static_cast<std::uint8_t>(step * 3);
        for (unsigned slot = 1; slot <= 3; ++slot) {
            store_color(slot, bus.read(static_cast<std::uint16_t>((paired ? 0x8BB7 : 0x8B89) + cpu_x)));
            if (paired)
                store_color(slot + 12, bus.read(static_cast<std::uint16_t>(0x8BC3 + cpu_x)));
            ++cpu_x;
        }
        return cpu_x;
    }
    case Handler::FadeThreeReversed:
        if (step >= 3) {
            finish_transition(bus);
            return cpu_x;
        }
        cpu_x = bus.read(static_cast<std::uint16_t>(0x8BED + step));
        for (unsigned slot = 13; slot <= 15; ++slot) {
            store_color(slot, bus.read(static_cast<std::uint16_t>(0x8BC3 + cpu_x)));
            ++cpu_x; // INX wraps before resolving the next ROM source.
        }
        return cpu_x;
    case Handler::FadeGroupIn:
    case Handler::FadeGroupOut: {
        if (step >= 5) {
            finish_transition(bus);
            return cpu_x;
        }
        cpu_x = step;
        const std::uint16_t table = handler == Handler::FadeGroupIn ? 0x8C7F : 0x8CAC;
        for (unsigned color = 0; color < 3; ++color)
            store_color(13 + color, bus.read(static_cast<std::uint16_t>(table + 5 * color + cpu_x)));
        return cpu_x;
    }
    case Handler::LayoutReversed:
        if (step == 3) {
            clear_transition_palette(bus); // $8C54 preserves wait and kind.
            return 0xFF;
        }
        if (step > 3) {
            finish_transition(bus);
            return cpu_x;
        }
        cpu_x = bus.read(static_cast<std::uint16_t>(0x8C5E + step));
        break;
    case Handler::Layout:
        if (step >= 4) {
            finish_transition(bus);
            return cpu_x;
        }
        cpu_x = step;
        break;
    default:
        assert(false); // All non-layout handlers return above.
        return cpu_x;
    }
    // $8BFA/$8C0C: twelve entries, each in a four-byte palette-frame
    // column. INX wraps four times per entry; source addition then carries
    // normally. Skip each fourth destination to retain background colors.
    for (unsigned color = 0; color < 12; ++color) {
        store_color(1 + color + color / 3,
                    bus.read(static_cast<std::uint16_t>(0x8C18 + cpu_x)));
        cpu_x = static_cast<std::uint8_t>(cpu_x + 4);
    }
    return cpu_x;
}

} // namespace golgo13::decomp
