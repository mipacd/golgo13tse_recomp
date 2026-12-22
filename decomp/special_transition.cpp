#include "special_transition.hpp"

#include "audio_sequence.hpp"

namespace golgo13::decomp {

void SpecialTransitionManager::import_legacy_state(BootBus& bus) {
    state_.template_address = static_cast<std::uint16_t>(
        bus.read(0x0002) | (bus.read(0x0003) << 8));
    state_.base_y = bus.read(0x0004);
    state_.base_x = bus.read(0x0005);
    state_.work_00 = bus.read(0x0000);
    state_.exit_sprite_latch = bus.read(0x0139);
    for (std::uint16_t i = 0; i < state_.visual_sprites.size(); ++i) {
        const std::uint16_t address = static_cast<std::uint16_t>(0x025C + i * 4);
        state_.visual_sprites[i] = {bus.read(address),
            bus.read(static_cast<std::uint16_t>(address + 1)),
            bus.read(static_cast<std::uint16_t>(address + 2)),
            bus.read(static_cast<std::uint16_t>(address + 3))};
    }
    for (std::uint16_t i = 0; i < state_.background_palette.size(); ++i)
        state_.background_palette[i] =
            bus.read(static_cast<std::uint16_t>(0x0140 + i));
}

void SpecialTransitionManager::export_legacy_state(BootBus& bus) const {
    bus.write(0x0002, static_cast<std::uint8_t>(state_.template_address));
    bus.write(0x0003, static_cast<std::uint8_t>(state_.template_address >> 8));
    bus.write(0x0004, state_.base_y);
    bus.write(0x0005, state_.base_x);
    bus.write(0x0000, state_.work_00);
    bus.write(0x0139, state_.exit_sprite_latch);
    for (std::uint16_t i = 0; i < state_.visual_sprites.size(); ++i) {
        const std::uint16_t address = static_cast<std::uint16_t>(0x025C + i * 4);
        const SpriteRecord& sprite = state_.visual_sprites[i];
        bus.write(address, sprite.y);
        bus.write(static_cast<std::uint16_t>(address + 1), sprite.tile);
        bus.write(static_cast<std::uint16_t>(address + 2), sprite.attributes);
        bus.write(static_cast<std::uint16_t>(address + 3), sprite.x);
    }
    for (std::uint16_t i = 0; i < state_.background_palette.size(); ++i)
        bus.write(static_cast<std::uint16_t>(0x0140 + i),
                  state_.background_palette[i]);
}

void SpecialTransitionManager::hide_visual_sprites(BootBus& bus) {
    // $DC77 clears only Y, leaving tile, attribute, and X bytes intact.
    for (std::uint16_t i = 0; i < state_.visual_sprites.size(); ++i) {
        state_.visual_sprites[i].y = 0xF0;
        bus.write(static_cast<std::uint16_t>(0x025C + i * 4), 0xF0);
    }
}

void SpecialTransitionManager::draw_template(BootBus& bus,
                                             std::uint8_t timer,
                                             const SpriteRecord& player) {
    // $DC87: eight little-endian pointers, one for each four-tick block.
    const std::uint8_t pointer_offset = static_cast<std::uint8_t>(
        (timer & 0x1C) >> 1);
    state_.template_address = static_cast<std::uint16_t>(
        bus.read(static_cast<std::uint16_t>(0xDCC4 + pointer_offset)) |
        (bus.read(static_cast<std::uint16_t>(0xDCC5 + pointer_offset)) << 8));
    bus.write(0x0002, static_cast<std::uint8_t>(state_.template_address));
    bus.write(0x0003, static_cast<std::uint8_t>(state_.template_address >> 8));
    const std::uint8_t count = bus.read(state_.template_address);
    std::uint8_t carry = 0; // The pointer-index LSR clears carry before ADC.
    // Shipped templates contain at most twelve records. Bound a malformed
    // data source to the OAM region owned by this semantic manager.
    for (std::uint16_t i = 0;
         i < count && i < state_.visual_sprites.size(); ++i) {
        const std::uint16_t record = static_cast<std::uint16_t>(
            state_.template_address + 1 + i * 4);
        const std::uint8_t relative_y = bus.read(record);
        const std::uint8_t tile = bus.read(static_cast<std::uint16_t>(record + 1));
        const std::uint8_t attributes = bus.read(static_cast<std::uint16_t>(record + 2));
        const std::uint8_t relative_x = bus.read(static_cast<std::uint16_t>(record + 3));
        // Two ADCs per coordinate, with carry preserved through the tile
        // and attribute loads and into the next sprite's Y calculation.
        std::uint16_t sum = static_cast<std::uint16_t>(player.y + state_.base_y + carry);
        carry = sum > 0xFF ? 1 : 0;
        sum = static_cast<std::uint16_t>(static_cast<std::uint8_t>(sum) +
                                         relative_y + carry);
        carry = sum > 0xFF ? 1 : 0;
        const std::uint8_t y = static_cast<std::uint8_t>(sum);
        sum = static_cast<std::uint16_t>(player.x + state_.base_x + carry);
        carry = sum > 0xFF ? 1 : 0;
        sum = static_cast<std::uint16_t>(static_cast<std::uint8_t>(sum) +
                                         relative_x + carry);
        carry = sum > 0xFF ? 1 : 0;
        const std::uint8_t x = static_cast<std::uint8_t>(sum);
        state_.visual_sprites[i] = {y, tile, attributes, x};
        const std::uint16_t address = static_cast<std::uint16_t>(0x025C + i * 4);
        bus.write(address, y);
        bus.write(static_cast<std::uint16_t>(address + 1), tile);
        bus.write(static_cast<std::uint16_t>(address + 2), attributes);
        bus.write(static_cast<std::uint16_t>(address + 3), x);
    }
}

void SpecialTransitionManager::update_palette(BootBus& bus,
                                               std::uint8_t frame_counter) {
    // $DDE1 repeats one of two four-color groups across all 16 BG entries.
    const std::uint8_t offset = (frame_counter & 2) == 0 ? 0 : 4;
    for (std::uint16_t i = 0; i < state_.background_palette.size(); ++i) {
        const std::uint8_t color = bus.read(static_cast<std::uint16_t>(
            0xDE0D + offset + (i & 3)));
        state_.background_palette[i] = color;
        bus.write(static_cast<std::uint16_t>(0x0140 + i), color);
    }
}

SpecialTransitionResult SpecialTransitionManager::advance_fade(
    BootBus& bus, std::uint8_t timer, const SpriteRecord& player,
    std::uint8_t frame_counter, AudioSequenceManager& audio) {
    hide_visual_sprites(bus);
    timer = static_cast<std::uint8_t>(timer + 1);
    bus.write(0x0035, timer);
    if (timer >= 0x40)
        return {timer, true, false, 0xE0};
    state_.base_y = 0xF8;
    state_.base_x = 0x20;
    bus.write(0x0004, state_.base_y);
    bus.write(0x0005, state_.base_x);
    draw_template(bus, timer, player);
    if (timer == 2)
        audio.queue_command(bus, 0x11, 0); // $DC87 returns X=0.
    if (timer >= 0x10)
        update_palette(bus, frame_counter);
    return {timer, false, false, static_cast<std::uint8_t>(
        timer >= 0x10 && (frame_counter & 2) != 0 ? 4 : 0)};
}

SpecialTransitionResult SpecialTransitionManager::advance_formation(
    BootBus& bus, std::uint8_t timer, std::uint8_t frame_counter,
    AudioSequenceManager& audio) {
    // $DE15: clear the old frame before updating the transition timer.
    hide_visual_sprites(bus);
    timer = static_cast<std::uint8_t>(timer + 1);
    bus.write(0x0035, timer);
    if (timer >= 0x50)
        return {timer, true, false, 0xE0};

    std::uint8_t base_y;
    std::uint8_t base_x;
    std::uint8_t sprite_count = 12;
    if (timer < 0x20) {
        state_.work_00 = timer;
        bus.write(0x0000, timer);
        // LSR leaves its low bit in carry for ADC #$B8.
        base_x = static_cast<std::uint8_t>(0xB8 + (timer >> 1) + (timer & 1));
        base_y = static_cast<std::uint8_t>(0xE0 - timer);
    } else {
        base_x = 0xC8;
        base_y = 0xC0;
        if (timer >= 0x30 && timer < 0x39) {
            if (timer == 0x30)
                audio.queue_command(bus, 0x0E, 0xE0);
            sprite_count = 18;
        }
    }
    state_.visual_sprites[0].y = base_y;
    state_.visual_sprites[0].x = base_x;
    bus.write(0x025F, base_x);
    bus.write(0x025C, base_y);

    for (std::uint16_t i = 0; i < sprite_count; ++i) {
        const std::uint16_t source = static_cast<std::uint16_t>(0xDE88 + i * 4);
        const std::uint8_t y = static_cast<std::uint8_t>(
            state_.visual_sprites[0].y + bus.read(source));
        const std::uint8_t tile = bus.read(static_cast<std::uint16_t>(source + 1));
        const std::uint8_t attributes = bus.read(static_cast<std::uint16_t>(source + 2));
        const std::uint8_t x = static_cast<std::uint8_t>(
            state_.visual_sprites[0].x + bus.read(static_cast<std::uint16_t>(source + 3)));
        state_.visual_sprites[i] = {y, tile, attributes, x};
        const std::uint16_t destination = static_cast<std::uint16_t>(0x025C + i * 4);
        bus.write(destination, y);
        bus.write(static_cast<std::uint16_t>(destination + 1), tile);
        bus.write(static_cast<std::uint16_t>(destination + 2), attributes);
        bus.write(static_cast<std::uint16_t>(destination + 3), x);
    }
    if (timer >= 0x30)
        update_palette(bus, frame_counter);
    return {timer, false, false, static_cast<std::uint8_t>(
        timer >= 0x30 ? ((frame_counter & 2) != 0 ? 4 : 0) : sprite_count * 4)};
}

SpecialTransitionResult SpecialTransitionManager::advance_exit(
    BootBus& bus, std::uint8_t timer, const SpriteRecord& player,
    std::uint8_t frame_counter, AudioSequenceManager& audio) {
    // $DED0/$DF02: room $77 returns to ordinary phase-zero setup at $80.
    hide_visual_sprites(bus);
    timer = static_cast<std::uint8_t>(timer + 1);
    bus.write(0x0035, timer);
    if (timer >= 0x80) {
        bus.write(0x0014, 0);
        bus.write(0x001B, 0);
        bus.write(0x0035, 0);
        state_.exit_sprite_latch = 0;
        bus.write(0x0139, 0);
        bus.write(0x0029, 0x1F);
        return {0, false, true, 0xE0};
    }
    state_.base_y = 0;
    state_.base_x = 0;
    bus.write(0x0004, 0);
    bus.write(0x0005, 0);
    draw_template(bus, timer, player);

    // $DF12: an additional sprite rises from the player after tick $20.
    // Once it reaches Y=$D0, $0139 prevents it from being drawn again.
    if (state_.exit_sprite_latch == 0 && timer >= 0x20) {
        const std::uint8_t y = static_cast<std::uint8_t>(
            player.y + static_cast<std::uint8_t>(timer - 0x20));
        state_.visual_sprites[12].y = y;
        bus.write(0x028C, y);
        if (y >= 0xD0) {
            state_.exit_sprite_latch = 0xF1;
            bus.write(0x0139, 0xF1);
        } else {
            state_.visual_sprites[12].tile = 0xAE;
            state_.visual_sprites[12].attributes = 0;
            state_.visual_sprites[12].x = player.x;
            bus.write(0x028D, 0xAE);
            bus.write(0x028E, 0);
            bus.write(0x028F, player.x);
        }
    }
    if (timer == 2)
        audio.queue_command(bus, 0x11, 0);
    if (timer >= 0x10)
        update_palette(bus, frame_counter);
    return {timer, false, false, static_cast<std::uint8_t>(
        timer >= 0x10 && (frame_counter & 2) != 0 ? 4 : 0)};
}

} // namespace golgo13::decomp
