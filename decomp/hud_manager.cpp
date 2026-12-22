#include "hud_manager.hpp"

namespace golgo13::decomp {
namespace {
constexpr std::uint16_t hud_oam = 0x02E0;

std::uint8_t digit_tile(std::uint8_t digit) {
    // $C9A2-$C9B5: ASL leaves its bit-seven carry set for the ADC #$E4.
    return static_cast<std::uint8_t>(
        static_cast<std::uint8_t>(digit << 1) + 0xE4 + (digit >> 7));
}

void mirror_sprite(BootBus& bus, unsigned index, const SpriteRecord& sprite) {
    const std::uint16_t base = static_cast<std::uint16_t>(hud_oam + index * 4);
    bus.write(base, sprite.y);
    bus.write(base + 1, sprite.tile);
    bus.write(base + 2, sprite.attributes);
    bus.write(base + 3, sprite.x);
}
}

void HudManager::import_legacy_state(BootBus& bus) {
    state_.primary_count = static_cast<std::uint16_t>(
        bus.read(0x0038) | (bus.read(0x0039) << 8));
    for (unsigned index = 0; index < state_.sprites.size(); ++index) {
        const std::uint16_t base = static_cast<std::uint16_t>(hud_oam + index * 4);
        SpriteRecord& sprite = state_.sprites[index];
        sprite.y = bus.read(base);
        sprite.tile = bus.read(base + 1);
        sprite.attributes = bus.read(base + 2);
        sprite.x = bus.read(base + 3);
    }
}

void HudManager::export_legacy_state(BootBus& bus) const {
    bus.write(0x0038, static_cast<std::uint8_t>(state_.primary_count));
    bus.write(0x0039, static_cast<std::uint8_t>(state_.primary_count >> 8));
    for (unsigned index = 0; index < state_.sprites.size(); ++index)
        mirror_sprite(bus, index, state_.sprites[index]);
}

void HudManager::hide_blank_maze_digits(BootBus& bus) {
    for (int i = 7; i >= 0; --i) {
        auto& sprite = state_.sprites[static_cast<unsigned>(i)];
        if (sprite.tile != 0xFE)
            continue;
        sprite.y = 0xF0;
        bus.write(static_cast<std::uint16_t>(hud_oam + 4 * i), 0xF0);
    }
}

void HudManager::advance(BootBus& bus, std::uint8_t phase,
                         std::uint8_t frame_counter, std::uint16_t ammunition) {
    // $C929: phase seven leaves the HUD untouched. The low clock bit
    // alternates which four-sprite group is refreshed.
    if (phase == 7)
        return;
    const bool second = (frame_counter & 1) != 0;
    const bool alternate_art = phase >= 0x10 && phase < 0x30;
    const unsigned group = second ? 4 : 0;
    const std::uint16_t template_address = static_cast<std::uint16_t>(
        0xC9B9 + (second ? 0x20 : 0) + (alternate_art ? 0x10 : 0));
    for (unsigned index = 0; index < 4; ++index) {
        const std::uint16_t source = static_cast<std::uint16_t>(template_address + index * 4);
        SpriteRecord& sprite = state_.sprites[group + index];
        sprite.y = bus.read(source);
        sprite.tile = bus.read(source + 1);
        sprite.attributes = bus.read(source + 2);
        sprite.x = bus.read(source + 3);
        mirror_sprite(bus, group + index, sprite);
    }

    // $C1A9 counts hundreds and tens by subtraction. The hundreds counter
    // is eight-bit, so values above 25,599 wrap its displayed digit.
    const std::uint16_t count = second ? ammunition : state_.primary_count;
    const std::uint8_t hundreds = static_cast<std::uint8_t>(count / 100);
    const std::uint8_t tens = static_cast<std::uint8_t>((count % 100) / 10);
    const std::uint8_t ones = static_cast<std::uint8_t>(count % 10);
    bus.write(0x0000, ones);
    bus.write(0x0001, tens);
    bus.write(0x0002, hundreds);
    bus.write(0x0003, static_cast<std::uint8_t>(ones - 10));
    bus.write(0x0004, 0);
    bus.write(0x0005, 0);
    if (hundreds != 0) {
        state_.sprites[group + 2].tile = digit_tile(hundreds);
        bus.write(static_cast<std::uint16_t>(hud_oam + (group + 2) * 4 + 1),
                  state_.sprites[group + 2].tile);
    }
    // $C997-$C9AD suppress only leading zeroes: a visible hundreds digit
    // also requires the tens digit, including the zero in 100/200/400.
    if (hundreds != 0 || tens != 0) {
        state_.sprites[group + 1].tile = digit_tile(tens);
        bus.write(static_cast<std::uint16_t>(hud_oam + (group + 1) * 4 + 1),
                  state_.sprites[group + 1].tile);
    }
    state_.sprites[group].tile = digit_tile(ones);
    bus.write(static_cast<std::uint16_t>(hud_oam + group * 4 + 1),
              state_.sprites[group].tile);
}

} // namespace golgo13::decomp
