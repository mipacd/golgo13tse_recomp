#include "overworld_map.hpp"
#include <algorithm>
#include <utility>

namespace golgo::host {
const MapRoom* OverworldMap::find(unsigned area) const {
    for (const auto& room:rooms_) if (room.area==area) return &room;
    return nullptr;
}
void OverworldMap::detach() { available_=linked_=through_maze_=false; }
namespace {
MapDirection reverse(MapDirection direction) {
    switch (direction) {
    case MapDirection::Left:return MapDirection::Right;
    case MapDirection::Right:return MapDirection::Left;
    case MapDirection::Up:return MapDirection::Down;
    case MapDirection::Down:return MapDirection::Up;
    default:return MapDirection::Unknown;
    }
}
}
void OverworldMap::rebuild_layout() {
    std::vector<bool> placed(rooms_.size(),false);
    int bottom=-2;
    for (unsigned root=0;root<rooms_.size();++root) {
        if (placed[root]) continue;
        rooms_[root].x=0;rooms_[root].y=bottom+2;placed[root]=true;
        bool changed=true;
        while (changed) {
            changed=false;
            for (const auto& link:connections_) {
                unsigned a=0,b=0;
                while (a<rooms_.size() && rooms_[a].area!=link.from) ++a;
                while (b<rooms_.size() && rooms_[b].area!=link.to) ++b;
                if (a==rooms_.size() || b==rooms_.size() || placed[a]==placed[b]) continue;
                auto direction=link.direction;int from=link.from_cell,to=link.to_cell;
                if (placed[b]) {std::swap(a,b);std::swap(from,to);direction=reverse(direction);}
                auto& room=rooms_[b];const auto& source=rooms_[a];
                room.x=source.x+from-to;room.y=source.y;
                switch (direction) {
                case MapDirection::Left:--room.x;break;
                case MapDirection::Right:++room.x;break;
                case MapDirection::Up:--room.y;break;
                case MapDirection::Down:++room.y;break;
                default:room.y+=2;break; // Untraced links remain schematic.
                }
                placed[b]=true;changed=true;
            }
        }
        for (unsigned i=0;i<rooms_.size();++i) if (placed[i]) bottom=std::max(bottom,rooms_[i].y);
    }
}
void OverworldMap::orient_connections(const std::vector<MapDirection>& directions) {
    bool changed=false;
    for (unsigned i=0;i<directions.size() && i<connections_.size();++i)
        if (directions[i]!=MapDirection::Unknown && directions[i]!=connections_[i].direction) {connections_[i].direction=directions[i];changed=true;}
    if (changed) rebuild_layout();
}
void OverworldMap::observe(const MapObservation& sample) {
    available_=false;
    if (sample.mode==MapMode::Transition) return;
    if (sample.mode==MapMode::Maze) { if (linked_) through_maze_=true; return; }
    if (sample.mode==MapMode::Hidden) { detach(); return; }
    if (sample.area>=158) { detach(); return; }
    const bool compact=sample.mode==MapMode::Scene || sample.mode==MapMode::Assassination;
    const unsigned cells=compact ? 1 : (std::clamp(sample.width,1u,4096u)+255)/256;
    const int position=compact ? 128 : std::clamp(sample.player_x,0,static_cast<int>(cells*256-1));
    const unsigned cell=static_cast<unsigned>(position)/256;
    bool topology_changed=false;
    auto existing=std::find_if(rooms_.begin(),rooms_.end(),[&](const MapRoom& room){return room.area==sample.area;});
    if (existing==rooms_.end()) {
        MapRoom room; room.area=sample.area; room.room=sample.room; room.cells=static_cast<std::uint8_t>(cells); room.compact=compact;
        rooms_.push_back(room); existing=rooms_.end()-1;
        topology_changed=true;
    }
    if (existing->cells!=cells || existing->compact!=compact) { detach(); return; }
    existing->discovered|=static_cast<std::uint16_t>(1u<<cell);
    existing->room=sample.room; // Latest ROM variant of a shared area.
    if (linked_ && (current_!=sample.area || through_maze_) && connections_.size()<512) {
        MapConnection link{static_cast<std::uint8_t>(current_),sample.area,static_cast<std::uint8_t>(cell_),static_cast<std::uint8_t>(cell),through_maze_,sample.entry_direction};
        const auto same=[&](const MapConnection& other) {
            return other.maze==link.maze && ((other.from==link.from && other.to==link.to && other.from_cell==link.from_cell && other.to_cell==link.to_cell) ||
                (other.from==link.to && other.to==link.from && other.from_cell==link.to_cell && other.to_cell==link.from_cell));
        };
        if (std::none_of(connections_.begin(),connections_.end(),same)) {connections_.push_back(link);topology_changed=true;}
    }
    if (topology_changed) rebuild_layout();
    current_=sample.area; cell_=cell; fraction_=(position%256+0.5)/256.0;
    available_=linked_=true; through_maze_=false;
}
std::vector<std::uint8_t> OverworldMap::serialize() const {
    std::vector<std::uint8_t> data{'O','M','0','3'};
    const auto byte=[&](unsigned v){ data.push_back(static_cast<std::uint8_t>(v)); };
    const auto word=[&](unsigned v){byte(v);byte(v>>8);};
    byte(static_cast<unsigned>(rooms_.size())); word(static_cast<unsigned>(connections_.size()));
    byte(current_); byte(cell_); byte(available_ | (linked_<<1) | (through_maze_<<2)); word(static_cast<unsigned>(fraction_*512+0.5));
    for (const auto& room:rooms_) {byte(room.area);byte(room.room);byte(room.cells);byte(room.compact);word(room.discovered);word(room.x+4096);word(room.y+4096);}
    for (const auto& link:connections_) {byte(link.from);byte(link.to);byte(link.from_cell);byte(link.to_cell);byte(link.maze | (static_cast<unsigned>(link.direction)<<1));}
    return data;
}
bool OverworldMap::restore(const std::uint8_t* data,std::size_t length) {
    if (!data || length<11 || data[0]!='O' || data[1]!='M' || data[2]!='0' || (data[3]!='1' && data[3]!='2' && data[3]!='3')) return false;
    const bool legacy=data[3]=='1';
    const unsigned count=data[4],links=data[5]+256u*data[6];
    const unsigned header=data[3]=='3' ? 12 : 11;
    if (count>158 || links>512 || length!=header+count*10+links*5 || data[9]>7 || data[8]>15) return false;
    OverworldMap candidate;
    const auto word=[&](std::size_t p){return data[p]+256u*data[p+1];};
    if(data[3]=='3' && word(10)>512)return false;
    std::size_t p=header;
    for (unsigned i=0;i<count;++i,p+=10) {
        MapRoom room;room.area=data[p];room.room=data[p+1];room.cells=data[p+2];room.compact=data[p+3]!=0;
        room.discovered=static_cast<std::uint16_t>(word(p+4));room.x=static_cast<int>(word(p+6))-4096;room.y=static_cast<int>(word(p+8))-(legacy ? 0 : 4096);
        if (room.area>=158 || room.room>=79 || !room.cells || room.cells>16 || data[p+3]>1 || (room.compact && room.cells!=1) ||
            !room.discovered || (room.discovered>>room.cells) || candidate.find(room.area) || room.x < -4096 || room.x>4096 || room.y < -316 || room.y>316) return false;
        candidate.rooms_.push_back(room);
    }
    for (unsigned i=0;i<links;++i,p+=5) {
        MapConnection link{data[p],data[p+1],data[p+2],data[p+3],bool(data[p+4]&1),legacy ? MapDirection::Unknown : static_cast<MapDirection>(data[p+4]>>1)};
        const auto* from=candidate.find(link.from);const auto* to=candidate.find(link.to);
        if (!from || !to || data[p+4]>(legacy ? 1 : 9) || link.from_cell>=from->cells || link.to_cell>=to->cells ||
            !(from->discovered&(1u<<link.from_cell)) || !(to->discovered&(1u<<link.to_cell))) return false;
        candidate.connections_.push_back(link);
    }
    candidate.current_=data[7];candidate.cell_=data[8];candidate.available_=data[9]&1;candidate.linked_=data[9]&2;candidate.through_maze_=data[9]&4;
    candidate.fraction_=data[3]=='3' ? word(10)/512.0 : data[10]/255.0;
    const auto* current=candidate.find(candidate.current_);
    if ((candidate.available_ || candidate.linked_) && (!current || candidate.cell_>=current->cells || !(current->discovered&(1u<<candidate.cell_)))) return false;
    if ((candidate.available_ && !candidate.linked_) || (candidate.through_maze_ && !candidate.linked_)) return false;
    *this=std::move(candidate);return true;
}
}
