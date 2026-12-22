#include "maze_event_catalog.hpp"

namespace golgo13::decomp {
MazeEventCatalog::MazeEventCatalog(const std::vector<std::uint8_t>& program) {
    if(program.size()!=8*16384)return;
    const auto byte=[&](unsigned address)->std::optional<std::uint8_t> {
        if(address<0x8000 || address>=0xc000)return std::nullopt;
        return program[4*16384+address-0x8000];
    };
    const auto word=[&](unsigned address)->std::optional<std::uint16_t> {
        const auto low=byte(address),high=byte(address+1);
        if(!low || !high)return std::nullopt;
        return static_cast<std::uint16_t>(*low | unsigned(*high)<<8);
    };
    for(unsigned index=0;index<actions_.size();++index) {
        const auto address=word(0x85b7+2*index);
        if(!address)continue;
        const auto action=classify_maze_room_event(*address);
        if(action)actions_[index]=Decision{static_cast<std::uint8_t>(index),action,*address};
    }
    for(unsigned index=0;index<rooms_.size();++index) {
        auto& room=rooms_[index];
        room.width=*byte(0x91cb+4*index+2);room.height=*byte(0x91cb+4*index+3);
        if(!room.width || room.width>16 || !room.height || room.height>16)continue;
        for(unsigned table=0;table<3;++table)room.compatibility_lists[table]=*word(0x976e + 0x24*table+2*index);
        for(unsigned offset=0;offset<256;++offset) {
            const auto cell=byte(room.compatibility_lists[0]+offset);
            if(!cell)break;
            // $FF terminates the sorted cell list. Stock layouts never contain
            // (15,15), so it is never an actual player cell.
            if(*cell==0xff){room.valid=room.width<16 || room.height<16;break;}
            const auto facing=byte(room.compatibility_lists[1]+offset),selection=byte(room.compatibility_lists[2]+offset);
            if(!facing || !selection || (!room.triggers.empty() && room.triggers.back().cell>*cell))break;
            room.triggers.push_back({*cell,*facing,*selection});
        }
        if(!room.valid)room.triggers.clear();
    }
}
const MazeEventCatalog::Room* MazeEventCatalog::room(unsigned selector) const noexcept {
    return selector<rooms_.size() && rooms_[selector].valid ? &rooms_[selector] : nullptr;
}
std::optional<MazeEventCatalog::Decision> MazeEventCatalog::lookup(unsigned selector,unsigned x,unsigned y,std::uint8_t facing) const noexcept {
    const auto* layout=room(selector);
    if(!layout || x>=layout->width || y>=layout->height)return std::nullopt;
    const unsigned cell=x*16+y;
    auto selected=static_cast<std::uint8_t>(facing+1);
    for(const auto& trigger:layout->triggers) {
        if(trigger.cell>cell)break;
        if(trigger.cell==cell && trigger.facing==facing){selected=trigger.selection;break;}
    }
    if(selected&0x80)return Decision{selected,std::nullopt,0};
    return actions_[selected];
}
}
