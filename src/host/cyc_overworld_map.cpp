#include "cyc_overworld_map.hpp"
#include "wide_flight.hpp"
#include "hw_internal.h"
#include "mod_savestate.h"
#include <algorithm>
#include <cstdlib>
#include <cstring>

namespace golgo::host {
namespace {
OverworldMap exploration;
MapDirection opposite(MapDirection direction) {
    switch (direction) {
    case MapDirection::Up:return MapDirection::Down;
    case MapDirection::Down:return MapDirection::Up;
    case MapDirection::Left:return MapDirection::Right;
    case MapDirection::Right:return MapDirection::Left;
    default:return MapDirection::Unknown;
    }
}
MapDirection event_direction(unsigned from,unsigned to,unsigned source_cell) {
    if (from>=79 || to>=79 || !hw_cart.prg || hw_cart.prg_len<8*16384) return MapDirection::Unknown;
    // $E089 scans fixed-bank $E192 pointers to six-byte trigger records:
    // X, Y/button gate, packed extent, target, initial scroll, spawn.
    const auto fixed=[&](unsigned address){return hw_cart.prg[7*16384+(address&0x3FFF)];};
    const unsigned pointer=0xE192+from*2;
    const unsigned list=fixed(pointer)+256u*fixed(pointer+1);
    if (list<0xC000 || list+1+6u*fixed(list)>0x10000) return MapDirection::Unknown;
    const unsigned columns=((hw_cart.prg[9+from*6+2]&15)+1)*16;
    MapDirection best=MapDirection::Unknown;int distance=100000;
    for (unsigned i=0;i<fixed(list);++i) {
        const unsigned entry=list+1+i*6;
        if (fixed(entry+3)!=to) continue;
        const unsigned x=fixed(entry),y=fixed(entry+1),extent=fixed(entry+2),end=x+(extent&15);
        const int center=static_cast<int>(source_cell*16+8);
        const int delta=center<static_cast<int>(x) ? static_cast<int>(x)-center : center>static_cast<int>(end) ? center-static_cast<int>(end) : 0;
        MapDirection direction=MapDirection::Unknown;
        if (y&0x80) direction=MapDirection::Up; // Explicit Up-button door gate.
        else if (x==0) direction=MapDirection::Left;
        else if (end>=columns-3) direction=MapDirection::Right;
        else if ((y&15)==0 && (extent&0xF0)<0xE0) direction=MapDirection::Up;
        else if ((y&15)>=12) direction=MapDirection::Down;
        if (delta<distance && direction!=MapDirection::Unknown) {best=direction;distance=delta;}
    }
    return best;
}
MapDirection connection_direction(const MapRoom& from,const MapRoom& to,unsigned from_cell,unsigned to_cell) {
    // A scene's scripted exit may use its local left edge even though its
    // overworld door was entered with Up. Prefer the reciprocal door there.
    if (from.compact && !to.compact) {
        const auto reverse=event_direction(to.room,from.room,to_cell);
        if (reverse!=MapDirection::Unknown) return opposite(reverse);
    }
    return event_direction(from.room,to.room,from_cell);
}
void orient_map() {
    std::vector<MapDirection> directions;
    for (const auto& link:exploration.connections()) {
        const auto* from=exploration.find(link.from);const auto* to=exploration.find(link.to);
        directions.push_back(!link.maze && from && to ? connection_direction(*from,*to,link.from_cell,link.to_cell) : MapDirection::Unknown);
    }
    exploration.orient_connections(directions);
}
MapObservation sample() {
    MapObservation result;
    const auto bank=hw.ram[0xFB],phase=hw.ram[0x14],room=hw.ram[0x17];
    if (bank==4 && phase==0x20) {result.mode=MapMode::Maze;return result;}
    if (bank==2 || (phase>=0x10 && phase<=0x13) || (bank==0 && phase==4)) return result;
    if (phase<=2) {result.mode=MapMode::Transition;return result;}
    if (room>=79 || !hw_cart.prg || hw_cart.prg_len<16384) return result;
    result.room=room;result.area=room;
    if (bank==5 && phase==4) {result.mode=MapMode::Assassination;result.area=static_cast<std::uint8_t>(79+room);return result;}
    const unsigned record=9+6*room;
    const auto* descriptor=hw_cart.prg+record;
    const unsigned expected=3+(descriptor[2]>>4);
    const bool dialogue=bank==3 && hw.ram[0x403]==0 && (hw.ram[0x402]==1 || hw.ram[0x402]==2);
    if (expected!=phase || !(bank==0 || bank==6 || bank==1 || (bank==3 && (dialogue || phase==7)))) return result;
    if (phase==3 || phase==5) {
        result.mode=phase==3 ? MapMode::Ground : MapMode::Underwater;
        result.width=((descriptor[2]&15)+1)*256;
        result.player_x=wide_player_world_x();
        // Matching mode/options and complete parameter streams identify reused
        // scrolling geometry across acts. CHR skin/enemy variants do not erase
        // exploration (e.g. $3C/$4D and $4C/$4E). Scene art is insufficient
        // evidence: different stations deliberately keep their own room IDs.
        const unsigned source=descriptor[0]+256u*descriptor[1],bytes=2*((descriptor[2]&15)+1);
        if (source<0x8000 || source+bytes>0xC000) return {};
        for (unsigned earlier=1;earlier<room;++earlier) {
            const auto* other=hw_cart.prg+9+earlier*6;
            const unsigned other_source=other[0]+256u*other[1];
            if (other_source<0x8000 || other_source+bytes>0xC000) continue;
            if (!std::memcmp(descriptor+2,other+2,2) && !std::memcmp(hw_cart.prg+source-0x8000,hw_cart.prg+other_source-0x8000,bytes)) {
                result.area=static_cast<std::uint8_t>(earlier);break;
            }
        }
    } else if ((phase==6 || phase==7) && room!=0) result.mode=MapMode::Scene;
    return result;
}
int save(std::uint8_t* output,int capacity) {
    const auto bytes=exploration.serialize();if (capacity<0 || bytes.size()>static_cast<unsigned>(capacity)) return -1;
    std::memcpy(output,bytes.data(),bytes.size());return static_cast<int>(bytes.size());
}
int validate(const std::uint8_t* data,int length) {OverworldMap candidate;return !length || (length>0 && candidate.restore(data,static_cast<unsigned>(length)));}
int load(const std::uint8_t* data,int length) {
    if (!length) {exploration.detach();return 1;} // Old saves retain known exploration but never infer a teleport edge.
    if (length<=0 || !exploration.restore(data,static_cast<unsigned>(length))) return 0;
    orient_map(); // Upgrade OM01 layouts without discarding exploration.
    return 1;
}
struct Registration {
    Registration() {
        if (!nes_mod_register_savestate_hook("golgo.overworld-map",save,load) ||
            !nes_mod_register_savestate_validator("golgo.overworld-map",validate)) std::abort();
    }
} registration;
}
OverworldMap& overworld_map() {return exploration;}
void observe_overworld_frame(bool restart) {
    if (restart) exploration.detach();
    auto observation=sample();
    const auto* previous=exploration.find(exploration.current_area());
    if (previous && observation.mode!=MapMode::Hidden && observation.area!=previous->area) {
        MapRoom next;next.room=observation.room;next.compact=observation.mode==MapMode::Scene || observation.mode==MapMode::Assassination;
        observation.entry_direction=connection_direction(*previous,next,exploration.current_cell(),static_cast<unsigned>(std::max(0,observation.player_x))/256);
    }
    exploration.observe(observation);
}
}
