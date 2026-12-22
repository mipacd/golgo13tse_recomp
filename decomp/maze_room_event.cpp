#include "maze_room.hpp"
#include "maze_room_event.hpp"
#include "maze_event_catalog.hpp"
#include "maze_preview_bus.hpp"
#include "cpu_data_source.hpp"

#include <cassert>

namespace golgo13::decomp {
namespace {
std::optional<std::uint8_t> event_byte(BootBus& bus,std::uint16_t binding,std::uint8_t index) {
    const auto low=bus.read(binding), high=bus.read(binding+1);
    return detail::CpuDataSource(static_cast<std::uint16_t>(low|(high<<8))).read(bus,index);
}
}

std::optional<std::uint8_t> MazeRoomManager::advance_room_event_unchecked(
    BootBus& bus,std::uint8_t incoming_x) {
    if(bus.maze_scenario())return advance_scenario_room_event(bus) ? std::optional<std::uint8_t>(incoming_x) : std::nullopt;
    if(const auto* catalog=bus.maze_event_catalog()) {
        const auto* room=catalog->room(state_.selector);
        if(!room)return std::nullopt;
        // The decoder owns pointer interpretation. These stores preserve the
        // compatibility snapshot; they are no longer inputs to native lookup.
        const auto project=[&](unsigned index,std::uint16_t address,std::uint16_t& field) {
            field=room->compatibility_lists[index];bus.write(address,static_cast<std::uint8_t>(field));
            bus.write(address+1,static_cast<std::uint8_t>(field>>8));
        };
        project(0,0x60,state_.event_cell_list);project(1,0x62,state_.event_facing_list);project(2,0x64,state_.event_payload_list);
        state_.event_cell_key=static_cast<std::uint8_t>((state_.grid_x<<4)|state_.grid_y);bus.write(0x6a,state_.event_cell_key);
        const auto event=catalog->lookup(state_.selector,state_.grid_x,state_.grid_y,state_.facing);
        if(!event)return std::nullopt;
        state_.movement_animation=state_.view_offset_x=state_.view_offset_y=0;
        bus.write(0x84,0);bus.write(0x7e,0);bus.write(0x7f,0);
        if(event->interaction()) {
            state_.interaction_index=event->interaction_index();bus.write(0x82,state_.interaction_index);return incoming_x;
        }
        state_.event_action=event->selection;bus.write(0x7d,state_.event_action);
        state_.indirect_handler=event->compatibility_handler;
        bus.write(0x6d,static_cast<std::uint8_t>(state_.indirect_handler));
        bus.write(0x6e,static_cast<std::uint8_t>(state_.indirect_handler>>8));
        return apply_room_event_handler(bus,*event->action,static_cast<std::uint8_t>(event->selection<<1));
    }
    const auto selector=static_cast<std::uint8_t>(state_.selector<<1);
    const auto publish=[&](std::uint16_t table,std::uint16_t address,std::uint16_t& owner) {
        const auto low=bus.read(static_cast<std::uint16_t>(table+selector));
        owner=static_cast<std::uint16_t>((owner&0xFF00)|low); bus.write(address,low);
        const auto high=bus.read(static_cast<std::uint16_t>(table+selector+1));
        owner=static_cast<std::uint16_t>(low|(high<<8)); bus.write(address+1,high);
    };
    publish(0x976E,0x60,state_.event_cell_list);
    publish(0x9792,0x62,state_.event_facing_list);
    publish(0x97B6,0x64,state_.event_payload_list);
    state_.event_cell_key=static_cast<std::uint8_t>((state_.grid_x<<4)|state_.grid_y);
    bus.write(0x6A,state_.event_cell_key);
    std::optional<std::uint8_t> selected;
    for (unsigned visit=0;visit<256;++visit) {
        const auto index=static_cast<std::uint8_t>(visit);
        const auto cell=event_byte(bus,0x60,index);
        if (!cell) return std::nullopt;
        if (*cell>state_.event_cell_key) {
            selected=static_cast<std::uint8_t>(state_.facing+1); break;
        }
        if (*cell!=state_.event_cell_key) continue;
        const auto facing=event_byte(bus,0x62,index);
        if (!facing) return std::nullopt;
        // Room events require an exact facing, including its high bit.
        if (*facing!=state_.facing) continue;
        selected=event_byte(bus,0x64,index);
        if (!selected) return std::nullopt;
        break;
    }
    if (!selected) return std::nullopt; // Byte-Y wrap repeats an unchanged search.
    state_.movement_animation=0; bus.write(0x84,0);
    state_.view_offset_x=0; bus.write(0x7E,0);
    state_.view_offset_y=0; bus.write(0x7F,0);
    if ((*selected&0x80)!=0) {
        state_.interaction_index=*selected&0x7F; bus.write(0x82,state_.interaction_index);
        return incoming_x;
    }
    state_.event_action=*selected; bus.write(0x7D,*selected);
    const auto cpu_x=static_cast<std::uint8_t>(*selected<<1);
    const auto low=bus.read(static_cast<std::uint16_t>(0x85B7+cpu_x));
    state_.indirect_handler=static_cast<std::uint16_t>((state_.indirect_handler&0xFF00)|low);
    bus.write(0x6D,low);
    const auto high=bus.read(static_cast<std::uint16_t>(0x85B8+cpu_x));
    state_.indirect_handler=static_cast<std::uint16_t>(low|(high<<8)); bus.write(0x6E,high);
    const auto handler=classify_maze_room_event(state_.indirect_handler);
    if (!handler) return std::nullopt;
    return apply_room_event_handler(bus,*handler,cpu_x);
}

std::optional<std::uint8_t> MazeRoomManager::try_advance_room_event(BootBus& bus,std::uint8_t incoming_x) {
    if(bus.execution_contract()==ExecutionContract::ExclusiveUpdate) {
        const auto result=advance_room_event_unchecked(bus,incoming_x);
        if(result)import_legacy_state(bus);
        return result;
    }
    detail::MazePreviewBus memory(bus); auto preview=*this;
    if (!preview.advance_room_event_unchecked(memory,incoming_x) || !memory.valid()) return std::nullopt;
    const auto result=advance_room_event_unchecked(bus,incoming_x); assert(result);
    if (result) import_legacy_state(bus);
    return result;
}

bool MazeRoomManager::advance_standard_navigation(BootBus& bus,std::uint8_t newly_pressed) {
    if(bus.execution_contract()==ExecutionContract::ExclusiveUpdate) {
        const bool result=advance_standard_navigation_unchecked(bus,newly_pressed);
        if(result)import_legacy_state(bus);
        return result;
    }
    detail::MazePreviewBus memory(bus); auto preview=*this;
    if (!preview.advance_standard_navigation_unchecked(memory,newly_pressed) || !memory.valid()) return false;
    const bool result=advance_standard_navigation_unchecked(bus,newly_pressed); assert(result);
    if (result) import_legacy_state(bus);
    return result;
}

} // namespace golgo13::decomp
