#include "maze_sprite_overlay.hpp"
#include "display_palette.hpp"
#include <algorithm>

namespace golgo13::native {
namespace {
std::array<std::uint32_t,4> palette(const TileBand& band,unsigned group,bool remove_black=false) {
    std::array<std::uint32_t,4> colors{};
    for(unsigned c=1;c<4;++c){
        const auto color=display_palette[band.colors[group*4+c]&511];
        if(!remove_black || (color&0xFFFFFF))colors[c]=color;
    }
    return colors;
}
TileQuad clipped(TileQuad quad,unsigned first,unsigned end) {
    quad.source_x+=first-quad.x;quad.x=first;quad.width=end-first;return quad;
}
}
MazeSpritePolicy maze_sprite_policy(const decomp::MazeRoomState& state) noexcept {
    MazeSpritePolicy policy;policy.suppressed[0]=true; // Original split marker.
    for(unsigned i=0;i<std::min<unsigned>(state.active_object_count,state.objects.size());++i){
        const auto& object=state.objects[i];
        const auto type=object.type&0x3F;
        if(!(object.type&0x80) || (type!=3 && type!=0x17))continue;
        const unsigned first=object.oam_offset/4,end=std::min(64u,first+object.sprite_count);
        for(unsigned slot=first;slot<end;++slot){
            // Visible beams already have emissive geometry in the 3D scene.
            // Retaining their row fragments duplicates the laser and can
            // submit hundreds of extra overlay quads. 2D uses TileFrame
            // directly, and visibility without goggles stays game-owned.
            if(type==0x17 && object.stage>=1){policy.suppressed[slot]=true;continue;}
            policy.suppressed[slot]=object.stage>=7 && object.graphic_index==0x0B;
            policy.grenades[slot]=type==3 && object.stage>=4 && object.stage<=6;
        }
    }
    policy.suppressed[0]=true;return policy;
}
MazeSpriteOverlay maze_sprite_overlay(const TileFrame& frame,const std::vector<std::uint8_t>& characters,
                                      const MazeSpritePolicy& policy) {
    MazeSpriteOverlay overlay;if(!frame.ready())return overlay;
    // Fragments are emitted by row, then ascending OAM slot. Suppression must
    // precede ownership, while original behind-background pixels still claim
    // ownership even when they are not drawn.
    for(unsigned grenade_pass=0;grenade_pass<2;++grenade_pass)for(const auto& band:frame.bands()){
        std::array<bool,256> claimed{};unsigned row=240;
        std::array<std::size_t,256> previous_strip;
        previous_strip.fill(static_cast<std::size_t>(-1));
        const auto first_tile=overlay.tiles.size();
        for(const auto& fragment:band.sprite_layers){
            const auto& q=fragment.quad;
            if(fragment.slot>=64 || policy.suppressed[fragment.slot] ||
               (grenade_pass && !policy.grenades[fragment.slot]) || q.y>=240 ||
               q.x+q.width>256 || q.height!=1 || q.palette>7)continue;
            if(q.y!=row){claimed.fill(false);row=q.y;}
            unsigned run=256;
            const auto flush=[&](unsigned end){if(run!=256){
                const auto cut=clipped(q,run,end);
                const auto colors=palette(band,q.palette);
                const auto index=previous_strip[run];
                bool merged=false;
                if(index>=first_tile && index<overlay.tiles.size()){
                    auto& previous=overlay.tiles[index];
                    auto& upper=previous.quad;
                    if(previous.colors==colors && upper.x==cut.x && upper.tile==cut.tile && upper.width==cut.width &&
                       upper.source_x==cut.source_x && upper.flip_x==cut.flip_x &&
                       upper.y+upper.height==cut.y && upper.source_y+upper.height==cut.source_y &&
                       upper.source_y+upper.height<8){
                        ++upper.height;merged=true;
                    }
                }
                if(!merged){
                    previous_strip[run]=overlay.tiles.size();
                    overlay.tiles.push_back({cut,colors});
                }
                run=256;
            }};
            for(unsigned x=q.x;x<q.x+q.width;++x){
                const bool owner=!claimed[x];claimed[x]=true;
                if(owner && (grenade_pass || !fragment.occluded)){if(run==256)run=x;}else flush(x);
            }
            flush(q.x+q.width);
        }
    }
    // Retain compass/inventory artwork but make its native black panel clear.
    for(const auto& band:frame.bands())for(const auto& q:band.quads){
        const unsigned x=std::max(8u,unsigned(q.x)),y=std::max(192u,unsigned(q.y));
        const unsigned right=std::min(176u,unsigned(q.x+q.width)),bottom=std::min(224u,unsigned(q.y+q.height));
        if(x>=right || y>=bottom || q.palette>7)continue;
        auto cut=clipped(q,x,right);cut.source_y+=y-q.y;cut.y=y;cut.height=bottom-y;
        overlay.tiles.push_back({cut,palette(band,q.palette,true)});
    }
    // Only a small glyph mask is needed, never a CPU image of the 3D scene.
    std::array<std::uint32_t,56*28> glyphs{};
    for(const auto& band:frame.bands()){
        const auto backdrop=band.colors[0];
        if((backdrop&63)!=0x20 && (backdrop&63)!=0x30)continue;
        for(unsigned y=std::max(16u,band.first_row);y<std::min(44u,band.end_row);++y)
            std::fill_n(glyphs.begin()+(y-16)*56,56,display_palette[backdrop&511]);
    }
    for(const auto& band:frame.bands())for(const auto& q:band.quads){
        if(q.palette>7 || q.source_x+q.width>8 || q.source_y+q.height>8 || q.tile*16u+15>=characters.size())continue;
        const unsigned left=std::max(8u,unsigned(q.x)),top=std::max(16u,unsigned(q.y));
        const unsigned right=std::min(64u,unsigned(q.x+q.width)),bottom=std::min(44u,unsigned(q.y+q.height));
        for(unsigned y=top;y<bottom;++y)for(unsigned x=left;x<right;++x){
            const unsigned sx=q.source_x+x-q.x,bit=q.flip_x ? sx : 7-sx;
            const unsigned at=q.tile*16+q.source_y+y-q.y;
            const unsigned c=((characters[at]>>bit)&1)|(((characters[at+8]>>bit)&1)<<1);
            if(!c)continue;
            const auto index=band.colors[q.palette*4+c];
            glyphs[(y-16)*56+x-8]=((index&63)==0x20 || (index&63)==0x30) ? display_palette[index&511] : 0;
        }
    }
    const auto glyph=[&](int x,int y)->std::uint32_t {
        return x>=8 && x<64 && y>=16 && y<44 ? glyphs[(y-16)*56+x-8] : 0;
    };
    for(unsigned y=15;y<45;++y){
        unsigned run=7;std::uint32_t previous=0;
        const auto flush=[&](unsigned end){if(previous)overlay.counters.push_back({run,y,end-run,1,previous});};
        for(unsigned x=7;x<65;++x){
            auto color=glyph(x,y);
            if(!color){
                bool border=false;
                for(int dy=-1;dy<=1;++dy)for(int dx=-1;dx<=1;++dx)border|=glyph(int(x)+dx,int(y)+dy)!=0;
                if(border)color=0xFF000000;
            }
            if(color!=previous){flush(x);run=x;previous=color;}
        }
        flush(65);
    }
    return overlay;
}
}
