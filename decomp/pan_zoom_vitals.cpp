#include "pan_zoom.hpp"
#include "pan_zoom_room_tables.hpp"

#include "frame_flow.hpp"
#include "gameplay_vitals.hpp"
#include "audio_sequence.hpp"
#include "hud_manager.hpp"
#include "opening_engine.hpp"

namespace golgo13::decomp {
namespace {
void write_word(BootBus& bus, std::uint16_t address, std::uint16_t value) {
    bus.write(address, static_cast<std::uint8_t>(value));
    bus.write(address+1, static_cast<std::uint8_t>(value >> 8));
}
}

std::uint8_t PanZoomManager::apply_object_damage(BootBus& bus,
    GameplayVitalsManager& vitals, std::uint8_t incoming_cpu_x) {
    if (state_.object_count == 0) return incoming_cpu_x;
    state_.destination = static_cast<std::uint16_t>((state_.destination & 0xFF00) | state_.object_count);
    bus.write(2, state_.object_count);
    state_.source = 0x310; write_word(bus, 0, state_.source);
    auto cpu_x = incoming_cpu_x;
    do {
        // $83D6 traverses physical page lows, including the header after
        // fifteen objects. $02 is the latched decrementing visit count.
        const unsigned record = (state_.source & 0xFF) / 16;
        if (page_record_byte(record, 0) == 0xC1 && (page_record_byte(record, 7) & 0x20) == 0) {
            const auto position = page_record_byte(record, 2);
            const std::uint8_t region = (page_record_byte(record, 14) & 0x80) ? 2 :
                (position >= 0x60 && position < 0xA0) ? 0 : 1;
            state_.destination = static_cast<std::uint16_t>((state_.destination & 0xFF) | (region << 8));
            bus.write(3, region);
            state_.records_remaining = PanZoomRoomTables(state_.room).relative_room();
            bus.write(4, state_.records_remaining);
            const unsigned tripled = static_cast<std::uint8_t>(state_.records_remaining << 1) + unsigned(state_.records_remaining);
            cpu_x = static_cast<std::uint8_t>(static_cast<std::uint8_t>(tripled) + region + (tripled > 255));
            const auto amount = bus.read(0x843A+cpu_x);
            state_.destination = static_cast<std::uint16_t>((state_.destination & 0xFF) | (amount << 8));
            bus.write(3, amount);
            vitals.damage_pan_zoom_health(bus, amount);
            store_page_record_byte(bus, record, 7, page_record_byte(record, 7) | 0x20);
        }
        state_.source = static_cast<std::uint16_t>((state_.source & 0xFF00) |
            static_cast<std::uint8_t>(state_.source+0x10));
        bus.write(0, static_cast<std::uint8_t>(state_.source));
        const auto remaining = static_cast<std::uint8_t>(state_.destination-1);
        state_.destination = static_cast<std::uint16_t>((state_.destination & 0xFF00) | remaining);
        bus.write(2, remaining);
    } while (static_cast<std::uint8_t>(state_.destination) != 0);
    return cpu_x;
}

void PanZoomManager::advance_health_warning(BootBus& bus,
    const GameplayVitalsManager& vitals, AudioSequenceManager& audio,
    std::uint8_t incoming_cpu_x) {
    if (vitals.state().health < 0x32) {
        if (state_.health_warning_latch == 0) {
            audio.queue_command(bus, 0x42, incoming_cpu_x);
            ++state_.health_warning_latch; bus.write(0x4A9, state_.health_warning_latch);
        }
    } else if (state_.health_warning_latch != 0) {
        audio.queue_command(bus, 0x44, incoming_cpu_x);
        --state_.health_warning_latch; bus.write(0x4A9, state_.health_warning_latch);
    }
}

std::uint8_t PanZoomManager::advance_special_countdown(BootBus& bus, std::uint8_t incoming_cpu_x) {
    const auto digit = [&](unsigned index, std::uint8_t value) {
        state_.countdown_digits[index] = value; bus.write(0x49B+index, value);
    };
    const bool running = state_.failure_status == 0 && state_.countdown_remaining != 0 &&
        (state_.special_variant & 0x7F) != 6;
    if (running) {
        ++state_.countdown_frame; bus.write(0x49A, state_.countdown_frame);
        if (state_.countdown_frame >= 0x3C) {
            --state_.countdown_remaining; bus.write(0x49E, state_.countdown_remaining);
            state_.countdown_frame = 0; bus.write(0x49A, 0);
            if (state_.countdown_digits[0] != 0) digit(0, static_cast<std::uint8_t>(state_.countdown_digits[0]-1));
            else {
                digit(0, 9);
                if (state_.countdown_digits[1] != 0) digit(1, static_cast<std::uint8_t>(state_.countdown_digits[1]-1));
                else if (state_.countdown_digits[2] != 0) {
                    digit(1, 5); digit(2, static_cast<std::uint8_t>(state_.countdown_digits[2]-1));
                } else { digit(0, 0); digit(1, 0); digit(2, 0); }
            }
        }
        if (state_.countdown_frame >= 0x23) {
            for (unsigned i = 60; i < 64; ++i) {
                state_.sprites[i].y = 0xF0; bus.write(0x200+4*i, 0xF0);
            }
            return incoming_cpu_x;
        }
    }
    for (unsigned i = 0; i < 16; ++i) {
        const auto value = bus.read(0x89D2+i);
        const unsigned sprite = 60+i/4;
        if (i%4 == 0) state_.sprites[sprite].y = value;
        else if (i%4 == 1) state_.sprites[sprite].tile = value;
        else if (i%4 == 2) state_.sprites[sprite].attributes = value;
        else state_.sprites[sprite].x = value;
        bus.write(0x2F0+i, value);
    }
    for (unsigned i = 0; i < 3; ++i) {
        const auto value = state_.countdown_digits[i];
        state_.sprites[60+i].tile = static_cast<std::uint8_t>(
            static_cast<std::uint8_t>(value << 1)+0xE4+(value >> 7));
        bus.write(0x2F1+4*i, state_.sprites[60+i].tile);
    }
    return 0x10;
}

std::uint8_t PanZoomManager::advance_failure(BootBus& bus,
    GameplayVitalsManager& vitals, SpriteMotionManager& sprites, HudManager& hud,
    AudioSequenceManager& audio, OpeningEngineManager& opening,
    std::uint8_t frame, std::uint8_t incoming_cpu_x) {
    if (state_.failure_status == 0) {
        const bool timer_expired = state_.room == 0x69 && state_.countdown_remaining == 0 && state_.special_variant != 6;
        if (!timer_expired) {
            if (vitals.normalize_pan_zoom_health(bus) || vitals.state().health != 0) return incoming_cpu_x;
        }
        state_.failure_frame = 0; bus.write(0x498, 0);
        state_.failure_work_499 = 0; bus.write(0x499, 0);
        ++state_.failure_status; bus.write(0x497, state_.failure_status);
    }
    hud.import_legacy_state(bus);
    hud.advance(bus, state_.phase, frame, static_cast<std::uint16_t>(
        sprites.state().ammo_low | (sprites.state().ammo_high << 8)));
    auto cpu_x = state_.phase == 7 ? incoming_cpu_x : static_cast<std::uint8_t>((frame & 1) ? 0x10 : 0);
    if (state_.room == 0x69) cpu_x = advance_special_countdown(bus, cpu_x);
    ++state_.failure_frame; bus.write(0x498, state_.failure_frame);
    if (state_.failure_frame == 0x50) audio.queue_command(bus, 0, cpu_x);
    if (state_.failure_frame < 0x78) {
        write_mmc1_chr_bank_one(bus, state_.chr_bank_one);
        set_ppu_control(bus, static_cast<std::uint8_t>(bus.read(0xFF) & 0xFC));
        restore_ppu_scroll(bus);
    } else {
        state_.failure_status = 0x80; bus.write(0x497, 0x80);
        opening.select_pan_zoom_death_opening(bus, state_.room, vitals);
        if (state_.room == 0x69) sprites.restore_pan_zoom_ammunition(bus, state_.saved_ammunition);
    }
    import_legacy_state(bus); // HUD/queue helpers reuse scratch and owned OAM.
    return cpu_x;
}

} // namespace golgo13::decomp
