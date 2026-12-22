#include "maze_survey.hpp"
#include "maze_enemy_view.hpp"
#include <algorithm>
#include <stdexcept>
#include <utility>

namespace golgo13::native {
namespace {
using namespace golgo::host;
bool same(const MazeMapObservation& a,const MazeMapObservation& b) noexcept {
    if(!a.active && !b.active)return true;
    return a.active==b.active && a.features_valid==b.features_valid &&
        a.floor==b.floor && a.width==b.width && a.height==b.height &&
        a.x==b.x && a.y==b.y && a.facing==b.facing &&
        a.geometry==b.geometry && a.features==b.features &&
        a.movement_valid==b.movement_valid && a.enemy_directions_valid==b.enemy_directions_valid &&
        a.enemy_directions==b.enemy_directions;
}
}
MazeLayoutCatalog::MazeLayoutCatalog(const decomp::NativeCartridgeImage& image):MazeLayoutCatalog(image.maze_world_data()) {}
MazeLayoutCatalog::MazeLayoutCatalog(std::shared_ptr<const decomp::MazeWorld> world):world_(std::move(world)) {
    if(!world_ || !world_->layout_count() || world_->layout_count()>18)throw std::invalid_argument("Invalid maze world");
    for(unsigned i=0;i<world_->layout_count();++i) {
        const auto* source=world_->layout(i);
        if(!source)throw std::invalid_argument("Invalid maze layout descriptor");
        for(unsigned j=0;j<i;++j)if(world_->layout(j)->identity==source->identity &&
            (world_->layout(j)->width!=source->width || world_->layout(j)->height!=source->height))
            throw std::invalid_argument("Conflicting maze layout aliases");
    }
}
golgo::host::MazeMapObservation MazeLayoutCatalog::sample(bool maze_active,
    const decomp::MazeRoomState& state) const noexcept {
    MazeMapObservation out;
    if(!maze_active)return out;
    const auto* source=world_->layout(state.selector);if(!source)return out;
    const auto& layout=*source;
    if(state.map_address!=layout.identity || state.width!=layout.width || state.height!=layout.height ||
       state.grid_x>=layout.width || state.grid_y>=layout.height || state.facing>=4 ||
       state.active_object_count>state.objects.size())return out;
    out.active=true;out.floor=layout.identity;out.width=layout.width;out.height=layout.height;
    out.x=state.grid_x;out.y=state.grid_y;out.facing=state.facing;
    out.geometry=*layout.cell(out.x,out.y);
    out.movement_valid=state.movement_kind==0;
    // $8188 and $826D input views own the current pose's objects. During a
    // turn/redraw the retained list can still describe the preceding facing.
    out.features_valid=state.frame_state==8 || state.frame_state==0x10;
    if(!out.features_valid)return out;
    out.enemy_directions_valid=true;
    for(unsigned i=0;i<state.active_object_count;++i) {
        const auto& object=state.objects[i];
        if(const auto view=decomp::maze_enemy_view(object.type)){
            const unsigned direction=(state.facing+static_cast<unsigned>(*view))&3;
            out.enemy_directions|=static_cast<std::uint8_t>(1u<<direction);
            if(*view==decomp::MazeEnemyView::Front)out.features|=MazeEnemy;
            continue;
        }
        switch(object.type&0x3f) {
        case 3:
            // A live drop wall supersedes this one directional layout field.
            // A blasted slab retains its object and aperture but is passable.
            out.geometry&=static_cast<std::uint8_t>(~(3u<<(out.facing*2)));
            if(!((object.type&0x80) && !(object.movement_block_flags&0x80))) {
                out.geometry|=static_cast<std::uint8_t>(1u<<(out.facing*2));
                out.features|=MazeTrap|MazeClosedWall;
            }
            break;
        case 5:
        case 0x16:case 0x17:case 0x18:case 0x19:case 0x1a:case 0x2c:
            out.features|=MazeTrap;break;
        default:break;
        }
    }
    return out;
}
bool MazeLayoutCatalog::accepts(const golgo::host::MazeMap& map) const noexcept {
    for(const auto& floor:map.floors()) {
        bool found=false;
        for(unsigned i=0;i<world_->layout_count();++i) {
            const auto* layout=world_->layout(i);
            if(layout && floor.identity==layout->identity && floor.width==layout->width && floor.height==layout->height){found=true;break;}
        }
        if(!found)return false;
    }
    return true;
}
MazeSurvey::MazeSurvey(std::shared_ptr<const MazeLayoutCatalog> layouts):layouts_(std::move(layouts)) {
    if(!layouts_)throw std::invalid_argument("Missing maze layouts");
    reset();
}
void MazeSurvey::reset() {
    map_=std::make_shared<const golgo::host::MazeMap>();previous_.reset();
}
bool MazeSurvey::observe(bool maze_active,const decomp::MazeRoomState& state) {
    const auto sample=layouts_->sample(maze_active,state);
    if(previous_ && same(*previous_,sample))return false;
    auto next=std::make_shared<golgo::host::MazeMap>(*map_);
    next->observe(sample);map_=std::move(next);previous_=sample;return true;
}
bool MazeSurvey::restore(const std::uint8_t* bytes,std::size_t size) {
    // Eighteen 16x16 floors, each with a four-byte descriptor and eight-byte
    // cell record, plus eleven header bytes. Reject before allocating a model.
    if(size>maximum_bytes)return false;
    auto next=std::make_shared<golgo::host::MazeMap>();
    if(!next->restore(bytes,size) || !layouts_->accepts(*next))return false;
    map_=std::move(next);previous_.reset();return true;
}
bool MazeSurvey::restore_snapshot(Snapshot state) {
    if(state && !layouts_->accepts(*state))return false;
    if(state)map_=std::move(state);else reset();
    previous_.reset();return true;
}
bool MazeSurvey::matches_context(bool maze_active,const decomp::MazeRoomState& state) const noexcept {
    if(!map_->available())return true;
    const auto sample=layouts_->sample(maze_active,state);
    const auto* floor=map_->current_floor();
    return sample.active && floor && floor->identity==sample.floor && floor->width==sample.width &&
        floor->height==sample.height && map_->x()==sample.x && map_->y()==sample.y && map_->facing()==sample.facing;
}
} // namespace golgo13::native
