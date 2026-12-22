#include "generated_maze.hpp"
#include <stdexcept>

namespace golgo13::native {
bool canonical_maze_selection(golgo::host::MazeSelection& selection) noexcept {
    if(static_cast<unsigned>(selection.difficulty)>2 || selection.stock< -1 || selection.stock>17 || selection.generation<1 || selection.generation>3)return false;
    if(selection.stock>=0){selection.seed=static_cast<std::uint32_t>(selection.stock);selection.generation=1;}
    else selection.seed&=selection.generation==1 ? 0xffffffu : selection.generation==2 ? 0x7fffffu : 0x3fffffu;
    return true;
}
void MazeRunProgress::observe(bool standard_view,bool completed,std::uint16_t health) noexcept {
    if(finished)return;
    if(!entered){if(!standard_view)return;entered=true;}
    else if(frames<maximum_frames)++frames;
    if(!health || completed){finished=true;won=health!=0 && completed;}
}
bool MazeRunProgress::valid(bool active,bool completed) const noexcept {
    if(!active)return !frames && !entered && !finished && !won && !completed;
    return frames<=maximum_frames && (entered || (!frames && !finished && !won && !completed)) &&
        (!won || (finished && completed)) && (!completed || finished);
}
GeneratedMaze::GeneratedMaze(golgo::host::MazeSelection selection,const decomp::MazeWorld& stock):GeneratedMaze(selection,stock.selectors()) {}
GeneratedMaze::GeneratedMaze(golgo::host::MazeSelection selection,std::array<std::uint8_t,6> selectors) {
    using namespace decomp;
    if(selection.stock!=-1 || static_cast<unsigned>(selection.difficulty)>2 || selection.generation<1 || selection.generation>3)
        throw std::invalid_argument("INVALID GENERATED MAZE SELECTION");
    definition_=golgo::host::generate_maze(selection);
    std::string error;if(!golgo::host::validate_maze(definition_,error))throw std::invalid_argument(error);
    std::vector<MazeLayout> layouts;std::vector<MazeScenarioRoom> rooms;
    for(unsigned i=0;i<definition_.floors.size();++i) {
        const auto& floor=definition_.floors[i];MazeLayout layout;
        layout.identity=static_cast<std::uint16_t>(0x8000+256*i);
        layout.width=static_cast<std::uint8_t>(floor.width);layout.height=static_cast<std::uint8_t>(floor.height);
        layout.palette=static_cast<std::uint8_t>(floor.palette);
        layout.start={static_cast<std::uint8_t>(floor.start_x),static_cast<std::uint8_t>(floor.start_y),MazeFacing::North};
        layout.sampling_window.fill(0x55);
        for(unsigned j=0;j<floor.width*floor.height;++j)layout.sampling_window[j]=floor.geometry[j];
        layouts.push_back(layout);MazeScenarioRoom room;
        for(const auto& e:floor.encounters)room.encounters.push_back({e.x,e.y,e.facing,e.type});
        for(const auto& p:floor.portals) {
            MazeScenarioPortal portal;
            portal.source={static_cast<std::uint8_t>(p.x),static_cast<std::uint8_t>(p.y),static_cast<MazeFacing>(p.facing)};
            portal.kind=static_cast<MazePortalKind>(p.kind);
            portal.destination=static_cast<std::uint8_t>(p.destination<0 ? 0 : p.destination);
            portal.target={static_cast<std::uint8_t>(p.target_x),static_cast<std::uint8_t>(p.target_y),static_cast<MazeFacing>(p.target_facing)};
            room.portals.push_back(portal);
        }
        rooms.push_back(std::move(room));
    }
    auto world=std::make_shared<const MazeWorld>(std::move(layouts),selectors);
    scenario_=std::make_shared<const MazeScenario>(std::move(world),std::move(rooms),selection.challenge);
}
}
