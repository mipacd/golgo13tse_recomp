#include "scenery_edges.hpp"
#include "display_palette.hpp"

namespace golgo13::native {
SceneryEdges::SceneryEdges(bool enabled,const decomp::SceneController* scene,
    const decomp::RoomAssets* rooms,const decomp::RoomTileAssets* tiles,unsigned scroll_x,
    const decomp::PanoramaAssets* panoramas) {
    if(!enabled || !scene)return;
    const unsigned phase=static_cast<unsigned>(scene->phase());
    const auto bank=scene->opening().state().prg_bank_shadow;
    panorama_=phase>=0x10 && phase<=0x13 && (bank==2 || (bank==1 && phase==0x13));
    if(panorama_) {
        if(!panoramas)return;
        const auto& view=scene->pan_zoom().state();
        const unsigned fine=scroll_x&255;
        const int delta=static_cast<int>((fine-view.camera.fine+128)&255)-128;
        camera_=static_cast<unsigned>(int(view.camera.coarse)*256+view.camera.fine+delta)&65535;
        if((fine&15)>0 && (fine&15)<=8)right_repair_=256-(fine&15);
        const unsigned points[]{248,255};
        for(unsigned i=0;i<2;++i) {
            indices_[i]=(camera_+points[i])/16;
            bool duplicate=false;
            for(unsigned j=0;j<i;++j)if(indices_[j]==indices_[i]){duplicate=true;break;}
            if(duplicate)continue;
            columns_[i]=panoramas->column(view.background_stream,view.palette_high,view.palette_low,indices_[i]);
        }
        // Initialization phases can still contain the preceding scene. A
        // known scenery stream is required before any mask can be removed.
        active_=decode_=column(248)!=nullptr && column(255)!=nullptr;
        return;
    }
    if(phase<3 || phase>5 || !rooms || !tiles)return;
    const auto& encounter=scene->encounters().state();
    const auto route=encounter.route;
    const bool dialogue=bank==3 && encounter.return_prg_bank==0 &&
        (route==decomp::BankThreeRoute::NametableTransition || route==decomp::BankThreeRoute::Encounter);
    if(bank!=0 && !dialogue)return;
    const auto& room=scene->rooms().state();
    const auto* definition=rooms->room(room.active_room);
    if(!definition)return;
    active_=true;decode_=!dialogue;
    if(!decode_)return; // Live dialogue nametables own their text/borders.
    // Settled temporary scroll already names the displayed first pixel.
    // Unlike a live PPU fetch observer, it has no prefetch-tile advance.
    const unsigned fine=scroll_x&255;
    const int delta=static_cast<int>((fine-room.fine_scroll+128)&255)-128;
    camera_=static_cast<unsigned>(int(room.coarse_scroll)*256+room.fine_scroll+delta)&65535;
    if((fine&15)>0 && (fine&15)<=8)right_repair_=256-(fine&15);
    const unsigned points[]{0,7,248,255};
    for(unsigned i=0;i<4;++i) {
        indices_[i]=(camera_+points[i])/16;
        bool duplicate=false;
        for(unsigned previous=0;previous<i;++previous)if(indices_[previous]==indices_[i]){duplicate=true;break;}
        if(duplicate)continue;
        columns_[i]=tiles->column(room.parameters,definition->record.parameter_words,
            room.palette_option_high,room.palette_option_low,indices_[i]);
    }
}
const decomp::RoomTileAssets::Column* SceneryEdges::column(unsigned x) const noexcept {
    const unsigned index=(camera_+x)/16;
    for(unsigned i=0;i<4;++i)if(indices_[i]==index && columns_[i])return &*columns_[i];
    return nullptr;
}
bool SceneryEdges::reveal(unsigned x) const noexcept {
    return active_ && ((!panorama_ && x<8) || x>=248) && (!decode_ || column(x));
}
unsigned SceneryEdges::boundary(unsigned x) const noexcept {
    if(!active_)return 256;
    if(!panorama_ && x<8)return 8;
    if(x<right_repair_)return right_repair_;
    return 256;
}
unsigned SceneryEdges::row_boundary(unsigned y) const noexcept {
    if(!active_ || !panorama_)return 240;
    return y==0 ? 1 : y<161 ? 161 : 240;
}
std::optional<SceneryEdges::Tile> SceneryEdges::replacement(unsigned x,unsigned local_y,unsigned screen_y) const noexcept {
    if(!active_ || !decode_ || local_y>=240)return std::nullopt;
    if(panorama_ ? screen_y==0 || screen_y>=161 || x<right_repair_ : x>=8 && x<right_repair_)return std::nullopt;
    const auto* data=column(x);if(!data)return std::nullopt;
    const unsigned world=camera_+x;
    return Tile{((world>>3)&1) ? data->right[local_y/8] : data->left[local_y/8],
        data->references[local_y/16].palette(),static_cast<std::uint8_t>(world&7),static_cast<std::uint8_t>(local_y&7)};
}
bool SceneryEdges::mask_row(unsigned index,unsigned y,unsigned x,unsigned tile,unsigned attributes,
    unsigned height,std::uint8_t low,std::uint8_t high,const std::array<std::uint16_t,32>& colors) const noexcept {
    if(!active_ || x!=248 || attributes!=3 || height!=16 || (low|high)!=255)return false;
    if(panorama_) {
        // $82BB template: slot zero is sprite zero; slots 1..10 mask the
        // scenery at Y 1..160. Compass/target counters below are not scenery.
        if(index<1 || index>10 || tile!=0xFC || y!=(index-1)*16)return false;
    } else if(index>=14 || tile!=0xF7 || y<8 || y>216 || (y&15)!=8)return false;
    for(unsigned bit=0;bit<8;++bit) {
        const unsigned color=((low>>bit)&1)|(((high>>bit)&1)<<1);
        if((display_palette[colors[28+color]&511]&0xFFFFFF)!=0)return false;
    }
    return true;
}
}
