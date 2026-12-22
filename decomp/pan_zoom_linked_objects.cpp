#include "pan_zoom.hpp"

#include "audio_sequence.hpp"

namespace golgo13::decomp {

void PanZoomManager::write_variant_palette(BootBus& bus,
    const std::array<std::uint8_t, 3>& colours) {
    for (unsigned i = 0; i < colours.size(); ++i) {
        state_.palette[0x19+i] = colours[i]; bus.write(0x159+i, colours[i]);
    }
}

std::optional<std::uint8_t> PanZoomManager::spawn_impact_at_object(BootBus& bus, unsigned slot,
    AudioSequenceManager& audio, const RoomManager& rooms, std::uint8_t cpu_x, bool preflight) {
    // $946C: copy position into an appended marker without clearing its
    // other bytes; $8EA2 supplies the common impact setup and old replacement.
    if (state_.object_count >= 15) return cpu_x;
    const auto source = state_.source;
    store_work_byte(bus, 4, static_cast<std::uint8_t>(source));
    store_work_byte(bus, 5, static_cast<std::uint8_t>(source >> 8));
    const unsigned child = state_.object_count;
    ++state_.object_count; bus.write(0x301, state_.object_count);
    store_work_byte(bus, 0, static_cast<std::uint8_t>(state_.object_count << 4));
    cpu_x = static_cast<std::uint8_t>(source);
    for (unsigned offset = 9; offset < 12; ++offset)
        store_object_byte(bus, child, offset, object_record_view(slot).byte(offset));
    store_object_byte(bus, child, 0, 0xC1);
    store_object_byte(bus, child, 1, object_record_view(slot).screen_y());
    store_object_byte(bus, child, 2, object_record_view(slot).screen_x());
    const auto result = activate_impact_object(bus, audio, rooms, cpu_x, preflight);
    if (!result) return std::nullopt;
    // The original restores the saved physical pointer, even when replacing
    // an earlier marker compacted records before the parent.
    store_work_byte(bus, 1, static_cast<std::uint8_t>(source >> 8));
    store_work_byte(bus, 0, static_cast<std::uint8_t>(source));
    return result;
}

std::optional<std::uint8_t> PanZoomManager::advance_linked_palette_object(BootBus& bus,
    std::uint16_t target, unsigned slot, AudioSequenceManager& audio, SpriteMotionManager& sprites,
    const RoomManager& rooms, std::uint8_t frame, std::uint8_t cpu_x, bool preflight) {
    const auto object = object_record_view(slot);
    const auto select_script = [&]() {
        const unsigned address = (target == 0xA2CA ? 0xA3E4 : 0xA4C6) + 2*(object.action_state() & 0x1F);
        store_work_byte(bus, 2, bus.read(address)); store_work_byte(bus, 3, bus.read(address+1));
    };
    select_script();
    if (object.animation_wait() == 0) {
        const auto finished = next_object_script_stage(bus, slot);
        if (!finished) return std::nullopt;
        if (*finished && target == 0xA2CA) {
            if (object.action_state() != 0) {
                if (!remove_selected_object(bus)) return std::nullopt;
                return 0;
            }
            // $A2FC changes this slot into the already-native type $12 and
            // returns immediately, without movement or projection this call.
            store_object_byte(bus, slot, 0, 0x52);
            for (unsigned i = 0; i < 5; ++i) store_object_byte(bus, slot, 4+i, bus.read(0xA3DF+i));
            store_object_byte(bus, slot, 11, static_cast<std::uint8_t>(object.world_y() + 0x10));
            store_object_byte(bus, slot, 14, 0x0C);
            write_variant_palette(bus, {0x16,0x18,0x09});
            return 5; // X from the five-byte template copy.
        }
        if (*finished) {
            std::uint8_t action = 2;
            if (object.action_state() == 3) {
                store_work_byte(bus, 4, bus.read(0xA19C + (state_.special_variant & 0x0F)));
                if (object.world_x_page_flags() != state_.records_remaining) {
                    store_work_byte(bus, 4, static_cast<std::uint8_t>(state_.records_remaining - 1));
                    action = (state_.records_remaining & 3) == object.world_x_page_flags() ? 0 : 1;
                }
            }
            store_object_byte(bus, slot, 7, action); store_object_byte(bus, slot, 14, 0);
            select_script();
        }
        if (!load_object_script_frame(bus, slot)) return std::nullopt;
        if (target == 0xA2CA && object.action_state() == 0 && object.state_byte_0e() == 1) {
            // $A379 shifts the physical neighbour as well, even beyond the
            // active count. Its negative branch intentionally masks only
            // the selected record's page, not the following record's page.
            const bool subtract = (sprites.next_random_value(bus) & 1) != 0;
            const unsigned neighbour = slot == header_object_slot ? 0 : slot + 1;
            for (const unsigned selected : {slot, neighbour}) {
                const auto moved = object_record_view(selected);
                const bool borrow = moved.world_x_offset() < 0x10;
                const unsigned sum = unsigned(moved.world_x_offset()) + 0x10;
                store_object_byte(bus, selected, 10, subtract
                    ? static_cast<std::uint8_t>(moved.world_x_offset() - 0x10)
                    : static_cast<std::uint8_t>(sum));
                auto page = subtract ? static_cast<std::uint8_t>(moved.world_x_page_flags() - borrow)
                                     : static_cast<std::uint8_t>(moved.world_x_page_flags() + (sum >> 8));
                if (!subtract || selected == slot) page &= 3;
                store_object_byte(bus, selected, 9, page);
            }
        }
        if (target == 0xA42E && object.action_state() == 2 &&
            (object.state_byte_0e() == 0x09 || object.state_byte_0e() == 0x21 || object.state_byte_0e() == 0x33)) {
            const auto result = (object.type() & 0x80) != 0
                ? spawn_impact_at_object(bus, slot, audio, rooms, cpu_x, preflight)
                : spawn_impact_object(bus, audio, rooms, cpu_x, preflight);
            if (!result) return std::nullopt;
            cpu_x = *result;
        }
    }
    const auto moved_x = advance_object_script_unchecked(bus, frame, cpu_x, true);
    if (!moved_x) return std::nullopt;
    if (target == 0xA2CA) {
        const unsigned selected = selected_object_slot();
        const auto current = object_record_view(selected);
        if (current.action_state() == 0 && current.state_byte_0e() == 5) {
            const auto wait = current.animation_wait();
            const unsigned offset = wait == 0x25 ? 0 : wait == 0x15 ? 3 : 6;
            if (wait == 0x25 || wait == 0x15 || wait == 9)
                write_variant_palette(bus, {bus.read(0xA3D6+offset),bus.read(0xA3D7+offset),bus.read(0xA3D8+offset)});
        }
    }
    return project_object(bus);
}

} // namespace golgo13::decomp
