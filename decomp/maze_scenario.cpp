#include "maze_scenario.hpp"
#include <stdexcept>
#include <utility>

namespace golgo13::decomp {
MazeScenario::MazeScenario(std::shared_ptr<const MazeWorld> world,std::vector<MazeScenarioRoom> rooms,bool challenge)
    :world_(std::move(world)),rooms_(std::move(rooms)),challenge_(challenge) {
    if(!world_ || rooms_.size()!=world_->layout_count())throw std::invalid_argument("Invalid scenario room count");
    for(unsigned i=0;i<rooms_.size();++i) {
        const auto* layout=world_->layout(i);
        if(!layout || rooms_[i].portals.size()>255)throw std::invalid_argument("Invalid scenario layout");
        const auto contains=[](const MazeLayout& room,MazePose pose){return room.cell(pose.x,pose.y) && static_cast<unsigned>(pose.facing)<4;};
        if(!contains(*layout,layout->start))throw std::invalid_argument("Invalid scenario start");
        for(const auto& p:rooms_[i].portals) {
            if(!contains(*layout,p.source) || static_cast<unsigned>(p.kind)>static_cast<unsigned>(MazePortalKind::InteriorDoor))
                throw std::invalid_argument("Invalid scenario portal");
            if(p.kind!=MazePortalKind::Exit) {
                const auto* target=world_->layout(p.destination);
                if(!target || !contains(*target,p.target))throw std::invalid_argument("Invalid scenario destination");
            }
        }
        for(const auto& e:rooms_[i].encounters)if(!layout->cell(e.x,e.y) || (e.facing>3 && e.facing!=255))
            throw std::invalid_argument("Invalid scenario encounter");
    }
}
const MazeScenarioPortal* MazeScenario::portal(MazeScenarioPortalKey key) const noexcept {
    return key.room<rooms_.size() && key.index<rooms_[key.room].portals.size() ? &rooms_[key.room].portals[key.index] : nullptr;
}
std::optional<MazeScenarioPortalKey> MazeScenario::portal(unsigned room,MazePose pose,bool fall) const noexcept {
    if(room>=rooms_.size())return std::nullopt;
    for(unsigned i=0;i<rooms_[room].portals.size();++i) {
        const auto& p=rooms_[room].portals[i];
        if(p.source.x==pose.x && p.source.y==pose.y && (fall ? p.kind==MazePortalKind::Fall :
           p.kind!=MazePortalKind::Fall && p.source.facing==pose.facing))
            return MazeScenarioPortalKey{static_cast<std::uint8_t>(room),static_cast<std::uint8_t>(i)};
    }
    return std::nullopt;
}
MazeScenarioSpawns MazeScenario::spawns(unsigned room,MazePose pose,bool goggles,unsigned grenades) const noexcept {
    MazeScenarioSpawns out;
    if(room>=rooms_.size() || portal(room,pose))return out; // Keep interaction views free.
    constexpr int dx[]{0,1,0,-1},dy[]{-1,0,1,0};
    for(const auto& e:rooms_[room].encounters) {
        if((e.type&63)==0x16 && e.facing<4) {
            const bool first=e.x==pose.x && e.y==pose.y && e.facing==static_cast<unsigned>(pose.facing);
            const bool other=int(pose.x)==int(e.x)+dx[e.facing] && int(pose.y)==int(e.y)+dy[e.facing] &&
                static_cast<unsigned>(pose.facing)==(e.facing^2u);
            if(first || other)out.types[1]=0xd6;
        } else if(e.x==pose.x && e.y==pose.y && (e.facing==255 || e.facing==static_cast<unsigned>(pose.facing)))out.types[0]=e.type;
    }
    if(out.types[0]==0xcf && goggles)out.types[0]=0;
    if(!grenades && (!out.types[0] || out.types[0]==0xd1))out.types[0]=0xd1;
    return out;
}
}
