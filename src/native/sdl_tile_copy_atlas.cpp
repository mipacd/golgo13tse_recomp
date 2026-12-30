#include "sdl_tile_copy_atlas.hpp"
#include "display_palette.hpp"
#include "native_memory_bus.hpp"
#include <algorithm>
#include <cmath>

namespace golgo13::native {
SdlTileCopyAtlas::Key SdlTileCopyAtlas::tile_key(const TileQuad& q,const std::array<std::uint16_t,32>& colors){
    const unsigned at=q.palette*4;
    return Key(q.tile)|(Key(colors[at+1]&511)<<13)|(Key(colors[at+2]&511)<<22)|
        (Key(colors[at+3]&511)<<31)|(Key(q.flip_x)<<40);
}
bool SdlTileCopyAtlas::prepare(const SideScrollFrame& frame,const decomp::NativeCartridgeImage& image,const std::vector<HudRectangle>& health){
    decoded_=copies_=0;frame_.clear();vertices_.clear();
    if(frame_.bucket_count()<capacity){frame_.reserve(capacity);cache_.reserve(capacity);}
    if(!identified_ || identity_!=image.identity()[1]){
        // Destruction also retires in-flight Vita reads before reusing slots.
        if(texture_)SDL_DestroyTexture(texture_);texture_=nullptr;
        cache_.clear();identity_=image.identity()[1];identified_=true;
    }
    const auto add_layer=[&](const auto& commands,const auto& colors){
        for(const auto& q:commands){
            if(q.tile>=8192 || q.palette>=8 || q.source_x+q.width>8 || q.source_y+q.height>8)return false;
            frame_.emplace(tile_key(q,colors),0);
        }return true;
    };
    for(const auto& band:frame.bands()){
        frame_.emplace(solid|display_palette[band.colors[0]&511],0);
        if(band.view.dialogue)frame_.emplace(solid|display_palette[band.live_colors[0]&511],0);
        if(!add_layer(band.background,band.colors) || !add_layer(band.overlay_background,band.live_colors) ||
            !add_layer(band.sprites,band.colors) || !add_layer(band.overlay_sprites,band.live_colors) || !add_layer(band.hud,band.live_colors)){
            SDL_SetError("INVALID DIRECT TILE COPY");return false;
        }
    }
    for(const auto& r:health)frame_.emplace(solid|(r.color|0xff000000u),0);
    if(frame_.size()>capacity){SDL_SetError("DIRECT TILE CACHE FRAME EXCEEDS CAPACITY");return false;}
    unsigned missing=0;for(const auto& entry:frame_)if(cache_.find(entry.first)==cache_.end())++missing;
    // Evict between frames only: every copy submitted this frame keeps its slot.
    if(cache_.size()+missing>capacity){SDL_DestroyTexture(texture_);texture_=nullptr;cache_.clear();}
    if(!texture_){
        texture_=SDL_CreateTexture(renderer_,SDL_PIXELFORMAT_ARGB8888,SDL_TEXTUREACCESS_STATIC,extent,extent);
        if(!texture_)return false;
        if(SDL_SetTextureBlendMode(texture_,SDL_BLENDMODE_BLEND)!=0 || SDL_SetTextureScaleMode(texture_,SDL_ScaleModeNearest)!=0){
            SDL_DestroyTexture(texture_);texture_=nullptr;return false;
        }
        pixels_.resize(extent*extent);
    }
    unsigned first=capacity,last=0;
    const auto& chr=image.character_data();
    for(auto& entry:frame_){
        const auto found=cache_.find(entry.first);
        if(found!=cache_.end()){entry.second=found->second;continue;}
        const unsigned slot=unsigned(cache_.size());entry.second=slot;cache_.emplace(entry.first,slot);
        const unsigned ox=(slot%columns)*8,oy=(slot/columns)*8;
        const auto key=entry.first;
        for(unsigned y=0;y<8;++y)for(unsigned x=0;x<8;++x){
            std::uint32_t color;
            if(key&solid)color=std::uint32_t(key)|0xff000000u;
            else {
                const unsigned tile=unsigned(key&8191),bit=(key&(Key{1}<<40)) ? x : 7-x;
                const unsigned value=((chr[tile*16+y]>>bit)&1)|(((chr[tile*16+y+8]>>bit)&1)<<1);
                color=value ? display_palette[(key>>(13+(value-1)*9))&511] : 0;
            }
            pixels_[(oy+y)*extent+ox+x]=color;
        }
        first=std::min(first,oy);last=std::max(last,oy+8);++decoded_;
    }
    if(first<last){
        const SDL_Rect dirty{0,int(first),int(extent),int(last-first)};
        if(SDL_UpdateTexture(texture_,&dirty,pixels_.data()+first*extent,extent*sizeof(std::uint32_t))!=0){
            SDL_DestroyTexture(texture_);texture_=nullptr;cache_.clear();return false;
        }
    }
    return true;
}
bool SdlTileCopyAtlas::layer(const std::vector<TileQuad>& commands,const std::array<std::uint16_t,32>& colors,float xscale){
    for(const auto& q:commands){
        if(!q.width || !q.height)continue;
        const auto found=frame_.find(tile_key(q,colors));if(found==frame_.end()){SDL_SetError("MISSING DIRECT TILE");return false;}
        const unsigned slot=found->second;
        const SDL_Rect source{int((slot%columns)*8+q.source_x),int((slot/columns)*8+q.source_y),q.width,q.height};
        if(xscale!=1.f){
            // The fixed HUD uses a 5:4 horizontal expansion. Sampling a whole
            // fractionally scaled glyph differs between SDL copy backends at
            // texel boundaries. Emit logical pixel columns with an unambiguous
            // source texel, retaining the original nearest-neighbor mapping.
            const int left=int(std::ceil(q.x*xscale-.5f)),right=int(std::ceil((q.x+q.width)*xscale-.5f));
            for(int x=left;x<right;){
                const auto sample=[&](int column){return std::clamp(int(std::floor((column+.5f)/xscale-q.x)),0,int(q.width)-1);};
                const int sx=sample(x);int end=x+1;while(end<right && sample(end)==sx)++end;
                const SDL_Rect strip{source.x+sx,source.y,1,source.h};
                const SDL_FRect destination{float(x),float(q.y),float(end-x),float(q.height)};
                copy(strip,destination);x=end;
            }
            continue;
        }
        const SDL_FRect destination{q.x*xscale,float(q.y),q.width*xscale,float(q.height)};
        copy(source,destination);
    }
    return true;
}
bool SdlTileCopyAtlas::rectangle(float x,float y,float w,float h,std::uint32_t color){
    const auto found=frame_.find(solid|(color|0xff000000u));if(found==frame_.end()){SDL_SetError("MISSING DIRECT SOLID TILE");return false;}
    const unsigned slot=found->second;
    const SDL_Rect source{int((slot%columns)*8),int((slot/columns)*8),8,8};
    // Match the logical pixel coverage of the original HUD rectangles before
    // scaling to the physical display; SDL copy backends round half-pixel
    // rectangle edges differently from fill/geometry commands.
    const float left=std::ceil(x-.5f),top=std::ceil(y-.5f);
    const SDL_FRect destination{left,top,std::ceil(x+w-.5f)-left,std::ceil(y+h-.5f)-top};
    copy(source,destination);return true;
}
void SdlTileCopyAtlas::copy(const SDL_Rect& source,const SDL_FRect& destination){
    constexpr SDL_Color white{255,255,255,255};
    constexpr float bias=1.f/8192.f;
    const float u0=std::min((source.x+bias)/extent,1.f),v0=std::min((source.y+bias)/extent,1.f);
    const float u1=std::min((source.x+source.w+bias)/extent,1.f),v1=std::min((source.y+source.h+bias)/extent,1.f);
    const float x=destination.x,y=destination.y,right=x+destination.w,bottom=y+destination.h;
    const SDL_Vertex a{{x,y},white,{u0,v0}},b{{right,y},white,{u1,v0}},c{{right,bottom},white,{u1,v1}},d{{x,bottom},white,{u0,v1}};
    for(const auto& vertex:{a,b,c,a,c,d})vertices_.push_back(vertex);
    ++copies_;
}
bool SdlTileCopyAtlas::submit(){
    return vertices_.empty() || SDL_RenderGeometry(renderer_,texture_,vertices_.data(),int(vertices_.size()),nullptr,0)==0;
}
}
