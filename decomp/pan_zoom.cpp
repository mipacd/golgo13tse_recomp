#include "pan_zoom.hpp"
#include "panorama_assets.hpp"
#include "pan_zoom_room_tables.hpp"

#include "frame_flow.hpp"
#include "room_manager.hpp"
#include "banked_preview_bus.hpp"
#include "ppu_stream.hpp"

namespace golgo13::decomp {
namespace {
std::uint16_t word(BootBus& bus, std::uint16_t address) {
    return static_cast<std::uint16_t>(bus.read(address) | (bus.read(address + 1) << 8));
}
void write_word(BootBus& bus, std::uint16_t address, std::uint16_t value) {
    bus.write(address, static_cast<std::uint8_t>(value));
    bus.write(address + 1, static_cast<std::uint8_t>(value >> 8));
}
}

std::uint8_t PanZoomObject::byte(unsigned offset) const noexcept {
    switch (offset) {
    case 0: return type;
    case 1: return screen_y;
    case 2: return screen_x;
    case 3: return oam_offset;
    case 4: return sprite_count_flags;
    case 5: return graphic_index;
    case 6: return hits_remaining;
    case 7: return action_state;
    case 8: return animation_wait;
    case 9: return world_x_page_flags;
    case 10: return world_x_offset;
    case 11: return world_y;
    case 12: return work_0c_0d[0];
    case 13: return work_0c_0d[1];
    case 14: return state_byte_0e;
    default: return packed_extent;
    }
}
void PanZoomObject::set_byte(unsigned offset, std::uint8_t value) noexcept {
    switch (offset) {
    case 0:
        if((type&31)!=(value&31))enemy_damage={};
        type = value; break;
    case 1: screen_y = value; break;
    case 2: screen_x = value; break;
    case 3: oam_offset = value; break;
    case 4: sprite_count_flags = value; break;
    case 5: graphic_index = value; break;
    case 6: hits_remaining = value; break;
    case 7: action_state = value; break;
    case 8: animation_wait = value; break;
    case 9: world_x_page_flags = value; break;
    case 10: world_x_offset = value; break;
    case 11: world_y = value; break;
    case 12: work_0c_0d[0] = value; break;
    case 13: work_0c_0d[1] = value; break;
    case 14: state_byte_0e = value; break;
    default: packed_extent = value; break;
    }
}

void PanZoomManager::import_legacy_state(BootBus& bus) {
    state_.cpu_x_known = false;
    state_.room = bus.read(0x17); state_.phase = bus.read(0x14);
    state_.background_stream = word(bus, 0x2C);
    state_.palette_high = bus.read(0x111); state_.palette_low = bus.read(0x112);
    state_.chr_bank_zero = bus.read(0xF9); state_.chr_bank_one = bus.read(0xFA);
    state_.source = word(bus, 0); state_.destination = word(bus, 2);
    state_.records_remaining = bus.read(4); state_.packed_coordinate = bus.read(5);
    state_.literal = word(bus, 6);
    state_.object_count = bus.read(0x301); state_.object_list_work = bus.read(0x303);
    state_.render_class = bus.read(0x300); state_.object_dispatch_cursor = bus.read(0x302);
    state_.object_handler = word(bus, 0x304);
    for (unsigned i = 0; i < state_.object_header_work.size(); ++i)
        state_.object_header_work[i] = bus.read(0x306 + i);
    for (unsigned offset = 0; offset < 16; ++offset)
        state_.overflow_record.set_byte(offset, bus.read(0x400 + offset));
    for (unsigned i = 0; i < state_.retained_scene_work.size(); ++i)
        state_.retained_scene_work[i] = bus.read(0x410 + i);
    state_.reserved_49f = bus.read(0x49F);
    for (unsigned i = 0; i < state_.target_counter_spill.size(); ++i)
        state_.target_counter_spill[i] = bus.read(0x4E0 + i);
    state_.impact_active = bus.read(0x35);
    for (unsigned i = 0; i < state_.palette.size(); ++i) state_.palette[i] = bus.read(0x140+i);
    state_.shot = {bus.read(0x490),bus.read(0x491),bus.read(0x492)};
    state_.hit_box = {bus.read(0x119),bus.read(0x11A),bus.read(0x11B),bus.read(0x11C),
        bus.read(8),bus.read(9)};
    state_.exit_stage = bus.read(0x495); state_.exit_frame = bus.read(0x496);
    state_.special_variant = bus.read(0x4AA);
    state_.special_work_ab = bus.read(0x4AB); state_.special_work_ac = bus.read(0x4AC);
    state_.countdown_frame = bus.read(0x49A);
    for (unsigned i = 0; i < 3; ++i) state_.countdown_digits[i] = bus.read(0x49B+i);
    state_.failure_status = bus.read(0x497); state_.work_ad = bus.read(0x4AD);
    state_.health_warning_latch = bus.read(0x4A9); state_.target_hud_request = bus.read(0x4A8);
    state_.countdown_remaining = bus.read(0x49E);
    state_.failure_frame = bus.read(0x498); state_.failure_work_499 = bus.read(0x499);
    state_.saved_ammunition = word(bus, 0x4AE);
    for (unsigned i = 0; i < 64; ++i)
        state_.sprites[i] = {bus.read(0x200+4*i),bus.read(0x201+4*i),bus.read(0x202+4*i),bus.read(0x203+4*i)};
    for (unsigned i = 0; i < 15; ++i)
        for (unsigned offset = 0; offset < 16; ++offset)
            state_.objects[i].set_byte(offset, bus.read(0x310+16*i+offset));
    for (unsigned i = 0; i < 8; ++i) state_.target_codes[i] = bus.read(0x4A0+i);
    for (unsigned i = 0; i < 48; ++i) state_.hud_tiles[i] = bus.read(0x4B0+i);
    state_.camera = {bus.read(0x15),bus.read(0x18),bus.read(0x19),bus.read(0x1A),
        bus.read(0x101),bus.read(0x493),bus.read(0x494),bus.read(0xFC)};
    RoomPaletteManager cache; cache.import_legacy_state(bus); state_.scroll_cache = cache.state();
}

void PanZoomManager::export_legacy_state(BootBus& bus) const {
    RoomPaletteManager cache; cache.restore(state_.scroll_cache); cache.export_legacy_state(bus);
    bus.write(0x17, state_.room); bus.write(0x14, state_.phase);
    write_word(bus, 0x2C, state_.background_stream);
    bus.write(0x111, state_.palette_high); bus.write(0x112, state_.palette_low);
    bus.write(0xF9, state_.chr_bank_zero); bus.write(0xFA, state_.chr_bank_one);
    write_word(bus, 0, state_.source); write_word(bus, 2, state_.destination);
    bus.write(4, state_.records_remaining); bus.write(5, state_.packed_coordinate);
    write_word(bus, 6, state_.literal);
    bus.write(0x119, state_.hit_box.mask); bus.write(0x11A, state_.hit_box.y);
    bus.write(0x11B, state_.hit_box.x); bus.write(0x11C, state_.hit_box.packed_extent);
    bus.write(8, state_.hit_box.end_y); bus.write(9, state_.hit_box.end_x);
    bus.write(0x301, state_.object_count); bus.write(0x303, state_.object_list_work);
    bus.write(0x300, state_.render_class); bus.write(0x302, state_.object_dispatch_cursor);
    write_word(bus, 0x304, state_.object_handler);
    for (unsigned i = 0; i < state_.object_header_work.size(); ++i)
        bus.write(0x306 + i, state_.object_header_work[i]);
    for (unsigned offset = 0; offset < 16; ++offset)
        bus.write(0x400 + offset, state_.overflow_record.byte(offset));
    for (unsigned i = 0; i < state_.retained_scene_work.size(); ++i)
        bus.write(0x410 + i, state_.retained_scene_work[i]);
    bus.write(0x49F, state_.reserved_49f);
    for (unsigned i = 0; i < state_.target_counter_spill.size(); ++i)
        bus.write(0x4E0 + i, state_.target_counter_spill[i]);
    bus.write(0x35, state_.impact_active);
    for (unsigned i = 0; i < state_.palette.size(); ++i) bus.write(0x140+i, state_.palette[i]);
    bus.write(0x490, state_.shot.state); bus.write(0x491, state_.shot.stage); bus.write(0x492, state_.shot.duration);
    bus.write(0x495, state_.exit_stage); bus.write(0x496, state_.exit_frame);
    bus.write(0x4AA, state_.special_variant);
    bus.write(0x4AB, state_.special_work_ab); bus.write(0x4AC, state_.special_work_ac);
    bus.write(0x49A, state_.countdown_frame);
    for (unsigned i = 0; i < 3; ++i) bus.write(0x49B+i, state_.countdown_digits[i]);
    bus.write(0x497, state_.failure_status); bus.write(0x4AD, state_.work_ad);
    bus.write(0x4A9, state_.health_warning_latch); bus.write(0x4A8, state_.target_hud_request);
    bus.write(0x49E, state_.countdown_remaining);
    bus.write(0x498, state_.failure_frame); bus.write(0x499, state_.failure_work_499);
    write_word(bus, 0x4AE, state_.saved_ammunition);
    for (unsigned i = 0; i < 64; ++i) {
        const auto& sprite = state_.sprites[i];
        bus.write(0x200+4*i, sprite.y); bus.write(0x201+4*i, sprite.tile);
        bus.write(0x202+4*i, sprite.attributes); bus.write(0x203+4*i, sprite.x);
    }
    for (unsigned i = 0; i < 15; ++i)
        for (unsigned offset = 0; offset < 16; ++offset)
            bus.write(0x310+16*i+offset, state_.objects[i].byte(offset));
    for (unsigned i = 0; i < 8; ++i) bus.write(0x4A0+i, state_.target_codes[i]);
    for (unsigned i = 0; i < 48; ++i) bus.write(0x4B0+i, state_.hud_tiles[i]);
    bus.write(0x15, state_.camera.pending_upload);
    bus.write(0x18, state_.camera.coarse); bus.write(0x19, state_.camera.fine);
    bus.write(0x1A, state_.camera.vertical); bus.write(0x101, state_.camera.slow);
    bus.write(0x493, state_.camera.delta_y); bus.write(0x494, state_.camera.delta_x);
    bus.write(0xFC, state_.camera.ppu_vertical_shadow);
}

bool PanZoomManager::supports_setup(BootBus& bus) const {
    detail::BankedPreviewBus memory(bus, 2);
    auto preview = *this;
    RoomManager rooms; rooms.import_legacy_state(memory);
    SpriteMotionManager sprites; sprites.import_legacy_state(memory);
    set_ppu_control(memory, static_cast<std::uint8_t>(memory.read(0xFF) & 0x7F));
    preview.begin_setup(memory, static_cast<std::uint16_t>(sprites.state().ammo_low |
        (sprites.state().ammo_high << 8)));
    if (!preview.initialize_scene_unchecked(memory, rooms)) return false;
    return preview.initialize_objects_unchecked(memory, sprites).has_value() && memory.valid();
}

void PanZoomManager::begin_setup(BootBus& bus, std::uint16_t ammunition) {
    for(auto& object:state_.objects)object.enemy_damage={};
    state_.overflow_record.enemy_damage={};
    // $8021-$8067; shared object dispatch and audio-control entry bytes.
    bus.write(0x300, 2);
    bus.write(0xF8, 0x1F); write_mmc1_control(bus, 0x1F);
    bus.write(0x119, 0x80); bus.write(0x11C, 0x33);
    state_.countdown_frame = 0;
    state_.countdown_digits[0] = state_.countdown_digits[1] = 0;
    bus.write(0x49A, 0); bus.write(0x49B, 0); bus.write(0x49C, 0);
    state_.failure_status = 0; bus.write(0x497, state_.failure_status);
    state_.exit_stage = 0; bus.write(0x495, state_.exit_stage);
    state_.work_ad = 0; bus.write(0x4AD, state_.work_ad);
    state_.health_warning_latch = 0; bus.write(0x4A9, state_.health_warning_latch);
    state_.target_hud_request = 0; bus.write(0x4A8, state_.target_hud_request);
    state_.countdown_remaining = 0xA7; bus.write(0x49E, state_.countdown_remaining);
    state_.saved_ammunition = ammunition; write_word(bus, 0x4AE, ammunition);
    state_.countdown_digits[2] = 3; bus.write(0x49D, state_.countdown_digits[2]);
    state_.special_variant = 1; bus.write(0x4AA, state_.special_variant);
}

void PanZoomManager::select_room_descriptor(BootBus& bus) {
    const auto address = PanZoomRoomTables(state_.room).descriptor_address();
    const auto* assets = bus.panorama_assets(2);
    const auto* entry = assets ? assets->descriptor(state_.room) : nullptr;
    state_.background_stream = entry ? entry->background_stream : word(bus, address);
    write_word(bus, 0x2C, state_.background_stream);
    const auto palette = entry ? entry->palette : bus.read(address+2);
    const auto banks = entry ? entry->banks : bus.read(address+3);
    state_.palette_high = palette >> 4; bus.write(0x111, state_.palette_high);
    state_.palette_low = palette & 15; bus.write(0x112, state_.palette_low);
    state_.chr_bank_zero = static_cast<std::uint8_t>(((banks & 0x70) >> 4) | 0x18);
    bus.write(0xF9, state_.chr_bank_zero); write_mmc1_chr_bank_zero(bus, state_.chr_bank_zero);
    state_.chr_bank_one = banks & 15;
    bus.write(0xFA, state_.chr_bank_one); write_mmc1_chr_bank_one(bus, state_.chr_bank_one);
}

bool PanZoomManager::initialize_scene(BootBus& bus, RoomManager& rooms) {
    detail::BankedPreviewBus memory(bus, 2);
    auto preview = *this;
    if (!preview.initialize_scene_unchecked(memory, rooms) || !memory.valid()) return false;
    return initialize_scene_unchecked(bus, rooms);
}

bool PanZoomManager::initialize_scene_unchecked(BootBus& bus, RoomManager& rooms) {
    set_ppu_mask(bus, static_cast<std::uint8_t>(bus.read(0xFE) & 0xE7));
    bus.write(0xFF, static_cast<std::uint8_t>(bus.read(0xFF) & 0xFC));
    bus.write(0x1A, 0x4E); bus.write(0x19, 0xF8);
    bus.write(0x15, 0); bus.write(0x101, 0);
    select_room_descriptor(bus);
    bus.write(0x18, 1);
    rooms.load_palette(bus);
    upload_palette(bus); restore_ppu_scroll(bus);
    for (unsigned i = 0; i < 256; ++i) bus.write(0x200+i, 0xF0);
    for (unsigned i = 0; i < 0x2C; ++i) bus.write(0x200+i, bus.read(0x82BB+i));
    for (unsigned i = 0x2C; i < 0x44; ++i) bus.write(0x20C+i, bus.read(0x82BB+i));
    for (const unsigned address : {0x22Cu,0x230u,0x234u}) bus.write(address, 0xA8);
    for (const unsigned address : {0x22Eu,0x232u,0x236u}) bus.write(address, 0);
    PpuCommandStreamParser parser;
    if (!parser.upload_unchecked(bus, 0x827B)) return false;
    // PPU parsing and palette selection reuse zero-page scratch; capture
    // the result without replacing typed object state during later decoding.
    import_legacy_state(bus);
    return true;
}

void PanZoomManager::initialize_targets(BootBus& bus) {
    if (state_.room == 0x69) return;
    for (unsigned i = 0; i < 48; ++i) {
        state_.hud_tiles[i] = bus.read(0x877C+i); bus.write(0x4B0+i, state_.hud_tiles[i]);
    }
    const auto index = PanZoomRoomTables(state_.room).target_offset();
    for (unsigned i = 0; i < 8; ++i) {
        state_.target_codes[i] = bus.read(0x86AC+static_cast<std::uint8_t>(index+i));
        bus.write(0x4A0+i, state_.target_codes[i]);
    }
    const auto tile = [&](unsigned offset, std::uint8_t value) {
        state_.hud_tiles[offset] = value; bus.write(0x4B0+offset, value);
    };
    for (unsigned i = 0; i < 8; ++i) {
        if (state_.target_codes[i] == 0xFF) {
            tile(2*i, 0x43); tile(2*i+1, 0x43);
            tile(16+2*i, 0x43); tile(17+2*i, 0x43);
        } else tile(33+2*i, static_cast<std::uint8_t>(state_.target_codes[i]+0xEB));
    }
    if (state_.room == 0x52) {
        tile(14, 0x60); tile(15, 0x61); tile(30, 0x62); tile(31, 0x63);
    }
    state_.source = static_cast<std::uint16_t>((state_.source & 0xFF00) | 0x28);
    bus.write(0, 0x28);
    set_ppu_control(bus, static_cast<std::uint8_t>(bus.read(0xFF) & 0xFB));
    for (unsigned row = 0; row < 3; ++row) {
        bus.read(0x2002); bus.write(0x2006, 0x2B);
        bus.write(0x2006, static_cast<std::uint8_t>(state_.source));
        for (unsigned i = 0; i < 16; ++i) bus.write(0x2007, state_.hud_tiles[16*row+i]);
        state_.source = static_cast<std::uint16_t>((state_.source & 0xFF00) |
            static_cast<std::uint8_t>(state_.source+0x20));
        bus.write(0, static_cast<std::uint8_t>(state_.source));
    }
}

void PanZoomManager::move_camera(BootBus& bus, std::uint8_t held) {
    auto& camera = state_.camera;
    camera.pending_upload = 0; bus.write(0x15, 0);
    const auto coarse = [&](int change) {
        camera.coarse = static_cast<std::uint8_t>(camera.coarse+change);
        bus.write(0x18, camera.coarse);
        camera.coarse &= 3; bus.write(0x18, camera.coarse);
    };
    const auto mark = [&] { ++camera.pending_upload; bus.write(0x15, camera.pending_upload); };
    const auto horizontal_step = [&](int change) {
        camera.fine = static_cast<std::uint8_t>(camera.fine+change); bus.write(0x19, camera.fine);
        camera.delta_x = static_cast<std::uint8_t>(camera.delta_x-change); bus.write(0x494, camera.delta_x);
    };
    const unsigned pixels = camera.slow == 0 ? 2 : 1;
    const auto horizontal = held & 0xC0;
    if (horizontal == 0x40) {
        if (camera.fine == 0) coarse(-1);
        else if ((camera.fine & 15) == 8) mark();
        for (unsigned i = 0; i < pixels; ++i) horizontal_step(-1);
    } else if (horizontal != 0) {
        if ((camera.fine & 15) == 8) { mark(); mark(); }
        else if (camera.fine >= (camera.slow == 0 ? 0xFE : 0xFF)) coarse(1);
        for (unsigned i = 0; i < pixels; ++i) horizontal_step(1);
    }
    const auto reticle_step = [&](int change) {
        for (unsigned i = 14; i < 20; ++i) {
            state_.sprites[i].y = static_cast<std::uint8_t>(state_.sprites[i].y+change);
            bus.write(0x200+4*i, state_.sprites[i].y);
        }
    };
    const auto vertical_step = [&](int change) {
        camera.vertical = static_cast<std::uint8_t>(camera.vertical+change); bus.write(0x1A, camera.vertical);
        camera.delta_y = static_cast<std::uint8_t>(camera.delta_y-change); bus.write(0x493, camera.delta_y);
    };
    const auto vertical = held & 0x30;
    if (vertical == 0) return;
    const bool up = vertical == 0x10;
    const auto reticle_y = state_.sprites[14].y;
    if ((up && reticle_y >= 0x18) || (!up && reticle_y < 0x88)) {
        for (unsigned i = 0; i < pixels; ++i) reticle_step(up ? -1 : 1);
    } else if ((up && camera.vertical != 0) || (!up && camera.vertical < 0x4E)) {
        for (unsigned i = 0; i < pixels; ++i) vertical_step(up ? -1 : 1);
    }
}

void PanZoomManager::update_scroll_indicators(BootBus& bus) {
    const auto fine = state_.camera.fine;
    const unsigned band = fine < 0x12 ? 0 : fine < 0x70 ? 6 : fine < 0x92 ? 12 : fine < 0xF0 ? 18 : 24;
    for (unsigned i = 0; i < 3; ++i) {
        state_.sprites[11+i].tile = bus.read(0xC90B+band+2*i);
        bus.write(0x22D+4*i, state_.sprites[11+i].tile);
        state_.sprites[11+i].x = bus.read(0xC90C+band+2*i);
        bus.write(0x22F+4*i, state_.sprites[11+i].x);
    }
    const auto coarse = state_.camera.coarse;
    const std::uint8_t base = coarse == 0 ? 0xD4 : coarse == 1 ? 0xD8 : coarse == 2 ? 0xDC : 0xD0;
    bus.write(0, base);
    for (unsigned i = 11; i < 14; ++i) {
        auto& tile = state_.sprites[i].tile;
        if (tile == 0xF0) tile = 0xFE;
        else {
            tile = static_cast<std::uint8_t>(tile+base);
            if (tile < 0xD0) tile = static_cast<std::uint8_t>(tile+0x10);
            else if (tile >= 0xE0) tile = static_cast<std::uint8_t>(tile-0x10);
        }
        bus.write(0x201+4*i, tile);
    }
    const auto half = static_cast<std::uint8_t>(fine >> 1);
    bus.write(1, half);
    const auto offset = static_cast<std::uint8_t>(0xBC-half); bus.write(2, offset);
    for (unsigned i = 11; i < 14; ++i) {
        auto& x = state_.sprites[i].x;
        if (x != 0xF0) x = static_cast<std::uint8_t>(x+offset);
        bus.write(0x203+4*i, x);
    }
    state_.source = static_cast<std::uint16_t>(base | (half << 8));
    state_.destination = word(bus, 2);
}

void PanZoomManager::advance_target_hud(BootBus& bus) {
    if (state_.target_hud_request == 0) return;
    const unsigned index = state_.target_hud_request & 15;
    const auto code = bus.read(0x4A0+index); // Eight normal codes; byte index may alias later work.
    const auto address = bus.read(0x912B+index);
    bus.read(0x2002); bus.write(0x2006, 0x2B); bus.write(0x2006, address);
    if (code != 0) bus.write(0x2007, static_cast<std::uint8_t>(code+0xEB));
    else {
        bus.write(0x2007, 0xFF); bus.write(0x4A0+index, 0xFF);
        if (index < 8) state_.target_codes[index] = 0xFF;
        set_ppu_control(bus, static_cast<std::uint8_t>(bus.read(0xFF) & 0xFB));
        bus.read(0x2002); bus.write(0x2006, 0x2B);
        const auto first = static_cast<std::uint8_t>(address-0x21); bus.write(0, first);
        // The second SBC inherits borrow from the first, including wrapped table reads.
        bus.write(0x2006, static_cast<std::uint8_t>(first-0x20-(address < 0x21 ? 1 : 0)));
        bus.write(0x2007, 0x43); bus.write(0x2007, 0x43);
        bus.read(0x2002); bus.write(0x2006, 0x2B); bus.write(0x2006, first);
        bus.write(0x2007, 0x43); bus.write(0x2007, 0x43);
        state_.source = static_cast<std::uint16_t>((state_.source & 0xFF00) | first);
    }
    // The source instruction reloads the request after a possible aliased store.
    if (bus.read(0x4A8) & 0x80) {
        state_.objects[0].work_0c_0d[0] = 1; bus.write(0x31C, 1);
    }
    state_.target_hud_request = 0; bus.write(0x4A8, 0);
    // Out-of-range low-nibble indices alias the adjacent work/ammo fields.
    // Reconcile those shared fields after the request's final store.
    import_legacy_state(bus);
}

bool PanZoomManager::advance_camera_rendering(BootBus& bus, RoomPaletteManager& palette,
    std::uint8_t held) {
    palette.import_legacy_state(bus);
    if (palette.state().pending_tile_upload != 0) palette.upload_pending_pan_zoom_tiles(bus);
    else {
        bus.write(0x2001, 0); upload_palette(bus); advance_target_hud(bus);
        bus.write(0x2001, bus.read(0xFE));
    }
    bus.write(0xFF, static_cast<std::uint8_t>(bus.read(0xFF) & 0xFC));
    bus.write(0xFD, state_.camera.fine);
    state_.camera.ppu_vertical_shadow = state_.camera.vertical;
    bus.write(0xFC, state_.camera.ppu_vertical_shadow);
    restore_ppu_scroll(bus);
    if ((held & 0xF0) != 0) {
        move_camera(bus, held);
        if (state_.camera.pending_upload != 0) {
            palette.import_legacy_state(bus);
            palette.select_scroll_band_addresses(bus, state_.camera.fine);
            palette.capture_scroll_band_attributes(bus);
            restore_ppu_scroll(bus);
            if (!palette.prepare_pan_zoom_tile_lookup(bus, state_.background_stream,
                    state_.camera.coarse, state_.camera.fine, state_.palette_high) ||
                !palette.decode_pan_zoom_tile_rows(bus, state_.palette_low) ||
                !palette.try_merge_scroll_band_attributes(bus, state_.camera.fine))
                return false;
        }
    }
    update_scroll_indicators(bus);
    return true;
}

bool PanZoomManager::advance_entry_scroll(BootBus& bus, RoomPaletteManager& palette) {
    auto& camera = state_.camera;
    if (camera.coarse == 2 && camera.fine == 0xF8) {
        camera.coarse = 3; bus.write(0x18, 3);
        camera.fine = 0; bus.write(0x19, 0); bus.write(0x10B, 0);
        ++state_.phase; bus.write(0x14, state_.phase);
        const auto address = PanZoomRoomTables(state_.room).descriptor_address();
        camera.slow = bus.read(address+3) & 0x80; bus.write(0x101, camera.slow);
        return true;
    }
    const unsigned next = unsigned(camera.fine)+0x10;
    camera.fine = static_cast<std::uint8_t>(next); bus.write(0x19, camera.fine);
    if (next > 255) { ++camera.coarse; bus.write(0x18, camera.coarse); }
    bus.write(0x10B, 0x80); transfer_sprites_to_oam(bus);
    if (!advance_camera_rendering(bus, palette, 0x80)) return false;
    restore_ppu_scroll(bus);
    --camera.fine; bus.write(0x19, camera.fine);
    --camera.fine; bus.write(0x19, camera.fine);
    import_legacy_state(bus);
    return true;
}

void PanZoomManager::finish_activation_raster(BootBus& bus) {
    bus.read(0x2002); bus.wait_for_sprite_zero_hit(); bus.read(0x2002);
    bus.write(0x2006, 0x2A); bus.write(0x2006, 0x80); bus.read(0x2002);
    bus.write(0x2005, 0); bus.write(0x2005, 0);
    bus.write(0xFF, static_cast<std::uint8_t>(bus.read(0xFF) | 2));
    bus.elapse_cpu_cycles(51); // LDY #10, ten DEY, nine taken BNE, one untaken.
    write_mmc1_chr_bank_one(bus, 5); // Physical mapping only; retain logical $FA.
}

} // namespace golgo13::decomp
