#pragma once
// Independent test-only color rasterizer. Production hosts consume GPU tile
// commands directly and never compile this helper.
#include "sidescroll_frame.hpp"
#include "display_palette.hpp"
#include "health_bar.hpp"
#include <algorithm>
#include <cmath>
#include <stdexcept>
namespace golgo13::native::test {
inline std::vector<std::uint32_t> render_sidescroll(const SideScrollFrame& frame,const std::vector<std::uint8_t>& chr,
    const std::vector<HudRectangle>& health={},unsigned width=0,unsigned height=0){
    if(width && height){const auto logical=render_sidescroll(frame,chr,health);const unsigned source_width=frame.bands().front().view.layout.width;
        const float fit=std::min(float(width)/source_width,float(height)/240),ox=(width-source_width*fit)/2,oy=(height-240*fit)/2;
        std::vector<std::uint32_t> result(width*height,0xff000000);
        for(unsigned y=0;y<height;++y)for(unsigned x=0;x<width;++x){const float sx=(x+.5f-ox)/fit,sy=(y+.5f-oy)/fit;
            if(sx>=0 && sx<source_width && sy>=0 && sy<240)result[y*width+x]=logical[unsigned(sy)*source_width+unsigned(sx)];}
        return result;
    }
    const unsigned canvas=frame.bands().front().view.layout.width;if(!width && !height){width=canvas;height=240;}
    const float fit=std::min(float(width)/canvas,float(height)/240),origin_x=(width-canvas*fit)/2,origin_y=(height-240*fit)/2;
    std::vector<std::uint32_t> pixels(width*height,0xff000000);
    const auto rectangle=[&](float x,unsigned y,float w,unsigned h,std::uint32_t color){
        const int left=std::max(0,int(std::ceil(origin_x+x*fit-.5f))),right=std::min<int>(width,std::ceil(origin_x+(x+w)*fit-.5f));
        const int top=std::max(0,int(std::ceil(origin_y+y*fit-.5f))),bottom=std::min<int>(height,std::ceil(origin_y+(y+h)*fit-.5f));
        for(int row=top;row<bottom;++row)if(right>left)std::fill(pixels.begin()+row*width+left,pixels.begin()+row*width+right,color);
    };
    const auto layer=[&](const auto& commands,const auto& colors,float scale=1.f){for(const auto& q:commands){
        if(!q.width || !q.height || q.source_x+q.width>8 || q.source_y+q.height>8 || q.tile*16u+15>=chr.size())throw std::runtime_error("Invalid GPU test command");
        const int left=std::max(0,int(std::ceil(origin_x+q.x*scale*fit-.5f))),right=std::min<int>(width,std::ceil(origin_x+(q.x+q.width)*scale*fit-.5f));
        const int top=std::max(0,int(std::ceil(origin_y+q.y*fit-.5f))),bottom=std::min<int>(height,std::ceil(origin_y+(q.y+q.height)*fit-.5f));
        for(int y=top;y<bottom;++y)for(int x=left;x<right;++x){
            const unsigned dx=std::clamp<int>(int(std::floor((x+.5f-origin_x)/(scale*fit)-q.x)),0,q.width-1),dy=std::clamp<int>(int(std::floor((y+.5f-origin_y)/fit-q.y)),0,q.height-1);
            const unsigned sx=q.source_x+dx,at=q.tile*16+q.source_y+dy;
            const unsigned bit=q.flip_x ? sx : 7-sx,c=((chr[at]>>bit)&1)|(((chr[at+8]>>bit)&1)<<1);
            if(c || q.palette<4)pixels[y*width+x]=display_palette[colors[c ? q.palette*4+c : 0]&511];
        }
    }};
    for(const auto& band:frame.bands()){
        rectangle(0,band.first_row,canvas,band.end_row-band.first_row,display_palette[band.colors[0]&511]);layer(band.background,band.colors);
        if(band.view.dialogue){const int left=std::max(0,band.view.layout.native_x),right=std::min<int>(canvas,band.view.layout.native_x+256);
            if(right>left)rectangle(left,band.first_row,right-left,band.end_row-band.first_row,display_palette[band.live_colors[0]&511]);}
        layer(band.overlay_background,band.live_colors);layer(band.sprites,band.colors);layer(band.overlay_sprites,band.live_colors);layer(band.hud,band.live_colors,1.25f);
    }
    for(const auto& r:health)rectangle(r.x*1.25f,r.y,r.width*1.25f,r.height,r.color);return pixels;
}
}
