#include "sdl_maze_renderer.hpp"
#include <SDL.h>
#include <algorithm>
#include <array>

namespace golgo13::native {
namespace {
// Render-target work must not leak viewport, scaling or clipping into the
// ordinary game/menu renderer, including on allocation or submission failure.
struct RenderState {
    SDL_Renderer* renderer;SDL_Texture* target;
    SDL_Rect viewport,clip;int logical_w=0,logical_h=0;float sx=1,sy=1;
    SDL_bool integer_scale,clipping;Uint8 r,g,b,a;SDL_BlendMode blend;
    explicit RenderState(SDL_Renderer* value):renderer(value),target(SDL_GetRenderTarget(value)) {
        SDL_RenderGetLogicalSize(value,&logical_w,&logical_h);SDL_RenderGetScale(value,&sx,&sy);
        integer_scale=SDL_RenderGetIntegerScale(value);SDL_RenderGetViewport(value,&viewport);
        clipping=SDL_RenderIsClipEnabled(value);SDL_RenderGetClipRect(value,&clip);
        SDL_GetRenderDrawColor(value,&r,&g,&b,&a);SDL_GetRenderDrawBlendMode(value,&blend);
    }
    ~RenderState(){
        SDL_SetRenderTarget(renderer,target);SDL_RenderSetLogicalSize(renderer,logical_w,logical_h);
        SDL_RenderSetIntegerScale(renderer,integer_scale);SDL_RenderSetScale(renderer,sx,sy);
        SDL_RenderSetViewport(renderer,&viewport);SDL_RenderSetClipRect(renderer,clipping ? &clip : nullptr);
        SDL_SetRenderDrawColor(renderer,r,g,b,a);SDL_SetRenderDrawBlendMode(renderer,blend);
    }
};
}
struct SdlMazeRenderer::Impl {
    SDL_Renderer* renderer;SDL_Texture* target=nullptr;SDL_Texture* artwork=nullptr;
    SdlMazeStats stats;golgo::host::MazeCameraTracker camera;
    std::array<std::uint32_t,256*240> pixels{};
    std::vector<SDL_Vertex> vertices;
    explicit Impl(SDL_Renderer* value):renderer(value){
        SDL_RendererInfo info{};stats.supported=SDL_GetRendererInfo(value,&info)==0 &&
            (info.flags&SDL_RENDERER_ACCELERATED) && (info.flags&SDL_RENDERER_TARGETTEXTURE);
        vertices.reserve(3072);
    }
    ~Impl(){SDL_DestroyTexture(target);SDL_DestroyTexture(artwork);}
};
SdlMazeRenderer::SdlMazeRenderer(SDL_Renderer* value):impl_(std::make_unique<Impl>(value)){}
SdlMazeRenderer::~SdlMazeRenderer()=default;
const SdlMazeStats& SdlMazeRenderer::stats() const noexcept{return impl_->stats;}
void SdlMazeRenderer::reset(){
    auto& p=*impl_;SDL_DestroyTexture(p.target);SDL_DestroyTexture(p.artwork);
    p.target=p.artwork=nullptr;p.camera.reset();p.stats.active=false;
}
SDL_Texture* SdlMazeRenderer::draw(const golgo::host::MazeSceneInput& input,const MazeSpriteOverlay& overlay,
    const std::vector<std::uint8_t>& characters,std::uint64_t frame,golgo::host::MazeRenderResolution quality,
    const std::vector<HudRectangle>& health,const std::vector<HudRectangle>& run) {
    auto& p=*impl_;p.stats.active=false;p.stats.triangles=0;p.stats.error.clear();
    if(!p.stats.supported){p.stats.error="3D MAZES REQUIRE HARDWARE RENDERING";return nullptr;}
    if(!input.active){p.camera.reset();return nullptr;}
    int out_w=0,out_h=0;SDL_GetRendererOutputSize(p.renderer,&out_w,&out_h);
    const int height=golgo::host::maze_render_height(quality,std::min(out_h,out_w*3/4));
    const int width=height*4/3;
    if(!p.target || p.stats.width!=unsigned(width) || p.stats.height!=unsigned(height)){
        auto* next=SDL_CreateTexture(p.renderer,SDL_PIXELFORMAT_ARGB8888,SDL_TEXTUREACCESS_TARGET,width,height);
        if(!next){p.stats.error=SDL_GetError();return nullptr;}
        SDL_SetTextureBlendMode(next,SDL_BLENDMODE_NONE);SDL_SetTextureScaleMode(next,SDL_ScaleModeLinear);
        SDL_DestroyTexture(p.target);p.target=next;p.stats.width=width;p.stats.height=height;
    }
    if(!p.artwork){
        p.artwork=SDL_CreateTexture(p.renderer,SDL_PIXELFORMAT_ARGB8888,SDL_TEXTUREACCESS_STREAMING,256,240);
        if(!p.artwork){p.stats.error=SDL_GetError();return nullptr;}
        SDL_SetTextureBlendMode(p.artwork,SDL_BLENDMODE_BLEND);SDL_SetTextureScaleMode(p.artwork,SDL_ScaleModeNearest);
    }
    const auto mesh=golgo::host::build_maze_scene(input,p.camera.update(input,frame),
        {quality==golgo::host::MazeRenderResolution::Portable240 ? 2u : 3u,1024});
    p.stats.truncated=mesh.truncated;
    if(mesh.triangles.empty()){p.stats.error="NO VISIBLE MAZE GEOMETRY";return nullptr;}
    p.vertices.clear();for(const auto& triangle:mesh.triangles)for(const auto& vertex:triangle.vertices){
        SDL_Vertex value{};value.position={vertex.x*width/256.f,vertex.y*height/240.f};
        value.color={Uint8(vertex.color>>16),Uint8(vertex.color>>8),Uint8(vertex.color),255};p.vertices.push_back(value);
    }
    // Only original 2D artwork is assembled here. All maze surfaces and their
    // lighting are rasterized by SDL_RenderGeometry on the accelerated device.
    p.pixels.fill(0);
    for(const auto& tile:overlay.tiles){
        const auto& q=tile.quad;
        if(q.x+q.width>256 || q.y+q.height>240 || q.source_x+q.width>8 || q.source_y+q.height>8 || q.tile*16u+15>=characters.size())continue;
        for(unsigned dy=0;dy<q.height;++dy)for(unsigned dx=0;dx<q.width;++dx){
            const unsigned sx=q.source_x+dx,bit=q.flip_x ? sx : 7-sx,at=q.tile*16+q.source_y+dy;
            const auto color=tile.colors[((characters[at]>>bit)&1)|(((characters[at+8]>>bit)&1)<<1)];
            if(color)p.pixels[(q.y+dy)*256+q.x+dx]=color;
        }
    }
    for(const auto& rect:overlay.counters)for(unsigned y=rect.y;y<std::min(240u,rect.y+rect.height);++y)
        for(unsigned x=rect.x;x<std::min(256u,rect.x+rect.width);++x)p.pixels[y*256+x]=rect.color;
    if(SDL_UpdateTexture(p.artwork,nullptr,p.pixels.data(),256*4)!=0){p.stats.error=SDL_GetError();return nullptr;}
    RenderState previous(p.renderer);
    if(SDL_SetRenderTarget(p.renderer,p.target)!=0){p.stats.error=SDL_GetError();return nullptr;}
    SDL_RenderSetLogicalSize(p.renderer,0,0);SDL_RenderSetIntegerScale(p.renderer,SDL_FALSE);
    SDL_RenderSetScale(p.renderer,1,1);SDL_RenderSetViewport(p.renderer,nullptr);SDL_RenderSetClipRect(p.renderer,nullptr);
    SDL_SetRenderDrawBlendMode(p.renderer,SDL_BLENDMODE_NONE);SDL_SetRenderDrawColor(p.renderer,0,0,0,255);SDL_RenderClear(p.renderer);
    if(SDL_RenderGeometry(p.renderer,nullptr,p.vertices.data(),int(p.vertices.size()),nullptr,0)!=0 ||
       SDL_RenderCopy(p.renderer,p.artwork,nullptr,nullptr)!=0){p.stats.error=SDL_GetError();return nullptr;}
    for(const auto* rectangles:{&health,&run})for(const auto& rect:*rectangles){
        const SDL_FRect bounds{rect.x*width/256.f,rect.y*height/240.f,rect.width*width/256.f,rect.height*height/240.f};
        SDL_SetRenderDrawColor(p.renderer,Uint8(rect.color>>16),Uint8(rect.color>>8),Uint8(rect.color),255);
        SDL_RenderFillRectF(p.renderer,&bounds);
    }
    p.stats.triangles=unsigned(mesh.triangles.size());p.stats.active=true;return p.target;
}
}
