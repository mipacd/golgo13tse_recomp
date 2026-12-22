#include "pan_zoom.hpp"
#include "pan_zoom_room_tables.hpp"

#include "audio_sequence.hpp"
#include "maze_preview_bus.hpp"
#include "opening_engine.hpp"
#include "room_manager.hpp"
#include "scene_phase.hpp"

namespace golgo13::decomp {

std::optional<std::uint8_t> PanZoomManager::advance_special_variant_unchecked(BootBus& bus,
    SpriteMotionManager& sprites, AudioSequenceManager& audio,
    std::uint8_t frame, std::uint8_t cpu_x) {
    if ((state_.special_variant & 0x7F) != 6) {
        if (state_.object_count != 1 || state_.special_work_ab != 0) return cpu_x;
        state_.special_work_ac = 0; bus.write(0x4AC, 0);
        ++state_.special_variant; bus.write(0x4AA, state_.special_variant);
        state_.special_variant &= 0x7F; bus.write(0x4AA, state_.special_variant);
        // $84B3: both decrements and the shift wrap as CPU byte operations.
        cpu_x = static_cast<std::uint8_t>(static_cast<std::uint8_t>(state_.special_variant - 2) << 1);
        const unsigned pointer = 0x8571 + cpu_x;
        const auto low = bus.read(pointer), high = bus.read(pointer + 1);
        store_work_byte(bus, 0, low); store_work_byte(bus, 1, high);
        store_work_byte(bus, 2, 0x20); store_work_byte(bus, 3, 3);

        // $8A0F retains low-byte destination wrap and ordered mutable reads.
        // The enclosing public entry owns this decoder's private preflight.
        const auto decoded = decode_object_list_unchecked(bus, sprites, cpu_x);
        if (!decoded) return std::nullopt;
        cpu_x = *decoded;
        ++state_.object_count; bus.write(0x301, state_.object_count);
        if (state_.special_variant == 3) {
            for (unsigned slot = 1; slot <= 3; ++slot)
                store_object_byte(bus, slot, 10, state_.objects[slot].world_x_offset | 4);
            // Y=$58/$68 addresses byte eight of slot five/six, not its type.
            const unsigned slot = (frame & 2) == 0 ? 5 : 6;
            const auto wait = static_cast<std::uint8_t>(sprites.next_random_value(bus) | 0x40);
            cpu_x = sprites.state().random_index;
            store_object_byte(bus, slot, 8, wait);
            state_.special_work_ab = 7; bus.write(0x4AB, 7);
        } else if (state_.special_variant == 5) store_object_byte(bus, 1, 10, 0x78);
        return cpu_x;
    }
    if ((state_.special_variant & 0x80) == 0) {
        if (state_.object_count != 1) return cpu_x;
        state_.special_variant |= 0x80; bus.write(0x4AA, state_.special_variant);
        audio.queue_command(bus, 0, cpu_x); audio.queue_command(bus, 0x1D, cpu_x);
    }
    if ((frame & 3) != 0) return cpu_x;
    if (state_.objects[0].world_y >= 0x50) {
        store_object_byte(bus, 0, 11, static_cast<std::uint8_t>(state_.objects[0].world_y - 1));
        return cpu_x;
    }
    if (state_.exit_stage == 0) {
        for (unsigned offset = 0; offset < 16; ++offset) store_object_byte(bus, 0, offset, 0);
        cpu_x = 0x10;
        state_.object_count = 0; bus.write(0x301, 0);
        state_.exit_stage = 0; bus.write(0x495, 0);
        ++state_.exit_stage; bus.write(0x495, state_.exit_stage);
        state_.exit_frame = 0x3C; bus.write(0x496, state_.exit_frame);
    }
    return cpu_x;
}

std::optional<std::uint8_t> PanZoomManager::advance_special_variant(BootBus& bus,
    SpriteMotionManager& sprites, AudioSequenceManager& audio,
    std::uint8_t frame, std::uint8_t incoming_cpu_x) {
    if(bus.execution_contract()==ExecutionContract::ExclusiveUpdate)
        return advance_special_variant_unchecked(bus,sprites,audio,frame,incoming_cpu_x);
    detail::MazePreviewBus preview_bus(bus);
    auto preview = *this; auto preview_sprites = sprites; auto preview_audio = audio;
    if (!preview.advance_special_variant_unchecked(preview_bus, preview_sprites, preview_audio,
        frame, incoming_cpu_x)) return std::nullopt;
    return advance_special_variant_unchecked(bus, sprites, audio, frame, incoming_cpu_x);
}

void PanZoomManager::update_last_target_direction(BootBus& bus, std::uint8_t frame) {
    if (state_.room == 0x69) return;
    store_work_byte(bus, 0, 0);
    for (const auto code : state_.target_codes) {
        if ((code & 0x80) == 0)
            store_work_byte(bus, 0, static_cast<std::uint8_t>(state_.source + code));
    }
    // The ROM reads physical slot zero even if the live count is zero.
    const auto& target = state_.objects[0];
    if (static_cast<std::uint8_t>(state_.source) != 1 || (target.type & 0x80) != 0) return;
    store_work_byte(bus, 4, 0xF8);
    const unsigned end = unsigned(state_.camera.fine) + 0xF8;
    store_work_byte(bus, 6, static_cast<std::uint8_t>(end));
    store_work_byte(bus, 5, (state_.camera.coarse + (end >> 8)) & 3);
    if (target.world_x_page_flags == state_.camera.coarse) {
        if (target.world_x_offset >= state_.camera.fine) return;
    } else if (target.world_x_page_flags == state_.packed_coordinate &&
               target.world_x_offset < static_cast<std::uint8_t>(state_.literal)) return;

    const unsigned center = unsigned(state_.camera.fine) + 0x80;
    store_work_byte(bus, 1, static_cast<std::uint8_t>(center));
    store_work_byte(bus, 0, (state_.camera.coarse + (center >> 8)) & 3);
    const auto center_page = static_cast<std::uint8_t>(state_.source);
    unsigned direction;
    if (target.world_x_page_flags == center_page)
        direction = target.world_x_offset < static_cast<std::uint8_t>(state_.source >> 8) ? 0 : 4;
    else {
        store_work_byte(bus, 0, static_cast<std::uint8_t>(state_.source + 1));
        const auto next_page = static_cast<std::uint8_t>(state_.source) & 3;
        store_work_byte(bus, 0, static_cast<std::uint8_t>(state_.source - 1));
        if (next_page == target.world_x_page_flags) direction = 4;
        else {
            store_work_byte(bus, 0, static_cast<std::uint8_t>(state_.source - 1));
            const auto previous_page = static_cast<std::uint8_t>(state_.source) & 3;
            if (previous_page == target.world_x_page_flags) direction = 0;
            else direction = target.world_x_offset < static_cast<std::uint8_t>(state_.source >> 8) ? 4 : 0;
        }
    }
    if ((frame & 8) == 0) return;
    auto& sprite = state_.sprites[55];
    sprite.y = bus.read(0x887A + direction); bus.write(0x2DC, sprite.y);
    sprite.tile = bus.read(0x887B + direction); bus.write(0x2DD, sprite.tile);
    sprite.attributes = bus.read(0x887C + direction); bus.write(0x2DE, sprite.attributes);
    sprite.x = bus.read(0x887D + direction); bus.write(0x2DF, sprite.x);
}

PanZoomExitResult PanZoomManager::advance_exit_delay(BootBus& bus,
    AudioSequenceManager& audio, std::uint8_t cpu_x) {
    if (state_.object_count != 0 || state_.failure_status != 0)
        return {PanZoomExitRoute::RasterSplit, cpu_x};
    if (state_.exit_stage == 0) {
        state_.exit_frame = 0; bus.write(0x496, 0);
        audio.queue_command(bus, 0, cpu_x);
        ++state_.exit_stage; bus.write(0x495, state_.exit_stage);
    }
    ++state_.exit_frame; bus.write(0x496, state_.exit_frame);
    if (state_.exit_frame == 0x4B) {
        // $80EC: descending X=$20..1 stores, with X zero on exit.
        for (unsigned index = 32; index != 0; --index) {
            state_.palette[index - 1] = 0x0F;
            bus.write(static_cast<std::uint16_t>(0x13F + index), 0x0F);
        }
        return {PanZoomExitRoute::RasterSplit, 0};
    }
    if (state_.exit_frame < 0x50) return {PanZoomExitRoute::RasterSplit, cpu_x};
    state_.exit_stage = 0; bus.write(0x495, 0);
    audio.queue_command(bus, 0, cpu_x);
    return {PanZoomExitRoute::RoomReturn, cpu_x};
}

void PanZoomManager::finish_failure_return(BootBus& bus) {
    state_.failure_status = 0; bus.write(0x497, 0);
    set_ppu_mask(bus, static_cast<std::uint8_t>(bus.read(0xFE) & 0xE7));
}

void PanZoomManager::schedule_room_return(BootBus& bus, RoomManager& rooms,
    PhaseManager& phases, OpeningEngineManager& opening) {
    state_.phase = state_.room == 0x69 ? 0x0C : 0;
    phases.set_phase(static_cast<GameplayPhase>(state_.phase)); phases.mirror_phase(bus);
    // This writes the logical selector only. The $81C3 table must still
    // be read from physical bank two after $FB has become zero.
    opening.select_prg_bank_shadow(bus, 0);
    rooms.clear_palette_hold(bus); state_.impact_active = 0;
    const PanZoomRoomTables tables(state_.room);
    const auto index = tables.relative_room();
    store_work_byte(bus, 0, index);
    const auto tripled = tables.return_offset();
    rooms.mark_transition_pending(bus);
    rooms.select_pending_scene(bus, bus.read(0x81C3 + tripled), bus.read(0x81C4 + tripled));
    rooms.set_spawn_coordinate(bus, bus.read(0x81C5 + tripled));
}

} // namespace golgo13::decomp
