#include "pan_zoom.hpp"

#include "audio_sequence.hpp"

namespace golgo13::decomp {

void PanZoomManager::set_camera_window_point(BootBus& bus) {
    // $9694: scratch $04 is the requested offset, $05/$06 the result.
    const unsigned x = unsigned(state_.records_remaining) + state_.camera.fine;
    store_work_byte(bus, 6, static_cast<std::uint8_t>(x));
    store_work_byte(bus, 5, static_cast<std::uint8_t>((state_.camera.coarse + (x >> 8)) & 3));
}

void PanZoomManager::reposition_normal_entrant(BootBus& bus, unsigned slot,
    SpriteMotionManager& sprites, std::uint8_t& cpu_x) {
    // $9643: the stored screen-X sign decides whether to randomize world X.
    const auto object = object_record_view(slot);
    if ((object.screen_x() & 0x80) == 0) {
        bool carry = false;
        const auto random = sprites.next_random_value(bus, carry);
        cpu_x = sprites.state().random_index;
        store_work_byte(bus, 4, random & 0x3F);
        const unsigned x = unsigned(object.world_x_offset()) + state_.records_remaining + carry;
        store_object_byte(bus, slot, 10, static_cast<std::uint8_t>(x));
        store_object_byte(bus, slot, 9, static_cast<std::uint8_t>((object.world_x_page_flags() + (x >> 8)) & 3));
    }
    auto y = static_cast<std::uint8_t>(state_.camera.vertical + 0x14);
    const auto type = object.type() & 0x1F;
    if (type == 4 || type == 5) y = static_cast<std::uint8_t>((y & 0x3F) | 0x10);
    store_object_byte(bus, slot, 11, y);
    store_object_byte(bus, slot, 7, 0); store_object_byte(bus, slot, 14, 0);
}

bool PanZoomManager::admit_normal_entrant(BootBus& bus, unsigned slot, std::uint8_t left_offset,
    SpriteMotionManager& sprites, std::uint8_t& cpu_x) {
    // $93C6/$95F4/$960A: two camera-relative endpoints, followed by a
    // full-byte page comparison. High page flags do not get masked here.
    store_work_byte(bus, 4, 0xC0); set_camera_window_point(bus);
    store_work_byte(bus, 7, state_.packed_coordinate);
    store_work_byte(bus, 8, static_cast<std::uint8_t>(state_.literal));
    store_work_byte(bus, 4, left_offset); set_camera_window_point(bus);
    const auto object = object_record_view(slot);
    const auto first_page = state_.packed_coordinate;
    const auto last_page = static_cast<std::uint8_t>(state_.literal >> 8);
    const auto first_x = static_cast<std::uint8_t>(state_.literal);
    const auto last_x = state_.hit_box.end_y;
    bool inside;
    if (first_page == last_page)
        inside = object.world_x_page_flags() == first_page && object.world_x_offset() >= first_x && object.world_x_offset() < last_x;
    else if (object.world_x_page_flags() == first_page) inside = object.world_x_offset() >= first_x;
    else inside = object.world_x_page_flags() == last_page && object.world_x_offset() < last_x;
    if (!inside) return false;
    reposition_normal_entrant(bus, slot, sprites, cpu_x);
    if (left_offset == 0x80) {
        // $93E1: a second draw's CMP carry enters ADC fine, without CLC.
        bool carry = false;
        const auto random = sprites.next_random_value(bus, carry);
        cpu_x = sprites.state().random_index;
        const unsigned x = unsigned((random & 0x3F) | 0x80) + state_.camera.fine + carry;
        store_object_byte(bus, slot, 10, static_cast<std::uint8_t>(x));
        store_object_byte(bus, slot, 9, static_cast<std::uint8_t>((state_.camera.coarse + (x >> 8)) & 3));
    }
    return true;
}

bool PanZoomManager::allocate_normal_projectile(BootBus& bus, unsigned slot,
    SpriteMotionManager& sprites, std::uint8_t& cpu_x) {
    // $AA84: append type $43, using existing scratch deltas but no page carry.
    if (state_.object_count >= 15) { store_work_byte(bus, 5, 0); return false; }
    const unsigned child = state_.object_count;
    ++state_.object_count; bus.write(0x301, state_.object_count);
    store_work_byte(bus, 4, static_cast<std::uint8_t>(state_.object_count << 4));
    store_work_byte(bus, 5, 3); store_object_byte(bus, child, 0, 0x43);
    const auto parent = object_record_view(slot);
    store_object_byte(bus, child, 9, parent.world_x_page_flags());
    store_object_byte(bus, child, 10, static_cast<std::uint8_t>(parent.world_x_offset() + static_cast<std::uint8_t>(state_.literal)));
    store_object_byte(bus, child, 11, static_cast<std::uint8_t>(parent.world_y() + (state_.literal >> 8)));
    store_work_byte(bus, 6, sprites.next_random_value(bus));
    cpu_x = sprites.state().random_index;
    return true;
}

void PanZoomManager::spawn_normal_projectile(BootBus& bus, unsigned slot,
    SpriteMotionManager& sprites, std::uint8_t& cpu_x) {
    // $96E8: four pixels below the parent, action four/five, initial wait one.
    store_work_byte(bus, 6, 0); store_work_byte(bus, 7, 4);
    spawn_projectile_from_deltas(bus, slot, sprites, cpu_x);
}

bool PanZoomManager::spawn_projectile_from_deltas(BootBus& bus, unsigned slot,
    SpriteMotionManager& sprites, std::uint8_t& cpu_x) {
    // $96F0 can also be entered with another caller's deltas already set.
    if (!allocate_normal_projectile(bus, slot, sprites, cpu_x)) return false;
    const unsigned child = state_.object_count - 1;
    store_object_byte(bus, child, 7, static_cast<std::uint8_t>((state_.literal & 1) + 4));
    store_object_byte(bus, child, 8, 1); store_object_byte(bus, child, 5, 1);
    return true;
}

std::optional<std::uint8_t> PanZoomManager::advance_normal_entrant(BootBus& bus,
    std::uint16_t target, unsigned slot, AudioSequenceManager& audio, SpriteMotionManager& sprites,
    const RoomManager& rooms, std::uint8_t frame, std::uint8_t cpu_x, bool preflight) {
    const auto object = object_record_view(slot);
    const auto select_script = [&]() {
        const auto mask = target == 0x90A6 ? 0x0F : 0x1F;
        const unsigned table = target == 0x90A6 ? 0x90D9 : target == 0x9360 ? 0x94E8 : 0x970C;
        const unsigned address = table + 2*(object.action_state() & mask);
        store_work_byte(bus, 2, bus.read(address)); store_work_byte(bus, 3, bus.read(address+1));
    };
    select_script();
    if (target == 0x90A6) {
        if ((object.animation_wait() & 0x3F) == 0) {
            const auto finished = next_object_script_stage(bus, slot);
            if (!finished) return std::nullopt;
            if (*finished) return activate_impact_object(bus, audio, rooms, cpu_x, preflight);
            if (!load_object_script_frame(bus, slot)) return std::nullopt;
        }
        // $8F79 masks the wait before subtraction, unlike ordinary $9ABA.
        const auto moved_x = advance_object_script_unchecked(bus, frame, cpu_x, false);
        if (!moved_x) return std::nullopt;
        if (state_.records_remaining != 0)
            store_object_byte(bus, slot, 8, static_cast<std::uint8_t>((object.animation_wait() & 0x3F) - 1));
        return project_object(bus);
    }
    const std::uint8_t dormant = target == 0x9360 ? 4 : 8;
    bool reload = false;
    if (object.action_state() == dormant) {
        if (!admit_normal_entrant(bus, slot, target == 0x9360 ? 0x80 : 0x30, sprites, cpu_x))
            return project_object(bus);
        select_script(); reload = true;
    } else if (object.animation_wait() == 0) {
        const auto finished = next_object_script_stage(bus, slot);
        if (!finished) return std::nullopt;
        if (*finished) {
            auto action = object.action_state();
            if (target == 0x9360) {
                if (action == 0) {
                    // $9406 inherits carry one from the expiry CMP.
                    store_object_byte(bus, slot, 11,
                        static_cast<std::uint8_t>((((frame & 0x1F) | 0x10) + state_.camera.vertical + 1) & 0x3F));
                    action = 1;
                } else if (action == 1) {
                    action = static_cast<std::uint8_t>((sprites.next_random_value(bus) & 3) | 2);
                    cpu_x = sprites.state().random_index;
                } else action = 3;
                store_object_byte(bus, slot, 7, action);
            } else {
                if (action != 0)
                    store_object_byte(bus, slot, 14, static_cast<std::uint8_t>(object.state_byte_0e() - 1));
                else {
                    action = sprites.next_random_value(bus) & 7;
                    cpu_x = sprites.state().random_index;
                    if (action == 0) action = (frame | 1) & 7;
                    store_object_byte(bus, slot, 7, action);
                }
            }
            store_object_byte(bus, slot, 14, 0); select_script();
        }
        reload = true;
    }
    if (reload) {
        if (!load_object_script_frame(bus, slot)) return std::nullopt;
        const auto action = object.action_state(), stage = object.state_byte_0e();
        if (target == 0x9360) {
            if (action == 0 && stage == 1 && (object.type() & 0x80) != 0) {
                const auto result = spawn_impact_object(bus, audio, rooms, cpu_x, preflight);
                if (!result) return std::nullopt;
                cpu_x = *result;
            } else if ((action == 1 && stage == 7) || (action == 3 && stage == 3))
                spawn_normal_projectile(bus, slot, sprites, cpu_x);
        } else {
            if (action == 0 && stage == 2) audio.queue_command(bus, 0x16, cpu_x);
            if (action != 0 && stage == 1 && (object.type() & 0x80) != 0)
                spawn_normal_projectile(bus, slot, sprites, cpu_x);
        }
    }
    const auto moved_x = advance_object_script_unchecked(bus, frame, cpu_x, target != 0x9360);
    if (!moved_x) return std::nullopt;
    const unsigned selected = selected_object_slot();
    const auto current = object_record_view(selected);
    if (target == 0x9360 && state_.records_remaining != 0) {
        if (current.action_state() == 0 && current.world_y() < 0x10) {
            store_object_byte(bus, selected, 14, 7); store_object_byte(bus, selected, 8, 1);
        }
        store_object_byte(bus, selected, 8, static_cast<std::uint8_t>(current.animation_wait() - 1));
    }
    const bool leaving = target == 0x9360 ? current.action_state() == 3 && current.world_y() < 0x0C
                                        : current.world_y() < 0x10;
    if (leaving) {
        store_object_byte(bus, selected, 9, static_cast<std::uint8_t>((current.world_x_page_flags() + 2) & 3));
        store_object_byte(bus, selected, 7, dormant);
        store_object_byte(bus, selected, 5, target == 0x9360 ? 0 : 9);
    }
    return project_object(bus);
}

} // namespace golgo13::decomp
