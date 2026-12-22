#include "maze_transition.hpp"

namespace golgo13::decomp {
namespace {
using Change=MazeCoordinateChange;
Change set(std::uint8_t value) {return {Change::Kind::Set,value};}
Change add(std::uint8_t value) {return {Change::Kind::Add,value};}
constexpr std::array<std::uint16_t,22> interaction_handlers{{
    0x8C5B,0x8C5C,0x8C6B,0x8C78,0x8C81,0x8C86,0x8C8B,0x8C90,
    0x8C95,0x8C9A,0x8C9F,0x8C95,0x8CA4,0x8CA9,0x8CB3,0x8CB8,
    0x8CC2,0x8CCB,0x8CD8,0x8CE1,0x8CEE,0x8CFD}};
constexpr std::array<std::uint16_t,18> fall_handlers{{
    0xA745,0xA759,0xA761,0xA761,0xA762,0xA761,0xA762,0xA762,0xA761,
    0xA761,0xA761,0xA761,0xA761,0xA768,0xA76B,0xA779,0xA761,0xA761}};
}
std::uint8_t MazeCoordinateChange::apply(std::uint8_t previous) const noexcept {
    switch(kind) {
    case Kind::Preserve:return previous;
    case Kind::Set:return value;
    case Kind::Add:return static_cast<std::uint8_t>(previous+value);
    }
    return previous;
}
MazeArrival MazeTransition::arrive(std::uint8_t selector,MazePose pose) const noexcept {
    for(unsigned step=0;step<room_steps;++step)selector=room.apply(selector);
    pose.x=x.apply(pose.x);pose.y=y.apply(pose.y);
    if(reverse_facing)pose.facing=static_cast<MazeFacing>((static_cast<unsigned>(pose.facing)+2)&3);
    return {selector,pose};
}
std::optional<MazeTransitionCatalog::Decision> MazeTransitionCatalog::stock_interaction(unsigned index) noexcept {
    if(index>=interaction_handlers.size())return std::nullopt;
    Decision result;result.compatibility_handler=interaction_handlers[index];auto& t=result.transition;
    // Destination selectors, independent of their original function addresses.
    constexpr std::array<std::uint8_t,22> destinations{{0,2,0,0,5,4,3,1,7,6,8,7,10,11,9,16,0,15,0,13,17,15}};
    if(index==0)return result;
    if(index==3 || index==16 || index==18) {
        t.campaign_room=index==3 ? 2 : index==16 ? 0x17 : 0x1a;return result;
    }
    t.room=set(destinations[index]);t.room_steps=1;t.reverse_facing=true;
    switch(index) {
    case 1:t.x=set(5);t.y=set(0);break;
    case 2:t.x=set(4);t.y=set(4);break;
    case 13:t.y=set(0);break;
    case 15:t.y=set(4);break;
    case 17:t.x=set(0);t.y=add(255);break;
    case 19:t.x=set(2);t.y=add(1);break;
    case 20:t.x=set(2);t.y=set(3);break;
    case 21:t.x=set(3);t.y=set(5);break;
    default:break;
    }
    return result;
}
std::optional<MazeTransitionCatalog::Decision> MazeTransitionCatalog::stock_fall(unsigned selector) noexcept {
    if(selector>=fall_handlers.size())return std::nullopt;
    Decision result;result.compatibility_handler=fall_handlers[selector];auto& t=result.transition;
    switch(selector) {
    case 0:t.room=set(2);t.room_steps=1;t.x=add(1);t.y=add(252);break;
    case 1:t.room=set(3);t.room_steps=1;break;
    case 4:case 6:case 7:t.room=add(1);t.room_steps=1;break;
    case 13:t.room=add(1);t.room_steps=2;t.x=set(1);t.y=add(255);break;
    case 14:t.room=add(1);t.room_steps=1;t.x=set(1);t.y=add(255);break;
    case 15:t.room=set(17);t.room_steps=1;t.x=set(1);t.y=set(0);break;
    default:t.reload_descriptor=false;break;
    }
    return result;
}
MazeTransitionCatalog::MazeTransitionCatalog(const std::vector<std::uint8_t>& program) {
    if(program.size()!=8*16384)return;
    const auto byte=[&](unsigned at){return program[4*16384+at-0x8000];};
    const auto word=[&](unsigned at){return static_cast<std::uint16_t>(byte(at)|unsigned(byte(at+1))<<8);};
    const bool interaction_prefix=byte(0x8c18)==0x20 && word(0x8c19)==0x8c1e &&
        byte(0x8c1b)==0x4c && word(0x8c1c)==0x917e;
    for(unsigned i=0;i<interactions_.size();++i)if(interaction_prefix && word(0x8c2f+2*i)==interaction_handlers[i])
        interactions_[i]=stock_interaction(i);
    for(unsigned i=0;i<falls_.size();++i)if(word(0xa721+2*i)==fall_handlers[i])falls_[i]=stock_fall(i);
    for(unsigned i=0;i<graphic_flags_.size();++i)graphic_flags_[i]=byte(0xa0fe + i);
}
const MazeTransitionCatalog::Decision* MazeTransitionCatalog::interaction(std::uint8_t index) const noexcept {
    const auto i=index&0x7f;return i<interactions_.size() && interactions_[i] ? &*interactions_[i] : nullptr;
}
const MazeTransitionCatalog::Decision* MazeTransitionCatalog::fall(std::uint8_t selector) const noexcept {
    const auto i=selector&0x7f;return i<falls_.size() && falls_[i] ? &*falls_[i] : nullptr;
}
}
