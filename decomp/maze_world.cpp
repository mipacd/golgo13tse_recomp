#include "maze_world.hpp"
#include <stdexcept>
#include <utility>

namespace golgo13::decomp {
MazeWorld::MazeWorld(const std::vector<std::uint8_t>& program) {
    if(program.size()!=8*16384)return;
    const auto byte=[&](unsigned address){return program[4*16384+address-0x8000];};
    const auto word=[&](unsigned address){return static_cast<std::uint16_t>(byte(address)|unsigned(byte(address+1))<<8);};
    for(unsigned i=0;i<selectors_.size();++i)selectors_[i]=byte(0x98f0+i);
    layouts_.resize(18);
    for(unsigned i=0;i<layouts_.size();++i) {
        auto& room=layouts_[i];
        room.identity=word(0x91cb+4*i);room.width=byte(0x91cd+4*i);room.height=byte(0x91ce + 4*i);
        if(!room.valid() || room.identity<0x8000 || unsigned(room.identity)+256>0xc000) {
            room.width=room.height=0;continue;
        }
        room.start={byte(0x9195+i),byte(0x91a7+i),static_cast<MazeFacing>(byte(0x91b9+i))};
        room.palette=byte(0x95e0+i);
        for(unsigned j=0;j<room.sampling_window.size();++j)room.sampling_window[j]=byte(room.identity+j);
    }
}
MazeWorld::MazeWorld(std::vector<MazeLayout> layouts,std::array<std::uint8_t,6> selectors)
    :layouts_(std::move(layouts)),selectors_(selectors) {
    if(layouts_.empty() || layouts_.size()>18)throw std::invalid_argument("Invalid maze world size");
    for(const auto& room:layouts_)if(!room.valid())throw std::invalid_argument("Invalid maze world layout");
}
const MazeLayout* MazeWorld::layout(unsigned selector) const noexcept {
    return selector<layouts_.size() && layouts_[selector].valid() ? &layouts_[selector] : nullptr;
}
std::optional<MazeViewSample> MazeWorld::sample(unsigned selector,MazePose pose) const noexcept {
    const auto* room=layout(selector);if(!room)return std::nullopt;
    return MazeViewSampler::sample(room->width,pose,room->sampling_window,selectors_);
}
}
