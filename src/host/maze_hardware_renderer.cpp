#include "maze_hardware_renderer.hpp"
#include "cyc_maze_walls.hpp"
#include "cyc_render.h"
#include "cyc_core.h"
#include "hw_internal.h"
#include <SDL.h>
#include <algorithm>
#include <array>
#include <vector>

namespace golgo::host {
namespace {
MazeSceneInput scene_input(std::string& reason) {
    MazeSceneInput input;const auto* ram=hw.ram;
    if (ram[0xFB]!=4 || ram[0x14]!=0x20) {reason="NOT A MAZE";return input;}
    const unsigned phase=ram[0x500];
    if ((phase<5 || phase>0x0B) && phase!=0x10) {reason="ORIGINAL SCRIPTED PAGE";return input;}
    if (phase==0x10) input.view=MazeViewKind::DoorCloseup;
    if (!hw_cart.prg || hw_cart.prg_len<5*16384 || ram[0x501]>=18) {reason="INVALID MAZE DESCRIPTOR";return input;}
    const auto rom=[](unsigned address){return hw_cart.prg[4*16384+(address&0x3FFF)];};
    const unsigned descriptor=0x91CB+4*ram[0x501],pointer=rom(descriptor)+256u*rom(descriptor+1);
    input.floor=static_cast<std::uint16_t>(pointer);input.width=rom(descriptor+2);input.height=rom(descriptor+3);
    input.x=ram[0x518];input.y=ram[0x519];input.facing=ram[0x51A];
    if (!input.width || !input.height || input.width>16 || input.height>16 || input.width*input.height>256 || pointer<0x8000 || pointer+input.width*input.height>0xC000 ||
        input.x>=input.width || input.y>=input.height || input.facing>3 || ram[0x514]+256u*ram[0x515]!=pointer || ram[0x516]!=input.width || ram[0x517]!=input.height) {reason="MAZE INITIALIZING";return {};}
    for (unsigned i=0;i<input.width*input.height;++i) input.geometry[i]=rom(pointer+i);
    if (remember_maze_walls_enabled()) for (unsigned y=0;y<input.height;++y) for (unsigned x=0;x<input.width;++x)
        for (unsigned facing=0;facing<4;++facing) if (destroyed_maze_walls().contains(input.floor,x,y,facing))
            input.breached_edges[y*input.width+x]|=static_cast<std::uint8_t>(1u<<facing);
    for (unsigned i=0;i<ram[0x301] && i<15;++i) {
        const unsigned record=0x310+i*16,type=ram[record]&0x3F;
        if (type==0x16 && ram[record+8]>=1) input.laser_emitters=true;
        if (type==0x17 && (ram[record]&0x80) && ram[record+8]>=1 && input.laser_count<input.lasers.size()) {
            // $B1CD/$B1ED grows the beam from Y=$30 through graphic 1..8;
            // $B225 sustains it, then $B250 retracts it. In the ordinary
            // $B1CD clears type bit $80 without the goggles ($0508|$050A
            // zero). Respect that original visibility decision: a live damage
            // object is not necessarily visible. Emitters remain visible.
            const unsigned graphic=std::min(8u,static_cast<unsigned>(ram[record+5]));
            input.lasers[input.laser_count++]={ram[record+2]+4.f,static_cast<float>(ram[record+1]),116.f*(graphic+1)/9};
        }
        if ((type==5 || type==0x1a) && ram[record+8]<16) {
            const unsigned stage=ram[record+8],timer=ram[record+11];
            const unsigned table=type==5 ? 0xA539 : 0xA7EC;
            const unsigned handler=rom(table+stage*2)+256u*rom(table+stage*2+1);
            input.fall.active=true;
            input.fall.opening=handler==0xA551 || handler==0xA55D ? 0.f : handler==0xA560 ? std::min(1.f,timer/8.f) : 1.f;
            if (handler==0xA698) input.fall.travel=std::min(1.f,ram[0xfc]/240.f);
            if (handler==0xA6D3 || handler==0xA6E4) input.fall.travel=1;
            if (handler==0xA78A || handler==0xA792 || handler==0xA7A5 || handler==0xA85C || handler==0xA875) {
                input.fall.landing=true;
                input.fall.travel=handler==0xA7A5 ? 1.f : std::min(1.f,ram[0xfc]/240.f);
            }
        }
        if (type==3 && phase==8) {
            auto& geometry=input.geometry[input.y*input.width+input.x];const unsigned shift=input.facing*2;
            geometry=static_cast<std::uint8_t>((geometry&~(3u<<shift))|(1u<<shift));
            const unsigned stage=ram[record+8];
            input.drop_progress=stage<2 ? 0.f : stage==2 ? std::min(1.f,ram[record+11]/16.f) : 1.f;
            input.drop_wall=((ram[record]&0x80) && !(ram[record+10]&0x80)) ? MazeDropWall::Breached :
                input.drop_progress<1 ? MazeDropWall::Lowering : MazeDropWall::Solid;
        }
    }
    // $9580-$95BF seeds $052E/$052F/$0530 -> BG entries 5/6/7:
    // bright floor, dark side wall, midtone front wall respectively.
    // Read the live PPU colors so floor changes and original fades are honored.
    input.wall_color=cyc_render_color(7);input.side_color=cyc_render_color(6);
    input.floor_color=cyc_render_color(5);input.seam_color=cyc_render_color(7);
    input.active=true;reason.clear();return input;
}
int sprite_place(int slot,int x,int,int* output,void* user) {
    const auto& suppressed=*static_cast<const std::array<bool,64>*>(user);
    if (!slot || suppressed[slot]) return 0;*output=x;return 1;
}
struct RenderState {
    SDL_Renderer* renderer;SDL_Texture* target;SDL_Rect viewport,clip;
    int logical_w=0,logical_h=0;float scale_x=1,scale_y=1;SDL_bool integer_scale,clipping;
    Uint8 r,g,b,a;SDL_BlendMode blend;
    explicit RenderState(SDL_Renderer* value):renderer(value),target(SDL_GetRenderTarget(value)) {
        SDL_RenderGetLogicalSize(value,&logical_w,&logical_h);SDL_RenderGetScale(value,&scale_x,&scale_y);
        integer_scale=SDL_RenderGetIntegerScale(value);SDL_RenderGetViewport(value,&viewport);
        clipping=SDL_RenderIsClipEnabled(value);SDL_RenderGetClipRect(value,&clip);
        SDL_GetRenderDrawColor(value,&r,&g,&b,&a);SDL_GetRenderDrawBlendMode(value,&blend);
    }
    ~RenderState() {
        SDL_SetRenderTarget(renderer,target);SDL_RenderSetLogicalSize(renderer,logical_w,logical_h);
        SDL_RenderSetIntegerScale(renderer,integer_scale);SDL_RenderSetScale(renderer,scale_x,scale_y);
        SDL_RenderSetViewport(renderer,&viewport);SDL_RenderSetClipRect(renderer,clipping ? &clip : nullptr);
        SDL_SetRenderDrawColor(renderer,r,g,b,a);SDL_SetRenderDrawBlendMode(renderer,blend);
    }
};
}
struct MazeHardwareRenderer::Impl {
    SDL_Renderer* renderer=nullptr;SDL_Texture* target=nullptr;SDL_Texture* sprites=nullptr;
    bool selected=false;MazeRenderResolution quality=MazeRenderResolution::Standard480;
    MazeHardwareStats stats;MazeCameraTracker camera;
    std::array<std::uint32_t,256*240> sprite_pixels{};
    std::vector<SDL_Vertex> vertices;
    ~Impl() {SDL_DestroyTexture(target);SDL_DestroyTexture(sprites);}
};
MazeHardwareRenderer::MazeHardwareRenderer(SDL_Renderer* renderer):impl_(std::make_unique<Impl>()) {
    auto& p=*impl_;p.renderer=renderer;SDL_RendererInfo info{};
    p.stats.supported=SDL_GetRendererInfo(renderer,&info)==0 && (info.flags&SDL_RENDERER_ACCELERATED) && (info.flags&SDL_RENDERER_TARGETTEXTURE);
    p.vertices.reserve(3072);
}
MazeHardwareRenderer::~MazeHardwareRenderer()=default;
bool MazeHardwareRenderer::enable(bool value,std::string& error) {
    if (value && !impl_->stats.supported) {error="3D MAZES REQUIRE HARDWARE RENDERING";return false;}
    impl_->selected=value;impl_->camera.reset();impl_->stats.active=false;error.clear();return true;
}
bool MazeHardwareRenderer::enabled() const {return impl_->selected;}
void MazeHardwareRenderer::resolution(MazeRenderResolution value) {impl_->quality=value;}
MazeRenderResolution MazeHardwareRenderer::resolution() const {return impl_->quality;}
void MazeHardwareRenderer::reset_camera() {impl_->camera.reset();}
const MazeHardwareStats& MazeHardwareRenderer::stats() const {return impl_->stats;}
SDL_Texture* MazeHardwareRenderer::draw(SDL_Texture* original,int width,int height,std::uint64_t frame) {
    auto& p=*impl_;p.stats.active=false;p.stats.triangles=0;p.stats.laser_beams=0;p.stats.fall_active=false;
    // Fail closed even if a saved setting requested 3D on a software host.
    if (!p.stats.supported || !p.selected || height!=240 || width<256) return nullptr;
    auto input=scene_input(p.stats.status);
    if (!input.active) {p.camera.reset();return nullptr;}
    if (input.fall.active && !(input.wall_color&0xffffff)) {
        // The original fall blanks its PPU palette while changing floors.
        // Rebuild the destination's materials from its original ROM template;
        // this also works after loading directly into a fall snapshot.
        const auto rom=[](unsigned a){return hw_cart.prg[4*16384+(a&0x3fff)];};
        const unsigned bright=rom(0x95F4+rom(0x95E0+hw.ram[0x501])),base=bright&31;
        const unsigned emphasis=(cyc_render_line_mask(120)>>5)<<6;
        input.floor_color=hw_palette_argb[bright|emphasis];input.side_color=hw_palette_argb[base|emphasis];
        input.wall_color=hw_palette_argb[(base+16)|emphasis];input.seam_color=input.wall_color;
    }
    int drawable_w=0,drawable_h=0;SDL_GetRendererOutputSize(p.renderer,&drawable_w,&drawable_h);
    const int render_h=maze_render_height(p.quality,std::min(drawable_h,drawable_w*240/width));
    const int render_w=std::max(1,width*render_h/240);int old_w=0,old_h=0;
    if (p.target) SDL_QueryTexture(p.target,nullptr,nullptr,&old_w,&old_h);
    if (!p.target || old_w!=render_w || old_h!=render_h) {
        SDL_DestroyTexture(p.target);p.target=SDL_CreateTexture(p.renderer,SDL_PIXELFORMAT_ARGB8888,SDL_TEXTUREACCESS_TARGET,render_w,render_h);
        if (p.target) {SDL_SetTextureBlendMode(p.target,SDL_BLENDMODE_NONE);SDL_SetTextureScaleMode(p.target,SDL_ScaleModeLinear);}
    }
    if (!p.sprites) {
        p.sprites=SDL_CreateTexture(p.renderer,SDL_PIXELFORMAT_ARGB8888,SDL_TEXTUREACCESS_STREAMING,256,240);
        if (p.sprites) {SDL_SetTextureBlendMode(p.sprites,SDL_BLENDMODE_BLEND);SDL_SetTextureScaleMode(p.sprites,SDL_ScaleModeNearest);}
    }
    if (!p.target || !p.sprites) {p.stats.status=SDL_GetError();return nullptr;}
    const auto camera=p.camera.update(input,frame);
    const MazeSceneBudget budget=p.quality==MazeRenderResolution::Portable240 ? MazeSceneBudget{2,512} : MazeSceneBudget{3,1024};
    const auto scene=build_maze_scene(input,camera,budget);
    if (scene.triangles.empty()) {p.stats.status="NO VISIBLE MAZE GEOMETRY";return nullptr;}
    const float scale=render_h/240.0f,origin=(width-256)*.5f*scale;
    p.vertices.clear();
    for (const auto& triangle:scene.triangles) for (const auto& v:triangle.vertices) {
        SDL_Vertex vertex{};vertex.position={origin+v.x*scale,v.y*scale};
        vertex.color={static_cast<Uint8>(v.color>>16),static_cast<Uint8>(v.color>>8),static_cast<Uint8>(v.color),255};p.vertices.push_back(vertex);
    }
    RenderState state(p.renderer);
    if (SDL_SetRenderTarget(p.renderer,p.target)!=0) {p.stats.status=SDL_GetError();return nullptr;}
    SDL_RenderSetIntegerScale(p.renderer,SDL_FALSE);SDL_RenderSetLogicalSize(p.renderer,0,0);SDL_RenderSetScale(p.renderer,1,1);SDL_RenderSetViewport(p.renderer,nullptr);SDL_RenderSetClipRect(p.renderer,nullptr);
    SDL_SetRenderDrawColor(p.renderer,0,0,0,255);SDL_SetRenderDrawBlendMode(p.renderer,SDL_BLENDMODE_NONE);SDL_RenderClear(p.renderer);
    const SDL_Rect pane{static_cast<int>(origin),0,static_cast<int>(256*scale),render_h};SDL_RenderSetClipRect(p.renderer,&pane);
    if (SDL_RenderGeometry(p.renderer,nullptr,p.vertices.data(),static_cast<int>(p.vertices.size()),nullptr,0)!=0) {p.stats.status=SDL_GetError();return nullptr;}
    // Use the frame's latched patterns, palette and OAM, preserving all enemy,
    // projectile and inventory art. Do not turn screen coordinates into world
    // positions or alter the original game's collision/interaction code.
    std::array<bool,64> suppressed{},grenade_slots{};
    // The broken wall's sprite is a colored ring around an otherwise absent
    // background. Its replacement is a complete GPU wall with an aperture.
    for (unsigned i=0;i<hw.ram[0x301] && i<15;++i) {
        const auto* object=hw.ram+0x310+i*16;
        if ((object[0]&0x3f)!=3 || !(object[0]&0x80)) continue;
        const unsigned first=object[3]/4,count=object[4];
        const bool ring=object[8]>=7 && object[5]==0x0b;
        const bool grenade=object[8]>=4 && object[8]<=6;
        for (unsigned j=first;j<std::min(64u,first+count);++j) {
            suppressed[j]=ring;grenade_slots[j]=grenade;
        }
    }
    // Retain original sprite priority for actor/UI pixel art. Visible laser
    // effects also have explicit GPU beams above, using the original goggles
    // visibility bit rather than exposing invisible damaging objects.
    p.sprite_pixels.fill(0);cyc_render_sprites(p.sprite_pixels.data(),256,240,0,cyc_frame_bg_opaque(),sprite_place,&suppressed);
    // Stages 4..6 of this same object own the thrown grenade and explosion.
    // Only stage 7's final hole ring is replaced by the breached-wall mesh.
    // Their native behind-BG priority must not clip effects against the old
    // wall mask after the architecture has been replaced.
    std::array<bool,64> non_grenade{};
    for (unsigned i=0;i<64;++i) non_grenade[i]=!grenade_slots[i];
    cyc_render_sprites(p.sprite_pixels.data(),256,240,0,nullptr,sprite_place,&non_grenade);
    // Maze counters use the NES white entries ($20/$30). Extract only their
    // glyphs from the latched CPU framebuffer so a sloped original wall cannot
    // leak into the high-resolution ceiling. This is not a GPU readback.
    const auto* indices=cyc_frame_index();const auto* pixels=cyc_frame_argb();
    // Preserve only non-black compass/inventory artwork. Its rectangular
    // native black backdrop is transparent in the hardware view.
    for (unsigned y=192;y<224;++y) for (unsigned x=8;x<176;++x) {
        const unsigned at=y*256+x;
        if ((pixels[at]&0xffffff)!=0) p.sprite_pixels[at]=pixels[at];
    }
    std::array<bool,56*28> glyphs{};
    for (unsigned y=16;y<44;++y) for (unsigned x=8;x<64;++x) {
        const unsigned at=y*256+x,color=indices[at]&63;
        glyphs[(y-16)*56+x-8]=color==0x20 || color==0x30;
    }
    const auto glyph_at=[&](int x,int y){return x>=8 && x<64 && y>=16 && y<44 && glyphs[(y-16)*56+x-8];};
    // One native pixel of outline follows each glyph, not the HUD rectangle.
    for (unsigned y=15;y<45;++y) for (unsigned x=7;x<65;++x) {
        const unsigned at=y*256+x;
        if (glyph_at(x,y)) continue;
        bool border=false;
        for (int dy=-1;dy<=1;++dy) for (int dx=-1;dx<=1;++dx) border|=glyph_at(static_cast<int>(x)+dx,static_cast<int>(y)+dy);
        if (border) p.sprite_pixels[at]=0xff000000;
    }
    for (unsigned y=16;y<44;++y) for (unsigned x=8;x<64;++x) if (glyph_at(x,y)) p.sprite_pixels[y*256+x]=pixels[y*256+x];
    SDL_UpdateTexture(p.sprites,nullptr,p.sprite_pixels.data(),256*4);SDL_RenderCopy(p.renderer,p.sprites,nullptr,&pane);
    p.stats.active=true;p.stats.width=render_w;p.stats.height=render_h;p.stats.triangles=static_cast<unsigned>(scene.triangles.size());p.stats.laser_beams=scene.laser_beams;p.stats.status.clear();
    p.stats.fall_active=scene.fall_active;p.stats.fall_landing=input.fall.landing;p.stats.fall_travel=input.fall.travel;
    return p.target;
}
}
