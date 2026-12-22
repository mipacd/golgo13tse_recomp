#include "maze_room.hpp"

namespace golgo13::decomp {
const MazeScenarioPortal* MazeRoomManager::scenario_destination(BootBus& bus,bool fall) const noexcept {
    const auto* scenario=bus.maze_scenario();if(!scenario)return nullptr;
    if(!fall && state_.scenario_portal) {
        const auto* pending=scenario->portal(*state_.scenario_portal);
        if(pending && pending->kind!=MazePortalKind::Fall)return pending;
    }
    const auto key=scenario->portal(state_.selector,{state_.grid_x,state_.grid_y,static_cast<MazeFacing>(state_.facing)},fall);
    return key ? scenario->portal(*key) : nullptr;
}
bool MazeRoomManager::apply_scenario_arrival(BootBus& bus,bool fall) {
    const auto* portal=scenario_destination(bus,fall);if(!portal)return false;
    if(portal->kind==MazePortalKind::Exit)state_.scenario_completed=true;
    else {
        state_.selector=portal->destination;bus.write(0x501,state_.selector);
        state_.grid_x=portal->target.x;bus.write(0x518,state_.grid_x);
        state_.grid_y=portal->target.y;bus.write(0x519,state_.grid_y);
        state_.facing=static_cast<std::uint8_t>(portal->target.facing);bus.write(0x51a,state_.facing);
    }
    state_.view_offset_x=state_.view_offset_y=state_.movement_animation=0;
    bus.write(0x7e,0);bus.write(0x7f,0);bus.write(0x84,0);
    state_.scenario_portal.reset();return true;
}
bool MazeRoomManager::prepare_scenario_door_confirmation(BootBus& bus) {
    if(!bus.maze_scenario() || state_.frame_state!=0x12 || state_.redraw_requested!=2)return false;
    const auto* portal=scenario_destination(bus);
    if(!portal || !portal->door())return false;
    state_.frame_state=0x18;bus.write(0x500,state_.frame_state);return true;
}
bool MazeRoomManager::advance_scenario_room_event(BootBus& bus) {
    const auto* scenario=bus.maze_scenario();if(!scenario)return false;
    state_.redraw_requested=state_.view_offset_x=state_.view_offset_y=state_.movement_animation=0;
    bus.write(0x7c,0);bus.write(0x7e,0);bus.write(0x7f,0);bus.write(0x84,0);
    state_.scenario_portal=scenario->portal(state_.selector,{state_.grid_x,state_.grid_y,static_cast<MazeFacing>(state_.facing)});
    if(!state_.scenario_portal)return true;
    const auto& portal=*scenario->portal(*state_.scenario_portal);
    if(portal.door()){state_.redraw_requested=2;bus.write(0x7c,2);}
    else {
        state_.interaction_index=portal.kind==MazePortalKind::LadderUp ? 2 : 1;
        bus.write(0x82,state_.interaction_index);
    }
    return true;
}
bool MazeRoomManager::spawn_scenario_objects(BootBus& bus) {
    const auto* scenario=bus.maze_scenario();if(!scenario)return false;
    if(state_.active_object_count)return true;
    const auto spawns=scenario->spawns(state_.selector,{state_.grid_x,state_.grid_y,static_cast<MazeFacing>(state_.facing)},
        (state_.route_gate_a|state_.view_overlay_gate_0a)!=0,state_.remaining_grenade_charges);
    for(auto type:spawns.types)if(type) {
        const auto slot=state_.active_object_count;
        if(slot>=state_.objects.size())return false;
        state_.objects[slot]=MazeObjectRecord{};state_.objects[slot].type=type;
        ++state_.active_object_count;bus.write(0x301,state_.active_object_count);
        const auto bytes=state_.objects[slot].encode();
        for(unsigned i=0;i<bytes.size();++i)bus.write(static_cast<std::uint16_t>(0x310+16*slot+i),bytes[i]);
    }
    if(state_.active_object_count){state_.object_cursor=0x310;bus.write(0,0x10);bus.write(1,3);}
    return true;
}
}
