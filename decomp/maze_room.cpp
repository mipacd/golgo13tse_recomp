#include "maze_room.hpp"
#include "frame_flow.hpp"
#include "maze_preview_bus.hpp"
#include "maze_world.hpp"
#include "maze_transition.hpp"
#include "audio_sequence.hpp"
#include "gameplay_vitals.hpp"
#include "sprite_motion.hpp"
#include "scene_phase.hpp"
#include "opening_engine.hpp"

#include <cstddef>
#include <optional>
#include <utility>
#include <stdexcept>

namespace golgo13::decomp {
namespace {

template <std::size_t N>
void copy_sprite_records_reverse(BootBus& bus, std::array<MazeSpriteRecord,N>& sprites,
                                 std::uint16_t destination, std::uint16_t source,
                                 unsigned count) {
    // The ROM copies whole four-byte records, in descending byte order.
    for (int i = static_cast<int>(count) - 1; i >= 0; --i) {
        auto& sprite = sprites[static_cast<unsigned>(i)];
        const auto src = static_cast<std::uint16_t>(source + 4*i);
        const auto dst = static_cast<std::uint16_t>(destination + 4*i);
        sprite.x = bus.read(src+3); bus.write(dst+3, sprite.x);
        sprite.attributes = bus.read(src+2); bus.write(dst+2, sprite.attributes);
        sprite.tile = bus.read(src+1); bus.write(dst+1, sprite.tile);
        sprite.y = bus.read(src); bus.write(dst, sprite.y);
    }
}


} // namespace

void MazeRoomManager::import_legacy_state(BootBus& bus) {
    state_.frame_state = bus.read(0x0500);
    state_.selector = bus.read(0x0501);
    state_.stage = bus.read(0x0502);
    state_.setup_flag = bus.read(0x0503);
    state_.entry_work_04 = bus.read(0x0504);
    state_.grid_x = bus.read(0x0518);
    state_.grid_y = bus.read(0x0519);
    state_.facing = bus.read(0x051A);
    state_.map_address = static_cast<std::uint16_t>(
        bus.read(0x0514) | (bus.read(0x0515) << 8));
    state_.width = bus.read(0x0516);
    state_.height = bus.read(0x0517);
    state_.remaining_grenade_charges = bus.read(0x051F);
    state_.collected_ammo_pickups = bus.read(0x051B);
    state_.collected_health_pickups = bus.read(0x051D);
    state_.opponent_variant_a = bus.read(0x051C);
    state_.opponent_variant_b = bus.read(0x051E);
    state_.opponent_completion_a = bus.read(0x0509);
    state_.opponent_completion_b = bus.read(0x050D);
    state_.map_view.forward_step = bus.read(0x0000);
    state_.map_view.side_step = bus.read(0x0001);
    for (std::uint16_t i = 0; i < state_.map_view.field_selectors.size(); ++i)
        state_.map_view.field_selectors[i] = bus.read(static_cast<std::uint16_t>(0x008C + i));
    for (std::uint16_t i = 0; i < state_.map_view.cell_bytes.size(); ++i)
        state_.map_view.cell_bytes[i] = bus.read(static_cast<std::uint16_t>(0x008F + i));
    for (std::uint16_t i = 0; i < state_.map_view.near_fields.size(); ++i)
        state_.map_view.near_fields[i] = bus.read(static_cast<std::uint16_t>(0x009B + i));
    for (std::uint16_t i = 0; i < state_.map_view.far_fields.size(); ++i)
        state_.map_view.far_fields[i] = bus.read(static_cast<std::uint16_t>(0x00A7 + i));
    state_.draw_palette_index = bus.read(0x0087);
    for (std::uint16_t i = 0; i < state_.draw_work.size(); ++i)
        state_.draw_work[i] = bus.read(static_cast<std::uint16_t>(0x0526 + i));
    for (std::uint16_t i = 0; i < state_.ppu_work_stream.size(); ++i)
        state_.ppu_work_stream[i] = bus.read(static_cast<std::uint16_t>(0x054A + i));
    state_.tile_strip_countdown = bus.read(0x058E);
    state_.health_failure_countdown = bus.read(0x058F);
    for (std::uint16_t i = 0; i < state_.attack_setup_oam.size(); ++i)
        state_.attack_setup_oam[i] = bus.read(static_cast<std::uint16_t>(0x0204 + i));
    state_.split_marker_sprite = {bus.read(0x0200),bus.read(0x0201),bus.read(0x0202),bus.read(0x0203)};
    state_.auxiliary_sprite = {bus.read(0x020C),bus.read(0x020D),bus.read(0x020E),bus.read(0x020F)};
    for (std::uint16_t i = 0; i < state_.facing_marker_sprites.size(); ++i) {
        const std::uint16_t oam = static_cast<std::uint16_t>(0x0210 + 4 * i);
        state_.facing_marker_sprites[i] = {
            bus.read(oam), bus.read(static_cast<std::uint16_t>(oam + 1)),
            bus.read(static_cast<std::uint16_t>(oam + 2)),
            bus.read(static_cast<std::uint16_t>(oam + 3))};
    }
    for (std::uint16_t i = 0; i < state_.view_sprites.size(); ++i) {
        const auto address = static_cast<std::uint16_t>(0x0220 + 4 * i);
        state_.view_sprites[i] = {bus.read(address),
            bus.read(static_cast<std::uint16_t>(address + 1)),
            bus.read(static_cast<std::uint16_t>(address + 2)),
            bus.read(static_cast<std::uint16_t>(address + 3))};
    }
    state_.object_page_header = bus.read(0x0300);
    state_.object_page_action_flags = bus.read(0x0309);
    state_.object_page_stage = bus.read(0x0308);
    state_.object_page_movement_flags = bus.read(0x030A);
    state_.page_hit = {bus.read(0x0303), bus.read(0x0304), bus.read(0x0305),
                       bus.read(0x030B), bus.read(0x030D), bus.read(0x030E),
                       bus.read(0x0306), bus.read(0x0307), bus.read(0x030C), bus.read(0x030F)};
    state_.active_object_count = bus.read(0x0301);
    state_.object_update_record = bus.read(0x0302);
    state_.object_update_word = static_cast<std::uint16_t>(
        bus.read(2) | (bus.read(3) << 8));
    state_.object_update_word_written = false;
    state_.object_remove_source = static_cast<std::uint16_t>(bus.read(4) | (bus.read(5) << 8));
    state_.object_remove_source_written = false;
    for (std::uint16_t i = 0; i < state_.objects.size(); ++i) {
        std::array<std::uint8_t, 16> bytes{};
        for (std::uint16_t j = 0; j < bytes.size(); ++j)
            bytes[j] = bus.read(static_cast<std::uint16_t>(0x0310 + 16 * i + j));
        const auto damage=state_.objects[i].enemy_damage;
        state_.objects[i] = MazeObjectRecord::decode(bytes);
        state_.objects[i].enemy_damage=damage;
    }
    state_.object_block_flags = bus.read(0x0071);
    state_.animation_busy = bus.read(0x006F);
    state_.attack_object_offset = bus.read(0x006B);
    state_.forward_path_selector = bus.read(0x009B);
    state_.movement_kind = bus.read(0x0072);
    for (std::uint16_t i = 0; i < state_.movement_history.size(); ++i)
        state_.movement_history[i] = bus.read(static_cast<std::uint16_t>(0x0073 + i));
    state_.redraw_requested = bus.read(0x007C);
    state_.movement_animation = bus.read(0x0084);
    state_.enemy_random_phase = bus.read(0x0085);
    state_.spawn_saved_cpu_x = bus.read(0x0086);
    state_.enemy_flash_step = bus.read(0x0088);
    state_.enemy_shake_step = bus.read(0x0089);
    state_.enemy_scroll_first = bus.read(0x00FD);
    state_.enemy_scroll_second = bus.read(0x00FC);
    state_.facing_transition_remaining = bus.read(0x008A);
    state_.health_alert_latch = bus.read(0x008B);
    state_.split_ppu_address_high = bus.read(0x0080);
    state_.interaction_flags = bus.read(0x0083);
    state_.interaction_kind = bus.read(0x0081);
    state_.interaction_index = bus.read(0x0082);
    state_.route_gate_a = bus.read(0x0508);
    state_.view_overlay_gate_0a = bus.read(0x050A);
    state_.route_gate_b = bus.read(0x050B);
    state_.route_gate_c = bus.read(0x050C);
    state_.ppu_upload_stub.call_opcode = bus.read(0x0520);
    state_.ppu_upload_stub.uploader = static_cast<std::uint16_t>(
        bus.read(0x0521) | (bus.read(0x0522) << 8));
    state_.ppu_upload_stub.stream = static_cast<std::uint16_t>(
        bus.read(0x0523) | (bus.read(0x0524) << 8));
    state_.ppu_upload_stub.return_opcode = bus.read(0x0525);
    for (std::uint16_t i = 0; i < state_.view_plan.size(); ++i)
        state_.view_plan[i] = bus.read(static_cast<std::uint16_t>(0x0510 + i));
    state_.object_cursor = static_cast<std::uint16_t>(
        bus.read(0x0000) | (bus.read(0x0001) << 8));
    state_.ppu_inline_return_address = static_cast<std::uint16_t>(
        bus.read(0x0005) | (bus.read(0x0006) << 8));
    state_.event_cell_list = static_cast<std::uint16_t>(
        bus.read(0x0060) | (bus.read(0x0061) << 8));
    state_.event_facing_list = static_cast<std::uint16_t>(
        bus.read(0x0062) | (bus.read(0x0063) << 8));
    state_.event_payload_list = static_cast<std::uint16_t>(
        bus.read(0x0064) | (bus.read(0x0065) << 8));
    state_.event_cell_key = bus.read(0x006A);
    state_.view_overlay_cursor = bus.read(0x006C);
    for (std::uint16_t i = 0; i < state_.view_bank_program.size(); ++i)
        state_.view_bank_program[i] = bus.read(i);
    state_.view_bank_program_written =
        state_.view_bank_program[2] == 0x20 &&
        state_.view_bank_program[3] == 0x98 &&
        state_.view_bank_program[4] == 0xC5 &&
        state_.view_bank_program[7] == 0x80 &&
        state_.view_bank_program[8] == 0x4C &&
        state_.view_bank_program[9] == 0x96 &&
        state_.view_bank_program[10] == 0xC5;
    state_.event_action = bus.read(0x007D);
    state_.view_offset_x = bus.read(0x007E);
    state_.view_offset_y = bus.read(0x007F);
    state_.indirect_handler = static_cast<std::uint16_t>(
        bus.read(0x006D) | (bus.read(0x006E) << 8));
}

void MazeRoomManager::export_legacy_state(BootBus& bus) const {
    // $90CF reads this shared program byte as its inherited random bias.
    bus.write(0x000A, state_.view_bank_program[10]);
    bus.write(0x0500, state_.frame_state);
    bus.write(0x0501, state_.selector);
    bus.write(0x0502, state_.stage);
    bus.write(0x0503, state_.setup_flag);
    bus.write(0x0504, state_.entry_work_04);
    bus.write(0x0518, state_.grid_x);
    bus.write(0x0519, state_.grid_y);
    bus.write(0x051A, state_.facing);
    bus.write(0x0514, static_cast<std::uint8_t>(state_.map_address));
    bus.write(0x0515, static_cast<std::uint8_t>(state_.map_address >> 8));
    bus.write(0x0516, state_.width);
    bus.write(0x0517, state_.height);
    bus.write(0x051F, state_.remaining_grenade_charges);
    bus.write(0x051B, state_.collected_ammo_pickups);
    bus.write(0x051D, state_.collected_health_pickups);
    bus.write(0x051C, state_.opponent_variant_a);
    bus.write(0x051E, state_.opponent_variant_b);
    bus.write(0x0509, state_.opponent_completion_a);
    bus.write(0x050D, state_.opponent_completion_b);
    bus.write(0x0000, state_.map_view.forward_step);
    bus.write(0x0001, state_.map_view.side_step);
    for (std::uint16_t i = 0; i < state_.map_view.field_selectors.size(); ++i)
        bus.write(static_cast<std::uint16_t>(0x008C + i),
                  state_.map_view.field_selectors[i]);
    for (std::uint16_t i = 0; i < state_.map_view.cell_bytes.size(); ++i)
        bus.write(static_cast<std::uint16_t>(0x008F + i),
                  state_.map_view.cell_bytes[i]);
    // $009B is also the navigation selector. That field owns its final
    // export value; near_fields[0] is synchronized when $9868 runs.
    for (std::uint16_t i = 1; i < state_.map_view.near_fields.size(); ++i)
        bus.write(static_cast<std::uint16_t>(0x009B + i),
                  state_.map_view.near_fields[i]);
    for (std::uint16_t i = 0; i < state_.map_view.far_fields.size(); ++i)
        bus.write(static_cast<std::uint16_t>(0x00A7 + i),
                  state_.map_view.far_fields[i]);
    bus.write(0x0087, state_.draw_palette_index);
    bus.write(0x0300, state_.object_page_header);
    bus.write(0x0309, state_.object_page_action_flags);
    bus.write(0x0308, state_.object_page_stage);
    bus.write(0x030A, state_.object_page_movement_flags);
    bus.write(0x0303, state_.page_hit.oam_offset);
    bus.write(0x0304, state_.page_hit.sprite_count);
    bus.write(0x0305, state_.page_hit.graphic_index);
    bus.write(0x030B, state_.page_hit.timer);
    bus.write(0x030D, state_.page_hit.recoil_step);
    bus.write(0x030E, state_.page_hit.remaining_hits);
    bus.write(0x0306, state_.page_hit.byte_06);
    bus.write(0x0307, state_.page_hit.byte_07);
    bus.write(0x030C, state_.page_hit.work_0c);
    bus.write(0x030F, state_.page_hit.packed_extent);
    bus.write(0x0301, state_.active_object_count);
    bus.write(0x0302, state_.object_update_record);
    for (std::uint16_t i = 0; i < state_.objects.size(); ++i) {
        const auto bytes = state_.objects[i].encode();
        for (std::uint16_t j = 0; j < bytes.size(); ++j)
            bus.write(static_cast<std::uint16_t>(0x0310 + 16 * i + j), bytes[j]);
    }
    for (std::uint16_t i = 0; i < state_.draw_work.size(); ++i)
        bus.write(static_cast<std::uint16_t>(0x0526 + i), state_.draw_work[i]);
    for (std::uint16_t i = 0; i < state_.ppu_work_stream.size(); ++i)
        bus.write(static_cast<std::uint16_t>(0x054A + i), state_.ppu_work_stream[i]);
    bus.write(0x058E, state_.tile_strip_countdown);
    bus.write(0x058F, state_.health_failure_countdown);
    for (std::uint16_t i = 0; i < state_.attack_setup_oam.size(); ++i)
        bus.write(static_cast<std::uint16_t>(0x0204 + i), state_.attack_setup_oam[i]);
    const auto mirror_sprite = [&bus](std::uint16_t base, const MazeSpriteRecord& sprite) {
        bus.write(base, sprite.y); bus.write(base+1, sprite.tile);
        bus.write(base+2, sprite.attributes); bus.write(base+3, sprite.x);
    };
    mirror_sprite(0x0200, state_.split_marker_sprite);
    mirror_sprite(0x020C, state_.auxiliary_sprite);
    for (std::uint16_t i = 0; i < state_.facing_marker_sprites.size(); ++i) {
        const std::uint16_t oam = static_cast<std::uint16_t>(0x0210 + 4 * i);
        const MazeSpriteRecord& sprite = state_.facing_marker_sprites[i];
        bus.write(oam, sprite.y);
        bus.write(static_cast<std::uint16_t>(oam + 1), sprite.tile);
        bus.write(static_cast<std::uint16_t>(oam + 2), sprite.attributes);
        bus.write(static_cast<std::uint16_t>(oam + 3), sprite.x);
    }
    for (std::uint16_t i = 0; i < state_.view_sprites.size(); ++i) {
        const auto address = static_cast<std::uint16_t>(0x0220 + 4 * i);
        const auto& sprite = state_.view_sprites[i];
        bus.write(address, sprite.y);
        bus.write(static_cast<std::uint16_t>(address + 1), sprite.tile);
        bus.write(static_cast<std::uint16_t>(address + 2), sprite.attributes);
        bus.write(static_cast<std::uint16_t>(address + 3), sprite.x);
    }
    bus.write(0x0071, state_.object_block_flags);
    bus.write(0x006F, state_.animation_busy);
    bus.write(0x006B, state_.attack_object_offset);
    bus.write(0x009B, state_.forward_path_selector);
    bus.write(0x0072, state_.movement_kind);
    for (std::uint16_t i = 0; i < state_.movement_history.size(); ++i)
        bus.write(static_cast<std::uint16_t>(0x0073 + i), state_.movement_history[i]);
    bus.write(0x007C, state_.redraw_requested);
    bus.write(0x0084, state_.movement_animation);
    bus.write(0x0085, state_.enemy_random_phase);
    bus.write(0x0086, state_.spawn_saved_cpu_x);
    bus.write(0x0088, state_.enemy_flash_step);
    bus.write(0x0089, state_.enemy_shake_step);
    bus.write(0x00FD, state_.enemy_scroll_first);
    bus.write(0x00FC, state_.enemy_scroll_second);
    bus.write(0x008A, state_.facing_transition_remaining);
    bus.write(0x008B, state_.health_alert_latch);
    bus.write(0x0080, state_.split_ppu_address_high);
    bus.write(0x0083, state_.interaction_flags);
    bus.write(0x0081, state_.interaction_kind);
    bus.write(0x0082, state_.interaction_index);
    bus.write(0x0508, state_.route_gate_a);
    bus.write(0x050A, state_.view_overlay_gate_0a);
    bus.write(0x050B, state_.route_gate_b);
    bus.write(0x050C, state_.route_gate_c);
    bus.write(0x0520, state_.ppu_upload_stub.call_opcode);
    bus.write(0x0521, static_cast<std::uint8_t>(state_.ppu_upload_stub.uploader));
    bus.write(0x0522, static_cast<std::uint8_t>(state_.ppu_upload_stub.uploader >> 8));
    bus.write(0x0523, static_cast<std::uint8_t>(state_.ppu_upload_stub.stream));
    bus.write(0x0524, static_cast<std::uint8_t>(state_.ppu_upload_stub.stream >> 8));
    bus.write(0x0525, state_.ppu_upload_stub.return_opcode);
    for (std::uint16_t i = 0; i < state_.view_plan.size(); ++i)
        bus.write(static_cast<std::uint16_t>(0x0510 + i), state_.view_plan[i]);
    bus.write(0x0060, static_cast<std::uint8_t>(state_.event_cell_list));
    bus.write(0x0061, static_cast<std::uint8_t>(state_.event_cell_list >> 8));
    bus.write(0x0062, static_cast<std::uint8_t>(state_.event_facing_list));
    bus.write(0x0063, static_cast<std::uint8_t>(state_.event_facing_list >> 8));
    bus.write(0x0064, static_cast<std::uint8_t>(state_.event_payload_list));
    bus.write(0x0065, static_cast<std::uint8_t>(state_.event_payload_list >> 8));
    bus.write(0x006A, state_.event_cell_key);
    bus.write(0x006C, state_.view_overlay_cursor);
    bus.write(0x007D, state_.event_action);
    bus.write(0x007E, state_.view_offset_x);
    bus.write(0x007F, state_.view_offset_y);
    bus.write(0x006D, static_cast<std::uint8_t>(state_.indirect_handler));
    bus.write(0x006E, static_cast<std::uint8_t>(state_.indirect_handler >> 8));
    if (state_.view_bank_program_written)
        for (std::uint16_t i = 0; i < state_.view_bank_program.size(); ++i)
            bus.write(i, state_.view_bank_program[i]);
    // $00/$01 are reused by the sampler's steps and object allocation.
    // The most recent bank-four routine owns their final value.
    bus.write(0x0000, static_cast<std::uint8_t>(state_.object_cursor));
    bus.write(0x0001, static_cast<std::uint8_t>(state_.object_cursor >> 8));
    if (state_.object_update_word_written) {
        bus.write(2, static_cast<std::uint8_t>(state_.object_update_word));
        bus.write(3, static_cast<std::uint8_t>(state_.object_update_word >> 8));
    }
    if (state_.object_remove_source_written)
        bus.write(4, static_cast<std::uint8_t>(state_.object_remove_source));
    bus.write(0x0005, static_cast<std::uint8_t>(state_.ppu_inline_return_address));
    bus.write(0x0006, static_cast<std::uint8_t>(state_.ppu_inline_return_address >> 8));
}

bool MazeRoomManager::select_frame_handler(BootBus& bus) {
    // $80B3 doubles $0500 and loads a word from $80C5. The pointer table
    // ends at $8106; larger indices read code bytes, so leave them to
    // the original dispatcher until those accidental entries are traced.
    if (state_.frame_state >= 33)
        return false;
    const std::uint16_t entry = static_cast<std::uint16_t>(
        0x80C5 + 2 * state_.frame_state);
    state_.indirect_handler = static_cast<std::uint16_t>(
        bus.read(entry) | (bus.read(static_cast<std::uint16_t>(entry + 1)) << 8));
    bus.write(0x006D, static_cast<std::uint8_t>(state_.indirect_handler));
    bus.write(0x006E, static_cast<std::uint8_t>(state_.indirect_handler >> 8));
    return true;
}

void MazeRoomManager::clear_entry_work(BootBus& bus, MazeEntryReset reset) {
    // These are original bulk clears, including unclassified padding. Keep
    // their RAM bridge here and refresh this owner's decoded fields after
    // the clear; do not reset unrelated room selectors or resource values.
    if (reset == MazeEntryReset::RoomAndNavigation)
        for (unsigned offset = 0x10; offset < 0x100; ++offset)
            bus.write(static_cast<std::uint16_t>(0x0500 + offset), 0);
    for (int offset = 0x7F; offset >= 0; --offset)
        bus.write(static_cast<std::uint16_t>(0x0060 + offset), 0);
    import_legacy_state(bus);
}

void MazeRoomManager::hide_all_sprites(BootBus& bus) {
    state_.split_marker_sprite.y = 0xF0;
    state_.attack_setup_oam[0] = state_.attack_setup_oam[4] = 0xF0;
    state_.auxiliary_sprite.y = 0xF0;
    for (auto& sprite : state_.facing_marker_sprites) sprite.y = 0xF0;
    for (auto& sprite : state_.view_sprites) sprite.y = 0xF0;
    for (unsigned slot = 0; slot < 64; ++slot)
        bus.write(static_cast<std::uint16_t>(0x0200 + 4*slot), 0xF0);
}

void MazeRoomManager::install_split_marker(BootBus& bus) {
    state_.split_marker_sprite = {0xBE,0xFE,0x20,0xD0};
    bus.write(0x0200, state_.split_marker_sprite.y);
    bus.write(0x0201, state_.split_marker_sprite.tile);
    bus.write(0x0202, state_.split_marker_sprite.attributes);
    bus.write(0x0203, state_.split_marker_sprite.x);
}

bool MazeRoomManager::supports_native_entry_frame(BootBus& bus) const {
    constexpr std::array<std::uint16_t,4> entries{0x8107,0x811D,0x8128,0x8112};
    if (state_.frame_state >= entries.size())
        return false;
    const auto word = [&bus](std::uint16_t address) {
        return static_cast<std::uint16_t>(bus.read(address) |
            (bus.read(static_cast<std::uint16_t>(address + 1)) << 8));
    };
    if (word(static_cast<std::uint16_t>(0x80C5 + 2*state_.frame_state)) != entries[state_.frame_state])
        return false;
    constexpr std::array<std::pair<std::uint16_t,std::uint16_t>,16> calls{{
        {0x8117,0x84F5}, {0x811A,0x8496}, {0x8122,0x84FF}, {0x8125,0x8496},
        {0x812D,0x84FF}, {0x8130,0x8496}, {0x84C3,0xC22C}, {0x84C8,0xC22C},
        {0x84CB,0x86D1}, {0x84CE,0x8473}, {0x84D1,0x8481}, {0x84D8,0xC554},
        {0x84DF,0xC56A}, {0x84E6,0xC580}, {0x84EB,0xC203}, {0x84F2,0xC196}
    }};
    for (const auto& call : calls) {
        const bool jump = call.first == 0x811A || call.first == 0x8125 ||
            call.first == 0x8130 || call.first == 0x84F2;
        if (bus.read(call.first) != (jump ? 0x4C : 0x20) ||
            word(static_cast<std::uint16_t>(call.first + 1)) != call.second)
            return false;
    }
    return true;
}

bool MazeRoomManager::advance_entry_frame(
    BootBus& bus, PhaseManager& phases, AudioSequenceManager& audio) {
    if (!supports_native_entry_frame(bus))
        return false;
    const auto entry = state_.frame_state;
    if (entry == 0) {
        state_.view_overlay_gate_0a = state_.route_gate_b = state_.route_gate_c = 0;
        bus.write(0x050A, 0); bus.write(0x050B, 0); bus.write(0x050C, 0);
    }
    state_.frame_state = entry == 1 ? 0x1C : entry == 2 ? 0x1E : 4;
    bus.write(0x0500, state_.frame_state);
    clear_entry_work(bus, entry == 0 || entry == 3 ?
        MazeEntryReset::RoomAndNavigation : MazeEntryReset::NavigationOnly);
    phases.enter_bank_four_handoff(bus);
    state_.object_page_header = 3;
    bus.write(0x0300, 3);
    state_.split_ppu_address_high = 0x23;
    bus.write(0x0080, 0x23);
    state_.enemy_scroll_first = state_.enemy_scroll_second = 0;
    bus.write(0x00FD, 0); bus.write(0x00FC, 0);
    state_.setup_flag = state_.entry_work_04 = 0;
    bus.write(0x0503, 0); bus.write(0x0504, 0);
    bus.write(0x4010, 0); bus.write(0x4011, 0);
    bus.write(0x4015, 0x0F); bus.write(0x4017, 0xC0);
    // Both clears finish with X=$FF. $C22C preserves it for each command.
    audio.queue_command(bus, 0, 0xFF);
    audio.queue_command(bus, 8, 0xFF);
    clear_view_objects(bus);
    hide_all_sprites(bus);
    install_split_marker(bus);
    bus.write(0x00F8, 0x1F); write_mmc1_control(bus, 0x1F);
    bus.write(0x00F9, 0x0C); write_mmc1_chr_bank_zero(bus, 0x0C);
    bus.write(0x00FA, 0x0B); write_mmc1_chr_bank_one(bus, 0x0B);
    set_ppu_mask(bus, 6);
    bus.write(0x00FF, 0x30);
    restore_ppu_scroll(bus);
    // Queue-count wrap can alias $06E0 itself; observe the resulting RAM
    // rather than retaining the intermediate INC value in the typed owner.
    audio.import_legacy_state(bus);
    return true;
}

bool MazeRoomManager::supports_native_frame_handler(BootBus& bus) const {
    std::uint16_t expected = 0;
    switch (state_.frame_state) {
    case 0x04: expected = 0x8133; break;
    case 0x07:
        expected = 0x8177;
        if (bus.read(0x817A) != 0x20 || bus.read(0x817B) != 0xC2 || bus.read(0x817C) != 0x95 ||
            bus.read(0x8185) != 0x4C || bus.read(0x8186) != 0xB7 || bus.read(0x8187) != 0x90)
            return false;
        break;
    case 0x09:
        expected = 0x81C1;
        if (bus.read(0x81C1) != 0xA9 || bus.read(0x81C2) != 0x45 ||
            bus.read(0x81C3) != 0x20 || bus.read(0x81C4) != 0x2C || bus.read(0x81C5) != 0xC2 ||
            bus.read(0x81C6) != 0x20 || bus.read(0x81C7) != 0xE8 || bus.read(0x81C8) != 0xAF ||
            bus.read(0x81C9) != 0x4C || bus.read(0x81CA) != 9 || bus.read(0x81CB) != 0x85)
            return false;
        break;
    case 0x0A:
        expected = 0x81CC;
        if (bus.read(0x81CF) != 0x20 || bus.read(0x81D0) != 0xBE || bus.read(0x81D1) != 0x90 ||
            bus.read(0x81E7) != 0x4C || bus.read(0x81E8) != 0x1B || bus.read(0x81E9) != 0x8D ||
            bus.read(0x81EF) != 0x20 || bus.read(0x81F0) != 0xC9 || bus.read(0x81F1) != 0x8B ||
            bus.read(0x81F2) != 0x4C || bus.read(0x81F3) != 0xFE || bus.read(0x81F4) != 0x82)
            return false;
        break;
    case 0x0C: expected = 0x8233; break;
    case 0x0E: expected = 0x8260; break;
    case 0x0F: expected = 0x8264; break;
    case 0x10: expected = 0x826D; break;
    case 0x11: expected = 0x8284; break;
    case 0x13: expected = 0x830E; break;
    case 0x15:
        expected = 0x8326;
        if (bus.read(0x8337) != 0x20 || bus.read(0x8338) != 0xC2 || bus.read(0x8339) != 0x95 ||
            bus.read(0x833A) != 0x4C || bus.read(0x833B) != 0xB7 || bus.read(0x833C) != 0x90)
            return false;
        break;
    case 0x16: expected = 0x833D; break;
    case 0x17: expected = 0x8361; break;
    case 0x19: expected = 0x838D; break;
    case 0x1A:
        expected = 0x8393;
        if (bus.read(0x8393) != 0x20 || bus.read(0x8394) != 0x18 || bus.read(0x8395) != 0x8C ||
            bus.read(0x8396) != 0x4C || bus.read(0x8397) != 0xFE || bus.read(0x8398) != 0x82 ||
            !supports_native_interaction_destination(bus))
            return false;
        break;
    case 0x1C: expected = 0x83B6; break;
    case 0x1F:
        expected = 0x841D;
        if (bus.read(0x8437) != 0x4C || bus.read(0x8438) != 0x2C ||
            bus.read(0x8439) != 0xC2)
            return false;
        break;
    case 0x20:
        expected = 0x8441;
        if (bus.read(0x8458) != 0x4C || bus.read(0x8459) != 0xBE ||
            bus.read(0x845A) != 0x90)
            return false;
        break;
    default: return false;
    }
    const std::uint16_t entry = static_cast<std::uint16_t>(
        0x80C5 + 2 * state_.frame_state);
    const std::uint16_t mapped = static_cast<std::uint16_t>(
        bus.read(entry) | (bus.read(static_cast<std::uint16_t>(entry + 1)) << 8));
    return mapped == expected;
}

bool MazeRoomManager::begin_health_failure(BootBus& bus, AudioSequenceManager& audio) {
    if (state_.frame_state != 0x1F || !supports_native_frame_handler(bus))
        return false;
    state_.frame_state = 0x20;
    bus.write(0x0500, state_.frame_state);
    state_.health_failure_countdown = 0x78;
    bus.write(0x058F, state_.health_failure_countdown);
    state_.stage = 5; // $9049 will upload palette work on the next interrupt.
    bus.write(0x0502, state_.stage);
    for (int index = 6; index >= 0; --index) {
        const auto value = bus.read(static_cast<std::uint16_t>(0x843A + index));
        state_.draw_work[4 + index] = value;
        bus.write(static_cast<std::uint16_t>(0x052A + index), value);
    }
    // The descending palette loop ends with X=$FF, not the frame-table X.
    audio.queue_command(bus, 0x45, 0xFF);
    return true;
}

bool MazeRoomManager::advance_health_failure(BootBus& bus, OpeningEngineManager& opening) {
    if (state_.frame_state != 0x20 || !supports_native_frame_handler(bus))
        return false;
    state_.health_failure_countdown = static_cast<std::uint8_t>(
        state_.health_failure_countdown - 1);
    bus.write(0x058F, state_.health_failure_countdown);
    if (state_.health_failure_countdown != 0)
        return true; // An incoming zero wraps to $FF and continues waiting.
    // LDY uses the full selector byte. Preserve adjacent-ROM lookups for
    // out-of-range values rather than clamping them to the eighteen rooms.
    const auto retry_room = bus.read(static_cast<std::uint16_t>(0x845C + state_.selector));
    opening.select_death_opening(bus, retry_room);
    state_.frame_state = 3; // $0500 now belongs to the bank-five engine.
    set_ppu_mask(bus, static_cast<std::uint8_t>(bus.read(0x00FE) & 0xE7));
    return true;
}

bool MazeRoomManager::advance_frame_state_07(BootBus& bus) {
    if (state_.frame_state != 7 || !supports_native_frame_handler(bus))
        return false;
    ++state_.frame_state;
    bus.write(0x0500, state_.frame_state);
    state_.stage = 5;
    bus.write(0x0502, 5);
    state_.redraw_requested = 0;
    bus.write(0x007C, 0);
    state_.facing_transition_remaining = 0x11;
    bus.write(0x008A, 0x11);
    set_ppu_mask(bus, static_cast<std::uint8_t>(bus.read(0x00FE) | 0x18));
    return true;
}

bool MazeRoomManager::advance_frame_state_09(BootBus& bus, AudioSequenceManager& audio) {
    if (state_.frame_state != 9 || !supports_native_frame_handler(bus))
        return false;
    audio.queue_command(bus, 0x45, 0x12); // X from $80B3's doubled frame index.
    std::uint8_t cpu_x = 0;
    prepare_view_palette_restore(bus, cpu_x); // Shared $AFE8, no enemy-specific state.
    state_.facing_transition_remaining = static_cast<std::uint8_t>(
        state_.facing_transition_remaining - 1);
    bus.write(0x008A, state_.facing_transition_remaining);
    const auto next_frame = [&] {
        ++state_.frame_state;
        bus.write(0x0500, state_.frame_state);
    };
    if (state_.facing_transition_remaining == 0) {
        next_frame();
        return true;
    }
    const auto delta = bus.read(static_cast<std::uint16_t>(0x8542 + state_.movement_kind));
    if (delta == 0) {
        next_frame();
        return true;
    }
    state_.event_cell_list = static_cast<std::uint16_t>(
        (state_.event_cell_list & 0xFF00) | delta);
    bus.write(0x0060, delta);
    for (int i = 3; i >= 0; --i) {
        auto& sprite = state_.facing_marker_sprites[static_cast<unsigned>(i)];
        auto x = static_cast<std::uint8_t>(sprite.x + delta);
        if (x == 0x2C || x == 0xAC)
            x = static_cast<std::uint8_t>(x ^ 0x80);
        sprite.x = x;
        bus.write(static_cast<std::uint16_t>(0x0213 + 4 * i), x);
    }
    update_facing_marker_visibility(bus);
    if ((state_.facing_marker_sprites[0].x & 0x1F) == 0x1C)
        next_frame();
    return true;
}

void MazeRoomManager::advance_health_alert(
    BootBus& bus, std::uint8_t health_low, AudioSequenceManager& audio) {
    const auto incoming_x = state_.health_alert_latch;
    if (health_low < 0x32) {
        if (incoming_x != 0)
            return;
        state_.health_alert_latch = 0x42;
        bus.write(0x008B, 0x42);
        audio.queue_command(bus, 0x42, incoming_x);
    } else if (incoming_x != 0) {
        state_.health_alert_latch = 0;
        bus.write(0x008B, 0);
        audio.queue_command(bus, 0x44, incoming_x);
    }
}

std::uint8_t MazeRoomManager::finish_interrupt_raster(BootBus& bus) {
    std::uint8_t cpu_x=0x10; // Audio's outgoing X if the split is disabled.
    if ((bus.read(0x00FE) & 0x18) == 0x18) {
        // $8059 captures A before the hit wait. Keep that address high
        // byte through all three writes, even if a scheduler advances time.
        const auto address_high = state_.split_ppu_address_high;
        bus.wait_for_sprite_zero_hit();
        bus.present_background_band({0,MazeDisplayLayout::compass_top,BackgroundSource::Scroll});
        bus.write(0x2005, 0);
        bus.read(0x2002);
        bus.write(0x2006, address_high);
        bus.write(0x2006, 0x20);
        bus.present_background_band({MazeDisplayLayout::compass_top,MazeDisplayLayout::lower_padding_top,
                                     BackgroundSource::VideoAddress});
        // $8075-$807D: Y is loaded only once. The later three passes
        // wrap zero through 256 iterations, rather than repeating $5A.
        bus.elapse_cpu_cycles(4309);
        bus.read(0x2002);
        bus.write(0x2006, address_high);
        bus.write(0x2006, 0xA0);
        bus.present_background_band({MazeDisplayLayout::lower_padding_top,MazeDisplayLayout::bottom_padding_top,
                                     BackgroundSource::VideoAddress});
        // $808A-$808D: LDX #$5A followed by one DEX/BNE loop.
        bus.elapse_cpu_cycles(451);
        cpu_x=bus.read(0x2002); // $808F LDX; the final $8098 LDA preserves X.
        bus.write(0x2006, address_high);
        bus.write(0x2006, 0xA0);
        bus.present_background_band({MazeDisplayLayout::bottom_padding_top,MazeDisplayLayout::image_bottom,
                                     BackgroundSource::VideoAddress});
    }
    bus.read(0x2002);
    set_ppu_control(bus, static_cast<std::uint8_t>(bus.read(0x00FF) | 0x80));
    return cpu_x;
}

bool MazeRoomManager::advance_frame_state_0a(BootBus& bus) {
    if (state_.frame_state != 0x0A || !supports_native_frame_handler(bus))
        return false;
    ++state_.frame_state;
    bus.write(0x0500, state_.frame_state);
    set_ppu_mask(bus, static_cast<std::uint8_t>(bus.read(0x00FE) & 0xE7));
    if (state_.selector == 0x0C && state_.grid_y == 2 && state_.facing == 1) {
        queue_room_event_route(bus, 0, 0x14, 0);
        bus.write(0x00FB, 0);
        bus.write(0x0014, 0);
        return true;
    }
    // $8D1B shifts the nine bytes backward, preserving the unread source.
    for (int i = 8; i >= 0; --i) {
        const auto value = i == 0 ? state_.movement_kind :
            state_.movement_history[static_cast<unsigned>(i - 1)];
        state_.movement_history[static_cast<unsigned>(i)] = value;
        bus.write(static_cast<std::uint16_t>(0x0073 + i), value);
    }
    return true;
}

bool MazeRoomManager::advance_frame_state_0e(BootBus& bus) {
    if (state_.frame_state != 0x0E)
        return false;
    state_.frame_state = static_cast<std::uint8_t>(state_.frame_state + 1);
    bus.write(0x0500, state_.frame_state);
    return true;
}

void MazeRoomManager::begin_object_update_frame(BootBus& bus) {
    state_.frame_state = static_cast<std::uint8_t>(state_.frame_state + 1);
    bus.write(0x0500, state_.frame_state);
}

bool MazeRoomManager::advance_frame_state_0f(BootBus& bus) {
    if (state_.frame_state != 0x0F)
        return false;
    // $8264 increments first. $95C2 sets the bank-four stage; the tail
    // at $90B7 ORs rendering bits into the existing PPUMASK shadow.
    state_.frame_state = static_cast<std::uint8_t>(state_.frame_state + 1);
    bus.write(0x0500, state_.frame_state);
    state_.stage = 5;
    bus.write(0x0502, state_.stage);
    set_ppu_mask(bus, static_cast<std::uint8_t>(bus.read(0x00FE) | 0x18));
    return true;
}

bool MazeRoomManager::advance_frame_and_disable_rendering(BootBus& bus) {
    switch (state_.frame_state) {
    case 0x04: case 0x0C: case 0x11: case 0x13:
    case 0x17: case 0x19: case 0x1C:
        break;
    default:
        return false;
    }
    // Each mapped entry is INC $0500; JMP $90BE. That tail masks both
    // rendering bits and jumps to the fixed-bank $C203 shadow/hardware write.
    state_.frame_state = static_cast<std::uint8_t>(state_.frame_state + 1);
    bus.write(0x0500, state_.frame_state);
    set_ppu_mask(bus, static_cast<std::uint8_t>(bus.read(0x00FE) & 0xE7));
    return true;
}

void MazeRoomManager::build_grenade_stream(BootBus& bus,
                                           std::uint8_t address_low) {
    // $9FD3 copies the eleven-byte command template backward, then fills
    // the two tile-row addresses. The caller decides whether to upload it.
    for (int i = 10; i >= 0; --i) {
        state_.ppu_work_stream[static_cast<std::size_t>(i)] = bus.read(
            static_cast<std::uint16_t>(0x9FEC + i));
        bus.write(static_cast<std::uint16_t>(0x054A + i),
                  state_.ppu_work_stream[static_cast<std::size_t>(i)]);
    }
    state_.ppu_work_stream[1] = address_low;
    bus.write(0x054B, address_low);
    state_.ppu_work_stream[6] = static_cast<std::uint8_t>(address_low + 0x20);
    bus.write(0x0550, state_.ppu_work_stream[6]);
}

void MazeRoomManager::prepare_grenade_display_slot(BootBus& bus) {
    // $9FBE masks the count in A but leaves $051F unchanged. Zero returns
    // before touching the command buffer or stage.
    const std::uint8_t slots = static_cast<std::uint8_t>(
        state_.remaining_grenade_charges & 0x03);
    if (slots == 0)
        return;

    // $9FE9 has three low PPU-address bytes: $42, $44, $46.
    build_grenade_stream(bus, bus.read(static_cast<std::uint16_t>(
        0x9FE9 + slots - 1)));
    state_.stage = 1;
    bus.write(0x0502, 1);
}

bool MazeRoomManager::draw_grenade_charge_icons(BootBus& bus) {
    // Unlike $9FBE, $9F94 stores the masked count back to $051F, even
    // when zero. It draws occupied slots from right to left.
    state_.remaining_grenade_charges = static_cast<std::uint8_t>(
        state_.remaining_grenade_charges & 0x03);
    bus.write(0x051F, state_.remaining_grenade_charges);
    for (std::uint8_t slot = state_.remaining_grenade_charges;
         slot != 0; --slot) {
        const std::uint8_t address_low = static_cast<std::uint8_t>(
            0x40 + 2 * slot); // $9FA6/$9FAE/$9FB6 immediates
        build_grenade_stream(bus, address_low);
        // $9074's inline word at $9077 points to the RAM command at $054A.
        if (!upload_view_stream(bus, 0x9077)) return false;
    }
    if (state_.remaining_grenade_charges != 0) {
        state_.object_cursor = static_cast<std::uint16_t>(
            bus.read(0x0000) | (bus.read(0x0001) << 8));
        state_.ppu_inline_return_address = static_cast<std::uint16_t>(
            bus.read(0x0005) | (bus.read(0x0006) << 8));
    }
    return true;
}

bool MazeRoomManager::upload_view_overlays(BootBus& bus) {
    // $A01B tests four independent flags in descending RAM-address order.
    // Each helper only changes the inline pointer at $0523/$0524 before
    // calling the $0520 RAM stub (JSR $C100; pointer; RTS).
    const std::array<std::pair<std::uint8_t, std::uint16_t>, 4> overlays{{
        {state_.route_gate_c, 0xA04D},
        {state_.route_gate_b, 0xA068},
        {state_.view_overlay_gate_0a, 0xA083},
        {state_.route_gate_a, 0xA09E}
    }};
    bool any_enabled = false;
    for (const auto& overlay : overlays)
        any_enabled = any_enabled || overlay.first != 0;
    if (!any_enabled)
        return true;
    const auto& stub = state_.ppu_upload_stub;
    if (stub.call_opcode != 0x20 || stub.uploader != 0xC100 ||
        stub.return_opcode != 0x60)
        return false;

    std::array<std::uint16_t, 4> streams{};
    for (std::size_t i = 0; i < overlays.size(); ++i) {
        if (overlays[i].first == 0)
            continue;
        const std::uint16_t helper = overlays[i].second;
        // Each $A04D/$A068/$A083/$A09E helper is two immediate loads,
        // two absolute stores to the inline pointer, then RTS.
        if (bus.read(helper) != 0xA9 ||
            bus.read(static_cast<std::uint16_t>(helper + 2)) != 0x8D ||
            bus.read(static_cast<std::uint16_t>(helper + 3)) != 0x23 ||
            bus.read(static_cast<std::uint16_t>(helper + 4)) != 0x05 ||
            bus.read(static_cast<std::uint16_t>(helper + 5)) != 0xA9 ||
            bus.read(static_cast<std::uint16_t>(helper + 7)) != 0x8D ||
            bus.read(static_cast<std::uint16_t>(helper + 8)) != 0x24 ||
            bus.read(static_cast<std::uint16_t>(helper + 9)) != 0x05 ||
            bus.read(static_cast<std::uint16_t>(helper + 10)) != 0x60)
            return false;
        streams[i] = static_cast<std::uint16_t>(
            bus.read(static_cast<std::uint16_t>(helper + 1)) |
            (bus.read(static_cast<std::uint16_t>(helper + 6)) << 8));
    }

    for (std::size_t i = 0; i < overlays.size(); ++i) {
        if (overlays[i].first == 0)
            continue;
        state_.ppu_upload_stub.stream = streams[i];
        bus.write(0x0523, static_cast<std::uint8_t>(streams[i]));
        bus.write(0x0524, static_cast<std::uint8_t>(streams[i] >> 8));
        if (!upload_view_stream(bus, 0x0523)) return false;
    }
    state_.object_cursor = static_cast<std::uint16_t>(
        bus.read(0x0000) | (bus.read(0x0001) << 8));
    state_.ppu_inline_return_address = static_cast<std::uint16_t>(
        bus.read(0x0005) | (bus.read(0x0006) << 8));
    return true;
}

void MazeRoomManager::append_view_object(BootBus& bus, std::uint8_t type) {
    // $8FAB increments the eight-bit count, shifts it left four times,
    // and uses page $03. A count divisible by 16 aliases the page header.
    state_.active_object_count = static_cast<std::uint8_t>(
        state_.active_object_count + 1);
    bus.write(0x0301, state_.active_object_count);
    const std::uint8_t offset = static_cast<std::uint8_t>(
        state_.active_object_count << 4);
    state_.object_cursor = static_cast<std::uint16_t>(0x0300 | offset);
    bus.write(0x0000, offset);
    bus.write(0x0001, 0x03);
    if (offset == 0)
        state_.object_page_header = type;
    else {
        auto& object=state_.objects[(offset >> 4)-1];object.type=type;object.enemy_damage={};
    }
    bus.write(state_.object_cursor, type);
}

bool MazeRoomManager::show_interaction_graphic(BootBus& bus,
                                                bool alternate) {
    // $A114 and $A144 each call $C100 with an inline ROM stream pointer,
    // then $8FAB and a one-byte object-type store at the allocated record.
    if (!upload_view_stream(bus, alternate ? 0xA147 : 0xA117)) return false;
    state_.ppu_inline_return_address = static_cast<std::uint16_t>(
        bus.read(0x0005) | (bus.read(0x0006) << 8));
    append_view_object(bus, alternate ? 0xD5 : 0xD4);
    return true;
}

bool MazeRoomManager::copy_view_nametable_strips(BootBus& bus) {
    // $9024's JSR $C100 is followed by the inline pointer $054A. Check
    // those two ROM bytes before touching the PPU or the work buffer.
    if (bus.read(0x9027) != 0x4A || bus.read(0x9028) != 0x05)
        return false;
    state_.painted_breach.reset();

    // $9006 clears base-nametable-select bit 1 in the control shadow.
    set_ppu_control(bus, static_cast<std::uint8_t>(bus.read(0x00FF) & 0xFD));
    state_.ppu_work_stream[0] = 0x28;
    state_.ppu_work_stream[1] = 0;
    state_.ppu_work_stream[2] = 0; // literal count 0 means 64 in $C100
    state_.tile_strip_countdown = 16;
    bus.write(0x054A, 0x28);
    bus.write(0x058E, 16);
    bus.write(0x054B, 0);
    bus.write(0x054C, 0);

    while (state_.tile_strip_countdown != 0) {
        // $8FCD writes PPUCTRL directly, without changing its RAM shadow.
        // The discarded first read accounts for the $2007 read buffer.
        bus.write(0x2000, 0);
        bus.read(0x2002);
        bus.write(0x2006, static_cast<std::uint8_t>(
            state_.ppu_work_stream[0] & 0x23));
        bus.write(0x2006, state_.ppu_work_stream[1]);
        bus.read(0x2007);
        for (std::uint8_t i = 0; i < 64; ++i) {
            const std::uint8_t tile = bus.read(0x2007);
            state_.ppu_work_stream[3 + i] = tile;
            bus.write(static_cast<std::uint16_t>(0x054D + i), tile);
        }
        state_.ppu_work_stream[67] = 0xFF;
        bus.write(0x058D, 0xFF);
        if (!upload_view_stream(bus, 0x9027, &state_.view_audio_cpu_x)) return false;
        state_.ppu_inline_return_address = 0x9026;

        // $9029-$9039 add $40 to the low address with carry into high.
        const std::uint16_t next = static_cast<std::uint16_t>(
            (state_.ppu_work_stream[0] << 8) | state_.ppu_work_stream[1]) + 0x40;
        state_.ppu_work_stream[0] = static_cast<std::uint8_t>(next >> 8);
        state_.ppu_work_stream[1] = static_cast<std::uint8_t>(next);
        bus.write(0x054B, state_.ppu_work_stream[1]);
        bus.write(0x054A, state_.ppu_work_stream[0]);
        --state_.tile_strip_countdown;
        bus.write(0x058E, state_.tile_strip_countdown);
    }
    return true;
}

bool MazeRoomManager::supports_native_view_builder(BootBus& bus) const {
    // $9963 is four JSRs followed by two calls to fixed-bank $C0E6.
    constexpr std::array<std::uint16_t, 6> targets{
        0x9975, 0x9A2C, 0x9A73, 0x9F2F, 0xC0E6, 0xC0E6};
    for (std::size_t i = 0; i < targets.size(); ++i) {
        const std::uint16_t address = static_cast<std::uint16_t>(
            0x9963 + 3 * i);
        const std::uint8_t opcode = i == 5 ? 0x4C : 0x20;
        if (bus.read(address) != opcode ||
            bus.read(static_cast<std::uint16_t>(address + 1)) !=
                static_cast<std::uint8_t>(targets[i]) ||
            bus.read(static_cast<std::uint16_t>(address + 2)) !=
                static_cast<std::uint8_t>(targets[i] >> 8))
            return false;
    }
    // The owned composition validates each plan/stream in its actual pass.
    // Checked callers still prove the complete dependent graphics prefix.
    if(bus.execution_contract()==ExecutionContract::ExclusiveUpdate)return true;
    if (!supports_view_background_template(bus)) return false;

    // $9A2C precedes $9A73 and changes shared zero-page pointer scratch.
    // A remapped field index can consume those bytes, so preview that prefix
    // before validating the live field pass.
    return supports_decorated_map_field_graphics(bus);
}

bool MazeRoomManager::supports_native_view_frame(BootBus& bus) const {
    if (state_.frame_state != 0x12 || !redraw_builds_view(bus) ||
        state_.selector >= 18 || bus.read(0xC34D) != 0x20 ||
        bus.read(0x9027) != 0x4A || bus.read(0x9028) != 0x05)
        return false;
    // $828A selects the $82B4 branch when $007C=2. Verify its dispatch
    // word and all eleven calls before making the first palette write.
    if (bus.read(0x80E9) != 0x8A || bus.read(0x80EA) != 0x82 ||
        bus.read(0x82B4) != 0xA9 || bus.read(0x82B5) != 0x06)
        return false;
    constexpr std::array<std::pair<std::uint16_t, std::uint16_t>, 11> calls{{
        {0x82B9, 0xC24E}, {0x82BC, 0x846E}, {0x82D1, 0x8546},
        {0x82D4, 0x9868}, {0x82D7, 0x9963}, {0x82DA, 0x9F94},
        {0x82DD, 0xA01B}, {0x82E0, 0xA0D9}, {0x82E3, 0x9006},
        {0x82E6, 0x8AD3}, {0x82EB, 0xC22C}
    }};
    for (const auto& call : calls)
        if (bus.read(call.first) != (call.first == 0x82EB ? 0x4C : 0x20) ||
            bus.read(static_cast<std::uint16_t>(call.first + 1)) !=
                static_cast<std::uint8_t>(call.second) ||
            bus.read(static_cast<std::uint16_t>(call.first + 2)) !=
                static_cast<std::uint8_t>(call.second >> 8))
            return false;

    if(bus.execution_contract()==ExecutionContract::ExclusiveUpdate)return state_.facing<4;
    detail::MazePreviewBus preview_bus(bus);
    MazeRoomManager preview = *this;
    preview.state_.grid_x = static_cast<std::uint8_t>(
        preview.state_.grid_x + preview.state_.view_offset_x);
    preview.state_.grid_y = static_cast<std::uint8_t>(
        preview.state_.grid_y + preview.state_.view_offset_y);
    if (preview.state_.facing >= 4)
        return false;
    if (!preview.sample_map_view(preview_bus)) return false;
    if (!preview.supports_native_view_builder(preview_bus))
        return false;
    if (!preview.draw_grenade_charge_icons(preview_bus)) return false;
    if (!preview.upload_view_overlays(preview_bus) ||
        !preview.update_view_interaction(preview_bus) ||
        !preview.spawn_object_for_view(preview_bus))
        return false;
    return true;
}

void MazeRoomManager::install_ppu_upload_stub(BootBus& bus) {
    // $909E copies the executable six-byte template backward. Decode its
    // final value into typed fields without reordering the bus operations.
    std::array<std::uint8_t,6> bytes{};
    for (int i = 5; i >= 0; --i) {
        bytes[static_cast<unsigned>(i)] = bus.read(static_cast<std::uint16_t>(0x9074 + i));
        bus.write(static_cast<std::uint16_t>(0x0520 + i), bytes[static_cast<unsigned>(i)]);
    }
    state_.ppu_upload_stub = {bytes[0],
        static_cast<std::uint16_t>(bytes[1] | (bytes[2] << 8)),
        static_cast<std::uint16_t>(bytes[3] | (bytes[4] << 8)), bytes[5]};
}

void MazeRoomManager::begin_initial_view_frame(BootBus& bus) {
    ++state_.frame_state;
    bus.write(0x0500, state_.frame_state);
    clear_palette(bus);
    clear_view_sprites(bus);
    state_.remaining_grenade_charges = 3;
    bus.write(0x051F, 3);
    install_ppu_upload_stub(bus);
    initialize_room(bus); // The complete-frame preflight verified the selector.
    draw_facing_marker(bus);
}

bool MazeRoomManager::supports_native_initial_view_frame(BootBus& bus) const {
    const auto word = [&bus](std::uint16_t address) {
        return static_cast<std::uint16_t>(bus.read(address) |
            (bus.read(static_cast<std::uint16_t>(address + 1)) << 8));
    };
    if (state_.frame_state != 5 || state_.selector >= 18 ||
        word(0x80CF) != 0x8139 || bus.read(0x8139) != 0xEE || word(0x813A) != 0x0500 ||
        bus.read(0xC34D) != 0x20 || word(0x9027) != 0x054A)
        return false;
    constexpr std::array<std::pair<std::uint16_t,std::uint16_t>,12> calls{{
        {0x813C,0xC24E}, {0x813F,0x846E}, {0x8147,0x909E},
        {0x814A,0x915B}, {0x814D,0x8546}, {0x8150,0x9868},
        {0x8153,0x9963}, {0x8156,0x9F94}, {0x8159,0xA01B},
        {0x815C,0xA0D9}, {0x815F,0x9006}, {0x8162,0xC196}
    }};
    for (const auto& call : calls)
        if (bus.read(call.first) != (call.first == 0x8162 ? 0x4C : 0x20) ||
            word(static_cast<std::uint16_t>(call.first + 1)) != call.second)
            return false;
    constexpr std::array<std::uint8_t,6> uploader{0x20,0,0xC1,0x4A,5,0x60};
    for (unsigned i = 0; i < uploader.size(); ++i)
        if (bus.read(static_cast<std::uint16_t>(0x9074 + i)) != uploader[i])
            return false;
    if(bus.execution_contract()==ExecutionContract::ExclusiveUpdate)return true;
    detail::MazePreviewBus preview_bus(bus);
    auto preview = *this;
    preview.begin_initial_view_frame(preview_bus);
    if (preview.state_.facing >= 4)
        return false;
    if (!preview.sample_map_view(preview_bus)) return false;
    if (!preview.supports_native_view_builder(preview_bus))
        return false;
    if (!preview.draw_grenade_charge_icons(preview_bus)) return false;
    return preview.upload_view_overlays(preview_bus) &&
           preview.update_view_interaction(preview_bus);
}

bool MazeRoomManager::supports_native_turn_view_frame(BootBus& bus) const {
    if (state_.frame_state != 0x0B || state_.selector >= 18 ||
        state_.facing >= 4 ||
        bus.read(0x80DB) != 0xF5 || bus.read(0x80DC) != 0x81 ||
        bus.read(0x81F5) != 0xA9 || bus.read(0x81F6) != 6 ||
        bus.read(0xC34D) != 0x20 ||
        bus.read(0x9027) != 0x4A || bus.read(0x9028) != 5)
        return false;
    constexpr std::array<std::pair<std::uint16_t, std::uint16_t>, 13> calls{{
        {0x81FA,0xC24E}, {0x81FD,0x846E}, {0x8200,0x9589},
        {0x8215,0x8B2D}, {0x8218,0x8546}, {0x821B,0x9868},
        {0x821E,0x9963}, {0x8221,0x9F94}, {0x8224,0xA01B},
        {0x8227,0xA0D9}, {0x822A,0x9006}, {0x822D,0xC196},
        {0x8230,0x8AD3}
    }};
    for (const auto& call : calls)
        if (bus.read(call.first) != (call.first == 0x8230 ? 0x4C : 0x20) ||
            bus.read(static_cast<std::uint16_t>(call.first + 1)) !=
                static_cast<std::uint8_t>(call.second) ||
            bus.read(static_cast<std::uint16_t>(call.first + 2)) !=
                static_cast<std::uint8_t>(call.second >> 8))
            return false;
    if(bus.execution_contract()==ExecutionContract::ExclusiveUpdate)return true;
    detail::MazePreviewBus preview_bus(bus);
    auto preview = *this;
    preview.begin_turn_view_frame(preview_bus);
    if (!preview.sample_map_view(preview_bus)) return false;
    if (!preview.supports_native_view_builder(preview_bus))
        return false;
    if (!preview.draw_grenade_charge_icons(preview_bus)) return false;
    return preview.upload_view_overlays(preview_bus) &&
           preview.update_view_interaction(preview_bus) &&
           preview.spawn_object_for_view(preview_bus);
}

void MazeRoomManager::begin_turn_view_frame(BootBus& bus) {
    // $81F5 differs from the offset redraw at $82B4: coordinates stay
    // fixed, palette packets are rebuilt, and surviving objects are remapped.
    state_.frame_state = 6;
    bus.write(0x0500, 6);
    clear_palette(bus);
    clear_view_sprites(bus);
    initialize_view_palette(bus);
    bus.write(0x00FF, static_cast<std::uint8_t>(bus.read(0x00FF) & 0xFC));
    state_.redraw_requested = 0;
    bus.write(0x007C, 0);
    state_.enemy_scroll_first = 0;
    state_.enemy_scroll_second = 0;
    bus.write(0x00FD, 0);
    bus.write(0x00FC, 0);
    state_.enemy_flash_step = 0;
    state_.enemy_shake_step = 0;
    bus.write(0x0088, 0);
    bus.write(0x0089, 0);
    reorient_view_objects(bus); // Native byte cursor includes wrapped header aliases.
    draw_facing_marker(bus);
}

void MazeRoomManager::begin_view_frame(BootBus& bus) {
    state_.frame_state = 6;
    bus.write(0x0500, 6);
    clear_palette(bus);
    clear_view_sprites(bus);
    state_.grid_x = static_cast<std::uint8_t>(
        state_.grid_x + state_.view_offset_x);
    state_.grid_y = static_cast<std::uint8_t>(
        state_.grid_y + state_.view_offset_y);
    bus.write(0x0518, state_.grid_x);
    bus.write(0x0519, state_.grid_y);
    draw_facing_marker(bus);
}

bool MazeRoomManager::upload_view_decoration_stream(BootBus& bus) {
    // $9A2C calls $C100; its inline word at $9A2F points to $9A32.
    // The parser leaves the stream cursor in $00/$01 and the JSR return
    // address in $05/$06, both shared with subsequent maze drawing code.
    if (!upload_view_stream(bus, 0x9A2F)) return false;
    state_.object_cursor = static_cast<std::uint16_t>(
        bus.read(0x0000) | (bus.read(0x0001) << 8));
    state_.ppu_inline_return_address = static_cast<std::uint16_t>(
        bus.read(0x0005) | (bus.read(0x0006) << 8));
    return true;
}

bool MazeRoomManager::upload_view_edge_details(BootBus& bus) {
    // $9F2F chooses up to four fixed PPU streams from the sampled fields.
    // Each inline address is the word immediately after a JSR $C100.
    const auto& near = state_.map_view.near_fields;
    const auto& far = state_.map_view.far_fields;
    if (near[0] == 0) {
        if (far[0] == 0 && near[4] == 0 && near[5] != 0)
            if (!upload_view_stream(bus, 0x9F42)) return false;
        if (far[4] == 0 && near[8] == 0 && near[9] != 0)
            if (!upload_view_stream(bus, 0x9F53)) return false;
        if (near[1] == 0) {
            if (far[1] == 0 && near[5] == 0 && near[6] != 0)
                if (!upload_view_stream(bus, 0x9F68)) return false;
            if (far[5] == 0 && near[9] == 0 && near[10] != 0)
                if (!upload_view_stream(bus, 0x9F79)) return false;
        }
    }

    // $9F7B is RTS. $9F7C is a separate entry, not a fall-through tail.
    state_.object_cursor = static_cast<std::uint16_t>(
        bus.read(0) | (bus.read(1) << 8));
    state_.ppu_inline_return_address = static_cast<std::uint16_t>(
        bus.read(5) | (bus.read(6) << 8));
    return true;
}

bool MazeRoomManager::supports_native_common_graphics(BootBus& bus) const {
    constexpr std::array<std::uint8_t, 11> bank_stub{
        0xA9,0x05,0x20,0x98,0xC5,0x20,0x0A,0x80,0x4C,0x96,0xC5};
    for (unsigned i = 0; i < bank_stub.size(); ++i)
        if (bus.read(static_cast<std::uint16_t>(0x9F89 + i)) != bank_stub[i])
            return false;
    return bus.read(0x9F7B) == 0x60 && bus.read(0x9F7C) == 0xA2 &&
           bus.read(0x9F7D) == 0x0A;
}

bool MazeRoomManager::upload_view_common_graphics(BootBus& bus) {
    begin_view_resource_program(bus, 0x9F89);
    if (!upload_view_stream(bus, 0xBD83)) return false; // Bank five $BD98.
    // $BD91 returns from the north/east branch before $BD92.
    if (!upload_view_stream(bus, (state_.facing & 2) == 0 ? 0xBD8F : 0xBD95)) return false;
    finish_view_resource_program(bus);
    return true;
}

void MazeRoomManager::begin_view_resource_program(BootBus& bus, std::uint16_t source) {
    // $9F7C/$A15F copy a RAM call program before mapping bank five.
    for (int index = 10; index >= 0; --index) {
        const std::uint8_t opcode = bus.read(static_cast<std::uint16_t>(
            source + index));
        state_.view_bank_program[static_cast<std::size_t>(index)] = opcode;
        bus.write(static_cast<std::uint16_t>(index), opcode);
    }
    state_.view_bank_program_written = true;
    state_.object_update_word_written = false; // RAM call program now owns $02/$03.
    state_.object_remove_source_written = false;
    write_mmc1_prg_bank(bus, 5);
}

void MazeRoomManager::finish_view_resource_program(BootBus& bus) {
    write_mmc1_prg_bank(bus, bus.read(0x00FB));
    state_.object_cursor = static_cast<std::uint16_t>(
        bus.read(0x0000) | (bus.read(0x0001) << 8));
    state_.ppu_inline_return_address = static_cast<std::uint16_t>(
        bus.read(0x0005) | (bus.read(0x0006) << 8));
    state_.view_bank_program[0] = static_cast<std::uint8_t>(state_.object_cursor);
    state_.view_bank_program[1] = static_cast<std::uint8_t>(state_.object_cursor >> 8);
    state_.view_bank_program[5] = static_cast<std::uint8_t>(
        state_.ppu_inline_return_address);
    state_.view_bank_program[6] = static_cast<std::uint8_t>(
        state_.ppu_inline_return_address >> 8);
}

bool MazeRoomManager::supports_native_interaction_graphics(BootBus& bus) const {
    constexpr std::array<std::uint8_t,11> program{
        0xA9,5,0x20,0x98,0xC5,0x20,0x0D,0x80,0x4C,0x96,0xC5};
    for (unsigned i = 0; i < program.size(); ++i)
        if (bus.read(static_cast<std::uint16_t>(0xA16C+i)) != program[i])
            return false;
    return bus.read(0xA15F) == 0xA2 && bus.read(0xA160) == 0x0A;
}

bool MazeRoomManager::upload_view_interaction_graphics(BootBus& bus) {
    begin_view_resource_program(bus, 0xA16C);
    // Bank-five $BDF9 only changes the shadow before choosing its layout.
    bus.write(0x00FF, static_cast<std::uint8_t>(bus.read(0x00FF) | 2));
    if (state_.interaction_kind == 1) {
        copy_sprite_records_reverse(bus, state_.facing_marker_sprites, 0x0210, 0xBE42, 2);
        state_.facing_marker_sprites[2].y = state_.facing_marker_sprites[3].y = 0xF0;
        bus.write(0x0218, 0xF0); bus.write(0x021C, 0xF0);
        copy_sprite_records_reverse(bus, state_.view_sprites, 0x0220, 0xBE5A, 22);
        if (!upload_view_stream(bus, 0xBF2D)) return false;
    } else if (state_.interaction_kind == 2) {
        copy_sprite_records_reverse(bus, state_.facing_marker_sprites, 0x0210, 0xBE4A, 4);
        copy_sprite_records_reverse(bus, state_.view_sprites, 0x0220, 0xBEB2, 30);
        if (!upload_view_stream(bus, 0xBF2D)) return false;
    }
    finish_view_resource_program(bus);
    return true;
}

bool MazeRoomManager::supports_native_frame_14(BootBus& bus) const {
    const auto word = [&bus](std::uint16_t address) {
        return static_cast<std::uint16_t>(bus.read(address) |
            (bus.read(static_cast<std::uint16_t>(address+1)) << 8));
    };
    if (state_.frame_state != 0x14 || word(0x80ED) != 0x8314 ||
        bus.read(0x8314) != 0xEE || word(0x8315) != 0x0500 ||
        bus.read(0xC34D) != 0x20 || !supports_native_interaction_graphics(bus))
        return false;
    constexpr std::array<std::pair<std::uint16_t,std::uint16_t>,5> calls{{
        {0x8317,0xC24E}, {0x831A,0x846E}, {0x831D,0xA15F},
        {0x8320,0xC196}, {0x8323,0x86D1}
    }};
    for (const auto& call : calls)
        if (bus.read(call.first) != (call.first == 0x8323 ? 0x4C : 0x20) ||
            word(static_cast<std::uint16_t>(call.first+1)) != call.second)
            return false;
    return true;
}

bool MazeRoomManager::begin_frame_state_14(BootBus& bus) {
    ++state_.frame_state;
    bus.write(0x0500, state_.frame_state);
    clear_palette(bus);
    clear_view_sprites(bus);
    if (!upload_view_interaction_graphics(bus)) return false;
    return true;
}

bool MazeRoomManager::advance_frame_state_15(BootBus& bus) {
    if (state_.frame_state != 0x15 || !supports_native_frame_handler(bus))
        return false;
    ++state_.frame_state;
    bus.write(0x0500, state_.frame_state);
    const auto color = state_.draw_work[8]; // $052E
    state_.draw_work[4] = state_.interaction_kind == 1 ?
        static_cast<std::uint8_t>(color & 0x0F) : color;
    bus.write(0x052A, state_.draw_work[4]);
    state_.stage = 5;
    bus.write(0x0502, 5);
    set_ppu_mask(bus, static_cast<std::uint8_t>(bus.read(0x00FE) | 0x18));
    return true;
}

bool MazeRoomManager::supports_native_interaction_destination(BootBus& bus) const {
    if(bus.maze_scenario())return scenario_destination(bus)!=nullptr;
    if(const auto* catalog=bus.maze_transitions())return catalog->interaction(state_.interaction_index)!=nullptr;
    const unsigned index = state_.interaction_index & 0x7F; // ASL wraps before indexing.
    const auto expected=MazeTransitionCatalog::stock_interaction(index);
    if(!expected)return false;
    const auto address = static_cast<std::uint16_t>(0x8C2F + 2*index);
    const auto target = static_cast<std::uint16_t>(bus.read(address) | (bus.read(address+1) << 8));
    return target == expected->compatibility_handler &&
        bus.read(0x8C18) == 0x20 && bus.read(0x8C19) == 0x1E && bus.read(0x8C1A) == 0x8C &&
        bus.read(0x8C1B) == 0x4C && bus.read(0x8C1C) == 0x7E && bus.read(0x8C1D) == 0x91;
}

bool MazeRoomManager::apply_interaction_destination(BootBus& bus) {
    if(bus.maze_scenario())return apply_scenario_arrival(bus);
    if (!supports_native_interaction_destination(bus))
        return false;
    const auto fallback=MazeTransitionCatalog::stock_interaction(state_.interaction_index&0x7f);
    const auto* catalog=bus.maze_transitions();
    const auto& decision=catalog ? *catalog->interaction(state_.interaction_index) : *fallback;
    const auto& transition=decision.transition;
    const auto arrival=transition.arrive(state_.selector,{state_.grid_x,state_.grid_y,static_cast<MazeFacing>(state_.facing)});
    state_.indirect_handler = decision.compatibility_handler;
    bus.write(0x006D, static_cast<std::uint8_t>(state_.indirect_handler));
    bus.write(0x006E, static_cast<std::uint8_t>(state_.indirect_handler >> 8));
    if(transition.x.changes()){state_.grid_x=arrival.pose.x;bus.write(0x0518,state_.grid_x);}
    if(transition.y.changes()){state_.grid_y=arrival.pose.y;bus.write(0x0519,state_.grid_y);}
    for(unsigned step=0;step<transition.room_steps;++step) {
        state_.selector=transition.room.apply(state_.selector);bus.write(0x0501,state_.selector);
    }
    if(transition.reverse_facing){state_.facing=static_cast<std::uint8_t>(arrival.pose.facing);bus.write(0x051a,state_.facing);}
    if(transition.campaign_room)queue_room_event_route(bus,0,*transition.campaign_room,0);
    return true;
}

bool MazeRoomManager::update_interaction_destination(BootBus& bus) {
    if (!apply_interaction_destination(bus))
        return false;
    reload_room_descriptor(bus);
    return true;
}

bool MazeRoomManager::supports_native_frame_18(BootBus& bus) const {
    const auto word = [&bus](std::uint16_t address) {
        return static_cast<std::uint16_t>(bus.read(address) | (bus.read(address+1) << 8));
    };
    if (state_.frame_state != 0x18 || word(0x80F5) != 0x8367 ||
        bus.read(0x8367) != 0xA9 || bus.read(0x8368) != 6 ||
        bus.read(0xC34D) != 0x20 || word(0x9027) != 0x054A ||
        !supports_native_interaction_destination(bus))
        return false;
    constexpr std::array<std::pair<std::uint16_t,std::uint16_t>,11> calls{{
        {0x836C,0xC24E}, {0x836F,0x846E}, {0x8372,0x8C18}, {0x8375,0x8546},
        {0x8378,0x9868}, {0x837B,0x9963}, {0x837E,0x9F94}, {0x8381,0xA01B},
        {0x8384,0xA0D9}, {0x8387,0x9006}, {0x838A,0xC196}
    }};
    for (const auto& call : calls)
        if (bus.read(call.first) != (call.first == 0x838A ? 0x4C : 0x20) ||
            word(static_cast<std::uint16_t>(call.first+1)) != call.second)
            return false;
    if(bus.execution_contract()==ExecutionContract::ExclusiveUpdate)return true;
    detail::MazePreviewBus preview_bus(bus);
    auto preview = *this;
    preview.begin_frame_state_18(preview_bus);
    if (preview.state_.selector >= 18 || preview.state_.facing >= 4)
        return false;
    if (!preview.sample_map_view(preview_bus)) return false;
    if (!preview.supports_native_view_builder(preview_bus))
        return false;
    if (!preview.draw_grenade_charge_icons(preview_bus)) return false;
    return preview.upload_view_overlays(preview_bus) && preview.update_view_interaction(preview_bus);
}

void MazeRoomManager::begin_frame_state_18(BootBus& bus) {
    state_.frame_state = 6; bus.write(0x0500, 6);
    clear_palette(bus);
    clear_view_sprites(bus);
    update_interaction_destination(bus);
    draw_facing_marker(bus);
}

bool MazeRoomManager::supports_native_resume_view_frame(BootBus& bus) const {
    const bool restore_plan = state_.frame_state == 0x1E;
    if ((!restore_plan && state_.frame_state != 0x1D) || state_.facing >= 4)
        return false;
    const auto word = [&bus](std::uint16_t address) {
        return static_cast<std::uint16_t>(bus.read(address) | (bus.read(address+1) << 8));
    };
    const std::uint16_t entry = restore_plan ? 0x83DF : 0x83BC;
    if (word(static_cast<std::uint16_t>(0x80C5 + 2*state_.frame_state)) != entry ||
        bus.read(entry) != 0xA9 || bus.read(entry+1) != 6 ||
        bus.read(0xC34D) != 0x20 || word(0x9027) != 0x054A)
        return false;
    constexpr std::array<std::uint16_t,3> prefix{0xC24E,0x846E,0x8546};
    for (unsigned i = 0; i < prefix.size(); ++i) {
        const auto call = static_cast<std::uint16_t>(entry + 5 + 3*i);
        if (bus.read(call) != 0x20 || word(call+1) != prefix[i]) return false;
    }
    if (restore_plan && (bus.read(0x8405) != 0x20 || word(0x8406) != 0x917E))
        return false;
    constexpr std::array<std::uint16_t,7> drawing{
        0x9868,0x9963,0x9F94,0xA01B,0xA0D9,0x9006,0xC196};
    for (unsigned i = 0; i < drawing.size(); ++i) {
        const auto call = static_cast<std::uint16_t>((restore_plan ? 0x8408 : 0x83CA) + 3*i);
        if (bus.read(call) != (i == 6 ? 0x4C : 0x20) || word(call+1) != drawing[i])
            return false;
    }
    if(bus.execution_contract()==ExecutionContract::ExclusiveUpdate)return true;
    detail::MazePreviewBus preview_bus(bus);
    auto preview = *this;
    preview.begin_resume_view_frame(preview_bus);
    // Keep map sampling independent of hardware reads in the preview.
    if (preview.state_.selector >= 18 || preview.state_.facing >= 4)
        return false;
    if (!preview.sample_map_view(preview_bus)) return false;
    if (!preview.supports_native_view_builder(preview_bus)) return false;
    if (!preview.draw_grenade_charge_icons(preview_bus)) return false;
    return preview.upload_view_overlays(preview_bus) && preview.update_view_interaction(preview_bus);
}

void MazeRoomManager::begin_resume_view_frame(BootBus& bus) {
    const bool restore_plan = state_.frame_state == 0x1E;
    state_.frame_state = 6; bus.write(0x0500, 6);
    clear_palette(bus);
    clear_view_sprites(bus);
    draw_facing_marker(bus); // The ROM intentionally uses the incoming facing.
    if (restore_plan) {
        state_.selector = state_.view_plan[0]; bus.write(0x0501, state_.selector);
        state_.grid_x = state_.view_plan[1]; bus.write(0x0518, state_.grid_x);
        state_.grid_y = state_.view_plan[2]; bus.write(0x0519, state_.grid_y);
        state_.facing = state_.view_plan[3]; bus.write(0x051A, state_.facing);
        reload_room_descriptor(bus);
    }
}

bool MazeRoomManager::advance_frame_state_1a(BootBus& bus, PhaseManager& phases) {
    if (state_.frame_state != 0x1A || !supports_native_frame_handler(bus))
        return false;
    update_interaction_destination(bus);
    bus.write(0x00FB, 0);
    phases.set_phase(GameplayPhase::Setup);
    phases.mirror_phase(bus);
    return true;
}

void MazeRoomManager::begin_frame_state_1b(BootBus& bus) {
    state_.frame_state = 6; bus.write(0x0500, 6);
    set_ppu_mask(bus, static_cast<std::uint8_t>(bus.read(0x00FE) & 0xE7));
    state_.draw_work[4] = 0x0F; bus.write(0x052A, 0x0F);
    clear_view_sprites(bus);
    draw_facing_marker(bus);
}

bool MazeRoomManager::supports_native_frame_1b(BootBus& bus) const {
    const auto word = [&bus](std::uint16_t address) {
        return static_cast<std::uint16_t>(bus.read(address) | (bus.read(address+1) << 8));
    };
    if (state_.frame_state != 0x1B || state_.facing >= 4 || word(0x80FB) != 0x8399 ||
        bus.read(0x8399) != 0xA9 || bus.read(0x839A) != 6 || bus.read(0xC34D) != 0x20)
        return false;
    constexpr std::array<std::pair<std::uint16_t,std::uint16_t>,4> calls{{
        {0x839E,0x90BE}, {0x83A6,0x846E}, {0x83A9,0x8546}, {0x83AC,0xA0D9}
    }};
    for (const auto& call : calls)
        if (bus.read(call.first) != 0x20 || word(static_cast<std::uint16_t>(call.first+1)) != call.second)
            return false;
    if(bus.execution_contract()==ExecutionContract::ExclusiveUpdate)return true;
    detail::MazePreviewBus preview_bus(bus);
    auto preview = *this;
    preview.begin_frame_state_1b(preview_bus);
    return preview.update_view_interaction(preview_bus);
}

bool MazeRoomManager::advance_frame_state_1b(BootBus& bus) {
    if (!supports_native_frame_1b(bus)) return false;
    begin_frame_state_1b(bus);
    if (!update_view_interaction(bus)) return false;
    bus.write(0x00FF, static_cast<std::uint8_t>(bus.read(0x00FF) & 0xFD));
    return true;
}

bool MazeRoomManager::supports_native_frame_0d(BootBus& bus) const {
    const auto word = [&bus](std::uint16_t address) {
        return static_cast<std::uint16_t>(bus.read(address) |
            (bus.read(static_cast<std::uint16_t>(address + 1)) << 8));
    };
    if (state_.frame_state != 0x0D || state_.selector >= 18 || state_.facing >= 4 ||
        word(0x80DF) != 0x8239 || bus.read(0x8239) != 0xEE || word(0x823A) != 0x0500 ||
        bus.read(0xC34D) != 0x20 || !supports_native_common_graphics(bus))
        return false;
    constexpr std::array<std::pair<std::uint16_t,std::uint16_t>,9> calls{{
        {0x823C,0xC24E}, {0x823F,0x846E}, {0x8242,0x8546},
        {0x8245,0x9F7C}, {0x824E,0xC196}, {0x8257,0x86D1},
        {0x825A,0x9589}, {0x825D,0xC309}, {0x9589,0x956B}
    }};
    for (const auto& call : calls)
        if (bus.read(call.first) != (call.first == 0x825D ? 0x4C : 0x20) ||
            word(static_cast<std::uint16_t>(call.first + 1)) != call.second)
            return false;
    return true;
}

bool MazeRoomManager::begin_frame_state_0d(BootBus& bus) {
    ++state_.frame_state;
    bus.write(0x0500, state_.frame_state);
    clear_palette(bus);
    clear_view_sprites(bus);
    draw_facing_marker(bus);
    if (!upload_view_common_graphics(bus)) return false;
    state_.enemy_scroll_first = 0;
    state_.enemy_scroll_second = 0;
    bus.write(0x00FD, 0);
    bus.write(0x00FC, 0);
    return true;
}

void MazeRoomManager::finish_frame_state_0d(BootBus& bus) {
    // $8251 changes only the shadow, after $C196 restored the old control.
    bus.write(0x00FF, static_cast<std::uint8_t>(bus.read(0x00FF) | 2));
    clear_view_objects(bus);
    initialize_view_palette(bus);
}

bool MazeRoomManager::clear_view_sprites(BootBus& bus) {
    // $846E starts X at fixed-ROM $C34D. The shipped table selects the
    // 56 view sprite slots after the four facing-marker slots.
    if (bus.read(0xC34D) != 0x20)
        return false;
    for (std::uint16_t i = 0; i < state_.view_sprites.size(); ++i) {
        state_.view_sprites[i].y = 0xF0;
        bus.write(static_cast<std::uint16_t>(0x0220 + 4 * i), 0xF0);
    }
    return true;
}

void MazeRoomManager::update_facing_marker_visibility(BootBus& bus) {
    // $8583-$85A0 visits sprite three first. Only X in [$5A,$9F)
    // receives a visible Y; all other marker pieces are hidden at $F0.
    for (int i = 3; i >= 0; --i) {
        auto& sprite = state_.facing_marker_sprites[i];
        sprite.y = sprite.x >= 0x5A && sprite.x < 0x9F ? 0xCA : 0xF0;
        bus.write(static_cast<std::uint16_t>(0x0210 + 4 * i), sprite.y);
    }
}

bool MazeRoomManager::draw_facing_marker(BootBus& bus) {
    if (state_.facing >= 4)
        return false;
    // $8546 writes four even tile numbers, then identical attributes.
    for (std::uint16_t i = 0; i < state_.facing_marker_sprites.size(); ++i) {
        MazeSpriteRecord& sprite = state_.facing_marker_sprites[i];
        sprite.tile = static_cast<std::uint8_t>(2 * i);
        bus.write(static_cast<std::uint16_t>(0x0211 + 4 * i), sprite.tile);
    }
    for (std::uint16_t i = 0; i < state_.facing_marker_sprites.size(); ++i) {
        MazeSpriteRecord& sprite = state_.facing_marker_sprites[i];
        sprite.attributes = 3;
        bus.write(static_cast<std::uint16_t>(0x0212 + 4 * i), 3);
    }
    // $8568 reads four adjacent ROM coordinate columns in reverse order.
    for (std::uint16_t i = 0; i < state_.facing_marker_sprites.size(); ++i) {
        MazeSpriteRecord& sprite = state_.facing_marker_sprites[i];
        sprite.x = bus.read(static_cast<std::uint16_t>(
            0x85A4 + state_.facing - i));
        bus.write(static_cast<std::uint16_t>(0x0213 + 4 * i), sprite.x);
    }
    update_facing_marker_visibility(bus);
    return true;
}

bool MazeRoomManager::advance_frame_state_10(BootBus& bus,
                                             std::uint8_t newly_pressed) {
    if (state_.frame_state != 0x10)
        return false;
    // The labeled door-facing save captures this handler at (7,7,N),
    // with PPUCTRL selecting the other nametable. The same location in
    // state $08 has the same palette/OAM but a different nametable page.
    // Keep this as a frame handler, not a persistent "door" state.
    // $8273's LSR tests original bit zero first. Its shifted AND #$10
    // then tests original bit five only if A was not newly pressed.
    if ((newly_pressed & 0x01) != 0)
        state_.frame_state = static_cast<std::uint8_t>(state_.frame_state + 1);
    else if ((newly_pressed & 0x20) != 0)
        state_.frame_state = 0x1B;
    else
        return true;
    bus.write(0x0500, state_.frame_state);
    return true;
}

bool MazeRoomManager::advance_frame_state_16(BootBus& bus,
                                             std::uint8_t newly_pressed) {
    if (state_.frame_state != 0x16)
        return false;
    if ((newly_pressed & 0x01) != 0) {
        // $8346-$8354 subtracts five from $007C in eight bits, keeps its
        // low bit, and indexes the two adjacent ROM state bytes.
        const std::uint8_t index = static_cast<std::uint8_t>(
            state_.redraw_requested - 5) & 1;
        state_.frame_state = bus.read(static_cast<std::uint16_t>(0x835F + index));
    } else if ((newly_pressed & 0x20) != 0) {
        state_.frame_state = 0x1B;
    } else {
        return true;
    }
    bus.write(0x0500, state_.frame_state);
    return true;
}

bool MazeRoomManager::initialize_room(BootBus& bus) {
    state_.selector = bus.read(0x0501);
    if (state_.selector >= 0x12) {
        // $9162-$916B rejects selectors after the eighteen descriptors.
        bus.write(0x00FB, 0);
        bus.write(0x0014, 0);
        state_.setup_flag = 0;
        bus.write(0x0503, 0);
        return false;
    }

    if(const auto* world=bus.maze_world()) {
        const auto* room=world->layout(state_.selector);
        if(!room)throw std::logic_error("Native maze entry has no layout");
        state_.grid_x=room->start.x;state_.grid_y=room->start.y;state_.facing=static_cast<std::uint8_t>(room->start.facing);
    } else {
        const std::uint8_t room = state_.selector;
        state_.grid_x = bus.read(static_cast<std::uint16_t>(0x9195 + room));
        state_.grid_y = bus.read(static_cast<std::uint16_t>(0x91A7 + room));
        state_.facing = bus.read(static_cast<std::uint16_t>(0x91B9 + room));
    }
    bus.write(0x0518, state_.grid_x);
    bus.write(0x0519, state_.grid_y);
    bus.write(0x051A, state_.facing);

    reload_room_descriptor(bus);
    return true;
}

void MazeRoomManager::reload_room_descriptor(BootBus& bus) {
    if(const auto* world=bus.maze_world()) {
        const auto* room=world->layout(state_.selector);
        if(!room)throw std::logic_error("Native maze descriptor is unavailable");
        state_.map_address=room->identity;state_.width=room->width;state_.height=room->height;
    } else {
        // $917E doubles twice in eight-bit X, preserving current grid/facing.
        const std::uint16_t descriptor = static_cast<std::uint16_t>(
            0x91CB + static_cast<std::uint8_t>(state_.selector << 2));
        state_.map_address = static_cast<std::uint16_t>(
            bus.read(descriptor) | (bus.read(descriptor + 1) << 8));
        state_.width = bus.read(descriptor + 2);
        state_.height = bus.read(descriptor + 3);
    }
    bus.write(0x0514, static_cast<std::uint8_t>(state_.map_address));
    bus.write(0x0515, static_cast<std::uint8_t>(state_.map_address >> 8));
    bus.write(0x0516, state_.width);
    bus.write(0x0517, state_.height);

    initialize_view_palette(bus);
}

void MazeRoomManager::reset_view_palette_work(BootBus& bus) {
    // Shared $956B: seed the palette packet without applying room colors.
    const auto write_work = [this, &bus](std::uint16_t address,
                                         std::uint8_t value) {
        state_.draw_work[address - 0x0526] = value;
        bus.write(address, value);
    };
    write_work(0x0526, 0x3F);
    write_work(0x0527, 0);
    write_work(0x0528, 0x20);
    write_work(0x0549, 0xFF);
    for (std::uint16_t offset = 0x20; offset != 0; --offset)
        write_work(static_cast<std::uint16_t>(0x0528 + offset), 0x0F);
}

void MazeRoomManager::initialize_view_palette(BootBus& bus) {
    const auto room = state_.selector;
    reset_view_palette_work(bus);
    const auto write_work = [this, &bus](std::uint16_t address, std::uint8_t value) {
        state_.draw_work[address - 0x0526] = value;
        bus.write(address, value);
    };

    // $958C-$95A1 copies two three-byte ROM templates into both packet
    // halves. The descending X order matters to a write-tracing bus.
    for (int offset = 2; offset >= 0; --offset) {
        const std::uint8_t first = bus.read(static_cast<std::uint16_t>(
            0x95FD + offset));
        write_work(static_cast<std::uint16_t>(0x0532 + offset), first);
        write_work(static_cast<std::uint16_t>(0x0542 + offset), first);
        const std::uint8_t second = bus.read(static_cast<std::uint16_t>(
            0x9600 + offset));
        write_work(static_cast<std::uint16_t>(0x0536 + offset), second);
        write_work(static_cast<std::uint16_t>(0x0546 + offset), second);
    }
    if(const auto* world=bus.maze_world()) {
        const auto* layout=world->layout(room);
        if(!layout)throw std::logic_error("Native maze palette has no layout");
        state_.draw_palette_index=layout->palette;
    } else state_.draw_palette_index = bus.read(static_cast<std::uint16_t>(0x95E0 + room));
    bus.write(0x0087, state_.draw_palette_index);
    const std::uint8_t palette = bus.read(static_cast<std::uint16_t>(
        0x95F4 + state_.draw_palette_index));
    const std::uint8_t base = static_cast<std::uint8_t>(palette & 0x1F);
    write_work(0x052E, palette);
    write_work(0x052B, base);
    write_work(0x052F, base);
    write_work(0x052C, static_cast<std::uint8_t>(base + 0x10));
    write_work(0x0530, static_cast<std::uint8_t>(base + 0x10));
    if (bus.read(0x0508) != 0) {
        write_work(0x0532, 0x0F);
        write_work(0x0533, 0);
        write_work(0x0534, 0x10);
    }
    state_.stage = 5;
    bus.write(0x0502, state_.stage);
}

void MazeRoomManager::append_room_event_object(BootBus& bus,
                                                std::uint8_t type) {
    // $B402 multiplies the old count by sixteen. A full list branches to
    // $B414's RTS with carry set; $B415 is a separate routine.
    if (state_.active_object_count < 15) {
        const std::uint8_t slot = state_.active_object_count++;
        state_.objects[slot].type = type;state_.objects[slot].enemy_damage={};
        bus.write(0x0301, state_.active_object_count);
        bus.write(static_cast<std::uint16_t>(0x0310 + 16 * slot), type);
    }
}

void MazeRoomManager::queue_room_event_route(BootBus& bus,
    std::uint8_t setup, std::uint8_t table_index, std::uint8_t redraw) {
    // $8BC9 stores A and Y, then copies three bytes backward from $8BE0+X
    // into $2B/$2A/$29. DEY/BNE stops at Y=0; $28 is written only once.
    state_.setup_flag = setup;
    state_.redraw_requested = redraw;
    bus.write(0x0503, setup);
    bus.write(0x007C, redraw);
    for (std::uint8_t offset = 0; offset < 3; ++offset)
        bus.write(static_cast<std::uint16_t>(0x002B - offset),
                  bus.read(static_cast<std::uint16_t>(
                      0x8BE0 + table_index - offset)));
    bus.write(0x0035, 0);
    bus.write(0x0028, 1);
}

void MazeRoomManager::write_view_plan(BootBus& bus,
    const std::array<std::uint8_t, 4>& plan) {
    state_.view_plan = plan;
    for (std::uint16_t i = 0; i < plan.size(); ++i)
        bus.write(static_cast<std::uint16_t>(0x0510 + i), plan[i]);
}

bool MazeRoomManager::prepare_story_resume(BootBus& bus,const MazeWorld& world,const MazeStoryContext& context) {
    const auto plan=context.plan;
    const auto* layout=world.layout(plan.selector);
    if(!layout || plan.pose.x>=layout->width || plan.pose.y>=layout->height || static_cast<unsigned>(plan.pose.facing)>=4 ||
        !context.graphics_uploader.supported() || context.grenade_charges>3)return false;
    write_view_plan(bus,{plan.selector,plan.pose.x,plan.pose.y,static_cast<std::uint8_t>(plan.pose.facing)});
    state_.ppu_upload_stub=context.graphics_uploader;
    const auto bytes=state_.ppu_upload_stub.bytes();
    for(int i=5;i>=0;--i)bus.write(static_cast<std::uint16_t>(0x0520+i),bytes[static_cast<unsigned>(i)]);
    state_.remaining_grenade_charges=context.grenade_charges;bus.write(0x051F,state_.remaining_grenade_charges);
    return true;
}

bool MazeRoomManager::update_view_interaction(BootBus& bus) {
    // $A0D9 returns immediately for every forward-field value except two.
    if (state_.forward_path_selector != 2) {
        state_.interaction_flags = 0;
        bus.write(0x0083, 0);
        return true;
    }
    if (!try_advance_room_event(bus,0)) return false;
    // Ordinary actions retain $82; only high-bit lookup results replace it.
    if(const auto* catalog=bus.maze_transitions())state_.interaction_flags=catalog->graphic_flags(state_.interaction_index);
    else {
        state_.interaction_index = bus.read(0x0082);
        state_.interaction_flags = bus.read(static_cast<std::uint16_t>(0xA0FE + state_.interaction_index));
    }
    bus.write(0x0083, state_.interaction_flags);
    if ((state_.interaction_flags & 1) != 0)
        if (!show_interaction_graphic(bus, false)) return false;
    if ((state_.interaction_flags & 2) != 0)
        if (!show_interaction_graphic(bus, true)) return false;
    return true;
}

void MazeRoomManager::finish_standard_frame(BootBus& bus, GameplayVitalsManager& vitals) {
    state_.frame_state = bus.read(static_cast<std::uint16_t>(0x81B8 + state_.redraw_requested));
    bus.write(0x0500, state_.frame_state);
    if (vitals.finish_maze_health_check(bus)) {
        state_.frame_state = 0x1F;
        bus.write(0x0500, state_.frame_state);
    }
}


} // namespace golgo13::decomp
