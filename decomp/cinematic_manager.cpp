#include "cinematic_manager.hpp"

namespace golgo13::decomp {
namespace {
constexpr std::uint16_t sequence_frame = 0x0029;
constexpr std::uint16_t screen_position = 0x0038;
constexpr std::uint16_t palette_step = 0x013D;
constexpr std::uint16_t color_selector = 0x0157;
constexpr std::uint16_t opening_oam_tile = 0x0205;
}

void CinematicManager::mirror_scene_palette_step(BootBus& bus) const {
    bus.write(palette_step, state_.palette_step);
}

void CinematicManager::import_legacy_state(BootBus& bus) {
    state_.sequence_frame = bus.read(sequence_frame);
    state_.screen_position = bus.read(screen_position);
    state_.palette_step = bus.read(palette_step);
    state_.color_selector = bus.read(color_selector);
    for (std::uint16_t i = 0; i < state_.opening_oam_tiles.size(); ++i)
        state_.opening_oam_tiles[i] = bus.read(static_cast<std::uint16_t>(
            opening_oam_tile + i * 4));
}

void CinematicManager::export_legacy_state(BootBus& bus) const {
    bus.write(sequence_frame, state_.sequence_frame);
    bus.write(screen_position, state_.screen_position);
    bus.write(palette_step, state_.palette_step);
    bus.write(color_selector, state_.color_selector);
    for (std::uint16_t i = 0; i < state_.opening_oam_tiles.size(); ++i)
        bus.write(static_cast<std::uint16_t>(opening_oam_tile + i * 4),
                  state_.opening_oam_tiles[i]);
}

void apply_fixed_bank_palette_fade(BootBus& bus, std::uint8_t step) {
    // $E8D3: only $40/$50/$60 darken colors; $70 and later force $0F.
    std::uint8_t threshold = 0;
    if (step == 0x40)
        threshold = 0x30;
    else if (step == 0x50)
        threshold = 0x20;
    else if (step == 0x60)
        threshold = 0x10;
    if (threshold != 0) {
        bus.write(0x0004, threshold); // Original scratch byte.
        for (std::uint16_t i = 0; i < 0x20; ++i) {
            const std::uint16_t address = static_cast<std::uint16_t>(0x0140 + i);
            const std::uint8_t color = bus.read(address);
            if (color >= threshold)
                bus.write(address, static_cast<std::uint8_t>(color - 0x10));
        }
    } else if (step >= 0x70) {
        for (std::uint16_t i = 0; i < 0x20; ++i)
            bus.write(static_cast<std::uint16_t>(0x0140 + i), 0x0F);
    }
}

void CinematicManager::update_palette(BootBus& bus) {
    apply_fixed_bank_palette_fade(bus, state_.palette_step);
}

void CinematicManager::advance_phase_six(BootBus& bus,
                                          std::uint8_t frame_counter) {
    // $DF44: initialize fifteen OAM tile slots once at timeline zero.
    if (state_.sequence_frame == 0) {
        for (std::uint16_t i = 0; i < state_.opening_oam_tiles.size(); ++i) {
            state_.opening_oam_tiles[i] = 0xFD;
            bus.write(static_cast<std::uint16_t>(opening_oam_tile + i * 4), 0xFD);
        }
    }

    if ((frame_counter & 7) == 0) {
        state_.sequence_frame = static_cast<std::uint8_t>(state_.sequence_frame + 1);
        bus.write(sequence_frame, state_.sequence_frame);
        if (state_.sequence_frame >= 0x90) {
            // $DF59 jumps directly to the second main-sprite position.
            bus.write(0x0238, bus.read(0xE016));
            bus.write(0x023B, bus.read(0xE017));
            return;
        }
    }

    const std::uint8_t step = state_.sequence_frame;
    const std::uint8_t image = step < 0x18
        ? bus.read(static_cast<std::uint16_t>(0xDFA4 + step)) : 9;
    const std::uint16_t image_base = static_cast<std::uint16_t>(0xDFBC + image * 8);
    for (std::uint16_t i = 0; i < 8; ++i)
        bus.write(static_cast<std::uint16_t>(0x0260 + i),
                  bus.read(static_cast<std::uint16_t>(image_base + i)));
    for (std::uint16_t i = 0; i < 8; ++i)
        bus.write(static_cast<std::uint16_t>(0x0268 + i),
                  bus.read(static_cast<std::uint16_t>(0xE00C + i)));

    // $E018 chooses one of six color entries at timeline thresholds.
    const unsigned color_index = step < 0x20 ? 0 : step < 0x23 ? 1 :
        step < 0x26 ? 2 : step < 0x29 ? 3 : step < 0x2C ? 4 : 5;
    state_.color_selector = bus.read(static_cast<std::uint16_t>(0xE03C + color_index));
    bus.write(color_selector, state_.color_selector);

    // $E042 slides the HUD's low counter in ten-pixel increments.
    if (step >= 0x30 && (frame_counter & 7) == 0) {
        state_.screen_position = static_cast<std::uint8_t>(state_.screen_position + 0x0A);
        if (state_.screen_position >= 0xC8)
            state_.screen_position = 0xC8;
        bus.write(screen_position, state_.screen_position);
    }

    // $E05E changes the palette only during the middle timeline interval.
    if (step == 0x50) {
        state_.palette_step = 0x40;
        bus.write(palette_step, state_.palette_step);
    } else if (step > 0x50 && step < 0x70) {
        state_.palette_step = static_cast<std::uint8_t>(state_.palette_step + 1);
        bus.write(palette_step, state_.palette_step);
        update_palette(bus);
    }

    bus.write(0x0238, bus.read(0xE014));
    bus.write(0x023B, bus.read(0xE015));
}

} // namespace golgo13::decomp
