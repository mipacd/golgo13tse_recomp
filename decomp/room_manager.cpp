#include "room_manager.hpp"

#include "boot.hpp"
#include "frame_flow.hpp"
#include "room_palette.hpp"
#include "room_record.hpp"
#include "sprite_motion.hpp"
#include "room_assets.hpp"

#include <initializer_list>

namespace golgo13::decomp {
namespace {
namespace ram {
constexpr std::uint16_t event_class = 0x0016;
constexpr std::uint16_t active_room = 0x0017;
constexpr std::uint16_t coarse_scroll = 0x0018;
constexpr std::uint16_t fine_scroll = 0x0019;
constexpr std::uint16_t vertical_scroll = 0x001A;
constexpr std::uint16_t transition_latch = 0x001B;
constexpr std::uint16_t transition_active = 0x0028;
constexpr std::uint16_t pending_room = 0x0029;
constexpr std::uint16_t packed_scroll = 0x002A;
constexpr std::uint16_t spawn_coordinate = 0x002B;
constexpr std::uint16_t input_gate_mask = 0x003E;
constexpr std::uint16_t palette_hold = 0x0035;
constexpr std::uint16_t sampled_ppu_tile = 0x003F;
constexpr std::uint16_t sample_ppu_address = 0x0040;
constexpr std::uint16_t record_low = 0x002C;
constexpr std::uint16_t palette_option_high = 0x0111;
constexpr std::uint16_t palette_option_low = 0x0112;
}

std::uint16_t read_word(BootBus& bus, std::uint16_t low_address) {
    return static_cast<std::uint16_t>(bus.read(low_address) |
        (bus.read(static_cast<std::uint16_t>(low_address + 1)) << 8));
}

void write_word(BootBus& bus, std::uint16_t low_address, std::uint16_t value) {
    bus.write(low_address, static_cast<std::uint8_t>(value));
    bus.write(static_cast<std::uint16_t>(low_address + 1),
              static_cast<std::uint8_t>(value >> 8));
}
} // namespace
std::uint8_t RoomManager::advance_transition_scroll() noexcept {
    const std::uint8_t previous = state_.fine_scroll;
    const std::uint8_t advanced = static_cast<std::uint8_t>(previous + 0x10);
    if (advanced < previous)
        state_.coarse_scroll = static_cast<std::uint8_t>(state_.coarse_scroll + 1);
    state_.fine_scroll = static_cast<std::uint8_t>((advanced & 0xF0) | 0x08);
    return advanced;
}

void RoomManager::advance_transition_scroll(BootBus& bus) {
    const std::uint8_t old_coarse = state_.coarse_scroll;
    const std::uint8_t advanced_fine = advance_transition_scroll();
    // $D105 publishes the fine-byte ADC before the coarse-byte INC.
    bus.write(ram::fine_scroll, advanced_fine);
    if (state_.coarse_scroll != old_coarse)
        bus.write(ram::coarse_scroll, state_.coarse_scroll);
}

void RoomManager::mirror_transition_scroll_offset(BootBus& bus) const {
    bus.write(ram::fine_scroll, state_.fine_scroll);
}

void RoomManager::import_legacy_state(BootBus& bus) {
    const std::uint8_t previous_room = state_.active_room;
    const std::uint16_t previous_record_address = state_.record_address;
    state_.transition_active = bus.read(ram::transition_active);
    state_.pending_room = bus.read(ram::pending_room);
    state_.active_room = bus.read(ram::active_room);
    state_.event_class = bus.read(ram::event_class);
    state_.packed_initial_scroll = bus.read(ram::packed_scroll);
    state_.spawn_coordinate = bus.read(ram::spawn_coordinate);
    state_.input_gate_mask = bus.read(ram::input_gate_mask);
    state_.sampled_ppu_tile = bus.read(ram::sampled_ppu_tile);
    state_.sample_ppu_address = read_word(bus, ram::sample_ppu_address);
    state_.coarse_scroll = bus.read(ram::coarse_scroll);
    state_.fine_scroll = bus.read(ram::fine_scroll);
    state_.vertical_scroll = bus.read(ram::vertical_scroll);
    state_.transition_latch = bus.read(ram::transition_latch);
    state_.palette_hold = bus.read(ram::palette_hold);
    state_.record_address = read_word(bus, ram::record_low);
    if (state_.active_room != previous_room ||
        state_.record_address != previous_record_address)
        state_.has_prepared_record = false;
    state_.palette_option_high = bus.read(ram::palette_option_high);
    state_.palette_option_low = bus.read(ram::palette_option_low);
    for (unsigned i=0;i<state_.parameters.bytes.size();++i)
        state_.parameters.bytes[i]=bus.read(static_cast<std::uint16_t>(RoomParameterBlock::ram_address+i));
    synchronize_chr_shadows(bus);
}

void RoomManager::export_legacy_state(BootBus& bus) const {
    bus.write(ram::pending_room, state_.pending_room);
    bus.write(ram::transition_active, state_.transition_active);
    bus.write(ram::active_room, state_.active_room);
    bus.write(ram::event_class, state_.event_class);
    bus.write(ram::packed_scroll, state_.packed_initial_scroll);
    bus.write(ram::spawn_coordinate, state_.spawn_coordinate);
    bus.write(ram::input_gate_mask, state_.input_gate_mask);
    bus.write(ram::sampled_ppu_tile, state_.sampled_ppu_tile);
    write_word(bus, ram::sample_ppu_address, state_.sample_ppu_address);
    bus.write(ram::coarse_scroll, state_.coarse_scroll);
    bus.write(ram::fine_scroll, state_.fine_scroll);
    bus.write(ram::vertical_scroll, state_.vertical_scroll);
    bus.write(ram::transition_latch, state_.transition_latch);
    bus.write(ram::palette_hold, state_.palette_hold);
    write_word(bus, ram::record_low, state_.record_address);
    bus.write(ram::palette_option_high, state_.palette_option_high);
    bus.write(ram::palette_option_low, state_.palette_option_low);
    bus.write(0x00F9, state_.chr_bank_zero);
    bus.write(0x00FA, state_.chr_bank_one);
    for (unsigned i=0;i<state_.parameters.bytes.size();++i)
        bus.write(static_cast<std::uint16_t>(RoomParameterBlock::ram_address+i),state_.parameters.bytes[i]);
}

void RoomManager::synchronize_scene_event_position(BootBus& bus) {
    state_.event_class = bus.read(ram::event_class);
    state_.active_room = bus.read(ram::active_room);
    state_.coarse_scroll = bus.read(ram::coarse_scroll);
}

void RoomManager::synchronize_chr_shadows(BootBus& bus) {
    state_.chr_bank_zero = bus.read(0x00F9);
    state_.chr_bank_one = bus.read(0x00FA);
}

void RoomManager::synchronize_transition_scroll(BootBus& bus) {
    state_.coarse_scroll = bus.read(ram::coarse_scroll);
    state_.fine_scroll = bus.read(ram::fine_scroll);
    state_.vertical_scroll = bus.read(ram::vertical_scroll);
}

void RoomManager::synchronize_palette_scroll(BootBus& bus) {
    state_.coarse_scroll = bus.read(ram::coarse_scroll);
    state_.fine_scroll = bus.read(ram::fine_scroll);
    state_.record_address = read_word(bus, ram::record_low);
}

void RoomManager::synchronize_fine_scroll(BootBus& bus) {
    state_.fine_scroll = bus.read(ram::fine_scroll);
}

void RoomManager::align_transition_scroll() noexcept {
    state_.fine_scroll = static_cast<std::uint8_t>(state_.fine_scroll & 0xF0);
}

void RoomManager::align_transition_scroll(BootBus& bus) {
    align_transition_scroll();
    bus.write(ram::fine_scroll, state_.fine_scroll);
}

void RoomManager::synchronize_palette_hold(BootBus& bus) {
    state_.palette_hold = bus.read(ram::palette_hold);
}

void RoomManager::advance_directional_scroll(BootBus& bus,
    RoomPaletteManager& palette, SpriteMotionManager& sprites,
    std::uint8_t held_buttons,bool auto_scroll) {
    // $CDE0: a player leaving the center position changes which screen
    // half controls horizontal movement before any scroll byte is touched.
    if (!auto_scroll && sprites.state().horizontal_side != 0 &&
        sprites.state().sprites[0].x != 0x78) {
        sprites.set_horizontal_side(bus,
            sprites.state().sprites[0].x < 0x78 ? 1 : 2);
        return;
    }

    if ((held_buttons & 0xC0) == 0x40) {
        if (state_.fine_scroll != 0) {
            if ((state_.fine_scroll & 0x0F) == 8)
                palette.increment_tile_upload_marker(bus, 1);
            --state_.fine_scroll;
            bus.write(ram::fine_scroll, state_.fine_scroll);
            sprites.set_horizontal_side(bus, 0);
            return;
        }
        if (state_.coarse_scroll == 0) {
            sprites.set_horizontal_side(bus, 1);
            return;
        }
        --state_.coarse_scroll;
        bus.write(ram::coarse_scroll, state_.coarse_scroll);
        --state_.fine_scroll; // $00 wraps to $FF on a coarse step left.
        bus.write(ram::fine_scroll, state_.fine_scroll);
        sprites.set_horizontal_side(bus, 0);
        return;
    }

    // The ROM treats held $80 and $C0 identically here. Room code three
    // advances by two fine-scroll units and retains even alignment.
    if (state_.fine_scroll != 0) {
        if ((state_.fine_scroll & 0x0F) == 8)
            palette.increment_tile_upload_marker(bus, 2);
        if (sprites.state().room_code == 3) {
            if (state_.fine_scroll >= 0xFE) {
                ++state_.coarse_scroll;
                bus.write(ram::coarse_scroll, state_.coarse_scroll);
                state_.fine_scroll = 0;
                bus.write(ram::fine_scroll, 0);
            } else {
                ++state_.fine_scroll;
                bus.write(ram::fine_scroll, state_.fine_scroll);
                ++state_.fine_scroll;
                bus.write(ram::fine_scroll, state_.fine_scroll);
                state_.fine_scroll &= 0xFE;
                bus.write(ram::fine_scroll, state_.fine_scroll);
            }
        } else {
            if (state_.fine_scroll == 0xFF) {
                ++state_.coarse_scroll;
                bus.write(ram::coarse_scroll, state_.coarse_scroll);
            }
            ++state_.fine_scroll;
            bus.write(ram::fine_scroll, state_.fine_scroll);
        }
        sprites.set_horizontal_side(bus, 0);
        return;
    }

    // At a tile boundary, room-record byte two supplies the rightmost
    // coarse-scroll limit. Reaching it changes the player's movement side.
    const std::uint8_t limit = static_cast<std::uint8_t>(
        bus.read(static_cast<std::uint16_t>(state_.record_address + 2)) & 0x0F);
    if (limit == state_.coarse_scroll) {
        sprites.set_horizontal_side(bus, 2);
        return;
    }
    if (sprites.state().room_code == 3) {
        ++state_.fine_scroll;
        bus.write(ram::fine_scroll, state_.fine_scroll);
    }
    ++state_.fine_scroll;
    bus.write(ram::fine_scroll, state_.fine_scroll);
    sprites.set_horizontal_side(bus, 0);
}

void RoomManager::select_chr_bank_zero(BootBus& bus, std::uint8_t bank) {
    state_.chr_bank_zero = bank;
    bus.write(0x00F9, bank);
    write_mmc1_chr_bank_zero(bus, bank);
}

void RoomManager::prepare_initial_state() noexcept {
    // $CBB7/$CBED: the game uses wrapping eight-bit packed scroll arithmetic.
    state_.active_room = state_.pending_room;
    const std::uint8_t room = state_.active_room;
    state_.event_class = room < 0x12 ? 0 : room < 0x30 ? 1 : room < 0x40 ? 2 : 3;
    const std::uint16_t offset = static_cast<std::uint16_t>(room * 6);
    state_.record_address = static_cast<std::uint16_t>(0x8009 + offset);
    state_.has_prepared_record = false;
    state_.coarse_scroll = static_cast<std::uint8_t>((state_.packed_initial_scroll >> 4) - 1);
    const std::uint8_t shifted = static_cast<std::uint8_t>(state_.packed_initial_scroll << 4);
    state_.fine_scroll = static_cast<std::uint8_t>(shifted - 8);
    if (shifted < 8)
        --state_.coarse_scroll;
    state_.vertical_scroll = 0;
    state_.palette_hold = 0;
}

void RoomManager::select_room_record(const RoomRecord& record) noexcept {
    state_.prepared_record = record;
    state_.has_prepared_record = true;
    state_.palette_option_high = record.option_high;
    state_.palette_option_low = record.option_low;
    state_.chr_bank_zero = record.chr_bank_zero;
    state_.chr_bank_one = record.chr_bank_one;
    state_.dispatch_code = record.dispatch_code;
}

void RoomManager::select_pending_room(BootBus& bus, std::uint8_t room) {
    state_.pending_room = room;
    bus.write(ram::pending_room, room);
}

void RoomManager::mark_transition_pending(BootBus& bus) {
    state_.transition_active = 1;
    bus.write(ram::transition_active, state_.transition_active);
}

void RoomManager::select_pending_scene(BootBus& bus, std::uint8_t room,
                                       std::uint8_t packed_scroll_value) {
    select_pending_scene(room, packed_scroll_value);
    bus.write(ram::pending_room, state_.pending_room);
    bus.write(ram::packed_scroll, state_.packed_initial_scroll);
}

void RoomManager::select_pending_scene(std::uint8_t room,
                                       std::uint8_t packed_scroll_value) noexcept {
    state_.pending_room = room;
    state_.packed_initial_scroll = packed_scroll_value;
}

void RoomManager::set_spawn_coordinate(BootBus& bus, std::uint8_t coordinate) {
    state_.spawn_coordinate = coordinate;
    bus.write(ram::spawn_coordinate, coordinate);
}

void RoomManager::activate_pending_room() noexcept {
    state_.active_room = state_.pending_room;
}

void RoomManager::activate_pending_room(BootBus& bus) {
    activate_pending_room();
    bus.write(ram::active_room, state_.active_room);
}

void RoomManager::set_active_room(BootBus& bus, std::uint8_t room) {
    state_.active_room = room;
    bus.write(ram::active_room, room);
}

void RoomManager::clear_palette_hold(BootBus& bus) {
    state_.palette_hold = 0;
    bus.write(ram::palette_hold, 0);
}

void RoomManager::clear_transition_latch(BootBus& bus) {
    state_.transition_latch = 0;
    bus.write(ram::transition_latch, 0);
}

void RoomManager::activate_special_room() noexcept {
    activate_pending_room();
    state_.palette_hold = 0;
}

void RoomManager::activate_special_room(BootBus& bus) {
    activate_special_room();
    bus.write(ram::active_room, state_.active_room);
    bus.write(ram::palette_hold, state_.palette_hold);
}

void RoomManager::finish_scene_transition() noexcept {
    state_.transition_active = 0;
    state_.pending_room = 0;
    state_.packed_initial_scroll = 0;
    state_.spawn_coordinate = 0;
}

void RoomManager::finish_scene_transition(BootBus& bus) {
    finish_scene_transition();
    bus.write(ram::transition_active, state_.transition_active);
    bus.write(ram::pending_room, state_.pending_room);
    bus.write(ram::packed_scroll, state_.packed_initial_scroll);
    bus.write(ram::spawn_coordinate, state_.spawn_coordinate);
}

bool RoomManager::schedule_phase_seven_followup(std::uint8_t selector) noexcept {
    struct Followup {
        std::uint8_t selector;
        std::uint8_t room;
        std::uint8_t packed_scroll;
        std::uint8_t spawn;
    };
    constexpr Followup routes[] = {
        {0x09, 0x09, 0x00, 0x72}, {0x12, 0x08, 0x00, 0xA7},
        {0x1E, 0x0A, 0x00, 0x43}, {0x2D, 0x19, 0x00, 0xA7},
        {0x33, 0x1C, 0x00, 0xA1}, {0x3C, 0x17, 0x2E, 0xA7},
        {0x42, 0x84, 0x00, 0x00}, {0x87, 0x1D, 0x20, 0xA8}
    };
    for (const Followup& route : routes) {
        if (route.selector != selector)
            continue;
        state_.pending_room = route.room;
        state_.packed_initial_scroll = route.packed_scroll;
        state_.spawn_coordinate = route.spawn;
        state_.transition_active = 1;
        return true;
    }
    return false;
}

void RoomManager::initialize(BootBus& bus) {
    prepare_initial_state();
    apply_initial_state(bus);
}

void RoomManager::apply_initial_state(BootBus& bus) {
    const std::uint8_t room = state_.active_room;
    bus.write(ram::active_room, room);
    bus.write(ram::event_class, state_.event_class);
    bus.write(0x0036, 1);
    bus.write(0x0138, 0);

    // $CBC7: each bank-zero record is six bytes. Keep the original scratch
    // pointer writes observed by neighboring fixed/banked routines.
    std::uint8_t offset_low = 0, offset_high = 0;
    bus.write(0x0000, 0);
    bus.write(0x0001, 0);
    for (unsigned field = 0; field < 6; ++field) {
        const unsigned sum = unsigned(offset_low) + room;
        offset_low = static_cast<std::uint8_t>(sum);
        if (sum > 0xFF) bus.write(0x0001, ++offset_high);
    }
    bus.write(0x0000, offset_low);
    bus.write(ram::record_low, static_cast<std::uint8_t>(offset_low + 9));
    if (unsigned(offset_low) + 9 > 0xFF) bus.write(0x0001, ++offset_high);
    bus.write(ram::record_low + 1, static_cast<std::uint8_t>(0x80 + offset_high));

    // $CBED: eight-bit arithmetic and the low-nibble borrow are intentional.
    const auto initial_coarse = static_cast<std::uint8_t>(state_.packed_initial_scroll >> 4);
    bus.write(ram::coarse_scroll, initial_coarse);
    bus.write(ram::coarse_scroll, static_cast<std::uint8_t>(initial_coarse - 1));
    bus.write(ram::fine_scroll, state_.fine_scroll);
    if ((state_.packed_initial_scroll & 0x0F) == 0)
        bus.write(ram::coarse_scroll, state_.coarse_scroll);
    for (std::uint16_t address : {0x001A, 0x0015, 0x0035, 0x010E, 0x010F, 0x0032})
        bus.write(address, 0);

    // $CC14: blank palette and OAM, then copy the fixed-bank sprite template.
    bus.write(0x00FF, static_cast<std::uint8_t>(bus.read(0x00FF) & 0xFC));
    for (std::uint16_t i = 0; i < 32; ++i)
        bus.write(static_cast<std::uint16_t>(0x0140 + i), 0x0F);
    upload_palette(bus);
    restore_ppu_scroll(bus);
    set_ppu_mask(bus, static_cast<std::uint8_t>(bus.read(0x00FE) & 0xE7));
    for (std::uint16_t i = 0; i < 256; ++i)
        bus.write(static_cast<std::uint16_t>(0x0200 + i), 0xF0);
    const auto* assets = bus.room_assets(0);
    if (const auto* sprites = assets ? assets->initial_sprites() : nullptr) {
        unsigned destination = 0x0200;
        for (const auto& sprite : *sprites) {
            bus.write(destination++, sprite.y); bus.write(destination++, sprite.tile);
            bus.write(destination++, sprite.attributes); bus.write(destination++, sprite.x);
        }
    } else {
        for (std::uint16_t i = 0; i < 0x38; ++i)
            bus.write(static_cast<std::uint16_t>(0x0200 + i),
                      bus.read(static_cast<std::uint16_t>(0xCC9B + i)));
    }

    // $CC4A: CHR banks and scene parameter words from the room record.
    const std::uint16_t record = state_.record_address;
    const auto* definition = assets ? assets->at_record_address(record) : nullptr;
    const RoomRecord room_record = state_.has_prepared_record
        ? state_.prepared_record : definition ? definition->record : read_room_record(bus, record);
    select_room_record(room_record);
    bus.write(ram::palette_option_high, state_.palette_option_high);
    bus.write(ram::palette_option_low, state_.palette_option_low);
    bus.write(0x00F9, state_.chr_bank_zero);
    bus.write(0x00FA, state_.chr_bank_one);
    write_mmc1_chr_bank_zero(bus, state_.chr_bank_zero);
    write_mmc1_chr_bank_one(bus, state_.chr_bank_one);

    load_parameters(bus, room_record);

    bus.write(0x0301, 0);
    for (std::uint16_t address = 0x0310; address <= 0x03FF; ++address) {
        bus.write(address, 0);
    }
}

RoomDispatchCode RoomManager::read_dispatch_code(BootBus& bus) {
    // $D136 reads this byte after bank zero has been selected again.
    if (const auto* assets = bus.room_assets(0)) {
        if (const auto* definition = assets->at_record_address(state_.record_address)) {
            state_.dispatch_code = definition->record.dispatch_code;
            return state_.dispatch_code;
        }
    }
    state_.dispatch_code = room_dispatch_code(static_cast<std::uint8_t>(
        bus.read(static_cast<std::uint16_t>(state_.record_address + 2)) >> 4));
    return state_.dispatch_code;
}

RoomDispatchCode RoomManager::dispatch_code_for_completion(BootBus& bus) {
    return state_.has_prepared_record
        ? state_.dispatch_code : read_dispatch_code(bus);
}

bool RoomManager::sample_input_gate_tile(BootBus& bus) {
    if (state_.input_gate_mask == 0)
        return false;
    // $F6BC-$F6EB: the first PPUDATA read returns the buffered value.
    bus.read(0x2002);
    bus.write(0x2006, static_cast<std::uint8_t>(state_.sample_ppu_address >> 8));
    bus.write(0x2006, static_cast<std::uint8_t>(state_.sample_ppu_address));
    bus.read(0x2007);
    state_.sampled_ppu_tile = bus.read(0x2007);
    bus.write(ram::sampled_ppu_tile, state_.sampled_ppu_tile);
    return true;
}

void RoomManager::update_input_gate(BootBus& bus, std::uint8_t room_code,
                                    const SpriteRecord& player,
                                    std::uint8_t held_buttons) {
    // $F29D always clears the mask first. Unsupported input leaves the old
    // sample address intact, just as the ROM does.
    state_.input_gate_mask = 0;
    bus.write(ram::input_gate_mask, 0);
    std::uint8_t sample_y = 0;
    std::uint8_t sample_x = 0;
    if (room_code == 0) {
        state_.input_gate_mask = 1;
        sample_y = static_cast<std::uint8_t>(player.y + 0x2F);
        sample_x = static_cast<std::uint8_t>(player.x + 7);
    } else if (room_code == 2) {
        unsigned aligned = player.x == 0x78
            ? ((state_.fine_scroll & 7) == 0 ? 1u : 0u)
            : ((player.x & 7) == 0 ? 1u : 0u);
        if ((player.y & 7) == 0)
            aligned += 2;
        if (aligned == 0)
            return;
        const std::uint8_t direction = static_cast<std::uint8_t>(held_buttons & 0xF0);
        std::uint8_t delta_y = 8;
        std::uint8_t delta_x = 8;
        if (aligned == 1) {
            const std::uint8_t horizontal = static_cast<std::uint8_t>(held_buttons & 0xC0);
            if (horizontal == 0) {
                bus.write(ram::input_gate_mask, 0); // $F38F after alignment succeeds.
                return;
            }
            delta_x = horizontal == 0x80 ? 0x10 : 0xF8;
            state_.input_gate_mask = horizontal;
        } else if (aligned == 2) {
            const std::uint8_t vertical = static_cast<std::uint8_t>(held_buttons & 0x30);
            if (vertical == 0) {
                bus.write(ram::input_gate_mask, 0);
                return;
            }
            delta_y = vertical == 0x10 ? 0xF8 : 0x10;
            state_.input_gate_mask = vertical;
        } else {
            // Both axes aligned: $F333 keeps X=3 from alignment and Y=0
            // from the preceding $C2D9 controller poll. Single-axis jumps
            // replace only one register; they do not use center offset 8.
            delta_y = 0;
            delta_x = 3;
            switch (direction) {
            case 0x10: delta_y = 0xF8; break;
            case 0x20: delta_y = 0x10; break;
            case 0x80: delta_x = 0x10; break;
            case 0x40: delta_x = 0xF8; break;
            case 0x90: delta_y = 0xF8; delta_x = 0x10; break;
            case 0xA0: delta_y = 0x10; delta_x = 0x10; break;
            case 0x50: delta_y = 0xF8; delta_x = 0xF8; break;
            case 0x60: delta_y = 0x10; delta_x = 0xF8; break;
            default: bus.write(ram::input_gate_mask, 0); return;
            }
            state_.input_gate_mask = direction;
        }
        sample_y = static_cast<std::uint8_t>(player.y + delta_y);
        sample_x = static_cast<std::uint8_t>(player.x + delta_x);
    } else {
        return;
    }

    bus.write(ram::input_gate_mask, state_.input_gate_mask);
    bus.write(0x0002, sample_y);
    bus.write(0x0003, sample_x);
    // $C4C8: add scroll with eight-bit wrap, then construct a nametable
    // address from the pixel's coarse X/Y bits. The two ASLs in the row
    // calculation discard their carry before ADC $00.
    const std::uint8_t pixel_x = static_cast<std::uint8_t>(sample_x + state_.fine_scroll);
    const std::uint8_t pixel_y = static_cast<std::uint8_t>(sample_y + state_.vertical_scroll);
    const std::uint8_t column = static_cast<std::uint8_t>(pixel_x >> 3);
    bus.write(0x0000, column);
    const std::uint8_t low = static_cast<std::uint8_t>(
        static_cast<std::uint8_t>((pixel_y & 0x38) << 2) + column);
    const std::uint8_t high = static_cast<std::uint8_t>(0x20 + (pixel_y >> 6));
    state_.sample_ppu_address = static_cast<std::uint16_t>((high << 8) | low);
    bus.write(0x0000, low);
    bus.write(0x0001, high);
    write_word(bus, ram::sample_ppu_address, state_.sample_ppu_address);
}

void RoomManager::scan_transition_event(BootBus& bus, std::uint8_t phase,
                                        std::uint8_t room_code,
                                        const SpriteRecord& player,
                                        std::uint8_t held_buttons,std::optional<std::int32_t> world_x) {
    // $E089 returns while an earlier transition is still pending.
    if (state_.transition_active != 0)
        return;

    // The 6502 rotates the carry from fine-scroll + sprite X into A before
    // three LSRs. Together they divide the nine-bit sum by 16.
    const std::uint16_t horizontal_sum = static_cast<std::uint16_t>(
        state_.fine_scroll + player.x);
    const std::uint8_t column = world_x ? static_cast<std::uint8_t>(*world_x/16) : static_cast<std::uint8_t>(
        (state_.coarse_scroll << 4) + (horizontal_sum >> 4));
    bus.write(0x0002, static_cast<std::uint8_t>(state_.coarse_scroll << 4));
    bus.write(0x0002, column);

    const std::uint8_t index = static_cast<std::uint8_t>(state_.active_room << 1);
    const std::uint16_t list = read_word(bus, static_cast<std::uint16_t>(0xE192 + index));
    write_word(bus, 0x0000, list);
    const std::uint8_t count = bus.read(list);
    // Each record has six bytes. After four INYs in the skip tail, the jump
    // returns to the fifth INY at $E0BD before reading the next record.
    for (std::uint16_t entry = 0; entry < count; ++entry) {
        const std::uint8_t offset = static_cast<std::uint8_t>(1 + entry * 6);
        const std::uint8_t y_field = bus.read(static_cast<std::uint16_t>(
            list + static_cast<std::uint8_t>(offset + 1)));
        const std::uint8_t y_start = static_cast<std::uint8_t>(y_field << 4);
        bus.write(0x0004, y_start);
        const std::uint8_t extent = bus.read(static_cast<std::uint16_t>(
            list + static_cast<std::uint8_t>(offset + 2)));
        const std::uint8_t y_end = static_cast<std::uint8_t>(
            y_start + (extent & 0xF0));
        bus.write(0x0005, y_end);
        if (player.y < y_start || player.y > y_end)
            continue;

        const std::uint8_t x_start = bus.read(static_cast<std::uint16_t>(
            list + offset));
        const std::uint8_t x_end = static_cast<std::uint8_t>(
            x_start + (extent & 0x0F));
        bus.write(0x0004, x_start);
        bus.write(0x0005, x_end);
        if (column < x_start || column > x_end)
            continue;

        // Phase three with a nonzero room code tests the old $29 first. Other
        // routes pre-load the candidate room before the optional button gate.
        if (phase != 3 || room_code == 0) {
            state_.pending_room = bus.read(static_cast<std::uint16_t>(
                list + static_cast<std::uint8_t>(offset + 3)));
            bus.write(ram::pending_room, state_.pending_room);
            if ((y_field & 0x80) != 0 && (held_buttons & 0x10) == 0)
                continue;
        }

        const std::uint8_t previous_room = state_.pending_room;
        if (previous_room >= 0x50 && previous_room < 0x78) {
            if (state_.transition_latch != 0)
                return;
            state_.transition_active = 1;
            bus.write(ram::transition_active, 1);
            state_.pending_room = bus.read(static_cast<std::uint16_t>(
                list + static_cast<std::uint8_t>(offset + 3)));
            state_.packed_initial_scroll = bus.read(static_cast<std::uint16_t>(
                list + static_cast<std::uint8_t>(offset + 4)));
            state_.spawn_coordinate = bus.read(static_cast<std::uint16_t>(
                list + static_cast<std::uint8_t>(offset + 5)));
            bus.write(ram::pending_room, state_.pending_room);
            bus.write(ram::packed_scroll, state_.packed_initial_scroll);
            bus.write(ram::spawn_coordinate, state_.spawn_coordinate);
            if (state_.pending_room == 0x69)
                return;
            state_.palette_hold = 1;
            bus.write(ram::palette_hold, 1);
            const bool excluded = state_.active_room == 0x1B ||
                state_.active_room == 0x3C || state_.active_room == 0x4C ||
                state_.active_room == 0x4D;
            if (!excluded) {
                state_.transition_latch = 1;
                bus.write(ram::transition_latch, 1);
            }
            return;
        }

        state_.transition_active = 1;
        bus.write(ram::transition_active, 1);
        state_.pending_room = bus.read(static_cast<std::uint16_t>(
            list + static_cast<std::uint8_t>(offset + 3)));
        state_.packed_initial_scroll = bus.read(static_cast<std::uint16_t>(
            list + static_cast<std::uint8_t>(offset + 4)));
        state_.spawn_coordinate = bus.read(static_cast<std::uint16_t>(
            list + static_cast<std::uint8_t>(offset + 5)));
        bus.write(ram::pending_room, state_.pending_room);
        bus.write(ram::packed_scroll, state_.packed_initial_scroll);
        bus.write(ram::spawn_coordinate, state_.spawn_coordinate);
        state_.transition_latch = 0;
        state_.palette_hold = 0;
        bus.write(ram::transition_latch, 0);
        bus.write(0x0113, 0);
        bus.write(ram::palette_hold, 0);
        for (std::uint16_t address = 0x0430; address <= 0x0433; ++address)
            bus.write(address, 0);
        return;
    }
    state_.transition_active = 0;
    bus.write(ram::transition_active, 0);
}

void RoomManager::load_palette(BootBus& bus) const {
    const std::uint8_t saved_bank = bus.read(0x00FB);
    bus.write(0x00FB, 2);
    write_mmc1_prg_bank(bus, 2);

    const std::uint8_t index = static_cast<std::uint8_t>(state_.active_room << 1);
    const auto* assets = bus.room_assets(2);
    const auto* palette = assets ? assets->palette(state_.active_room) : nullptr;
    const std::uint8_t background = palette ? palette->background_id : bus.read(static_cast<std::uint16_t>(0xBA6C + index));
    const std::uint8_t sprites = palette ? palette->sprite_id : bus.read(static_cast<std::uint16_t>(0xBA6D + index));
    const std::uint16_t background_pointer = static_cast<std::uint16_t>(0xBB42 + background * 16);
    const std::uint16_t sprite_pointer = static_cast<std::uint16_t>(0xBDA2 + sprites * 16);
    // $C508/$C513 and $C524/$C52F store each high byte twice: first
    // base-plus-low-byte-carry, then the descriptor's high nibble.
    bus.write(0x0000, static_cast<std::uint8_t>(background_pointer));
    bus.write(0x0001, static_cast<std::uint8_t>(0xBB +
        (unsigned(static_cast<std::uint8_t>(background << 4)) + 0x42 > 255)));
    bus.write(0x0001, static_cast<std::uint8_t>(background_pointer >> 8));
    bus.write(0x0002, static_cast<std::uint8_t>(sprite_pointer));
    bus.write(0x0003, static_cast<std::uint8_t>(0xBD +
        (unsigned(static_cast<std::uint8_t>(sprites << 4)) + 0xA2 > 255)));
    bus.write(0x0003, static_cast<std::uint8_t>(sprite_pointer >> 8));
    for (std::uint16_t i = 0; i < 16; ++i)
        bus.write(static_cast<std::uint16_t>(0x0140 + i),
                  palette ? palette->background[i] : bus.read(static_cast<std::uint16_t>(background_pointer + i)));
    for (std::uint16_t i = 0; i < 16; ++i)
        bus.write(static_cast<std::uint16_t>(0x0150 + i),
                  palette ? palette->sprites[i] : bus.read(static_cast<std::uint16_t>(sprite_pointer + i)));
    bus.write(0x00FB, saved_bank);
    write_mmc1_prg_bank(bus, saved_bank);
}

} // namespace golgo13::decomp
