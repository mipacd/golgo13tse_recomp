#include "overworld_survey.hpp"
#include <algorithm>
#include <stdexcept>
#include <utility>
namespace golgo13::native {
namespace {
using namespace golgo::host;
MapDirection opposite(MapDirection direction) noexcept {
    switch(direction) {
    case MapDirection::Left:return MapDirection::Right;
    case MapDirection::Right:return MapDirection::Left;
    case MapDirection::Up:return MapDirection::Down;
    case MapDirection::Down:return MapDirection::Up;
    default:return MapDirection::Unknown;
    }
}
bool visible(MapMode mode) noexcept {return mode==MapMode::Ground || mode==MapMode::Underwater || mode==MapMode::Scene || mode==MapMode::Assassination;}
bool same(const MapObservation& a,const MapObservation& b) noexcept {
    return a.mode==b.mode && (!visible(a.mode) || (a.area==b.area && a.room==b.room && a.width==b.width && a.player_x==b.player_x));
}
}
OverworldLayoutCatalog::OverworldLayoutCatalog(const decomp::NativeCartridgeImage& image) {
    const auto& program=image.program_data();
    const auto fixed=[&](unsigned address){return program.at(7*16384+address-0xc000);};
    for(unsigned room=0;room<rooms_.size();++room) {
        auto& layout=rooms_[room];const unsigned descriptor=9+6*room;
        layout.identity=static_cast<std::uint8_t>(room);layout.phase=static_cast<std::uint8_t>(3+(program[descriptor+2]>>4));
        layout.cells=static_cast<std::uint8_t>(1+(program[descriptor+2]&15));layout.options=program[descriptor+3];
        const unsigned source=program[descriptor]|unsigned(program[descriptor+1])<<8;
        layout.parameters_valid=source>=0x8000 && source+2u*layout.cells<=0xc000;
        if(layout.parameters_valid)for(unsigned i=0;i<2u*layout.cells;++i)layout.parameters[i]=program[source-0x8000+i];
        if(layout.parameters_valid && (layout.phase==3 || layout.phase==5))
            for(unsigned earlier=1;earlier<room;++earlier) {
                const auto& other=rooms_[earlier];
                if(other.parameters_valid && other.phase==layout.phase && other.cells==layout.cells && other.options==layout.options &&
                    std::equal(layout.parameters.begin(),layout.parameters.begin()+2*layout.cells,other.parameters.begin())) {
                    layout.identity=static_cast<std::uint8_t>(earlier);break;
                }
            }
        const unsigned pointer=0xe192+2*room,list=fixed(pointer)|unsigned(fixed(pointer+1))<<8;
        if(list<0xc000 || list+1+6u*fixed(list)>0x10000)continue;
        for(unsigned i=0;i<fixed(list);++i) {
            const unsigned at=list+1+6*i;
            layout.exits.push_back({fixed(at),fixed(at+1),fixed(at+2),fixed(at+3)});
        }
    }
}
golgo::host::MapObservation OverworldLayoutCatalog::sample(const decomp::SceneController& scene) const noexcept {
    return sample_owned(scene.opening().state().prg_bank_shadow,scene.phase(),scene.rooms().state(),
        scene.encounters().state(),scene.sprites().state());
}
golgo::host::MapObservation OverworldLayoutCatalog::sample(const decomp::SceneSnapshot& scene) const noexcept {
    return sample_owned(scene.opening.prg_bank_shadow,scene.phase_state.phase,scene.room,scene.encounter,scene.sprites);
}
golgo::host::MapObservation OverworldLayoutCatalog::sample_owned(std::uint8_t bank,decomp::GameplayPhase owned_phase,
    const decomp::RoomState& room,const decomp::EncounterState& encounter,const decomp::SpriteMotionState& sprites) const noexcept {
    MapObservation result;
    const unsigned phase=static_cast<unsigned>(owned_phase);
    if(bank==4 && phase==0x20){result.mode=MapMode::Maze;return result;}
    if(bank==2 || (phase>=0x10 && phase<=0x13) || (bank==0 && phase==4))return result;
    if(phase<=2){result.mode=MapMode::Transition;return result;}
    if(room.active_room>=rooms_.size())return result;
    result.room=room.active_room;result.area=room.active_room;
    if(bank==5 && phase==4){result.mode=MapMode::Assassination;result.area=static_cast<std::uint8_t>(79+room.active_room);return result;}
    const auto& layout=rooms_[room.active_room];
    const bool dialogue=bank==3 && encounter.return_prg_bank==0 &&
        (encounter.route==decomp::BankThreeRoute::NametableTransition || encounter.route==decomp::BankThreeRoute::Encounter);
    if(layout.phase!=phase || !(bank==0 || bank==6 || bank==1 || (bank==3 && (dialogue || phase==7))))return {};
    if(phase==3 || phase==5) {
        if(!layout.parameters_valid)return {};
        result.mode=phase==3 ? MapMode::Ground : MapMode::Underwater;
        result.area=layout.identity;result.width=unsigned(layout.cells)*256;
        result.player_x=unsigned(room.coarse_scroll)*256+room.fine_scroll+sprites.sprites[0].x;
    } else if((phase==6 || phase==7) && room.active_room)result.mode=MapMode::Scene;
    return result;
}
golgo::host::MapDirection OverworldLayoutCatalog::event_direction(unsigned from,unsigned to,unsigned cell) const noexcept {
    if(from>=rooms_.size() || to>=rooms_.size())return MapDirection::Unknown;
    const auto& layout=rooms_[from];MapDirection best=MapDirection::Unknown;int distance=100000;
    for(const auto& event:layout.exits) {
        if(event.target!=to)continue;
        const unsigned end=unsigned(event.x)+(event.extent&15);const int center=static_cast<int>(cell*16+8);
        const int delta=center<int(event.x) ? int(event.x)-center : center>int(end) ? center-int(end) : 0;
        MapDirection direction=MapDirection::Unknown;
        if(event.y&0x80)direction=MapDirection::Up;
        else if(!event.x)direction=MapDirection::Left;
        else if(end>=unsigned(layout.cells)*16-3)direction=MapDirection::Right;
        else if(!(event.y&15) && (event.extent&0xf0)<0xe0)direction=MapDirection::Up;
        else if((event.y&15)>=12)direction=MapDirection::Down;
        if(delta<distance && direction!=MapDirection::Unknown){best=direction;distance=delta;}
    }
    return best;
}
golgo::host::MapDirection OverworldLayoutCatalog::connection_direction(const MapRoom& from,const MapRoom& to,
    unsigned from_cell,unsigned to_cell) const noexcept {
    if(from.compact && !to.compact) {
        const auto reverse=event_direction(to.room,from.room,to_cell);
        if(reverse!=MapDirection::Unknown)return opposite(reverse);
    }
    return event_direction(from.room,to.room,from_cell);
}
bool OverworldLayoutCatalog::accepts(const OverworldMap& map) const noexcept {
    for(const auto& room:map.rooms()) {
        if(room.room>=rooms_.size())return false;
        const auto& layout=rooms_[room.room];
        if(room.area==79+room.room) {if(!room.compact || room.cells!=1)return false;}
        else if(room.compact) {if(!room.room || room.area!=room.room || (layout.phase!=6 && layout.phase!=7) || room.cells!=1)return false;}
        else if(!layout.parameters_valid || (layout.phase!=3 && layout.phase!=5) || room.area!=layout.identity || room.cells!=layout.cells)return false;
    }
    return true;
}
OverworldSurvey::OverworldSurvey(std::shared_ptr<const OverworldLayoutCatalog> layouts):layouts_(std::move(layouts)) {
    if(!layouts_)throw std::invalid_argument("Missing overworld layouts");
}
void OverworldSurvey::reset(){map_=OverworldMap{};cached_.reset();previous_.reset();}
void OverworldSurvey::observe(const decomp::SceneController& scene) {
    auto sample=layouts_->sample(scene);
    if(previous_ && same(*previous_,sample))return;
    previous_=sample;
    const auto* from=map_.find(map_.current_area());
    if(from && visible(sample.mode) && from->area!=sample.area) {
        MapRoom to;to.room=sample.room;to.compact=sample.mode==MapMode::Scene || sample.mode==MapMode::Assassination;
        sample.entry_direction=layouts_->connection_direction(*from,to,map_.current_cell(),unsigned(std::max(0,sample.player_x))/256);
    }
    map_.observe(sample);cached_.reset();
}
OverworldSurvey::Snapshot OverworldSurvey::snapshot() const {
    if(map_.rooms().empty())return {};
    if(!cached_)cached_=std::make_shared<const OverworldMap>(map_);
    return cached_;
}
bool OverworldSurvey::restore_snapshot(Snapshot state) {
    if(state && !layouts_->accepts(*state))return false;
    map_=state ? *state : OverworldMap{};cached_=std::move(state);previous_.reset();return true;
}
bool OverworldSurvey::matches_context(const decomp::SceneController& scene) const noexcept {
    return matches(layouts_->sample(scene));
}
bool OverworldSurvey::matches_context(const decomp::SceneSnapshot& scene) const noexcept {
    return matches(layouts_->sample(scene));
}
bool OverworldSurvey::matches(const MapObservation& sample) const noexcept {
    if(!map_.available())return true;
    const auto* room=map_.find(map_.current_area());
    if(!visible(sample.mode) || !room || sample.area!=room->area || sample.room!=room->room)return false;
    const bool compact=sample.mode==MapMode::Scene || sample.mode==MapMode::Assassination;
    const unsigned cells=compact ? 1 : sample.width/256;
    const int position=compact ? 128 : std::clamp(sample.player_x,0,int(cells*256-1));
    return room->compact==compact && room->cells==cells && map_.current_cell()==unsigned(position)/256 &&
        map_.player_fraction()==(position%256+0.5)/256.0;
}
}
