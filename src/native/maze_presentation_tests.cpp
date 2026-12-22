#include "frame_runtime.hpp"
#include "capture_fixture.hpp"
#include "display_palette.hpp"
#include "maze_sprite_overlay.hpp"
#include "tile_probe_scene.hpp"
#include "tile_test_renderer.hpp"
#include <cmath>
#include <fstream>
#include <iostream>
#include <stdexcept>
using namespace golgo13::native;
using namespace golgo13::decomp;
using namespace golgo::host;
namespace {
void require(bool value,const char* why){if(!value)throw std::runtime_error(why);}
std::vector<std::uint8_t> load(const std::string& path){std::ifstream file(path,std::ios::binary);require(bool(file),"Missing assets");return {std::istreambuf_iterator<char>(file),std::istreambuf_iterator<char>()};}
void assets(const std::vector<std::uint8_t>& program){
    MazeVisualAssets visuals(program);require(visuals.valid(),"Visual catalog invalid");
    for(unsigned palette=0;palette<256;++palette)
        require(visuals.bright_color(palette)==program[4*16384+0x15F4+palette],"Palette asset differs");
    for(unsigned family=0;family<2;++family)for(unsigned stage=0;stage<16;++stage){
        const unsigned offset=4*16384+(family ? 0x27EC : 0x2539)+2*stage;
        const unsigned handler=program[offset]|(unsigned(program[offset+1])<<8);
        auto expected=MazeFallPicture::Open;
        if(handler==0xA551 || handler==0xA55D)expected=MazeFallPicture::Closed;
        if(handler==0xA560)expected=MazeFallPicture::Opening;
        if(handler==0xA698)expected=MazeFallPicture::Descending;
        if(handler==0xA6D3 || handler==0xA6E4)expected=MazeFallPicture::BelowFloor;
        if(handler==0xA78A || handler==0xA792 || handler==0xA85C || handler==0xA875)expected=MazeFallPicture::Landing;
        if(handler==0xA7A5)expected=MazeFallPicture::Landed;
        require(visuals.fall_picture(family ? 0xDA : 0xC5,stage)==expected,"Fall presentation differs from table");
    }
    require(!MazeVisualAssets({}).valid() && visuals.fall_picture(3,0)==MazeFallPicture::None &&
        visuals.fall_picture(5,16)==MazeFallPicture::None,"Invalid visual source accepted");
    auto changed=program;changed[4*16384+0x15F4]^=15;MazeVisualAssets replacement(changed);
    require(replacement.bright_color(0)!=visuals.bright_color(0),"Visual cache ignored replacement image");
}
MazeRoomState pose(const MazeLayout& layout,unsigned selector){
    MazeRoomState state;state.selector=selector;state.map_address=layout.identity;state.width=layout.width;state.height=layout.height;
    state.grid_x=layout.start.x;state.grid_y=layout.start.y;state.facing=static_cast<std::uint8_t>(layout.start.facing);state.frame_state=8;return state;
}
void scenes(const NativeCartridgeImage& image){
    std::array<std::uint16_t,32> colors{};colors.fill(0x0F);colors[5]=0x31;colors[6]=0x11;colors[7]=0x21;
    unsigned views=0;
    for(unsigned selector=0;selector<18;++selector){
        const auto* layout=image.maze_world().layout(selector);require(layout,"Missing stock layout");
        auto state=pose(*layout,selector);
        for(unsigned facing=0;facing<4;++facing){
            state.facing=facing;
            const auto scene=maze_scene_input(true,image.maze_world(),image.maze_visuals(),state,colors,0,false);
            require(scene.active && scene.geometry==layout->sampling_window && scene.wall_color==display_palette[0x21] &&
                scene.floor_color==display_palette[0x31] && scene.side_color==display_palette[0x11],"Stock scene geometry/materials differ");
            const auto mesh=build_maze_scene(scene,maze_camera_at(scene),{2,1024});
            require(!mesh.triangles.empty() && mesh.triangles.size()<=1024 && mesh.floor_tiles && mesh.ceiling_tiles,"Empty/unbounded maze mesh");
            for(const auto& triangle:mesh.triangles)for(const auto& vertex:triangle.vertices)
                require(std::isfinite(vertex.x) && std::isfinite(vertex.y) && std::isfinite(vertex.z),"Invalid projected maze vertex");
            ++views;
        }
        state.frame_state=0x10;
        const auto close=maze_scene_input(true,image.maze_world(),image.maze_visuals(),state,colors,0,false);
        require(close.active && close.view==MazeViewKind::DoorCloseup && !build_maze_scene(close,maze_camera_at(close)).triangles.empty(),"Door scene missing");
        state.map_address^=1;require(!maze_scene_input(true,image.maze_world(),image.maze_visuals(),state,colors,0,false).active,"Initializing layout accepted");
    }
    const auto* layout=image.maze_world().layout(0);auto state=pose(*layout,0);
    const auto sample=[&](bool remember=false){return maze_scene_input(true,image.maze_world(),image.maze_visuals(),state,colors,0,remember);};
    state.active_object_count=1;state.objects[0].type=0x43;state.objects[0].stage=2;state.objects[0].timer=8;state.objects[0].movement_block_flags=0x80;
    require(sample().drop_wall==MazeDropWall::Lowering && sample().drop_progress==0.5f,"Lowering slab lost");
    state.objects[0].stage=7;state.objects[0].type=0xC3;state.objects[0].movement_block_flags=0;
    require(sample().drop_wall==MazeDropWall::Breached,"Breached slab deleted");
    state.objects[0].type=0x17;state.objects[0].stage=1;state.objects[0].graphic_index=8;
    require(sample().laser_count==0,"Invisible damage laser exposed");
    state.objects[0].type=0x97;require(sample().laser_count==1 && sample().lasers[0].length==116.f,"Visible laser omitted");
    state.objects[0].type=0x16;require(sample().laser_emitters,"Emitter omitted");
    for(unsigned type:{5u,0x1Au})for(unsigned stage=0;stage<16;++stage){
        state.objects[0].type=type;state.objects[0].stage=stage;state.objects[0].timer=4;state.enemy_scroll_second=120;
        const auto scene=sample();require(scene.fall.active && scene.fall.opening>=0 && scene.fall.opening<=1 && scene.fall.travel>=0 && scene.fall.travel<=1,"Fall animation outside bounds");
    }
    state.objects[0].type=5;state.objects[0].stage=2;colors.fill(0x0F);
    const auto fall=sample();require((fall.wall_color&0xFFFFFF)!=0 && (fall.floor_color&0xFFFFFF)!=0,"Blanked fall lost destination palette");
    state.active_object_count=0;
    require(state.destroyed_walls.remember({layout->identity,1,1,1}),"Cannot remember test breach");
    const auto remembered=sample(true),original=sample(false);
    require((remembered.breached_edges[layout->width+1]&2) && (remembered.breached_edges[layout->width+2]&8) &&
        !original.breached_edges[layout->width+1],"Physical breach sides/policy differ");
    state.frame_state=0;require(!sample().active,"Scripted page replaced by 3D");
    std::cout<<views<<" stock views, door pages, mesh bounds, material/fall tables, laser visibility and remembered slab sides passed\n";
}
void captures(const std::shared_ptr<const NativeCartridgeImage>& image,const std::string& path){
    unsigned scenes=0,frames=0;
    for(const auto& capture:test::captured_checkpoints(path,image)){
        if(capture.checkpoint.session.scene.opening.prg_bank_shadow!=4)continue;
        auto game=std::make_unique<FrameRuntime>(image),control=std::make_unique<FrameRuntime>(image);TileFrame tiles;
        require(game->restore(capture.checkpoint) && control->restore(capture.checkpoint),"Cannot restore maze capture");
        tiles.capture_sprite_layers(true);game->set_tile_output(&tiles,false);
        for(unsigned i=0;i<32;++i){
            require(game->update(0).status==NativeStepStatus::Advanced && control->update(0).status==NativeStepStatus::Advanced,"Native maze stopped");
            std::vector<std::uint8_t> a,b;std::string error;
            require(game->export_save(a,error) && control->export_save(b,error) && a==b && game->display().pcm()==control->display().pcm(),"Presentation changed game or audio");
            const auto scene=game->maze_scene(tiles);if(scene.active){require(!build_maze_scene(scene,maze_camera_at(scene),{2,1024}).triangles.empty(),"Captured mesh empty");++frames;}
            test::verify_tiles(tiles,image->character_data(),control->display().pixels());
            const auto overlay=maze_sprite_overlay(tiles,image->character_data(),{});
            std::array<std::uint32_t,58*30> counters{};
            for(const auto& rectangle:overlay.counters){
                require(rectangle.x>=7 && rectangle.x+rectangle.width<=65 && rectangle.y>=15 &&
                    rectangle.y+rectangle.height<=45,"Counter outline escaped HUD bounds");
                for(unsigned y=rectangle.y;y<rectangle.y+rectangle.height;++y)
                    for(unsigned x=rectangle.x;x<rectangle.x+rectangle.width;++x)counters[(y-15)*58+x-7]=rectangle.color;
            }
            const auto glyph=[&](int x,int y)->std::uint32_t {
                if(x<8 || x>=64 || y<16 || y>=44)return 0;
                const auto index=control->display().pixels()[y*256+x];
                return (index&63)==0x20 || (index&63)==0x30 ? display_palette[index&511] : 0;
            };
            for(int y=15;y<45;++y)for(int x=7;x<65;++x){
                auto expected=glyph(x,y);
                if(!expected)for(int dy=-1;dy<=1;++dy)for(int dx=-1;dx<=1;++dx)if(glyph(x+dx,y+dy))expected=0xFF000000;
                require(counters[(y-15)*58+x-7]==expected,"GPU overlay counter differs from completed native pixels");
            }
        }
        ++scenes;
    }
    require(scenes==7 && frames,"Maze capture coverage missing");std::cout<<scenes<<" captured maze contexts; "<<frames<<" renderable mesh frames; exact game saves and PCM\n";
}
void sprites(){
    // Build both streams from identical mapped art and split-band inputs.
    auto image=test::tile_probe_assets();FrameDevices display,control;TileFrame layers,plain;
    layers.capture_sprite_layers(true);
    test::tile_probe_scene(display,layers,image,true);test::tile_probe_scene(control,plain,image,true);
    require(display.pixels()==control.pixels(),"Optional actor capture changed original pixels");
    test::verify_tiles(layers,image->character_data(),control.pixels());
    unsigned fragments=0;
    for(unsigned i=0;i<layers.bands().size();++i){
        const auto& band=layers.bands()[i];const auto& ordinary=plain.bands()[i];
        require(ordinary.sprite_layers.empty() && band.quads.size()==ordinary.quads.size(),"Disabled actor capture allocated commands");
        for(const auto& layer:band.sprite_layers){
            const auto& q=layer.quad;require(q.height==1 && q.y>=band.first_row && q.y<band.end_row,"Actor escaped captured band");
            for(unsigned dx=0;dx<q.width;++dx){
                const unsigned sx=q.source_x+dx,bit=q.flip_x ? sx : 7-sx,at=q.tile*16+q.source_y;
                require(((image->character_data()[at]|image->character_data()[at+8])&(1u<<bit))!=0,"Transparent actor texel claimed ownership");
            }
            ++fragments;
        }
    }
    require(fragments,"No captured actors");
    // A hidden native foreground ring must not consume the sprite beneath it;
    // an unrelated behind-BG owner still consumes its pixel. Grenades override
    // that obsolete background only in their dedicated second pass.
    TileFrame frame;
    FrameDevices device;NativeMemoryBus bus(image,device);NativePpuMemoryState video;
    for(unsigned i=0;i<64;++i)video.oam[i*4]=240;
    for(unsigned i=0;i<4;++i){video.oam[i*4]=79;video.oam[i*4+1]=0;video.oam[i*4+2]=i==2 ? 0x21 : 0;video.oam[i*4+3]=i<2 ? 40 : 64;}
    video.palette[17]=0x20;video.palette[21]=0x16;
    NativePpuRegisterState registers;registers.mask=0x1E;
    frame.capture_sprite_layers(true);device.set_tile_output(&frame,true);
    require(device.restore_video(video,registers),"Cannot prepare ownership scene");device.begin_frame();device.finish_frame(bus);
    MazeSpritePolicy policy;policy.suppressed[0]=true;
    auto overlay=maze_sprite_overlay(frame,image->character_data(),policy);
    const auto visible=[&](const MazeSpriteOverlay& value,unsigned x){
        std::uint32_t color=0;
        for(const auto& tile:value.tiles)if(tile.quad.y==80 && x>=tile.quad.x && x<tile.quad.x+tile.quad.width)color=tile.colors[1];
        return color;
    };
    require(visible(overlay,40)==display_palette[0x20],"Suppressed marker hid underlying actor");
    require(!visible(overlay,64),"Behind-background owner leaked an underlying sprite");
    policy.grenades[2]=true;overlay=maze_sprite_overlay(frame,image->character_data(),policy);
    require(visible(overlay,64)==display_palette[0x16],"Thrown grenade still clipped by obsolete background");
    MazeRoomState state;state.active_object_count=1;state.objects[0].type=0xC3;
    state.objects[0].oam_offset=8;state.objects[0].sprite_count=20;state.objects[0].stage=7;state.objects[0].graphic_index=0x0B;
    const auto ring=maze_sprite_policy(state);require(ring.suppressed[2] && ring.suppressed[21] && !ring.suppressed[22],"Ring sprite range differs");
    state.objects[0].stage=4;const auto grenade=maze_sprite_policy(state);
    require(grenade.grenades[2] && !grenade.suppressed[2] && grenade.suppressed[0],"Grenade or marker policy differs");
    state.objects[0].type=0x97;state.objects[0].stage=1;
    const auto laser=maze_sprite_policy(state);
    require(laser.suppressed[2] && laser.suppressed[21] && !laser.suppressed[22] && !laser.grenades[2],
        "Geometry laser retained duplicate pixel fragments or suppressed another object");
    state.objects[0].type=0x17;
    require(!maze_sprite_policy(state).suppressed[2],"Invisible beam acquired a visible overlay policy");
    // A white backdrop (including disabled background rendering) contributes
    // to the same glyph/outline mask as the completed original frame.
    video.palette[0]=0x20;registers.mask=0;
    require(device.restore_video(video,registers),"Cannot prepare white backdrop");device.begin_frame();device.finish_frame(bus);
    const auto flash=maze_sprite_overlay(frame,image->character_data(),{});
    unsigned white_pixels=0;for(const auto& rectangle:flash.counters)
        if(rectangle.color==display_palette[0x20])white_pixels+=rectangle.width*rectangle.height;
    require(white_pixels==56*28,"White backdrop counter mask differs from original framebuffer");
    // Disabling the stream releases every published fragment on next frame.
    layers.capture_sprite_layers(false);test::tile_probe_scene(display,layers,image,true);
    for(const auto& current:layers.bands())require(current.sprite_layers.empty(),"Stale actor layers survived disable");
    std::cout<<fragments<<" split-band actor fragments, optional capture, sprite ownership and grenade/ring policy passed\n";
}
}
int main(int argc,char** argv){try{
    require(argc==3,"Expected assets/capture fixture");const auto program=load(std::string(argv[1])+"/prg.bin");
    auto image=std::make_shared<const NativeCartridgeImage>(program,load(std::string(argv[1])+"/chr.bin"));
    assets(program);scenes(*image);sprites();captures(image,argv[2]);
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
