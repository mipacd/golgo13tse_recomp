#include "maze_room.hpp"
#include "maze_room_event.hpp"

namespace golgo13::decomp {

std::uint8_t MazeRoomManager::apply_room_event_handler(BootBus& bus,
    MazeRoomEventHandler handler,std::uint8_t cpu_x) {
    using Handler=MazeRoomEventHandler;
    const auto append=[&](std::uint8_t type) {
        const auto count=state_.active_object_count;
        append_room_event_object(bus,type);
        if (count<15) cpu_x=static_cast<std::uint8_t>(count<<4);
    };
    const auto route=[&](std::uint8_t setup,std::uint8_t index,std::uint8_t redraw) {
        queue_room_event_route(bus,setup,index,redraw);
        cpu_x=static_cast<std::uint8_t>(index-3);
    };
    switch (handler) {
    case Handler::Stop:
        state_.redraw_requested = 0;
        break;
    case Handler::North: --state_.view_offset_y; state_.redraw_requested = 2; break;
    case Handler::East: ++state_.view_offset_x; state_.redraw_requested = 2; break;
    case Handler::South: ++state_.view_offset_y; state_.redraw_requested = 2; break;
    case Handler::West: --state_.view_offset_x; state_.redraw_requested = 2; break;
    case Handler::ExitOrSpawnGateA:
        if ((state_.route_gate_a | state_.route_gate_b) == 0) {
            // $85FC loads Y=$EA, calls $B402, then enters action zero.
            append(0xEA);
            state_.redraw_requested = 0;
            bus.write(0x007C, 0);
            return cpu_x;
        }
        // $85F4 -> $8604 -> $8BC9: the two $05xx gates bypass
        // $B402, and the fixed three-byte $8BE5 route chooses room
        // $30, scroll $00, spawn $A7. $8BC9 writes $28=1 separately.
        route(0, 8, 3);
        return cpu_x;
    case Handler::WestOrSpawnGateA:
        // $860D takes action four if either maze gate is active;
        // otherwise it appends type $E9 through the shared $B402.
        if ((state_.route_gate_a | state_.route_gate_c) == 0) {
            append(0xE9);
            state_.redraw_requested = 0;
            bus.write(0x007C, 0);
        } else {
            --state_.view_offset_x;
            state_.redraw_requested = 2;
            bus.write(0x007E, state_.view_offset_x);
            bus.write(0x007C, 2);
        }
        return cpu_x;
    case Handler::EnterRoute:
        // $861D sets $050C then enters $8BC9 with A=1, X=5, Y=4.
        state_.route_gate_c = 1;
        bus.write(0x050C, 1);
        route(1, 5, 4);
        return cpu_x;
    case Handler::FirstViewPlanOrSpawn:
    case Handler::SecondViewPlanOrSpawn:
        // Both handlers append $E9 while their gates are clear.
        // Otherwise they prepare a four-byte view plan and redraw 8.
        if ((state_.route_gate_a | state_.route_gate_c) == 0) {
            append(0xE9);
            state_.redraw_requested = 0;
            bus.write(0x007C, 0);
        } else {
            write_view_plan(bus, handler == Handler::FirstViewPlanOrSpawn ?
                std::array<std::uint8_t, 4>{6, 1, 7, 0} :
                std::array<std::uint8_t, 4>{4,
                    static_cast<std::uint8_t>(state_.grid_x + 3), 0, 2});
            state_.setup_flag = 1;
            state_.redraw_requested = 8;
            bus.write(0x0503, 1);
            bus.write(0x007C, 8);
        }
        return cpu_x;
    case Handler::WestOrSpawnGateB:
        if ((state_.route_gate_a | state_.route_gate_c) == 0) {
            append(0xE9);
            state_.redraw_requested = 0;
            bus.write(0x007C, 0);
        } else {
            --state_.view_offset_x; // $865F jumps to action four.
            state_.redraw_requested = 2;
            bus.write(0x007E, state_.view_offset_x);
            bus.write(0x007C, 2);
        }
        return cpu_x;
    case Handler::ExitOrSpawnGateB:
        if (state_.route_gate_a == 0) {
            append(0xEB);
            state_.redraw_requested = 0;
            bus.write(0x007C, 0);
        } else
            route(0, 0x0B, 3);
        return cpu_x;
    case Handler::FixedExit:
        route(0, 0x11, 3);
        return cpu_x;
    case Handler::FixedViewPlanExit: {
        const auto plan=story_resume_plan();
        write_view_plan(bus, {plan.selector,plan.pose.x,plan.pose.y,static_cast<std::uint8_t>(plan.pose.facing)});
        route(1, 0x0E, 7);
        return cpu_x;
    }
    }
    if (handler == Handler::North || handler == Handler::South)
        bus.write(0x007F, state_.view_offset_y);
    else if (handler == Handler::East || handler == Handler::West)
        bus.write(0x007E, state_.view_offset_x);
    bus.write(0x007C, state_.redraw_requested);
    return cpu_x;
}

} // namespace golgo13::decomp
