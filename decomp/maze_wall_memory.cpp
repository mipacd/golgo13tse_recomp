#include "maze_room.hpp"
#include "frame_flow.hpp"
#include <vector>

namespace golgo13::decomp {
std::optional<MazeWallPose> MazeRoomManager::current_wall_pose(BootBus& bus) const {
    if(state_.selector>=18 || !state_.width || !state_.height || state_.width>16 || state_.height>16 ||
       state_.grid_x>=state_.width || state_.grid_y>=state_.height || state_.facing>=4)return std::nullopt;
    // Validate the legacy import boundary against the selected layout record.
    // Physical progress is keyed by layout identity, not its selector alias.
    std::uint16_t layout=0;
    if(const auto* world=bus.maze_world()) {
        const auto* room=world->layout(state_.selector);
        if(!room || room->identity!=state_.map_address || room->width!=state_.width || room->height!=state_.height)return std::nullopt;
        layout=room->identity;
    } else {
        const auto descriptor=static_cast<std::uint16_t>(0x91CB+4*state_.selector);
        layout=static_cast<std::uint16_t>(bus.read(descriptor)|(bus.read(descriptor+1)<<8));
        if(layout!=state_.map_address || bus.read(descriptor+2)!=state_.width || bus.read(descriptor+3)!=state_.height)return std::nullopt;
    }
    MazeWallPose pose{layout,state_.grid_x,state_.grid_y,state_.facing};
    return MazeWallEdge::from_pose(pose) ? std::optional<MazeWallPose>(pose) : std::nullopt;
}

bool MazeRoomManager::ensure_remembered_wall_object(BootBus& bus) {
    if(!wall_memory_enabled(bus))return true;
    const auto pose=current_wall_pose(bus);
    if(!pose || !state_.destroyed_walls.contains(*pose))return true;
    if(state_.active_object_count>state_.objects.size())return false;
    for(unsigned i=0;i<state_.active_object_count;++i)if((state_.objects[i].type&0x3f)==3)return true;
    if(state_.active_object_count==state_.objects.size())return false;
    // Opposite approaches need the same slab and original aperture sprites,
    // even when the original direction-specific event creates no wall here.
    const auto slot=state_.active_object_count;
    append_view_object(bus,0x43);
    state_.objects[slot]=MazeObjectRecord{};state_.objects[slot].type=0x43;
    const auto encoded=state_.objects[slot].encode();
    for(unsigned i=0;i<encoded.size();++i)bus.write(static_cast<std::uint16_t>(0x0310+16*slot+i),encoded[i]);
    state_.painted_breach.reset();return true;
}

bool MazeRoomManager::paint_remembered_breach(BootBus& bus) {
    struct Tile {std::uint16_t address;std::uint8_t value;};
    std::vector<Tile> aperture;
    std::array<bool,256> visited{};
    unsigned index=0;
    // Decode the original explosion's readback rectangles before any write.
    // The untouched source page supplies live corridor tiles, not a screenshot
    // or a stored whole-room image. Cyclic/invalid tables reject explicitly.
    for(unsigned visit=0;index!=255;++visit) {
        if(visit==32 || visited[index])return false;
        visited[index]=true;
        const auto record=static_cast<std::uint16_t>(0xA40F+4*index);
        const unsigned address=bus.read(record)|(bus.read(record+1)<<8),control=bus.read(record+2);
        const unsigned count=(control&63) ? control&63 : 64,step=(control&128) ? 32 : 1;
        for(unsigned i=0;i<count;++i) {
            const unsigned destination=address+i*step,source=(address&0x23ff)+i*step;
            if(destination<0x2800 || destination>=0x2c00 || source<0x2000 || source>=0x2400)return false;
            const auto tile=bus.peek_ppu_memory(static_cast<std::uint16_t>(source));
            if(!tile)return false;
            aperture.push_back({static_cast<std::uint16_t>(destination),*tile});
        }
        index=bus.read(record+3);
    }
    const auto control=bus.read(0x00FF);
    bus.write(0x2000,static_cast<std::uint8_t>(control&~4));
    const auto address=[&](std::uint16_t value) {
        bus.read(0x2002);bus.write(0x2006,static_cast<std::uint8_t>(value>>8));
        bus.write(0x2006,static_cast<std::uint8_t>(value));
    };
    for(unsigned row=6;row<=21;++row) {
        address(static_cast<std::uint16_t>(0x2800+row*32+4));
        for(unsigned column=4;column<28;++column)bus.write(0x2007,3);
    }
    for(const auto& tile:aperture){address(tile.address);bus.write(0x2007,tile.value);}
    set_ppu_control(bus,static_cast<std::uint8_t>(control|2)); // Display the lowered slab page.
    restore_ppu_scroll(bus);
    return true;
}

bool MazeRoomManager::refresh_remembered_breach(BootBus& bus) {
    if(!wall_memory_enabled(bus) || (state_.frame_state!=7 && state_.frame_state!=8)) {
        state_.painted_breach.reset();return true;
    }
    const auto pose=current_wall_pose(bus);
    if(!pose){state_.painted_breach.reset();return true;}
    // Old saves have no history. Learn a visible, fully completed breach;
    // do not guess whether an unseen wall had been destroyed in their past.
    for(unsigned i=0;i<std::min<std::size_t>(state_.active_object_count,state_.objects.size());++i) {
        const auto& object=state_.objects[i];
        if((object.type&0x3f)==3 && (object.type&0x80) && object.stage==7 && !(object.movement_block_flags&0x80) &&
           !state_.destroyed_walls.contains(*pose)) {
            if(!state_.destroyed_walls.remember(*pose))return false;
            state_.painted_breach=*pose;
        }
    }
    if(!state_.destroyed_walls.contains(*pose)){state_.painted_breach.reset();return true;}
    if(state_.painted_breach && *state_.painted_breach==*pose)return true;
    if(!paint_remembered_breach(bus))return false;
    state_.painted_breach=*pose;return true;
}
} // namespace golgo13::decomp
