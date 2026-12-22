#include "maze_room.hpp"

namespace golgo13::decomp {

std::uint8_t MazeRoomManager::prepare_navigation_blockers(
    BootBus& bus, std::uint8_t incoming_cpu_x) {
    std::uint8_t blockers = 0;
    if (state_.active_object_count != 0) {
        // Four ASLs wrap the raw count. A nonzero multiple of sixteen
        // starts at the header, then visits records fifteen through one.
        auto offset = static_cast<std::uint8_t>(state_.active_object_count << 4);
        do {
            blockers = static_cast<std::uint8_t>(blockers | (offset == 0 ?
                state_.object_page_movement_flags :
                state_.objects[offset / 16 - 1].movement_block_flags));
            incoming_cpu_x = offset;
            offset = static_cast<std::uint8_t>(offset - 16);
        } while (offset != 0);
    }
    state_.object_block_flags = blockers;
    bus.write(0x0071, blockers);
    return incoming_cpu_x;
}

bool MazeRoomManager::advance_standard_navigation_unchecked(BootBus& bus,
                                                  std::uint8_t newly_pressed) {
    const auto cpu_x = prepare_navigation_blockers(bus, 0);
    const auto blockers = state_.object_block_flags;

    const bool room_event = (newly_pressed & 0xF0) == 0x10 &&
        (blockers & 0x80) == 0 && state_.animation_busy == 0 &&
        state_.forward_path_selector >= 3;
    if ((newly_pressed & 0x80) != 0) {
        if ((blockers & 0x40) == 0 && state_.animation_busy == 0) {
            state_.facing = static_cast<std::uint8_t>((state_.facing + 1) & 3);
            state_.redraw_requested = 1;
            state_.movement_kind = 2;
            bus.write(0x051A, state_.facing);
            bus.write(0x007C, 1);
            bus.write(0x0072, 2);
        }
        return true;
    }
    if ((newly_pressed & 0x40) != 0) {
        if ((blockers & 0x40) == 0 && state_.animation_busy == 0) {
            state_.facing = static_cast<std::uint8_t>((state_.facing - 1) & 3);
            state_.redraw_requested = 1;
            state_.movement_kind = 1;
            bus.write(0x051A, state_.facing);
            bus.write(0x007C, 1);
            bus.write(0x0072, 1);
        }
        return true;
    }
    if ((newly_pressed & 0x20) != 0) {
        if ((blockers & 0x20) == 0) {
            state_.facing = static_cast<std::uint8_t>((state_.facing + 2) & 3);
            state_.movement_kind = 3;
            state_.redraw_requested = 1;
            bus.write(0x051A, state_.facing);
            bus.write(0x0072, 3);
            bus.write(0x007C, 1);
        }
        return true;
    }
    if ((newly_pressed & 0x10) == 0 ||
        (blockers & 0x80) != 0 || state_.animation_busy != 0 ||
        state_.forward_path_selector == 1)
        return true;
    if (state_.forward_path_selector == 2) {
        // $96DF/$9750: a nonzero low two-bit interaction flag selects a
        // display value from $9758 using the retained interaction index.
        const std::uint8_t kind = static_cast<std::uint8_t>(
            state_.interaction_flags & 3);
        if (kind != 0) {
            state_.interaction_kind = kind;
            state_.redraw_requested = bus.read(static_cast<std::uint16_t>(
                0x9758 + state_.interaction_index));
            bus.write(0x0081, kind);
            bus.write(0x007C, state_.redraw_requested);
        }
        return true;
    }
    if (room_event) return advance_room_event_unchecked(bus,cpu_x).has_value();

    // $968F-$96DE moves one cell. East and south compare for equality
    // with the exclusive limit; west and north reject zero before decrement.
    bool moved = false;
    switch (state_.facing) {
    case 0:
        if (state_.grid_y != 0) {
            --state_.grid_y;
            bus.write(0x0519, state_.grid_y);
            moved = true;
        }
        break;
    case 1: {
        const std::uint8_t next = static_cast<std::uint8_t>(state_.grid_x + 1);
        if (next != state_.width) {
            state_.grid_x = next;
            bus.write(0x0518, next);
            moved = true;
        }
        break;
    }
    case 2: {
        const std::uint8_t next = static_cast<std::uint8_t>(state_.grid_y + 1);
        if (next != state_.height) {
            state_.grid_y = next;
            bus.write(0x0519, next);
            moved = true;
        }
        break;
    }
    default:
        if (state_.grid_x != 0) {
            --state_.grid_x;
            bus.write(0x0518, state_.grid_x);
            moved = true;
        }
        break;
    }
    if (moved) {
        state_.movement_kind = 0;
        state_.movement_animation = 0;
        state_.redraw_requested = 1;
        bus.write(0x0072, 0);
        bus.write(0x0084, 0);
        bus.write(0x007C, 1);
    }
    return true;
}

} // namespace golgo13::decomp
