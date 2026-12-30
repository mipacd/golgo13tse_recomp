#include "sdl_sidescroll_renderer.hpp"
#include "native_memory_bus.hpp"
#include "display_palette.hpp"
#include "sdl_tile_copy_atlas.hpp"
#include <SDL.h>
#include <algorithm>
namespace golgo13::native {
namespace {
struct RenderState {
    SDL_Renderer* renderer;SDL_Texture* target;SDL_Rect viewport,clip;int logical_w=0,logical_h=0;float sx=1,sy=1;
    SDL_bool integer_scale,clipping;Uint8 r,g,b,a;SDL_BlendMode blend;
    explicit RenderState(SDL_Renderer* p):renderer(p),target(SDL_GetRenderTarget(p)){
        SDL_RenderGetLogicalSize(p,&logical_w,&logical_h);SDL_RenderGetScale(p,&sx,&sy);integer_scale=SDL_RenderGetIntegerScale(p);
        SDL_RenderGetViewport(p,&viewport);clipping=SDL_RenderIsClipEnabled(p);SDL_RenderGetClipRect(p,&clip);
        SDL_GetRenderDrawColor(p,&r,&g,&b,&a);SDL_GetRenderDrawBlendMode(p,&blend);
    }
    ~RenderState(){SDL_SetRenderTarget(renderer,target);SDL_RenderSetLogicalSize(renderer,logical_w,logical_h);
        SDL_RenderSetIntegerScale(renderer,integer_scale);SDL_RenderSetScale(renderer,sx,sy);SDL_RenderSetViewport(renderer,&viewport);
        SDL_RenderSetClipRect(renderer,clipping ? &clip : nullptr);SDL_SetRenderDrawColor(renderer,r,g,b,a);SDL_SetRenderDrawBlendMode(renderer,blend);}
};
}
struct SdlSideScrollRenderer::Impl {
    SDL_Renderer* renderer;std::array<SDL_Texture*,3> masks{};SDL_Texture* target=nullptr;SDL_Texture* output=nullptr;
    unsigned canvas_width=0,output_width=0,output_height=0;
    std::uint64_t fingerprint=0;bool uploaded=false;std::vector<SDL_Vertex> vertices;SdlSideScrollStats stats;
    float scale=1,origin_x=0,origin_y=0;
    SdlTileCopyAtlas copy_atlas;
    explicit Impl(SDL_Renderer* p):renderer(p),copy_atlas(p){SDL_RendererInfo info{};if(SDL_GetRendererInfo(p,&info)==0)stats.supported=(info.flags&SDL_RENDERER_TARGETTEXTURE)!=0;}
    ~Impl(){SDL_DestroyTexture(target);SDL_DestroyTexture(output);for(auto* mask:masks)SDL_DestroyTexture(mask);}
    bool atlas(const decomp::NativeCartridgeImage& image){
        if(uploaded && fingerprint==image.identity()[1])return true;
        const auto& chr=image.character_data();std::vector<std::uint32_t> pixels(1024*512);
        for(unsigned plane=0;plane<3;++plane){
            if(!masks[plane]){masks[plane]=SDL_CreateTexture(renderer,SDL_PIXELFORMAT_ARGB8888,SDL_TEXTUREACCESS_STATIC,1024,512);
                if(!masks[plane])return false;SDL_SetTextureBlendMode(masks[plane],SDL_BLENDMODE_BLEND);SDL_SetTextureScaleMode(masks[plane],SDL_ScaleModeNearest);}
            std::fill(pixels.begin(),pixels.end(),0);
            for(unsigned tile=0;tile<8192;++tile)for(unsigned y=0;y<8;++y)for(unsigned x=0;x<8;++x){
                const auto at=tile*16+y;const unsigned color=((chr[at]>>(7-x))&1)|(((chr[at+8]>>(7-x))&1)<<1);
                if(color==plane+1)pixels[((tile/128)*8+y)*1024+(tile%128)*8+x]=0xffffffffu;
            }
            if(SDL_UpdateTexture(masks[plane],nullptr,pixels.data(),1024*4)!=0)return false;
        }
        fingerprint=image.identity()[1];uploaded=true;return true;
    }
    bool layer(const std::vector<TileQuad>& commands,const std::array<std::uint16_t,32>& colors,float xscale=1){
        for(unsigned plane=0;plane<3;++plane){vertices.clear();vertices.reserve(commands.size()*6);
            for(const auto& q:commands){
                const auto rgb=display_palette[colors[q.palette*4+plane+1]&511];const SDL_Color color{Uint8(rgb>>16),Uint8(rgb>>8),Uint8(rgb),255};
                const float left=origin_x+q.x*xscale*scale,right=origin_x+(q.x+q.width)*xscale*scale,top=origin_y+q.y*scale,bottom=origin_y+(q.y+q.height)*scale;
                const float tx=(q.tile%128)*8,ty=(q.tile/128)*8;
                // Fractional HUD scaling can put a pixel center exactly on
                // a texel boundary. Choose the intended side of that boundary
                // despite float interpolation rounding, including flipped U.
                constexpr float bias=1.f/8192.f;const float direction=q.flip_x ? -1.f : 1.f;
                const float u0=std::clamp((tx+(q.flip_x ? 8-q.source_x : q.source_x)+direction*bias)/1024.f,0.f,1.f),u1=std::clamp((tx+(q.flip_x ? 8-q.source_x-q.width : q.source_x+q.width)+direction*bias)/1024.f,0.f,1.f);
                const float v0=std::clamp((ty+q.source_y+bias)/512.f,0.f,1.f),v1=std::clamp((ty+q.source_y+q.height+bias)/512.f,0.f,1.f);
                const SDL_Vertex a{{left,top},color,{u0,v0}},b{{right,top},color,{u1,v0}},c{{left,bottom},color,{u0,v1}},d{{right,bottom},color,{u1,v1}};
                for(const auto& vertex:{a,b,c,c,b,d})vertices.push_back(vertex);
            }
            if(!vertices.empty() && SDL_RenderGeometry(renderer,masks[plane],vertices.data(),int(vertices.size()),nullptr,0)!=0)return false;
        }return true;
    }
    bool rectangle(float x,float y,float w,float h,std::uint32_t rgb){const SDL_FRect bounds{origin_x+x*scale,origin_y+y*scale,w*scale,h*scale};SDL_SetRenderDrawColor(renderer,Uint8(rgb>>16),Uint8(rgb>>8),Uint8(rgb),255);return SDL_RenderFillRectF(renderer,&bounds)==0;}
    bool compose(const SideScrollFrame& frame,const std::vector<HudRectangle>& health,unsigned width){
        for(const auto& band:frame.bands()){
            if(!rectangle(0,band.first_row,width,band.end_row-band.first_row,display_palette[band.colors[0]&511]) || !layer(band.background,band.colors))return false;
            if(band.view.dialogue){const int left=std::max(0,band.view.layout.native_x),right=std::min<int>(width,band.view.layout.native_x+256);
                if(right>left && !rectangle(left,band.first_row,right-left,band.end_row-band.first_row,display_palette[band.live_colors[0]&511]))return false;}
            if(!layer(band.overlay_background,band.live_colors) || !layer(band.sprites,band.colors) ||
                !layer(band.overlay_sprites,band.live_colors) || !layer(band.hud,band.live_colors,1.25f))return false;
            stats.quads+=unsigned(band.background.size()+band.overlay_background.size()+band.sprites.size()+band.overlay_sprites.size()+band.hud.size());
        }
        for(const auto& r:health)if(!rectangle(r.x*1.25f,r.y,r.width*1.25f,r.height,r.color))return false;
        return true;
    }
};
SdlSideScrollRenderer::SdlSideScrollRenderer(SDL_Renderer* renderer):impl_(std::make_unique<Impl>(renderer)){}
SdlSideScrollRenderer::~SdlSideScrollRenderer()=default;
const SdlSideScrollStats& SdlSideScrollRenderer::stats() const noexcept{return impl_->stats;}
SDL_Texture* SdlSideScrollRenderer::draw(const SideScrollFrame& frame,const decomp::NativeCartridgeImage& image,const std::vector<HudRectangle>& health,unsigned target_width,unsigned target_height){
    auto& p=*impl_;p.stats.active=false;p.stats.error.clear();p.stats.quads=0;
    if(!p.stats.supported || !frame.ready() || frame.bands().empty())return nullptr;
    const unsigned width=frame.bands().front().view.layout.width;
    if((width!=427 && width!=560) || !std::all_of(frame.bands().begin(),frame.bands().end(),[&](const auto& band){return band.background_valid && band.view.layout.extended && unsigned(band.view.layout.width)==width;}))return nullptr;
    const auto fail=[&]()->SDL_Texture*{p.stats.error=SDL_GetError();return nullptr;};
    if(!target_width && !target_height){target_width=width;target_height=240;}
    if(!target_width || !target_height || target_width>2048 || target_height>2048){p.stats.error="INVALID COMPOSED TARGET SIZE";return nullptr;}
    p.scale=1;p.origin_x=0;p.origin_y=0;
    if(!p.atlas(image))return fail();
    if(!p.target || p.canvas_width!=width){auto* next=SDL_CreateTexture(p.renderer,SDL_PIXELFORMAT_ARGB8888,SDL_TEXTUREACCESS_TARGET,width,240);if(!next)return fail();SDL_DestroyTexture(p.target);p.target=next;p.canvas_width=width;SDL_SetTextureScaleMode(p.target,SDL_ScaleModeNearest);}
    p.stats.width=target_width;p.stats.height=target_height;
    RenderState previous(p.renderer);if(SDL_SetRenderTarget(p.renderer,p.target)!=0)return fail();
    SDL_RenderSetLogicalSize(p.renderer,0,0);SDL_RenderSetIntegerScale(p.renderer,SDL_FALSE);SDL_RenderSetScale(p.renderer,1,1);SDL_RenderSetViewport(p.renderer,nullptr);SDL_RenderSetClipRect(p.renderer,nullptr);
    SDL_SetRenderDrawBlendMode(p.renderer,SDL_BLENDMODE_NONE);SDL_SetRenderDrawColor(p.renderer,0,0,0,255);SDL_RenderClear(p.renderer);
    if(!p.compose(frame,health,width))return fail();
    if(target_width==width && target_height==240){p.stats.active=true;return p.target;}
    if(!p.output || p.output_width!=target_width || p.output_height!=target_height){auto* next=SDL_CreateTexture(p.renderer,SDL_PIXELFORMAT_ARGB8888,SDL_TEXTUREACCESS_TARGET,target_width,target_height);if(!next)return fail();SDL_DestroyTexture(p.output);p.output=next;p.output_width=target_width;p.output_height=target_height;SDL_SetTextureScaleMode(p.output,SDL_ScaleModeNearest);}
    if(SDL_SetRenderTarget(p.renderer,p.output)!=0)return fail();SDL_SetRenderDrawColor(p.renderer,0,0,0,255);SDL_RenderClear(p.renderer);
    const float scale=std::min(float(target_width)/width,float(target_height)/240);
    const SDL_FRect bounds{(target_width-width*scale)/2,(target_height-240*scale)/2,width*scale,240*scale};
    if(SDL_RenderCopyF(p.renderer,p.target,nullptr,&bounds)!=0)return fail();
    p.stats.active=true;return p.output;
}
bool SdlSideScrollRenderer::draw_to_window(const SideScrollFrame& frame,const decomp::NativeCartridgeImage& image,const std::vector<HudRectangle>& health){
    auto& p=*impl_;p.stats.active=false;p.stats.error.clear();p.stats.quads=p.stats.copies=p.stats.decoded_tiles=0;
    if(!p.stats.supported || !frame.ready() || frame.bands().empty())return false;
    const unsigned width=frame.bands().front().view.layout.width;
    if((width!=427 && width!=560) || !std::all_of(frame.bands().begin(),frame.bands().end(),[&](const auto& b){return b.background_valid && b.view.layout.extended && unsigned(b.view.layout.width)==width;}))return false;
    p.scale=1;p.origin_x=0;p.origin_y=0;p.stats.width=width;p.stats.height=240;
    if(SDL_GetRenderTarget(p.renderer)){p.stats.error="DIRECT DRAW REQUIRES WINDOW TARGET";return false;}
    const auto fail=[&](){p.stats.error=SDL_GetError();return false;};
    if(!p.copy_atlas.prepare(frame,image,health))return fail();
    for(const auto& b:frame.bands()){
        if(!p.copy_atlas.rectangle(0,b.first_row,width,b.end_row-b.first_row,display_palette[b.colors[0]&511]) || !p.copy_atlas.layer(b.background,b.colors))return fail();
        if(b.view.dialogue){const int left=std::max(0,b.view.layout.native_x),right=std::min<int>(width,b.view.layout.native_x+256);
            if(right>left && !p.copy_atlas.rectangle(left,b.first_row,right-left,b.end_row-b.first_row,display_palette[b.live_colors[0]&511]))return fail();}
        if(!p.copy_atlas.layer(b.overlay_background,b.live_colors) || !p.copy_atlas.layer(b.sprites,b.colors) ||
            !p.copy_atlas.layer(b.overlay_sprites,b.live_colors) || !p.copy_atlas.layer(b.hud,b.live_colors,1.25f))return fail();
        p.stats.quads+=unsigned(b.background.size()+b.overlay_background.size()+b.sprites.size()+b.overlay_sprites.size()+b.hud.size());
    }
    for(const auto& r:health)if(!p.copy_atlas.rectangle(r.x*1.25f,r.y,r.width*1.25f,r.height,r.color))return fail();
    if(!p.target || p.canvas_width!=width){
        auto* next=SDL_CreateTexture(p.renderer,SDL_PIXELFORMAT_ARGB8888,SDL_TEXTUREACCESS_TARGET,width,240);
        if(!next)return fail();
        if(p.target)SDL_DestroyTexture(p.target);
        p.target=next;p.canvas_width=width;SDL_SetTextureScaleMode(p.target,SDL_ScaleModeNearest);
    }
    {
        RenderState previous(p.renderer);
        if(SDL_SetRenderTarget(p.renderer,p.target)!=0)return fail();
        SDL_RenderSetLogicalSize(p.renderer,0,0);SDL_RenderSetIntegerScale(p.renderer,SDL_FALSE);
        SDL_RenderSetScale(p.renderer,1,1);SDL_RenderSetViewport(p.renderer,nullptr);SDL_RenderSetClipRect(p.renderer,nullptr);
        SDL_SetRenderDrawColor(p.renderer,0,0,0,255);SDL_RenderClear(p.renderer);
        if(!p.copy_atlas.submit())return fail();
    }
    // Each tile edge is rasterized at integer NES-canvas coordinates. Scale
    // the completed picture once, avoiding fractional cracks between quads.
    SDL_SetRenderDrawColor(p.renderer,0,0,0,255);SDL_RenderClear(p.renderer);
    const SDL_FRect destination{0,0,float(width),240};
    if(SDL_RenderCopyF(p.renderer,p.target,nullptr,&destination)!=0)return fail();
    p.stats.copies=p.copy_atlas.copies();p.stats.decoded_tiles=p.copy_atlas.decoded();
    p.stats.active=true;return true;
}
}
