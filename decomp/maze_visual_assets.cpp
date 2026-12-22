#include "maze_visual_assets.hpp"
namespace golgo13::decomp {
MazeVisualAssets::MazeVisualAssets(const std::vector<std::uint8_t>& program){
    if(program.size()!=8*16384)return;
    const auto byte=[&](unsigned address){return program[4*16384+address-0x8000];};
    upload_stub_={byte(0x9074),static_cast<std::uint16_t>(byte(0x9075)|(unsigned(byte(0x9076))<<8)),
        static_cast<std::uint16_t>(byte(0x9077)|(unsigned(byte(0x9078))<<8)),byte(0x9079)};
    for(unsigned i=0;i<colors_.size();++i)colors_[i]=byte(0x95F4+i);
    for(unsigned family=0;family<2;++family)for(unsigned stage=0;stage<16;++stage){
        const unsigned address=(family ? 0xA7EC : 0xA539)+2*stage;
        const unsigned handler=byte(address)|(unsigned(byte(address+1))<<8);
        auto picture=MazeFallPicture::Open;
        switch(handler){
        case 0xA551:case 0xA55D:picture=MazeFallPicture::Closed;break;
        case 0xA560:picture=MazeFallPicture::Opening;break;
        case 0xA698:picture=MazeFallPicture::Descending;break;
        case 0xA6D3:case 0xA6E4:picture=MazeFallPicture::BelowFloor;break;
        case 0xA78A:case 0xA792:case 0xA85C:case 0xA875:picture=MazeFallPicture::Landing;break;
        case 0xA7A5:picture=MazeFallPicture::Landed;break;
        }
        falls_[family][stage]=picture;
    }
    valid_=true;
}
MazeFallPicture MazeVisualAssets::fall_picture(std::uint8_t type,std::uint8_t stage) const noexcept {
    type&=63;
    return valid_ && stage<16 && (type==5 || type==0x1A) ? falls_[type==0x1A][stage] : MazeFallPicture::None;
}
}
