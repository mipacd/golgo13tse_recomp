#include "maze_presentation.hpp"
#include "display_palette.hpp"
#include <algorithm>

namespace golgo13::native {
golgo::host::MazeSceneInput maze_scene_input(bool active,const decomp::MazeWorld& world,
    const decomp::MazeVisualAssets& visuals,const decomp::MazeRoomState& state,
    const std::array<std::uint16_t,32>& colors,std::uint8_t mask,bool remember_walls) noexcept {
    using namespace golgo::host;using decomp::MazeFallPicture;
    MazeSceneInput out;
    if(!active || !visuals.valid() || ((state.frame_state<5 || state.frame_state>0x0B) && state.frame_state!=0x10))return out;
    const auto* layout=world.layout(state.selector);
    if(!layout || layout->identity!=state.map_address || layout->width!=state.width || layout->height!=state.height ||
        state.grid_x>=layout->width || state.grid_y>=layout->height || state.facing>=4 || state.active_object_count>state.objects.size())return out;
    out.floor=layout->identity;out.width=layout->width;out.height=layout->height;
    out.x=state.grid_x;out.y=state.grid_y;out.facing=state.facing;out.geometry=layout->sampling_window;
    out.view=state.frame_state==0x10 ? MazeViewKind::DoorCloseup : MazeViewKind::Corridor;
    if(remember_walls && !state.destroyed_walls.edges().empty())for(unsigned y=0;y<out.height;++y)for(unsigned x=0;x<out.width;++x)
        for(unsigned direction=0;direction<4;++direction)
            if(state.destroyed_walls.contains({out.floor,static_cast<std::uint8_t>(x),static_cast<std::uint8_t>(y),static_cast<std::uint8_t>(direction)}))
                out.breached_edges[y*out.width+x]|=static_cast<std::uint8_t>(1u<<direction);
    for(unsigned i=0;i<state.active_object_count;++i){
        const auto& object=state.objects[i];const unsigned type=object.type&63;
        if(type==0x16 && object.stage>=1)out.laser_emitters=true;
        // The original driver clears the visible type bit without goggles.
        // Preserve that distinction: an active damage object can be invisible.
        if(type==0x17 && (object.type&0x80) && object.stage>=1 && out.laser_count<out.lasers.size())
            out.lasers[out.laser_count++]={object.x+4.f,float(object.y),116.f*(std::min(8u,unsigned(object.graphic_index))+1)/9};
        const auto fall=visuals.fall_picture(object.type,object.stage);
        if(fall!=MazeFallPicture::None){
            out.fall.active=true;
            out.fall.opening=fall==MazeFallPicture::Closed ? 0.f : fall==MazeFallPicture::Opening ? std::min(1.f,object.timer/8.f) : 1.f;
            out.fall.travel=fall==MazeFallPicture::Descending ? std::min(1.f,state.enemy_scroll_second/240.f) :
                fall==MazeFallPicture::BelowFloor || fall==MazeFallPicture::Landed ? 1.f : 0.f;
            out.fall.landing=fall==MazeFallPicture::Landing || fall==MazeFallPicture::Landed;
            if(fall==MazeFallPicture::Landing)out.fall.travel=std::min(1.f,state.enemy_scroll_second/240.f);
        }
        if(type==3 && state.frame_state==8){
            auto& cell=out.geometry[out.y*out.width+out.x];const unsigned shift=out.facing*2;
            cell=static_cast<std::uint8_t>((cell&~(3u<<shift))|(1u<<shift));
            out.drop_progress=object.stage<2 ? 0.f : object.stage==2 ? std::min(1.f,object.timer/16.f) : 1.f;
            out.drop_wall=(object.type&0x80) && !(object.movement_block_flags&0x80) ? MazeDropWall::Breached :
                out.drop_progress<1 ? MazeDropWall::Lowering : MazeDropWall::Solid;
        }
    }
    out.wall_color=display_palette[colors[7]&511];out.side_color=display_palette[colors[6]&511];
    out.floor_color=display_palette[colors[5]&511];out.seam_color=out.wall_color;
    if(out.fall.active && !(out.wall_color&0xFFFFFF)){
        // Falls blank the PPU palette while changing floors. Reconstruct the
        // destination material from owned palette data, including emphasis.
        const unsigned bright=visuals.bright_color(layout->palette),base=bright&31;
        const unsigned emphasis=(mask>>5)<<6,color_mask=(mask&1) ? 0x30 : 0x3F;
        const auto color=[&](unsigned index){return display_palette[(index&color_mask)|emphasis];};
        out.floor_color=color(bright);out.side_color=color(base);out.wall_color=color(base+16);out.seam_color=out.wall_color;
    }
    out.active=true;return out;
}
}
