#include "health_bar.hpp"
#include "difficulty.hpp"
#include "display_palette.hpp"
#include <algorithm>

namespace golgo13::native {
bool HealthBarOverlay::gameplay(unsigned route,unsigned phase) noexcept {
    return ((route==0 || route==6) && phase>=3 && phase<=5) ||
        (route==2 && phase>=0x10 && phase<=0x13) ||
        (route==4 && phase==0x20) || (route==5 && phase==4);
}
void HealthBarOverlay::capture(const decomp::NativeVideoReadView& video,
    const decomp::NativePpuRegisterState& registers,
    const std::array<std::uint8_t,256>& oam,
    const std::array<std::uint16_t,32>& colors,unsigned first,unsigned end) {
    if(!(registers.mask&16) || end<=y || first>=y+height)return;
    const unsigned sprite_height=(registers.control&32) ? 16 : 8;
    for(unsigned sy=std::max(first,y);sy<std::min(end,y+height);++sy) {
        for(unsigned sprite=56;sprite<60;++sprite) {
            const unsigned top=unsigned(oam[sprite*4])+1,left=oam[sprite*4+3];
            if(sy<top || sy>=top+sprite_height)continue;
            const unsigned tile=oam[sprite*4+1],attr=oam[sprite*4+2];
            const auto luminance=[&](unsigned color) {
                const auto rgb=display_palette[colors[16+(attr&3)*4+color]&511];
                return ((rgb>>16)&255)*299+((rgb>>8)&255)*587+(rgb&255)*114;
            };
            const unsigned ink=std::max({luminance(1),luminance(2),luminance(3)});
            const unsigned row=(attr&128) ? sprite_height-1-(sy-top) : sy-top;
            const unsigned pattern=sprite_height==16 ? (tile&1)*4096+(tile&254)*16+(row/8)*16+row%8 :
                ((registers.control&8) ? 4096 : 0)+tile*16+row;
            const auto low=video.pattern(static_cast<std::uint16_t>(pattern));
            const auto high=video.pattern(static_cast<std::uint16_t>(pattern+8));
            for(unsigned dx=0;dx<8;++dx) {
                const unsigned sx=left+dx;
                if(sx<x || sx>=x+width)continue;
                const unsigned bit=(attr&64) ? dx : 7-dx;
                const unsigned color=((low>>bit)&1)|(((high>>bit)&1)<<1);
                if(!color)continue;
                // Select the original sprite palette's brightest ink. Some
                // pan/zoom scenes use gray digits; an absolute white threshold
                // would hide them. Ignore blank/black palettes and backing ink.
                if(ink>32000 && luminance(color)==ink)
                    glyphs_[(sy-y)*width+sx-x]=true;
            }
        }
    }
}
void HealthBarOverlay::complete(std::uint16_t health,bool show) {
    rectangles_.clear();if(!show)return;
    const unsigned value=(health&0x8000) ? 0 : std::min(200u,unsigned(health));
    rectangles_.push_back({x,y,width,height,0xff252b30});
    const auto fill=golgo::host::health_bar_width(value);
    if(fill)rectangles_.push_back({x,y,fill,height,0xff000000|golgo::host::health_bar_color(value)});
    // Emit row runs, not one GPU primitive per pixel. Outline first, ink last.
    for(unsigned ink=0;ink<2;++ink)for(unsigned row=0;row<height;++row) {
        const auto selected=[&](unsigned column) {
            if(ink)return glyphs_[row*width+column];
            for(int dy=-1;dy<=1;++dy)for(int dx=-1;dx<=1;++dx) {
                const int gx=int(column)+dx,gy=int(row)+dy;
                if(gx>=0 && gx<int(width) && gy>=0 && gy<int(height) && glyphs_[gy*width+gx])return true;
            }
            return false;
        };
        unsigned column=0;
        while(column<width) {
            if(!selected(column)){++column;continue;}
            const auto start=column++;while(column<width && selected(column))++column;
            rectangles_.push_back({x+start,y+row,column-start,1,ink ? 0xffffffffu : 0xff000000u});
        }
    }
}
void HealthBarOverlay::paint(std::array<std::uint32_t,256*240>& pixels) const noexcept {
    for(const auto& rectangle:rectangles_)for(unsigned row=rectangle.y;row<rectangle.y+rectangle.height;++row)
        std::fill_n(pixels.data()+row*256+rectangle.x,rectangle.width,rectangle.color);
}
} // namespace golgo13::native
