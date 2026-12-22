#include "encounter_manager.hpp"
#include "scene_ppu_dispatch.hpp"

#include "audio_sequence.hpp"
#include "bank_three_frame.hpp"
#include "encounter.hpp"
#include "encounter_data_bus.hpp"
#include "encounter_script_dispatch.hpp"
#include "frame_flow.hpp"
#include "gameplay.hpp"
#include "scene_controller.hpp"

#include <bitset>

namespace golgo13::decomp {
namespace {
namespace ram {
constexpr std::uint16_t scene_step = 0x0030;
constexpr std::uint16_t scene_selector = 0x0036;
constexpr std::uint16_t object_low = 0x005C;
constexpr std::uint16_t program_list_base = 0x006A;
constexpr std::uint16_t current_record = 0x006C;
constexpr std::uint16_t program_pointer = 0x006E;
constexpr std::uint16_t stream_pointer_b = 0x0058;
constexpr std::uint16_t visual_block_pointer = 0x0070;
constexpr std::uint16_t stream_pointer_a = 0x0056;
constexpr std::uint16_t first_scroll_shadow = 0x00FD;
constexpr std::uint16_t prg_bank_shadow = 0x00FB;
constexpr std::uint16_t character_setup = 0x0015;
constexpr std::uint16_t encounter_pending = 0x0113;
constexpr std::uint16_t room_dispatch_output = 0x0300;
constexpr std::uint16_t active_object_count = 0x0301;
constexpr std::uint16_t encounter_id = 0x0400;
constexpr std::uint16_t route = 0x0402;
constexpr std::uint16_t return_prg_bank = 0x0403;
constexpr std::uint16_t transition_event = 0x0404;
constexpr std::uint16_t frame_stage = 0x0410;
constexpr std::uint16_t ppu_transition_state = 0x0421;
constexpr std::uint16_t stage_countdown = 0x0411;
constexpr std::uint16_t queued_tile = 0x0412;
constexpr std::uint16_t capture_column = 0x0413;
constexpr std::uint16_t saved_scroll = 0x0414;
constexpr std::uint16_t capture_half_step = 0x0415;
constexpr std::uint16_t draw_count_a = 0x0416;
constexpr std::uint16_t draw_count_b = 0x0417;
constexpr std::uint16_t script_state = 0x0418;
constexpr std::uint16_t queued_tile_value = 0x0419;
constexpr std::uint16_t text_tile_offset = 0x0072;
constexpr std::uint16_t program_offset = 0x041B;
constexpr std::uint16_t clearing_step = 0x041C;
constexpr std::uint16_t program_delay = 0x041D;
constexpr std::uint16_t marker_delay = 0x041E;
constexpr std::uint16_t end_of_list_accepts = 0x040C;
constexpr std::uint16_t animation_timer_a = 0x0408;
constexpr std::uint16_t animation_index_a = 0x0409;
constexpr std::uint16_t animation_timer_b = 0x040A;
constexpr std::uint16_t animation_index_b = 0x040B;
constexpr std::uint16_t transition_text_delay = 0x041F;
constexpr std::uint16_t transition_text_offset = 0x0422;
constexpr std::uint16_t transition_text_tile = 0x0423;
constexpr std::uint16_t ppu_cursor = 0x0425;
constexpr std::uint16_t ppu_cursor_high = 0x0426;
constexpr std::uint16_t transition_text_ready = 0x0427;
constexpr std::uint16_t ppu_cursor_base = 0x042D;
constexpr std::uint16_t ppu_attribute_index = 0x042E;
constexpr std::uint16_t restore_tile_offset = 0x0428;
constexpr std::uint16_t restore_saved_index = 0x0429;
constexpr std::uint16_t restore_tile_step = 0x042A;
constexpr std::uint16_t restore_saved_step = 0x042B;
constexpr std::uint16_t restore_run_remaining = 0x042C;
}
}

void EncounterManager::mirror_ppu_transition_state(BootBus& bus) const {
    bus.write(ram::ppu_transition_state, state_.ppu_transition_state);
}

void EncounterManager::synchronize_scene_selector(BootBus& bus) {
    state_.scene_selector = bus.read(ram::scene_selector);
}

void EncounterManager::import_legacy_state(BootBus& bus) {
    state_.active_object_count = bus.read(ram::active_object_count);
    state_.encounter_id = bus.read(ram::encounter_id);
    state_.route = static_cast<BankThreeRoute>(bus.read(ram::route));
    state_.return_prg_bank = bus.read(ram::return_prg_bank);
    state_.prg_bank_shadow = bus.read(ram::prg_bank_shadow);
    state_.frame_stage = bus.read(ram::frame_stage);
    state_.ppu_transition_state = bus.read(ram::ppu_transition_state);
    state_.transition_event = bus.read(ram::transition_event);
    state_.character_setup_state = bus.read(ram::character_setup);
    state_.encounter_pending = bus.read(ram::encounter_pending);
    state_.scene_step = bus.read(ram::scene_step);
    state_.scene_selector = bus.read(ram::scene_selector);
    for (std::uint16_t i = 0; i < state_.scene_visual_sprites.size(); ++i) {
        const std::uint16_t base = static_cast<std::uint16_t>(0x02C0 + i * 4);
        state_.scene_visual_sprites[i] = {bus.read(base),
            bus.read(static_cast<std::uint16_t>(base + 1)),
            bus.read(static_cast<std::uint16_t>(base + 2)),
            bus.read(static_cast<std::uint16_t>(base + 3))};
    }
    state_.room_dispatch_output = bus.read(ram::room_dispatch_output);
    state_.object_address = static_cast<std::uint16_t>(
        bus.read(ram::object_low) | (bus.read(ram::object_low + 1) << 8));
    state_.program_list_base = static_cast<std::uint16_t>(
        bus.read(ram::program_list_base) |
        (bus.read(ram::program_list_base + 1) << 8));
    state_.current_record = static_cast<std::uint16_t>(
        bus.read(ram::current_record) | (bus.read(ram::current_record + 1) << 8));
    state_.program_pointer = static_cast<std::uint16_t>(
        bus.read(ram::program_pointer) | (bus.read(ram::program_pointer + 1) << 8));
    state_.stream_pointer_b = static_cast<std::uint16_t>(
        bus.read(ram::stream_pointer_b) | (bus.read(ram::stream_pointer_b + 1) << 8));
    state_.visual_block_pointer = static_cast<std::uint16_t>(
        bus.read(ram::visual_block_pointer) |
        (bus.read(ram::visual_block_pointer + 1) << 8));
    state_.first_scroll_shadow = bus.read(ram::first_scroll_shadow);
    state_.stage_countdown = bus.read(ram::stage_countdown);
    state_.queued_tile = bus.read(ram::queued_tile);
    state_.capture_column = bus.read(ram::capture_column);
    state_.saved_scroll = bus.read(ram::saved_scroll);
    state_.capture_half_step = bus.read(ram::capture_half_step);
    state_.draw_count_a = bus.read(ram::draw_count_a);
    state_.draw_count_b = bus.read(ram::draw_count_b);
    if (state_.drawing.retained || (state_.frame_stage == 3 && state_.route != BankThreeRoute::NametableTransition))
        state_.drawing.import_legacy_state(bus);
    state_.script_state = bus.read(ram::script_state);
    state_.queued_tile_value = bus.read(ram::queued_tile_value);
    state_.text_tile_offset = bus.read(ram::text_tile_offset);
    state_.program_offset = bus.read(ram::program_offset);
    state_.clearing_step = bus.read(ram::clearing_step);
    state_.program_delay = bus.read(ram::program_delay);
    state_.marker_delay = bus.read(ram::marker_delay);
    state_.end_of_list_accepts = bus.read(ram::end_of_list_accepts);
    state_.animation_timer_a = bus.read(ram::animation_timer_a);
    state_.animation_index_a = bus.read(ram::animation_index_a);
    state_.animation_timer_b = bus.read(ram::animation_timer_b);
    state_.animation_index_b = bus.read(ram::animation_index_b);
    if ((state_.script_state & 0x0F) == 6) {
        state_.palette_fade_spill.synchronize(bus);
        for (std::uint16_t i = 0; i < state_.palette_fade_colors.size(); ++i)
            state_.palette_fade_colors[i] =
                bus.read(static_cast<std::uint16_t>(0x0440 + i));
    }
    state_.transition_text_delay = bus.read(ram::transition_text_delay);
    state_.transition_text_offset = bus.read(ram::transition_text_offset);
    state_.transition_text_tile = bus.read(ram::transition_text_tile);
    state_.ppu_cursor = bus.read(ram::ppu_cursor);
    state_.ppu_cursor_high = bus.read(ram::ppu_cursor_high);
    state_.transition_text_ready = bus.read(ram::transition_text_ready);
    state_.ppu_cursor_base = bus.read(ram::ppu_cursor_base);
    state_.ppu_attribute_index = bus.read(ram::ppu_attribute_index);
    state_.restore_tile_offset = bus.read(ram::restore_tile_offset);
    state_.restore_saved_index = bus.read(ram::restore_saved_index);
    state_.restore_tile_step = bus.read(ram::restore_tile_step);
    state_.restore_saved_step = bus.read(ram::restore_saved_step);
    state_.restore_run_remaining = bus.read(ram::restore_run_remaining);
    if (state_.route == BankThreeRoute::NametableTransition ||
        state_.ppu_transition_state != 0) {
        state_.transition_capture_spill.synchronize(bus);
        for (std::uint16_t i = 0; i < state_.transition_tiles.size(); ++i)
            state_.transition_tiles[i] = bus.read(static_cast<std::uint16_t>(0x0440 + i));
        for (std::uint16_t i = 0; i < state_.transition_attributes.size(); ++i)
            state_.transition_attributes[i] = bus.read(static_cast<std::uint16_t>(0x0480 + i));
    }
    state_.stream_pointer_a = static_cast<std::uint16_t>(
        bus.read(ram::stream_pointer_a) |
        (bus.read(ram::stream_pointer_a + 1) << 8));
    if (state_.frame_stage==4 && state_.route!=BankThreeRoute::NametableTransition &&
        EncounterObjectAddress(state_.object_address).supported())
        state_.object.bind(bus,state_.object_address);
    else state_.object.synchronize(bus);
}

void EncounterManager::export_legacy_state(BootBus& bus) const {
    state_.object.export_legacy_state(bus); // Named overlapping work fields below have priority.
    bus.write(ram::active_object_count, state_.active_object_count);
    bus.write(ram::encounter_id, state_.encounter_id);
    bus.write(ram::route, static_cast<std::uint8_t>(state_.route));
    bus.write(ram::return_prg_bank, state_.return_prg_bank);
    bus.write(ram::prg_bank_shadow, state_.prg_bank_shadow);
    bus.write(ram::frame_stage, state_.frame_stage);
    bus.write(ram::ppu_transition_state, state_.ppu_transition_state);
    bus.write(ram::transition_event, state_.transition_event);
    bus.write(ram::character_setup, state_.character_setup_state);
    bus.write(ram::encounter_pending, state_.encounter_pending);
    bus.write(ram::scene_step, state_.scene_step);
    bus.write(ram::scene_selector, state_.scene_selector);
    for (std::uint16_t i = 0; i < state_.scene_visual_sprites.size(); ++i) {
        const std::uint16_t base = static_cast<std::uint16_t>(0x02C0 + i * 4);
        const SpriteRecord& sprite = state_.scene_visual_sprites[i];
        bus.write(base, sprite.y);
        bus.write(static_cast<std::uint16_t>(base + 1), sprite.tile);
        bus.write(static_cast<std::uint16_t>(base + 2), sprite.attributes);
        bus.write(static_cast<std::uint16_t>(base + 3), sprite.x);
    }
    bus.write(ram::room_dispatch_output, state_.room_dispatch_output);
    bus.write(ram::object_low, static_cast<std::uint8_t>(state_.object_address));
    bus.write(ram::object_low + 1, static_cast<std::uint8_t>(state_.object_address >> 8));
    bus.write(ram::program_list_base, static_cast<std::uint8_t>(state_.program_list_base));
    bus.write(ram::program_list_base + 1,
              static_cast<std::uint8_t>(state_.program_list_base >> 8));
    bus.write(ram::current_record, static_cast<std::uint8_t>(state_.current_record));
    bus.write(ram::current_record + 1,
              static_cast<std::uint8_t>(state_.current_record >> 8));
    bus.write(ram::program_pointer, static_cast<std::uint8_t>(state_.program_pointer));
    bus.write(ram::program_pointer + 1,
              static_cast<std::uint8_t>(state_.program_pointer >> 8));
    bus.write(ram::stream_pointer_b, static_cast<std::uint8_t>(state_.stream_pointer_b));
    bus.write(ram::stream_pointer_b + 1,
              static_cast<std::uint8_t>(state_.stream_pointer_b >> 8));
    bus.write(ram::visual_block_pointer,
              static_cast<std::uint8_t>(state_.visual_block_pointer));
    bus.write(ram::visual_block_pointer + 1,
              static_cast<std::uint8_t>(state_.visual_block_pointer >> 8));
    bus.write(ram::first_scroll_shadow, state_.first_scroll_shadow);
    bus.write(ram::stage_countdown, state_.stage_countdown);
    bus.write(ram::queued_tile, state_.queued_tile);
    bus.write(ram::capture_column, state_.capture_column);
    bus.write(ram::saved_scroll, state_.saved_scroll);
    bus.write(ram::capture_half_step, state_.capture_half_step);
    bus.write(ram::draw_count_a, state_.draw_count_a);
    bus.write(ram::draw_count_b, state_.draw_count_b);
    if (state_.drawing.retained || (state_.frame_stage == 3 && state_.route != BankThreeRoute::NametableTransition))
        state_.drawing.export_legacy_state(bus);
    bus.write(ram::script_state, state_.script_state);
    bus.write(ram::queued_tile_value, state_.queued_tile_value);
    bus.write(ram::text_tile_offset, state_.text_tile_offset);
    bus.write(ram::program_offset, state_.program_offset);
    bus.write(ram::clearing_step, state_.clearing_step);
    bus.write(ram::program_delay, state_.program_delay);
    bus.write(ram::marker_delay, state_.marker_delay);
    bus.write(ram::end_of_list_accepts, state_.end_of_list_accepts);
    bus.write(ram::animation_timer_a, state_.animation_timer_a);
    bus.write(ram::animation_index_a, state_.animation_index_a);
    bus.write(ram::animation_timer_b, state_.animation_timer_b);
    bus.write(ram::animation_index_b, state_.animation_index_b);
    if ((state_.script_state & 0x0F) == 6) {
        state_.palette_fade_spill.export_legacy_state(bus);
        for (std::uint16_t i = 0; i < state_.palette_fade_colors.size(); ++i)
            bus.write(static_cast<std::uint16_t>(0x0440 + i),
                      state_.palette_fade_colors[i]);
    }
    bus.write(ram::transition_text_delay, state_.transition_text_delay);
    bus.write(ram::transition_text_offset, state_.transition_text_offset);
    bus.write(ram::transition_text_tile, state_.transition_text_tile);
    bus.write(ram::ppu_cursor, state_.ppu_cursor);
    bus.write(ram::ppu_cursor_high, state_.ppu_cursor_high);
    bus.write(ram::transition_text_ready, state_.transition_text_ready);
    bus.write(ram::ppu_cursor_base, state_.ppu_cursor_base);
    bus.write(ram::ppu_attribute_index, state_.ppu_attribute_index);
    bus.write(ram::restore_tile_offset, state_.restore_tile_offset);
    bus.write(ram::restore_saved_index, state_.restore_saved_index);
    bus.write(ram::restore_tile_step, state_.restore_tile_step);
    bus.write(ram::restore_saved_step, state_.restore_saved_step);
    bus.write(ram::restore_run_remaining, state_.restore_run_remaining);
    if (state_.route == BankThreeRoute::NametableTransition ||
        state_.ppu_transition_state != 0) {
        state_.transition_capture_spill.export_legacy_state(bus);
        for (std::uint16_t i = 0; i < state_.transition_tiles.size(); ++i)
            bus.write(static_cast<std::uint16_t>(0x0440 + i), state_.transition_tiles[i]);
        for (std::uint16_t i = 0; i < state_.transition_attributes.size(); ++i)
            bus.write(static_cast<std::uint16_t>(0x0480 + i), state_.transition_attributes[i]);
    }
    bus.write(ram::stream_pointer_a,
        static_cast<std::uint8_t>(state_.stream_pointer_a));
    bus.write(ram::stream_pointer_a + 1,
        static_cast<std::uint8_t>(state_.stream_pointer_a >> 8));
}

void EncounterManager::advance_phase_seven_selection(
    BootBus& bus, std::uint8_t active_room, std::uint8_t sound_variant,
    SpriteMotionManager& sprites, AudioSequenceManager& audio) {
    // $D4D3: $F6EC indexes variant-specific (room, selector) pairs.
    const std::uint8_t variant_offset = static_cast<std::uint8_t>(sound_variant << 1);
    const std::uint16_t list = static_cast<std::uint16_t>(
        bus.read(static_cast<std::uint16_t>(0xF6EC + variant_offset)) |
        (bus.read(static_cast<std::uint16_t>(0xF6ED + variant_offset)) << 8));
    bus.write(0x0000, static_cast<std::uint8_t>(list));
    bus.write(0x0001, static_cast<std::uint8_t>(list >> 8));
    for (unsigned pair = 0; pair < 128; ++pair) {
        const std::uint8_t offset = static_cast<std::uint8_t>(pair * 2);
        const std::uint8_t candidate = bus.read(static_cast<std::uint16_t>(list + offset));
        if (candidate == 0xFF)
            break;
        if (candidate != active_room)
            continue;

        const std::uint8_t selector = bus.read(static_cast<std::uint16_t>(
            list + static_cast<std::uint8_t>(offset + 1)));
        bus.write(0x0002, selector);
        state_.scene_selector = static_cast<std::uint8_t>(selector * 3);
        bus.write(ram::scene_selector, state_.scene_selector);
        const std::uint8_t flags = bus.read(static_cast<std::uint16_t>(
            0xF77A + state_.scene_selector));
        if ((flags & 3) == 2) {
            state_.scene_step = 3;
        } else if ((flags & 3) != 0) {
            queue_scene_sound_transition(bus, sprites, audio);
            return;
        } else {
            const std::uint8_t template_offset = static_cast<std::uint8_t>(
                (flags & 0x10) << 1);
            for (std::uint16_t i = 0; i < 32; ++i) {
                const std::uint8_t value = bus.read(static_cast<std::uint16_t>(
                    0xD533 + template_offset + i));
                const std::uint16_t base = static_cast<std::uint16_t>(0x02C0 + i);
                bus.write(base, value);
                SpriteRecord& sprite = state_.scene_visual_sprites[i / 4];
                switch (i & 3) {
                case 0: sprite.y = value; break;
                case 1: sprite.tile = value; break;
                case 2: sprite.attributes = value; break;
                default: sprite.x = value; break;
                }
            }
            state_.scene_step = 2;
        }
        bus.write(ram::scene_step, state_.scene_step);
        return;
    }
    state_.scene_step = 8;
    bus.write(ram::scene_step, state_.scene_step);
}

void EncounterManager::advance_phase_seven_visual(BootBus& bus,
                                                  std::uint8_t frame_counter) {
    // $D573 checks the first X coordinate before moving any sprite.
    if (state_.scene_visual_sprites[0].x < 0x88) {
        state_.scene_step = static_cast<std::uint8_t>(state_.scene_step + 1);
        bus.write(ram::scene_step, state_.scene_step);
        return;
    }
    if ((frame_counter & 1) == 0) {
        for (std::uint16_t i = 0; i < state_.scene_visual_sprites.size(); ++i) {
            SpriteRecord& sprite = state_.scene_visual_sprites[i];
            sprite.x = static_cast<std::uint8_t>(sprite.x - 1);
            bus.write(static_cast<std::uint16_t>(0x02C3 + i * 4), sprite.x);
        }
    }
    if ((frame_counter & 0x0F) != 2)
        return;

    const std::uint8_t direction =
        (state_.scene_visual_sprites[0].tile & 0x10) == 0 ? 0x10 : 0xF0;
    std::uint8_t tile = static_cast<std::uint8_t>(
        state_.scene_visual_sprites[0].tile + direction);
    for (std::uint16_t i = 0; i < state_.scene_visual_sprites.size(); ++i) {
        state_.scene_visual_sprites[i].tile = tile;
        bus.write(static_cast<std::uint16_t>(0x02C1 + i * 4), tile);
        tile = static_cast<std::uint8_t>(tile + 2);
    }
}

void EncounterManager::queue_scene_sound_transition(
    BootBus& bus, SpriteMotionManager& sprites, AudioSequenceManager& audio) {
    // $D5F9: the 6502 retains selector*3 in X for the queue's X-save byte.
    audio.queue_command(bus, 0x0F, state_.scene_selector);
    state_.scene_step = 5;
    bus.write(ram::scene_step, state_.scene_step);
    sprites.reset_scene_timer(bus);
}

void EncounterManager::advance_phase_seven_return(
    BootBus& bus, SpriteMotionManager& sprites, AudioSequenceManager& audio) {
    const std::uint8_t flags = bus.read(static_cast<std::uint16_t>(
        0xF77A + state_.scene_selector));
    const std::uint8_t route = static_cast<std::uint8_t>(flags & 0x0C);
    if (route == 0x04 || route == 0x08) {
        queue_scene_sound_transition(bus, sprites, audio);
        return;
    }
    state_.scene_step = route == 0x0C ? 6 : 8;
    bus.write(ram::scene_step, state_.scene_step);
    sprites.reset_scene_timer(bus);
}

void EncounterManager::advance_phase_seven_reveal(BootBus& bus,
                                                   SpriteMotionManager& sprites) {
    // $D607: the timer wraps as an eight-bit RAM counter.
    SpriteMotionState motion = sprites.snapshot();
    motion.work_31 = static_cast<std::uint8_t>(motion.work_31 + 1);
    sprites.restore(motion);
    bus.write(0x0031, motion.work_31);
    if (motion.work_31 == 1) {
        for (std::uint16_t i = 0; i < 32; ++i) {
            bus.write(static_cast<std::uint16_t>(0x02C0 + i), 0xF0);
            SpriteRecord& sprite = state_.scene_visual_sprites[i / 4];
            switch (i & 3) {
            case 0: sprite.y = 0xF0; break;
            case 1: sprite.tile = 0xF0; break;
            case 2: sprite.attributes = 0xF0; break;
            default: sprite.x = 0xF0; break;
            }
        }
        return;
    }
    if (motion.work_31 == 2 || motion.work_31 == 0x40) {
        const std::uint8_t base = motion.work_31 == 2 ? 0 : 0x14;
        bus.write(0x0000, base);
        const std::uint8_t flags = bus.read(static_cast<std::uint16_t>(
            0xF77A + state_.scene_selector));
        const std::uint8_t offset = static_cast<std::uint8_t>(base +
            ((flags & 0x08) != 0 ? 0x28 : 0));
        for (std::uint16_t i = 0; i < 20; ++i) {
            const std::uint8_t value = bus.read(static_cast<std::uint16_t>(
                0xD654 + offset + i));
            bus.write(static_cast<std::uint16_t>(0x02C0 + i), value);
            SpriteRecord& sprite = state_.scene_visual_sprites[i / 4];
            switch (i & 3) {
            case 0: sprite.y = value; break;
            case 1: sprite.tile = value; break;
            case 2: sprite.attributes = value; break;
            default: sprite.x = value; break;
            }
        }
        return;
    }
    if (motion.work_31 >= 0x70) {
        state_.scene_step = static_cast<std::uint8_t>(state_.scene_step + 2);
        bus.write(ram::scene_step, state_.scene_step);
    }
}

void EncounterManager::advance_phase_seven_tiles(BootBus& bus,
                                                  SpriteMotionManager& sprites) {
    // $D6A4: sparse timer table controls the eight sprite tile numbers.
    SpriteMotionState motion = sprites.snapshot();
    motion.work_31 = static_cast<std::uint8_t>(motion.work_31 + 1);
    sprites.restore(motion);
    bus.write(0x0031, motion.work_31);
    if (motion.work_31 >= 0xE8) {
        state_.scene_step = static_cast<std::uint8_t>(state_.scene_step + 1);
        bus.write(ram::scene_step, state_.scene_step);
        return;
    }
    for (std::uint16_t pair = 0; pair < 6; ++pair) {
        const std::uint16_t entry = static_cast<std::uint16_t>(0xD6D4 + pair * 2);
        if (bus.read(entry) != motion.work_31)
            continue;
        std::uint8_t offset = bus.read(static_cast<std::uint16_t>(entry + 1));
        for (std::uint16_t i = 0; i < state_.scene_visual_sprites.size(); ++i) {
            const std::uint8_t tile = bus.read(static_cast<std::uint16_t>(
                0xD6E0 + offset));
            state_.scene_visual_sprites[i].tile = tile;
            bus.write(static_cast<std::uint16_t>(0x02C1 + i * 4), tile);
            offset = static_cast<std::uint8_t>(offset + 1);
        }
        return;
    }
}

void EncounterManager::start_phase_seven_encounter(BootBus& bus) {
    // Shared $D5C5 tail: callers have already published the encounter ID.
    state_.object_address = 0x028C;
    state_.route = BankThreeRoute::Encounter;
    state_.frame_stage = 0;
    state_.return_prg_bank = 0;
    state_.prg_bank_shadow = 3;
    bus.write(ram::object_low, 0x8C);
    bus.write(ram::object_low + 1, 2);
    bus.write(ram::route, static_cast<std::uint8_t>(state_.route));
    bus.write(ram::frame_stage, state_.frame_stage);
    bus.write(ram::return_prg_bank, state_.return_prg_bank);
    bus.write(ram::prg_bank_shadow, state_.prg_bank_shadow);
    write_mmc1_prg_bank(bus, state_.prg_bank_shadow);
    state_.scene_step = static_cast<std::uint8_t>(state_.scene_step + 1);
    bus.write(ram::scene_step, state_.scene_step);
}

void EncounterManager::begin_phase_seven_script(BootBus& bus) {
    // $D5BD indexes the first encounter ID by the scene selector at $36.
    state_.encounter_id = bus.read(static_cast<std::uint16_t>(0xF77B + state_.scene_selector));
    bus.write(ram::encounter_id, state_.encounter_id);
    start_phase_seven_encounter(bus);
}

void EncounterManager::advance_phase_seven_final_entry(BootBus& bus,
                                                       AudioSequenceManager& audio) {
    // $D710 reads the third selector byte and queues two commands for three
    // special IDs before jumping into the shared $D5C5 encounter setup.
    state_.encounter_id = bus.read(static_cast<std::uint16_t>(
        0xF77C + state_.scene_selector));
    bus.write(ram::encounter_id, state_.encounter_id);
    std::uint8_t first = 0;
    std::uint8_t second = 0;
    switch (state_.encounter_id) {
    case 0x0A: first = 0; second = 0x08; break;
    case 0x28: first = 0x1E; second = 0x14; break;
    case 0x2A: first = 0x22; second = 0x15; break;
    default: break;
    }
    if (state_.encounter_id == 0x0A || state_.encounter_id == 0x28 ||
        state_.encounter_id == 0x2A) {
        audio.queue_command(bus, first, state_.scene_selector);
        audio.queue_command(bus, second, state_.scene_selector);
    }
    start_phase_seven_encounter(bus);
}

bool EncounterManager::finish_phase_seven(BootBus& bus, RoomManager& rooms,
                                          PhaseManager& phases,
                                          SpriteMotionManager& sprites) {
    const std::uint8_t flags = bus.read(static_cast<std::uint16_t>(
        0xF77A + state_.scene_selector));
    if ((flags & 0x40) != 0 &&
        rooms.schedule_phase_seven_followup(state_.scene_selector)) {
        const RoomState& room = rooms.state();
        bus.write(0x0029, room.pending_room);
        bus.write(0x002A, room.packed_initial_scroll);
        bus.write(0x002B, room.spawn_coordinate);
        bus.write(0x0028, room.transition_active);
    }
    if ((flags & 0x80) != 0) {
        phases.advance_sound_variant();
        bus.write(0x0100, phases.state().sound_variant);
    }
    sprites.set_scene_end_pose(bus);
    return (flags & 0x80) != 0;
}

std::uint8_t EncounterManager::lookup_transition_event(BootBus& bus,
                                                        const RoomState& room,
                                                        std::uint8_t phase) {
    // $DB07: a transition already in progress cannot start another event.
    if (state_.ppu_transition_state != 0) {
        state_.transition_event = 0xFF;
        bus.write(ram::transition_event, state_.transition_event);
        return state_.transition_event;
    }

    // $DB0F-$DB28: one pointer per room class at $DB81. Retain the two
    // zero-page words because subsequent native routines observe scratch.
    const std::uint16_t pointer_address = static_cast<std::uint16_t>(
        0xDB81 + 2 * room.event_class);
    bus.write(0x0000, static_cast<std::uint8_t>(pointer_address));
    bus.write(0x0001, static_cast<std::uint8_t>(pointer_address >> 8));
    const std::uint16_t table = static_cast<std::uint16_t>(
        bus.read(pointer_address) | (bus.read(pointer_address + 1) << 8));
    bus.write(0x0002, static_cast<std::uint8_t>(table));
    bus.write(0x0003, static_cast<std::uint8_t>(table >> 8));

    // Each usual four-byte record is (room, packed scroll, one-shot flag,
    // event). Preserve the ROM's unusual $DB55 -> $DB38 branch: a fine
    // coordinate behind the current one advances the cursor by three bytes.
    for (std::uint8_t offset = 0;;) {
        const std::uint8_t candidate_room = bus.read(static_cast<std::uint16_t>(table + offset));
        if (candidate_room == 0xFF || candidate_room > room.active_room)
            break;
        if (candidate_room < room.active_room) {
            offset = static_cast<std::uint8_t>(offset + 4);
            continue;
        }

        const std::uint8_t packed = bus.read(static_cast<std::uint16_t>(table +
            static_cast<std::uint8_t>(offset + 1)));
        bus.write(0x0000, packed); // $DB40 replaces the old pointer scratch.
        const std::uint8_t coarse = static_cast<std::uint8_t>(packed & 0x0F);
        const std::uint8_t fine = static_cast<std::uint8_t>(packed & 0xF0);
        if (coarse > room.coarse_scroll)
            break;
        if (coarse < room.coarse_scroll) {
            offset = static_cast<std::uint8_t>(offset + 4);
            continue;
        }
        if (fine > room.fine_scroll)
            break;
        if (fine < room.fine_scroll) {
            offset = static_cast<std::uint8_t>(offset + 3);
            continue;
        }

        const std::uint8_t flag = bus.read(static_cast<std::uint16_t>(table +
            static_cast<std::uint8_t>(offset + 2)));
        if (bus.read(static_cast<std::uint16_t>(0x0430 + flag)) != 0)
            break;
        if (phase != 7 && bus.read(0x023B) != 0x78)
            break;
        bus.write(static_cast<std::uint16_t>(0x0430 + flag), 1);
        state_.transition_event = bus.read(static_cast<std::uint16_t>(table +
            static_cast<std::uint8_t>(offset + 3)));
        bus.write(ram::transition_event, state_.transition_event);
        return state_.transition_event;
    }
    state_.transition_event = 0xFF;
    bus.write(ram::transition_event, state_.transition_event);
    return state_.transition_event;
}

bool EncounterManager::try_begin_nametable_transition(BootBus& bus,
                                                       std::uint8_t fine_scroll) {
    if (state_.character_setup_state != 0 || state_.transition_event == 0xFF)
        return false;
    state_.ppu_transition_state = 0;
    state_.return_prg_bank = 0;
    state_.route = BankThreeRoute::NametableTransition;
    state_.first_scroll_shadow = fine_scroll;
    bus.write(ram::ppu_transition_state, state_.ppu_transition_state);
    bus.write(ram::return_prg_bank, state_.return_prg_bank);
    bus.write(ram::route, static_cast<std::uint8_t>(state_.route));
    bus.write(ram::first_scroll_shadow, state_.first_scroll_shadow);
    restore_ppu_scroll(bus);
    // $CB5E changes the shadow; the shared tail applies the mapper later.
    state_.prg_bank_shadow = 3;
    bus.write(ram::prg_bank_shadow, state_.prg_bank_shadow);
    return true;
}

void EncounterManager::set_room_dispatch_output(BootBus& bus, std::uint8_t value) {
    state_.room_dispatch_output = value;
    bus.write(ram::room_dispatch_output, value);
}

void EncounterManager::clear_character_setup(BootBus& bus) {
    state_.character_setup_state = 0;
    bus.write(ram::character_setup, state_.character_setup_state);
}

void EncounterManager::select_bank_six(BootBus& bus) {
    state_.prg_bank_shadow = 6;
    bus.write(ram::prg_bank_shadow, state_.prg_bank_shadow);
    write_mmc1_prg_bank(bus, state_.prg_bank_shadow);
}

void EncounterManager::map_bank_three_for_ppu(BootBus& bus) {
    state_.prg_bank_shadow = 3;
    bus.write(ram::prg_bank_shadow, state_.prg_bank_shadow);
    write_mmc1_prg_bank(bus, state_.prg_bank_shadow);
}

void EncounterManager::select_fixed_bank(BootBus& bus) {
    state_.prg_bank_shadow = 0;
    bus.write(ram::prg_bank_shadow, state_.prg_bank_shadow);
    write_mmc1_prg_bank(bus, state_.prg_bank_shadow);
}

void EncounterManager::restore_fixed_bank_after_ppu(BootBus& bus) {
    select_fixed_bank(bus);
}

void EncounterManager::advance_bank_three_frame(BootBus& bus,
                                                InputSource* input) {
    // $8010: the route and stage come from typed entry state. Individual
    // drawing/script routines still use their existing semantic helpers.
    // SceneController owns the conditional $C0E6 audio tail after this route.
    native_frame_supported_=true;
    advance_gameplay_clock(bus);
    if (state_.route == BankThreeRoute::NametableTransition) {
        if (!advance_scene_ppu_transition(bus)) { native_frame_supported_=false; return; }
        restore_ppu_scroll(bus);
        import_legacy_state(bus);
        if (state_.ppu_transition_state == 3) {
            detail::EncounterDataBus data(bus,native_frame_supported_);
            advance_transition_text(data);
        }
    } else {
        // $8051 is reached for every stage other than 0, 1 and 2. Unknown
        // stage bytes still transfer sprites before the conditional audio
        // tail; only stages 3/4 continue into drawing or script work.
        if (state_.frame_stage >= 3) transfer_sprites_to_oam(bus);
        switch (state_.frame_stage) {
        case 0:
            initialize_capture(bus);
            break;
        case 1:
            advance_tile_capture(bus);
            restore_ppu_scroll(bus);
            break;
        case 2:
            advance_attribute_transform(bus);
            restore_ppu_scroll(bus);
            break;
        case 3:
            if (!advance_encounter_draw(bus)) native_frame_supported_ = false;
            restore_ppu_scroll(bus);
            break;
        case 4:
            if (!advance_active_ppu(bus)) native_frame_supported_ = false;
            restore_ppu_scroll(bus);
            if (input == nullptr) {
                poll_controllers(bus);
            } else {
                const InputFrame frame = input->sample();
                bus.write(0x010B, frame.player_one_held);
                bus.write(0x010C, frame.player_two_held);
                bus.write(0x010D, frame.player_one_pressed);
            }
            import_legacy_state(bus);
            advance_active_script(bus, bus.read(0x0010));
            restore_ppu_scroll(bus);
            break;
        default:
            break;
        }
    }
    import_legacy_state(bus);
}

std::uint16_t EncounterManager::ppu_state_target(BootBus& bus) const {
    const auto dispatch = ScenePpuDispatch::read(bus, state_.ppu_transition_state);
    return dispatch ? static_cast<std::uint16_t>(dispatch->handler) : 0;
}

void EncounterManager::advance_wait_marker(BootBus& bus) {
    // $8B77: the on-object indicator alternates after twenty calls.
    if (state_.marker_delay < 0x14) {
        state_.marker_delay = static_cast<std::uint8_t>(state_.marker_delay + 1);
        bus.write(ram::marker_delay, state_.marker_delay);
        return;
    }
    state_.marker_delay = 0;
    bus.write(ram::marker_delay, 0);
    const std::uint16_t marker = static_cast<std::uint16_t>(state_.object_address + 0x2D);
    if (bus.read(marker) != 0xFF) {
        bus.write(marker, 0xFF);
        return;
    }
    const bool later_state = (state_.script_state & 0x0F) >= 3;
    bus.write(marker, later_state ? 0x5E : 0xFD);
    bus.write(static_cast<std::uint16_t>(state_.object_address + 0x2F),
        static_cast<std::uint8_t>((later_state ? 0xA8 : 0xC0) -
                                  state_.first_scroll_shadow));
}

void EncounterManager::advance_end_of_list(BootBus& bus,
                                            std::uint8_t pressed_buttons) {
    // $89BA-$8A18: the encounter's ROM flag chooses immediate exit, a
    // persistent completion state, or an input-driven restart of its list.
    const std::uint8_t flags = bus.read(static_cast<std::uint16_t>(
        0x8CCD + state_.encounter_id));
    if ((flags & 0x80) != 0) {
        if ((flags & 0x40) == 0) {
            leave_current_encounter(bus);
            import_legacy_state(bus);
            return;
        }
        state_.script_state = 4;
        state_.program_delay = 0;
        bus.write(ram::script_state, state_.script_state);
        bus.write(ram::program_delay, state_.program_delay);
        return;
    }

    state_.script_state = 3;
    bus.write(ram::script_state, state_.script_state);
    advance_restart_prompt(bus, pressed_buttons);
}

void EncounterManager::advance_restart_prompt(BootBus& bus,
                                               std::uint8_t pressed_buttons) {
    // $89DE is also reached directly by state three on later frames.
    const std::uint8_t press = static_cast<std::uint8_t>(pressed_buttons & 3);
    if (press == 0) {
        advance_wait_marker(bus);
        return;
    }
    if (press != 1) {
        leave_current_encounter(bus);
        import_legacy_state(bus);
        return;
    }
    state_.end_of_list_accepts =
        static_cast<std::uint8_t>(state_.end_of_list_accepts + 1);
    bus.write(ram::end_of_list_accepts, state_.end_of_list_accepts);
    if (state_.end_of_list_accepts < 4)
        return;
    state_.end_of_list_accepts = 0;
    state_.current_record = state_.program_list_base;
    state_.clearing_step = 1;
    state_.stage_countdown = 2;
    bus.write(ram::end_of_list_accepts, 0);
    bus.write(ram::current_record, static_cast<std::uint8_t>(state_.current_record));
    bus.write(ram::current_record + 1,
              static_cast<std::uint8_t>(state_.current_record >> 8));
    bus.write(ram::clearing_step, state_.clearing_step);
    bus.write(ram::stage_countdown, state_.stage_countdown);
}

void EncounterManager::advance_timed_completion(BootBus& bus,
                                                 std::uint8_t held_buttons) {
    // $8C7E: wait up to $B4 calls, or exit early on held button bit one.
    state_.program_delay = static_cast<std::uint8_t>(state_.program_delay + 1);
    bus.write(ram::program_delay, state_.program_delay);
    if (state_.program_delay < 0xB4 && (held_buttons & 2) == 0)
        return;
    if (state_.program_delay < 0xB4) {
        state_.scene_step = 8;
        bus.write(ram::scene_step, state_.scene_step);
    }
    state_.program_delay = 0;
    bus.write(ram::program_delay, 0);
    leave_current_encounter(bus);
    import_legacy_state(bus);
}

void EncounterManager::advance_paired_streams(BootBus& bus) {
    // $8D5C: each stream is a sequence of (duration, tile) pairs. A $FF
    // duration in the next pair terminates that side of the animation.
    const auto finish_streams = [&]() {
        if ((state_.script_state & 0x30) != 0x30)
            return;
        state_.script_state = static_cast<std::uint8_t>(state_.script_state & 0xCF);
        bus.write(ram::script_state, state_.script_state);
        if ((state_.script_state & 0x80) == 0) {
            leave_current_encounter(bus);
            import_legacy_state(bus);
            return;
        }
        // The high-bit command uses a 32-color palette fade before exit.
        state_.script_state = static_cast<std::uint8_t>(state_.script_state + 1);
        state_.animation_index_a = 0;    // Reused as palette byte cursor.
        state_.animation_index_b = 0x30; // Reused as fade threshold.
        bus.write(ram::script_state, state_.script_state);
        bus.write(ram::animation_index_a, state_.animation_index_a);
        bus.write(ram::animation_index_b, state_.animation_index_b);
        for (std::uint16_t i = 0; i < state_.palette_fade_colors.size(); ++i) {
            state_.palette_fade_colors[i] =
                bus.read(static_cast<std::uint16_t>(0x0140 + i));
            bus.write(static_cast<std::uint16_t>(0x0440 + i),
                      state_.palette_fade_colors[i]);
        }
    };

    if ((state_.script_state & 0x10) == 0) {
        state_.animation_timer_a = static_cast<std::uint8_t>(state_.animation_timer_a + 1);
        bus.write(ram::animation_timer_a, state_.animation_timer_a);
        const std::uint8_t offset = static_cast<std::uint8_t>(state_.animation_index_a << 1);
        const std::uint8_t duration = bus.read(static_cast<std::uint16_t>(
            state_.stream_pointer_a + offset));
        if (duration < state_.animation_timer_a) {
            state_.animation_index_a = static_cast<std::uint8_t>(state_.animation_index_a + 1);
            bus.write(ram::animation_index_a, state_.animation_index_a);
            const std::uint8_t next_offset = static_cast<std::uint8_t>(offset + 2);
            if (bus.read(static_cast<std::uint16_t>(
                    state_.stream_pointer_a + next_offset)) == 0xFF) {
                state_.script_state = static_cast<std::uint8_t>(state_.script_state | 0x10);
                bus.write(ram::script_state, state_.script_state);
                finish_streams();
                return; // The ROM skips stream B on this call.
            }
            state_.animation_timer_a = 0;
            bus.write(ram::animation_timer_a, 0);
            const std::uint8_t tile = bus.read(static_cast<std::uint16_t>(
                state_.stream_pointer_a +
                static_cast<std::uint8_t>((state_.animation_index_a << 1) + 1)));
            bus.write(static_cast<std::uint16_t>(state_.object_address + 1), tile);
            bus.write(static_cast<std::uint16_t>(state_.object_address + 5),
                      static_cast<std::uint8_t>(tile + 2));
        }
    }

    if ((state_.script_state & 0x20) != 0)
        return;
    state_.animation_timer_b = static_cast<std::uint8_t>(state_.animation_timer_b + 1);
    bus.write(ram::animation_timer_b, state_.animation_timer_b);
    const std::uint8_t offset = static_cast<std::uint8_t>(state_.animation_index_b << 1);
    const std::uint8_t duration = bus.read(static_cast<std::uint16_t>(
        state_.stream_pointer_b + offset));
    if (duration >= state_.animation_timer_b)
        return;
    state_.animation_index_b = static_cast<std::uint8_t>(state_.animation_index_b + 1);
    bus.write(ram::animation_index_b, state_.animation_index_b);
    const std::uint8_t next_offset = static_cast<std::uint8_t>(offset + 2);
    if (bus.read(static_cast<std::uint16_t>(
            state_.stream_pointer_b + next_offset)) == 0xFF) {
        state_.script_state = static_cast<std::uint8_t>(state_.script_state | 0x20);
        bus.write(ram::script_state, state_.script_state);
        finish_streams();
        return;
    }
    state_.animation_timer_b = 0;
    bus.write(ram::animation_timer_b, 0);
    bus.write(static_cast<std::uint16_t>(state_.object_address + 9),
              bus.read(static_cast<std::uint16_t>(state_.stream_pointer_b +
                  static_cast<std::uint8_t>((state_.animation_index_b << 1) + 1))));
}

EncounterProgramStep EncounterManager::advance_program_bytes(BootBus& bus) {
    // Borrow the shared scratch only at this boundary. The reader owns its
    // typed execution state throughout preflight and commit, including
    // self-modifying aliases; other script helpers retain their own state.
    EncounterProgramReader reader;
    reader.import_legacy_state(bus);
    const auto result = reader.advance(bus);
    const auto& program = reader.state();
    state_.program_pointer = program.program_address;
    state_.program_offset = program.offset;
    state_.program_delay = program.delay;
    state_.queued_tile_value = program.queued_tile_value;
    state_.queued_tile = program.queued_tile_request;
    state_.text_tile_offset = program.ppu_row;
    return result;
}

void EncounterManager::advance_active_script(BootBus& bus,
                                              std::uint8_t frame_counter) {
    detail::EncounterDataBus data(bus,native_frame_supported_);
    advance_active_script_data(data,bus,frame_counter);
}

void EncounterManager::advance_active_script_data(BootBus& bus, BootBus& hardware_bus,
                                                  std::uint8_t frame_counter) {
    // $8866: one dispatcher owns the current record, script state, and exit.
    const bool initializing=state_.stage_countdown==0;
    if (initializing) {
        if (!initialize_active_encounter(bus)) { native_frame_supported_=false; return; }
    }
    if (state_.clearing_step != 0)
        return;
    if (!initializing) {
        advance_object_animation(bus, frame_counter);
        if (!native_frame_supported_) return;
    }
    if (state_.stage_countdown == 2) {
        if (!load_current_encounter_record(bus)) { native_frame_supported_=false; return; }
        // $887B enters $88D4; record loading falls through to $88F9's
        // script-delay step on this same interrupt.
    }
    const std::uint8_t substate = static_cast<std::uint8_t>(state_.script_state & 0x0F);
    if (state_.script_state == 0) {
        const EncounterProgramStep step = advance_program_bytes(bus);
        if (step == EncounterProgramStep::InvalidData) native_frame_supported_=false;
        if (step != EncounterProgramStep::ControlCommand)
            return;
        const std::uint8_t command = bus.read(0x0000);
        if (command == 0x41) {
            begin_button_wait(bus,bus.read(0x010B));
        } else if (command == 0x42 || command == 0x43) {
            const EncounterRecordAdvance next =
                begin_next_record(bus, command == 0x42);
            if (next == EncounterRecordAdvance::EndOfList) {
                import_legacy_state(bus);
                advance_end_of_list(bus, bus.read(0x010D));
            }
        } else {
            import_legacy_state(bus);
            begin_scripted_animation(bus);
        }
        import_legacy_state(bus); // Control transitions also reset the shared text cursor.
        return;
    }
    if (substate < 3) {
        bus.write(0,substate); // $888B retains the masked state before B handling.
        import_legacy_state(bus); // The object animation may change shared state.
        const std::uint8_t flags = bus.read(static_cast<std::uint16_t>(
            0x8CCD + state_.encounter_id));
        if ((bus.read(0x010B) & 2) != 0 && (flags & 0x3F) == 0) {
            leave_current_encounter(bus);
            import_legacy_state(bus);
            return;
        }
    }
    // $88A8/$88AD publish the selected indirect target, even when its
    // handler preserves the scratch word or immediately returns.
    const auto dispatch = EncounterScriptDispatch::read(bus,substate);
    if (!dispatch) { native_frame_supported_ = false; return; }
    bus.write(0,static_cast<std::uint8_t>(dispatch->cpu_address));
    bus.write(1,static_cast<std::uint8_t>(dispatch->cpu_address >> 8));
    switch (dispatch->handler) {
    case EncounterScriptHandler::Idle: break;
    case EncounterScriptHandler::WaitForAdvance: advance_button_wait(bus,bus.read(0x010B)); break;
    case EncounterScriptHandler::WaitForRecord: advance_record_wait(bus,bus.read(0x010B)); break;
    case EncounterScriptHandler::RestartPrompt: advance_restart_prompt(bus,bus.read(0x010D)); break;
    case EncounterScriptHandler::TimedCompletion: advance_timed_completion(bus,bus.read(0x010B)); break;
    case EncounterScriptHandler::PairedAnimation: advance_paired_streams(bus); break;
    case EncounterScriptHandler::PaletteCompletion: advance_palette_completion(hardware_bus,bus.read(0x0011)); break;
    }
    import_legacy_state(bus); // Reconcile native dispatch's remaining legacy helper writes.
}

void EncounterManager::begin_scripted_animation(BootBus& bus) {
    // $893D routes commands other than $40-$43 to $8D0C. Its comparison
    // with $48 has identical branches; both initialize animation state 5.
    const std::uint8_t first_offset =
        static_cast<std::uint8_t>(state_.program_offset + 1);
    const std::uint8_t second_offset =
        static_cast<std::uint8_t>(state_.program_offset + 2);
    const std::uint8_t first_stream = bus.read(static_cast<std::uint16_t>(
        state_.program_pointer + first_offset));
    const std::uint8_t second_stream = bus.read(static_cast<std::uint16_t>(
        state_.program_pointer + second_offset));
    bus.write(ram::stream_pointer_a, first_stream);
    bus.write(ram::stream_pointer_b, second_stream);
    state_.script_state = 5;
    bus.write(ram::script_state, state_.script_state);
    bus.write(static_cast<std::uint16_t>(state_.object_address + 0x2D), 0xFF);
    state_.animation_index_a = 0;
    state_.animation_index_b = 0;
    bus.write(ram::animation_index_a, 0);
    bus.write(ram::animation_index_b, 0);

    // The command's two parameters index overlapping word tables at
    // $8EBD and $8EC1. 6502 ASL makes each index eight-bit.
    const std::uint8_t a_index = static_cast<std::uint8_t>(first_stream << 1);
    const std::uint8_t b_index = static_cast<std::uint8_t>(second_stream << 1);
    const std::uint16_t a_table = static_cast<std::uint16_t>(0x8EBD + a_index);
    const std::uint16_t b_table = static_cast<std::uint16_t>(0x8EC1 + b_index);
    state_.stream_pointer_a = static_cast<std::uint16_t>(
        bus.read(a_table) | (bus.read(static_cast<std::uint16_t>(a_table + 1)) << 8));
    state_.stream_pointer_b = static_cast<std::uint16_t>(
        bus.read(b_table) | (bus.read(static_cast<std::uint16_t>(b_table + 1)) << 8));
    bus.write(ram::stream_pointer_a, static_cast<std::uint8_t>(state_.stream_pointer_a));
    bus.write(ram::stream_pointer_a + 1,
              static_cast<std::uint8_t>(state_.stream_pointer_a >> 8));
    bus.write(ram::stream_pointer_b, static_cast<std::uint8_t>(state_.stream_pointer_b));
    bus.write(ram::stream_pointer_b + 1,
              static_cast<std::uint8_t>(state_.stream_pointer_b >> 8));

    // $8E90/$8EAB load the initial object tiles from each stream.
    state_.animation_timer_a = 0;
    state_.animation_timer_b = 0;
    bus.write(ram::animation_timer_a, 0);
    const std::uint8_t tile_a = bus.read(static_cast<std::uint16_t>(
        state_.stream_pointer_a + 1));
    bus.write(static_cast<std::uint16_t>(state_.object_address + 1), tile_a);
    bus.write(static_cast<std::uint16_t>(state_.object_address + 5),
              static_cast<std::uint8_t>(tile_a + 2));
    bus.write(ram::animation_timer_b, 0);
    bus.write(static_cast<std::uint16_t>(state_.object_address + 9),
        bus.read(static_cast<std::uint16_t>(state_.stream_pointer_b + 1)));
}

void EncounterManager::advance_object_animation(BootBus& bus,
                                                 std::uint8_t frame_counter) {
    // $8BB9-$8C7D. This visual-block animation runs on even clock frames
    // before the encounter program reader or the $41/$42 wait handlers.
    if ((frame_counter & 1) != 0 || (state_.script_state & 0x0F) >= 5)
        return;
    const auto visual = [&](std::uint8_t offset) {
        return bus.read(static_cast<std::uint16_t>(state_.visual_block_pointer + offset));
    };

    if (visual(0) != 0xFF) {
        state_.animation_timer_a =
            static_cast<std::uint8_t>(state_.animation_timer_a + 1);
        bus.write(ram::animation_timer_a, state_.animation_timer_a);
        const std::uint8_t duration = visual(static_cast<std::uint8_t>(
            7 + state_.animation_index_a));
        if (duration != 0xFF && duration == state_.animation_timer_a) {
            // $8BEE overwrites the timer before each fetch. Only the
            // index survives into the next zero-duration iteration, so a
            // repeated index proves a cycle even for mutable RAM sources.
            std::bitset<256> visited;
            for (;;) {
                if (visited.test(state_.animation_index_a)) {
                    native_frame_supported_ = false;
                    return;
                }
                visited.set(state_.animation_index_a);
                state_.animation_timer_a = 0;
                bus.write(ram::animation_timer_a, 0);
                state_.animation_index_a =
                    static_cast<std::uint8_t>(state_.animation_index_a + 1);
                bus.write(ram::animation_index_a,state_.animation_index_a);
                if (state_.animation_index_a == 3)
                    { state_.animation_index_a = 0; bus.write(ram::animation_index_a,0); }
                const std::uint8_t next_duration = visual(static_cast<std::uint8_t>(
                    7 + state_.animation_index_a));
                if (next_duration == 0)
                    continue;
                if (next_duration == 0xFF)
                    break;
                const std::uint8_t offset =
                    static_cast<std::uint8_t>(state_.animation_index_a << 2);
                bus.write(0x0000, offset);
                const std::uint8_t first_tile =
                    static_cast<std::uint8_t>(visual(0) + offset);
                bus.write(0x0000, first_tile);
                bus.write(static_cast<std::uint16_t>(state_.object_address + 1),
                          first_tile);
                const std::uint8_t second_tile =
                    static_cast<std::uint8_t>(first_tile + 2);
                bus.write(0x0000, static_cast<std::uint8_t>(first_tile + 1));
                bus.write(0x0000, second_tile);
                bus.write(static_cast<std::uint16_t>(state_.object_address + 5),
                          second_tile);
                // A's object slots can alias B's timer/index or $0418.
                // $8C2C reads those RAM values after the tile stores.
                import_legacy_state(bus);
                break;
            }
        }
    }

    if (visual(4) == 0xFF ||
        (state_.script_state != 0 && state_.animation_index_b == 0))
        return;
    state_.animation_timer_b =
        static_cast<std::uint8_t>(state_.animation_timer_b + 1);
    bus.write(ram::animation_timer_b, state_.animation_timer_b);
    if (visual(static_cast<std::uint8_t>(0x0A + state_.animation_index_b)) !=
        state_.animation_timer_b)
        return;
    std::bitset<256> visited;
    for (;;) {
        // The increment is observable before AND #1. Retain both stores,
        // including an initially unnormalized index, when checking cycles.
        if (visited.test(state_.animation_index_b)) {
            native_frame_supported_ = false;
            return;
        }
        visited.set(state_.animation_index_b);
        state_.animation_timer_b = 0;
        bus.write(ram::animation_timer_b, 0);
        state_.animation_index_b =
            static_cast<std::uint8_t>(state_.animation_index_b + 1);
        bus.write(ram::animation_index_b,state_.animation_index_b);
        state_.animation_index_b &= 1;
        bus.write(ram::animation_index_b, state_.animation_index_b);
        if (visual(static_cast<std::uint8_t>(0x0A + state_.animation_index_b)) == 0)
            continue;
        const std::uint8_t offset =
            static_cast<std::uint8_t>(state_.animation_index_b << 1);
        bus.write(0x0000, offset);
        bus.write(static_cast<std::uint16_t>(state_.object_address + 9),
                  static_cast<std::uint8_t>(visual(4) + offset));
        // The caller's script dispatch also observes aliased tile stores.
        import_legacy_state(bus);
        return;
    }
}

void EncounterManager::advance_transition_text(BootBus& bus) {
    // $92B7-$9361. At offset zero the selected event's pointer and first
    // nametable address are reloaded on every frame until the first glyph.
    if (state_.transition_text_offset == 0) {
        const std::uint8_t table_offset =
            static_cast<std::uint8_t>(state_.transition_event << 1);
        const std::uint16_t table = static_cast<std::uint16_t>(0x9427 + table_offset);
        state_.stream_pointer_a = static_cast<std::uint16_t>(
            bus.read(table) | (bus.read(static_cast<std::uint16_t>(table + 1)) << 8));
        bus.write(ram::stream_pointer_a,
            static_cast<std::uint8_t>(state_.stream_pointer_a));
        bus.write(ram::stream_pointer_a + 1,
            static_cast<std::uint8_t>(state_.stream_pointer_a >> 8));
        state_.ppu_cursor = static_cast<std::uint8_t>(state_.ppu_cursor_base + 0x21);
        state_.ppu_cursor_high = 0x20;
        state_.transition_text_tile = 0xFF;
        bus.write(ram::ppu_cursor, state_.ppu_cursor);
        bus.write(ram::ppu_cursor_high, state_.ppu_cursor_high);
        bus.write(ram::transition_text_tile, state_.transition_text_tile);
    }

    state_.transition_text_delay =
        static_cast<std::uint8_t>(state_.transition_text_delay + 1);
    bus.write(ram::transition_text_delay, state_.transition_text_delay);
    if (state_.transition_text_delay < 5)
        return;
    state_.transition_text_delay = 0;
    bus.write(ram::transition_text_delay, 0);

    std::uint8_t cursor = state_.transition_text_offset;
    // During the skip prefix, only $0425 changes in RAM. Y is a local
    // cursor: the saved $0422 remains unchanged until a glyph/end marker.
    // Equal (Y, PPU cursor) pairs therefore have identical future behavior.
    std::bitset<65536> visited;
    for (;;) {
        const auto key = static_cast<std::uint16_t>((cursor << 8) | state_.ppu_cursor);
        if (visited.test(key)) {
            native_frame_supported_ = false;
            return;
        }
        visited.set(key);
        const std::uint16_t address = static_cast<std::uint16_t>(
            state_.stream_pointer_a + cursor);
        const std::uint8_t token = bus.read(address);
        if (token == 0xFF) {
            // $92F9: spaces advance within the 32-column nametable row.
            state_.ppu_cursor = (state_.ppu_cursor & 0x1F) == 0x1F ?
                static_cast<std::uint8_t>(state_.ppu_cursor & 0xE0) :
                static_cast<std::uint8_t>(state_.ppu_cursor + 1);
            bus.write(ram::ppu_cursor, state_.ppu_cursor);
            cursor = static_cast<std::uint8_t>(cursor + 1);
            continue;
        }
        if (token == 0x40) {
            state_.ppu_cursor = static_cast<std::uint8_t>(state_.ppu_cursor_base + 0x41);
            bus.write(ram::ppu_cursor, state_.ppu_cursor);
            cursor = static_cast<std::uint8_t>(cursor + 1);
            continue;
        }
        if (token == 0x43) {
            // The stream's end marker leaves bank three through its saved
            // return-bank shadow; the caller then decides whether to tick audio.
            state_.transition_text_offset = 0;
            state_.route = BankThreeRoute::None;
            state_.prg_bank_shadow = state_.return_prg_bank;
            state_.ppu_transition_state =
                static_cast<std::uint8_t>(state_.ppu_transition_state + 1);
            state_.transition_text_delay=0;
            bus.write(ram::transition_text_delay,0); // $932B repeats the delay clear.
            bus.write(ram::transition_text_offset, 0);
            bus.write(ram::route, 0);
            bus.write(0x010B, 0);
            bus.write(ram::prg_bank_shadow, state_.prg_bank_shadow);
            bus.write(ram::ppu_transition_state, state_.ppu_transition_state);
            return;
        }
        // Positive tokens consume a following byte; negative tokens are
        // the glyph itself. The ORs at $934E/$9350 are overwritten by the
        // following LDA, so they do not affect the queued tile.
        if ((token & 0x80) == 0) {
            cursor = static_cast<std::uint8_t>(cursor + 1);
            state_.transition_text_tile = bus.read(static_cast<std::uint16_t>(
                state_.stream_pointer_a + cursor));
        } else {
            state_.transition_text_tile = token;
        }
        bus.write(ram::transition_text_tile, state_.transition_text_tile);
        state_.transition_text_offset = static_cast<std::uint8_t>(cursor + 1);
        state_.transition_text_ready = 1;
        bus.write(ram::transition_text_offset, state_.transition_text_offset);
        bus.write(ram::transition_text_ready, 1);
        return;
    }
}

void EncounterManager::initialize_ppu_cursor(BootBus& bus, std::uint8_t fine_scroll) {
    // $8261 uses eight-bit arithmetic to place the nametable cursor.
    const std::uint8_t coarse_row = static_cast<std::uint8_t>((fine_scroll & 0xE0) >> 3);
    const std::uint8_t cursor = static_cast<std::uint8_t>((coarse_row + 0x88) & 0xDF);
    state_.ppu_cursor_base = cursor;
    state_.ppu_cursor = cursor;
    state_.ppu_attribute_index = static_cast<std::uint8_t>((cursor & 0x1F) >> 2);
    bus.write(ram::ppu_cursor_base, state_.ppu_cursor_base);
    bus.write(ram::ppu_cursor, state_.ppu_cursor);
    bus.write(ram::ppu_attribute_index, state_.ppu_attribute_index);
}

} // namespace golgo13::decomp
