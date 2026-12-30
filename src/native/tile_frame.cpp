#include "tile_frame.hpp"
#include "scenery_edges.hpp"
#include <algorithm>

namespace golgo13::native {
using namespace decomp;
void raster_native_tiles(const TileFrame& frame,const std::vector<std::uint8_t>& chr,std::array<std::uint16_t,256*240>& pixels){
    for(const auto& band:frame.bands()){
        for(unsigned y=band.first_row;y<band.end_row;++y)std::fill_n(pixels.data()+y*256,256,band.colors[0]);
        for(const auto& q:band.quads)for(unsigned y=0;y<q.height;++y)for(unsigned x=0;x<q.width;++x){
            const unsigned at=q.tile*16+q.source_y+y,bit=q.flip_x ? q.source_x+x : 7-q.source_x-x;
            const unsigned color=((chr[at]>>bit)&1)|(((chr[at+8]>>bit)&1)<<1);
            if(color || q.palette<4)pixels[(q.y+y)*256+q.x+x]=band.colors[color ? q.palette*4+color : 0];
        }
    }
}
namespace {
constexpr auto first_bit_index=[] {
    std::array<unsigned,32> table{};
    for(unsigned i=0;i<32;++i)table[((std::uint32_t{1}<<i)*0x077cb531u)>>27]=i;
    return table;
}();
static_assert([]{
    for(unsigned i=0;i<32;++i)
        if(first_bit_index[((std::uint32_t{1}<<i)*0x077cb531u)>>27]!=i)return false;
    return true;
}(),"Sprite mask lookup must preserve every OAM slot");
unsigned take_first(std::uint32_t& mask) noexcept {
    const auto first=mask&(~mask+1u);mask^=first;
    return first_bit_index[(first*0x077cb531u)>>27];
}
struct Background {
    const NativeVideoReadView& video;
    const NativePpuRegisterState& registers;
    unsigned scroll_x,scroll_y,source_first;
    const SceneryEdges* edges;
    unsigned pattern(unsigned x,unsigned y) const {
        const auto wx=(x+scroll_x)&511,wy=(y-source_first+scroll_y)%480;
        if(edges)if(const auto tile=edges->replacement(x,wy%240,y))
            return ((registers.control&16) ? 4096 : 0)+tile->graphic*16+tile->y;
        const auto tile=video.tile((wy/240)*2+wx/256,(wx&255)/8,(wy%240)/8);
        return ((registers.control&16) ? 4096 : 0)+tile*16+(wy%240)%8;
    }
    bool opaque(unsigned x,unsigned y) const {
        if(!(registers.mask&8) || (x<8 && !(registers.mask&2) && !(edges && edges->reveal(x))))return false;
        unsigned sx=(x+scroll_x)&7;
        if(edges)if(const auto tile=edges->replacement(x,(y-source_first+scroll_y)%240,y))sx=tile->x;
        const auto at=pattern(x,y),bit=7-sx;
        return ((video.pattern(at)|video.pattern(at+8))&(1u<<bit))!=0;
    }
};
}

void TileFrame::begin() {
    // Retain allocated command capacity across frames, including their bands.
    ready_=false;used_=0;
    for(auto& band:bands_){band.quads.clear();band.sprite_layers.clear();}
}

void TileFrame::append(const NativeVideoReadView& video,const NativePpuRegisterState& state,
                       const std::array<std::uint8_t,256>& oam,
                       const std::array<std::uint16_t,32>& colors,
                       unsigned first,unsigned end,unsigned source_first,BackgroundSource source,const SceneryEdges* edges) {
    if(used_==bands_.size())bands_.emplace_back();
    auto& band=bands_[used_++];band.first_row=first;band.end_row=end;band.colors=colors;band.mask=state.mask;
    const unsigned address=source==BackgroundSource::VideoAddress ? state.address : state.temporary_address;
    const Background background{video,state,((address>>10)&1)*256+(address&31)*8+state.fine_x,
        ((address>>11)&1)*240+((address>>5)&31)*8+((address>>12)&7),source_first,edges};
    if(state.mask&8) {
        for(unsigned y=first;y<end;) {
            const auto wy=(y-source_first+background.scroll_y)%480,local_y=wy%240;
            const unsigned sy=local_y&7,ty=local_y/8;
            unsigned h=std::min(8-sy,end-y);
            if(edges)h=std::min(h,edges->row_boundary(y)-y);
            for(unsigned x=((state.mask&2) || (edges && edges->reveal(0))) ? 0 : 8;x<256;) {
                const auto wx=(x+background.scroll_x)&511,tx=(wx&255)/8,sx=wx&7;
                const unsigned table=(wy/240)*2+wx/256;
                unsigned w=std::min(8-sx,256-x);
                if(edges)w=std::min(w,edges->boundary(x)-x);
                const auto tile=video.tile(table,tx,ty),attribute=video.attribute(table,tx,ty);
                const unsigned shift=((ty&2)<<1)|(tx&2);
                TileQuad quad;
                quad.tile=video.tile_id(((state.control&16) ? 4096 : 0)+tile*16);
                quad.x=x;quad.y=y;quad.source_x=sx;quad.source_y=sy;quad.width=w;quad.height=h;
                quad.palette=(attribute>>shift)&3;band.quads.push_back(quad);x+=w;
                if(edges)if(const auto replacement=edges->replacement(quad.x,local_y,y)) {
                    auto& filled=band.quads.back();
                    filled.tile=video.tile_id(((state.control&16) ? 4096 : 0)+replacement->graphic*16);
                    filled.source_x=replacement->x;filled.source_y=replacement->y;filled.palette=replacement->palette;
                }
            }
            y+=h;
        }
    }
    if(!(state.mask&16))return;
    const unsigned sprite_height=(state.control&32) ? 16 : 8;
    const auto first_sprite_quad=band.quads.size();
    std::array<std::size_t,256> previous_strip;
    previous_strip.fill(static_cast<std::size_t>(-1));
    // Bin OAM into the rows it actually covers. Two 32-bit masks per row
    // preserve slot priority without scanning all active sprites on every
    // line. Storage is under 2 KiB, with no per-frame allocation.
    std::array<std::array<std::uint32_t,2>,240> sprite_rows{};
    for(unsigned sprite=0;sprite<64;++sprite){
        const unsigned top=unsigned(oam[sprite*4])+1;
        for(unsigned y=std::max(top,first);y<std::min(top+sprite_height,end);++y)
            sprite_rows[y][sprite/32]|=std::uint32_t{1}<<(sprite%32);
    }
    for(unsigned y=first;y<end;++y) {
        if(!(sprite_rows[y][0]|sprite_rows[y][1]))continue;
        std::array<bool,256> claimed{};
        for(unsigned group=0;group<2;++group){
        auto pending=sprite_rows[y][group];
        while(pending) {
            const unsigned sprite=group*32+take_first(pending);
            const unsigned top=unsigned(oam[sprite*4])+1,left=oam[sprite*4+3];
            const auto tile=oam[sprite*4+1],attributes=oam[sprite*4+2];
            const unsigned row=(attributes&128) ? sprite_height-1-(y-top) : y-top;
            const unsigned pattern=sprite_height==16 ? (tile&1)*4096+(tile&254)*16+(row/8)*16+row%8 :
                ((state.control&8) ? 4096 : 0)+tile*16+row;
            const auto low=video.pattern(pattern),high=video.pattern(pattern+8);
            if(!(low|high))continue;
            const bool edge_mask=edges && edges->mask_row(sprite,top-1,left,tile,attributes,sprite_height,low,high,colors);
            unsigned run=8;
            unsigned layer_run=8;bool layer_occluded=false;
            const auto flush_layer=[&](unsigned end_x) {
                if(layer_run==8)return;
                TileQuad quad;quad.tile=video.tile_id(pattern);quad.x=left+layer_run;quad.y=y;
                quad.source_x=layer_run;quad.source_y=row%8;quad.width=end_x-layer_run;quad.height=1;
                quad.palette=4+(attributes&3);quad.flip_x=(attributes&64)!=0;
                band.sprite_layers.push_back({quad,static_cast<std::uint8_t>(sprite),layer_occluded});layer_run=8;
            };
            const auto flush=[&](unsigned end_x) {
                if(run==8)return;
                TileQuad quad;quad.tile=video.tile_id(pattern);quad.x=left+run;quad.y=y;
                quad.source_x=run;quad.source_y=row%8;quad.width=end_x-run;quad.height=1;
                quad.palette=4+(attributes&3);quad.flip_x=(attributes&64)!=0;
                // Visibility/ownership is already resolved per pixel. Equal
                // adjacent strips can share one GPU quad without changing
                // priority, transparency, tile boundaries or source sampling.
                const auto previous=previous_strip[quad.x];
                bool merged=false;
                if(previous>=first_sprite_quad && previous<band.quads.size()){
                    auto& upper=band.quads[previous];
                    if(upper.tile==quad.tile && upper.x==quad.x && upper.width==quad.width &&
                       upper.source_x==quad.source_x && upper.flip_x==quad.flip_x && upper.palette==quad.palette &&
                       upper.y+upper.height==quad.y && upper.source_y+upper.height==quad.source_y &&
                       upper.source_y+upper.height<8){++upper.height;merged=true;}
                }
                if(!merged){previous_strip[quad.x]=band.quads.size();band.quads.push_back(quad);}
                run=8;
            };
            unsigned dx=0;
            for(;dx<8 && left+dx<256;++dx) {
                const unsigned x=left+dx,bit=(attributes&64) ? dx : 7-dx;
                const auto color=((low>>bit)&1)|(((high>>bit)&1)<<1);
                bool visible=false;
                if(edge_mask && edges->reveal(x)){flush(dx);flush_layer(dx);continue;}
                const bool opaque=color && (x>=8 || (state.mask&4) || (edges && edges->reveal(x)));
                const bool occluded=opaque && (attributes&32) &&
                    (capture_sprite_layers_ || !claimed[x]) && background.opaque(x,y);
                if(capture_sprite_layers_) {
                    if(!opaque || (layer_run!=8 && occluded!=layer_occluded))flush_layer(dx);
                    if(opaque && layer_run==8){layer_run=dx;layer_occluded=occluded;}
                }
                if(opaque && !claimed[x]) {
                    claimed[x]=true;
                    visible=!occluded;
                }
                if(visible){if(run==8)run=dx;}else flush(dx);
            }
            flush(dx);
            flush_layer(dx);
        }
        }
    }
}

} // namespace golgo13::native
