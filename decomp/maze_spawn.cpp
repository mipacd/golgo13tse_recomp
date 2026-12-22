#include "maze_room.hpp"
#include "maze_preview_bus.hpp"
#include "cpu_data_source.hpp"

#include <cassert>

namespace golgo13::decomp {
namespace {
std::optional<std::uint8_t> spawn_list_byte(
    BootBus& bus,std::uint16_t binding,std::uint8_t index) {
    const auto low=bus.read(binding);
    const auto high=bus.read(binding+1);
    return detail::CpuDataSource(static_cast<std::uint16_t>(low|(high<<8))).read(bus,index);
}
}

std::optional<std::uint8_t> MazeRoomManager::spawn_object_for_view_unchecked(
    BootBus& bus,std::uint8_t incoming_x) {
    if (state_.active_object_count!=0) return incoming_x;
    if(bus.maze_scenario())return spawn_scenario_objects(bus) ? std::optional<std::uint8_t>(incoming_x) : std::nullopt;
    const auto cpu_x=static_cast<std::uint8_t>(state_.selector<<1);
    const auto publish=[&](std::uint16_t table,std::uint16_t address,std::uint16_t& owner) {
        const auto low=bus.read(static_cast<std::uint16_t>(table+cpu_x));
        owner=static_cast<std::uint16_t>((owner&0xFF00)|low); bus.write(address,low);
        const auto high=bus.read(static_cast<std::uint16_t>(table+cpu_x+1));
        owner=static_cast<std::uint16_t>(low|(high<<8)); bus.write(address+1,high);
    };
    publish(0x86DF,0x60,state_.event_cell_list);
    publish(0x8703,0x62,state_.event_facing_list);
    publish(0x8727,0x64,state_.event_payload_list);
    state_.event_cell_key=static_cast<std::uint8_t>((state_.grid_x<<4)|state_.grid_y);
    bus.write(0x6A,state_.event_cell_key);
    // Nothing in the search writes CPU memory. After all byte-Y positions
    // fail to return/spawn, Y wraps to the identical search state: a cycle.
    for (unsigned visit=0;visit<256;++visit) {
        const auto index=static_cast<std::uint8_t>(visit);
        const auto cell=spawn_list_byte(bus,0x60,index);
        if (!cell) return std::nullopt;
        if (*cell>state_.event_cell_key) return cpu_x;
        if (*cell!=state_.event_cell_key) continue;
        const auto facing=spawn_list_byte(bus,0x62,index);
        if (!facing) return std::nullopt;
        if ((*facing&0x80)==0 && *facing!=state_.facing) continue;
        // $8FAB precedes the payload read. Sources can alias the count or
        // newly published current-record pointer at $00/$01.
        state_.active_object_count=1; bus.write(0x301,1);
        state_.object_cursor=0x310; bus.write(0,0x10); bus.write(1,3);
        const auto type=spawn_list_byte(bus,0x64,index);
        if (!type) return std::nullopt;
        state_.objects[0].type=*type; bus.write(0x310,*type);
        return cpu_x;
    }
    return std::nullopt;
}

std::optional<std::uint8_t> MazeRoomManager::try_spawn_object_for_view(
    BootBus& bus,std::uint8_t incoming_x) {
    if (state_.active_object_count!=0) {
        if(!ensure_remembered_wall_object(bus))return std::nullopt;
        state_.view_audio_cpu_x=incoming_x;
        return incoming_x;
    }
    const bool exclusive=bus.execution_contract()==ExecutionContract::ExclusiveUpdate;
    if(!exclusive) {
        detail::MazePreviewBus memory(bus); auto preview=*this;
        if (!preview.spawn_object_for_view_unchecked(memory,incoming_x) || !memory.valid())
            return std::nullopt;
    }
    const auto result=spawn_object_for_view_unchecked(bus,incoming_x);
    assert(result || exclusive);
    if (result) { import_legacy_state(bus); state_.view_audio_cpu_x=*result; }
    if(result && !ensure_remembered_wall_object(bus))return std::nullopt;
    return result;
}

bool MazeRoomManager::spawn_object_for_view(BootBus& bus) {
    return try_spawn_object_for_view(bus,state_.view_audio_cpu_x).has_value();
}

} // namespace golgo13::decomp
