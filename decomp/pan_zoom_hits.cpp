#include "pan_zoom.hpp"

#include "audio_sequence.hpp"
#include "gameplay_vitals.hpp"
#include "maze_preview_bus.hpp"

namespace golgo13::decomp {

PanZoomObject& PanZoomManager::physical_object_record(unsigned slot) {
    return slot == state_.objects.size() ? state_.overflow_record : state_.objects[slot];
}

std::uint8_t PanZoomManager::page_record_byte(unsigned record, unsigned offset) const {
    if (record >= 17) return compaction_tail_byte((record - 17) * 16 + offset);
    if (record != 0)
        return (record == 16 ? state_.overflow_record : state_.objects[record - 1]).byte(offset);
    switch (offset) {
    case 0: return state_.render_class;
    case 1: return state_.object_count;
    case 2: return state_.object_dispatch_cursor;
    case 3: return state_.object_list_work;
    case 4: return static_cast<std::uint8_t>(state_.object_handler);
    case 5: return static_cast<std::uint8_t>(state_.object_handler >> 8);
    default: return state_.object_header_work[offset - 6];
    }
}

void PanZoomManager::store_page_record_byte(BootBus& bus, unsigned record,
    unsigned offset, std::uint8_t value) {
    if (record >= 17) {
        store_compaction_tail_byte(bus, (record - 17) * 16 + offset, value);
        return;
    }
    if (record != 0) {
        store_object_byte(bus, record - 1, offset, value);
        return;
    }
    switch (offset) {
    case 0: state_.render_class = value; break;
    case 1: state_.object_count = value; break;
    case 2: state_.object_dispatch_cursor = value; break;
    case 3: state_.object_list_work = value; break;
    case 4: state_.object_handler = static_cast<std::uint16_t>((state_.object_handler & 0xFF00) | value); break;
    case 5: state_.object_handler = static_cast<std::uint16_t>((state_.object_handler & 0xFF) | (value << 8)); break;
    default: state_.object_header_work[offset - 6] = value; break;
    }
    bus.write(static_cast<std::uint16_t>(0x300 + offset), value);
}

void PanZoomManager::store_object_byte(BootBus& bus, unsigned slot, unsigned offset,
                                      std::uint8_t value) {
    if (slot == header_object_slot) {
        store_page_record_byte(bus, 0, offset, value);
        return;
    }
    physical_object_record(slot).set_byte(offset, value);
    bus.write(static_cast<std::uint16_t>(0x310 + 16*slot + offset), value);
}

void PanZoomManager::store_work_byte(BootBus& bus, unsigned offset, std::uint8_t value) {
    // The response routines reuse the decoder's scratch, including half pointers.
    switch (offset) {
    case 0: state_.source = static_cast<std::uint16_t>((state_.source & 0xFF00) | value); break;
    case 1: state_.source = static_cast<std::uint16_t>((state_.source & 0x00FF) | (value << 8)); break;
    case 2: state_.destination = static_cast<std::uint16_t>((state_.destination & 0xFF00) | value); break;
    case 3: state_.destination = static_cast<std::uint16_t>((state_.destination & 0x00FF) | (value << 8)); break;
    case 4: state_.records_remaining = value; break;
    case 5: state_.packed_coordinate = value; break;
    case 6: state_.literal = static_cast<std::uint16_t>((state_.literal & 0xFF00) | value); break;
    case 7: state_.literal = static_cast<std::uint16_t>((state_.literal & 0x00FF) | (value << 8)); break;
    case 8: state_.hit_box.end_y = value; break;
    case 9: state_.hit_box.end_x = value; break;
    }
    bus.write(static_cast<std::uint16_t>(offset), value);
}

void PanZoomManager::make_page_hit_effect(BootBus& bus, unsigned record, std::uint8_t wait) {
    // $AFC6 (wait four) and the matching portion of $AFE3 (wait $18).
    store_page_record_byte(bus, record, 0, 0xD0);
    store_page_record_byte(bus, record, 4, 2);
    store_page_record_byte(bus, record, 5, 0);
    store_page_record_byte(bus, record, 7, 0);
    store_page_record_byte(bus, record, 14, 0);
    store_page_record_byte(bus, record, 8, wait);
}

void PanZoomManager::make_following_page_hit_effect(BootBus& bus, unsigned record) {
    // $AFE3 adds to the full indexed address: record 15 reaches $0400.
    ++record;
    make_page_hit_effect(bus, record, 0x18);
    const unsigned x = unsigned(page_record_byte(record,10)) + 4;
    store_page_record_byte(bus, record, 10, static_cast<std::uint8_t>(x));
    store_page_record_byte(bus, record, 9,
        static_cast<std::uint8_t>((page_record_byte(record,9) + (x >> 8)) & 3));
}

std::uint8_t PanZoomManager::reward_hit(BootBus& bus, GameplayVitalsManager& vitals,
                                       SpriteMotionManager& sprites, std::uint8_t type) {
    const auto index = static_cast<std::uint8_t>(type << 1);
    vitals.add_pan_zoom_health(bus, bus.read(0xAE76 + index));
    sprites.add_pan_zoom_ammo_reward(bus, bus.read(0xAE77 + index));
    return index;
}

bool PanZoomManager::spawn_split_objects(BootBus& bus, unsigned record) {
    // $ABE0 advances only the low pointer byte: a crowded split writes
    // $0300, not $0400. Header writes can replace the incremented count.
    ++state_.object_count; bus.write(0x301, state_.object_count);
    const auto first_low = static_cast<std::uint8_t>(state_.object_count << 4);
    const unsigned first = first_low / 16;
    ++state_.object_count; bus.write(0x301, state_.object_count);
    store_work_byte(bus, 3, first_low); store_work_byte(bus, 4, 3);
    for (unsigned offset = 0; offset < 9; ++offset)
        store_page_record_byte(bus, first, offset, bus.read(0xAC49 + offset));
    const bool borrow = page_record_byte(record,10) < 8;
    store_page_record_byte(bus, first, 10, static_cast<std::uint8_t>(page_record_byte(record,10) - 8));
    store_page_record_byte(bus, first, 9,
        static_cast<std::uint8_t>((page_record_byte(record,9) - borrow) & 3));
    store_page_record_byte(bus, first, 11, static_cast<std::uint8_t>(page_record_byte(record,11) - 16));
    store_page_record_byte(bus, first, 14, 0);
    store_work_byte(bus, 3, static_cast<std::uint8_t>(first_low + 16));
    const unsigned second = static_cast<std::uint8_t>(first_low + 16) / 16;
    for (unsigned offset = 0; offset < 9; ++offset)
        store_page_record_byte(bus, second, offset, bus.read(0xAC52 + offset));
    for (unsigned offset = 9; offset < 12; ++offset)
        store_page_record_byte(bus, second, offset, page_record_byte(record,offset));
    store_page_record_byte(bus, second, 14, 0);
    return remove_selected_object(bus);
}

std::uint8_t PanZoomManager::spawn_variant_object(BootBus& bus, SpriteMotionManager& sprites,
                                                std::uint8_t frame) {
    // $AC8A/$AD18: retain byte-sized 12*selector and its carry into ADC #$30.
    const auto variant = state_.special_variant & 0x7F;
    std::uint8_t selector = 0;
    if (variant == 3) {
        if (state_.special_work_ab == 7) {
            selector = bus.read(0xAD2A + (sprites.next_random_value(bus) & 3));
            store_work_byte(bus, 3, selector);
        } else {
            selector = bus.read(0xAD23 + state_.special_work_ab);
            store_work_byte(bus, 3, selector);
            if ((selector & 0x80) != 0) {
                selector &= 3; store_work_byte(bus, 3, selector);
                selector = bus.read(0xAD2A + selector + (sprites.next_random_value(bus) & 1));
                store_work_byte(bus, 3, selector);
            }
        }
    } else {
        selector = state_.special_work_ab == 3 ? (frame >> 1) & 1
                                              : static_cast<std::uint8_t>(state_.special_work_ab - 1);
        store_work_byte(bus, 3, selector);
    }
    const auto four = static_cast<std::uint8_t>(selector << 2);
    store_work_byte(bus, 3, four);
    const unsigned sum = static_cast<std::uint8_t>(four << 1) + unsigned(four);
    auto index = static_cast<std::uint8_t>(sum);
    if (variant == 3) index = static_cast<std::uint8_t>(index + 0x30 + (sum > 255));
    else {
        store_work_byte(bus, 3, index);
        if (variant == 2) index = static_cast<std::uint8_t>(index + 0x18);
    }
    ++state_.object_count; bus.write(0x301, state_.object_count);
    store_work_byte(bus, 4, static_cast<std::uint8_t>(state_.object_count << 4));
    store_work_byte(bus, 5, 3);
    const unsigned record = state_.records_remaining >> 4;
    for (unsigned offset = 0; offset < 12; ++offset) {
        store_page_record_byte(bus, record, offset, bus.read(0xAD2E + index));
        ++index;
    }
    return index;
}

std::optional<std::uint8_t> PanZoomManager::resolve_special_hit(
    BootBus& bus, unsigned record, SpriteMotionManager& sprites,
    std::uint8_t frame, std::uint8_t cpu_x) {
    const unsigned type = page_record_byte(record,0) & 0x1F;
    const auto address = static_cast<std::uint16_t>(0xAB9D + 2*(type - 0x11));
    const auto target = static_cast<std::uint16_t>(bus.read(address) | (bus.read(address + 1) << 8));
    store_work_byte(bus, 3, static_cast<std::uint8_t>(target));
    store_work_byte(bus, 4, static_cast<std::uint8_t>(target >> 8));
    switch (target) {
    case 0xABAB:
        state_.special_work_ab &= page_record_byte(record,13);
        bus.write(0x4AB, state_.special_work_ab);
        make_page_hit_effect(bus, record, 4); return cpu_x;
    case 0xABB9:
        if (!spawn_split_objects(bus, record)) return std::nullopt;
        return 0; // $C43D's clearing loop consumes X.
    case 0xABBD:
        for (unsigned offset = 0; offset < 9; ++offset)
            store_page_record_byte(bus, record, offset, bus.read(0xAC81 + offset));
        store_page_record_byte(bus, record, 14, 0);
        if ((page_record_byte(record + 1,0) & 0x1F) == 0x13) {
            make_following_page_hit_effect(bus, record);
            store_page_record_byte(bus, record + 1, 8, 4);
        }
        return cpu_x;
    case 0xABC1:
        make_page_hit_effect(bus, record, 4);
        if (state_.special_work_ab == 0) return cpu_x;
        return spawn_variant_object(bus, sprites, frame);
    case 0xABCD: make_page_hit_effect(bus, record, 4); return cpu_x;
    case 0xAB9C: return cpu_x;
    case 0xABD1:
        if (page_record_byte(record,7) != 0) {
            make_page_hit_effect(bus, record, 4);
            state_.special_variant = 6; bus.write(0x4AA, 6);
        }
        return cpu_x;
    default: return std::nullopt;
    }
}

std::optional<std::uint8_t> PanZoomManager::resolve_object_hits_unchecked(
    BootBus& bus, GameplayVitalsManager& vitals, SpriteMotionManager& sprites,
    std::uint8_t frame, std::uint8_t incoming_cpu_x) {
    if (state_.object_count == 0) return incoming_cpu_x;
    const auto initial_count = state_.object_count;
    store_work_byte(bus, 2, state_.object_count);
    store_work_byte(bus, 0, 0x10); store_work_byte(bus, 1, 3);
    for (unsigned visited = 0; visited < initial_count; ++visited) {
        const unsigned record = (state_.source & 0xFF) >> 4;
        if ((page_record_byte(record,4) & 0x80) != 0) {
            const auto type = static_cast<std::uint8_t>(page_record_byte(record,0) & 0x1F);
            if (state_.room == 0x69) {
                if (type == 0x11 && (state_.special_variant & 0x80) == 0) return incoming_cpu_x;
                if (type == 0x12 && page_record_byte(record,7) != 4) return incoming_cpu_x;
            }
            if (state_.room == 0x69 || type != 3) {
                const auto hp=page_record_byte(record,6);
                const auto amount=record>0 && record<=15 && hp!=0 ? state_.objects[record-1].enemy_damage.apply(
                    bus.gameplay_rules().difficulty,type,hp) : 1;
                const auto next=bus.gameplay_rules().difficulty==Difficulty::Normal || record==0 || record>15 || hp==0 ?
                    static_cast<std::uint8_t>(hp-1) : static_cast<std::uint8_t>(hp>amount ? hp-amount : 0);
                store_page_record_byte(bus, record, 6, next);
                if (page_record_byte(record,6) != 0) {
                    if (state_.room == 0x69) return incoming_cpu_x;
                    // Ordinary targets allow later marked objects to be processed.
                    store_work_byte(bus, 0, static_cast<std::uint8_t>(state_.source + 16));
                    store_work_byte(bus, 2, static_cast<std::uint8_t>(state_.destination - 1));
                    continue;
                }
            }
            if (state_.room == 0x69 && (type < 0x11 || type >= 0x18)) return incoming_cpu_x;
            const auto cpu_x = reward_hit(bus, vitals, sprites, type);
            if (state_.room == 0x69) return resolve_special_hit(bus, record, sprites, frame, cpu_x);
            state_.target_hud_request = type; bus.write(0x4A8, type);
            if (type == 9) make_following_page_hit_effect(bus, record);
            make_page_hit_effect(bus, record, 4);
            return advance_target_hud_request(bus);
        }
        store_work_byte(bus, 0, static_cast<std::uint8_t>(state_.source + 16));
        store_work_byte(bus, 2, static_cast<std::uint8_t>(state_.destination - 1));
    }
    return incoming_cpu_x;
}

std::optional<std::uint8_t> PanZoomManager::resolve_object_hits(BootBus& bus,
    GameplayVitalsManager& vitals, SpriteMotionManager& sprites,
    std::uint8_t frame, std::uint8_t incoming_cpu_x) {
    if(bus.execution_contract()==ExecutionContract::ExclusiveUpdate)
        return resolve_object_hits_unchecked(bus,vitals,sprites,frame,incoming_cpu_x);
    detail::MazePreviewBus preview_bus(bus);
    auto preview = *this; auto preview_vitals = vitals; auto preview_sprites = sprites;
    if (!preview.resolve_object_hits_unchecked(preview_bus, preview_vitals, preview_sprites,
            frame, incoming_cpu_x)) return std::nullopt;
    return resolve_object_hits_unchecked(bus, vitals, sprites, frame, incoming_cpu_x);
}

std::optional<std::uint8_t> PanZoomManager::advance_shot_frame_unchecked(BootBus& bus,
    GameplayVitalsManager& vitals, SpriteMotionManager& sprites, AudioSequenceManager& audio,
    std::uint8_t pressed, std::uint8_t frame, std::uint8_t incoming_cpu_x) {
    const auto shot_x = advance_shot_animation_unchecked(bus, sprites, audio, pressed, incoming_cpu_x);
    if (!shot_x) return std::nullopt;
    auto cpu_x = *shot_x;
    const bool can_hit = (state_.room == 0x69 || (sprites.state().ammo_low | sprites.state().ammo_high) != 0)
        && state_.failure_status == 0 && (pressed & 1) != 0 && state_.shot.state == 1;
    if (can_hit) {
        ++state_.shot.state; bus.write(0x490, state_.shot.state);
        if (state_.object_count != 0) {
            state_.hit_box.y = static_cast<std::uint8_t>(state_.sprites[14].y + 2);
            bus.write(0x11A, state_.hit_box.y);
            state_.hit_box.x = static_cast<std::uint8_t>(state_.sprites[14].x + 2);
            bus.write(0x11B, state_.hit_box.x);
            const auto marked_x = mark_object_hits(bus);
            const auto resolved_x = resolve_object_hits_unchecked(bus, vitals, sprites, frame, marked_x);
            if (!resolved_x) return std::nullopt;
            cpu_x = *resolved_x;
            if (state_.room == 0x69) return cpu_x; // Special route skips $AF4E's HUD tail.
        }
    }
    if (state_.target_hud_request == 0 && (state_.objects[0].type & 0x1F) == 0x0C
        && state_.objects[0].state_byte_0e == 4) {
        state_.target_hud_request = 0xA7; bus.write(0x4A8, 0xA7);
        state_.target_codes[7] = 0; bus.write(0x4A7, 0);
    }
    return cpu_x;
}

std::optional<std::uint8_t> PanZoomManager::advance_shot_frame(BootBus& bus,
    GameplayVitalsManager& vitals, SpriteMotionManager& sprites, AudioSequenceManager& audio,
    std::uint8_t pressed, std::uint8_t frame, std::uint8_t incoming_cpu_x) {
    if(bus.execution_contract()==ExecutionContract::ExclusiveUpdate)
        return advance_shot_frame_unchecked(bus,vitals,sprites,audio,pressed,frame,incoming_cpu_x);
    detail::MazePreviewBus preview_bus(bus);
    auto preview = *this; auto preview_vitals = vitals;
    auto preview_sprites = sprites; auto preview_audio = audio;
    if (!preview.advance_shot_frame_unchecked(preview_bus, preview_vitals, preview_sprites,
            preview_audio, pressed, frame, incoming_cpu_x)) return std::nullopt;
    return advance_shot_frame_unchecked(bus, vitals, sprites, audio, pressed, frame, incoming_cpu_x);
}

} // namespace golgo13::decomp
