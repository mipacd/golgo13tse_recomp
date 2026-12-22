#include "sidescroll_frame.hpp"
#include "sidescroll_sprites.hpp"
#include "actor_sprite_layout.hpp"
#include "capture_fixture.hpp"
#include "tile_probe_scene.hpp"
#include "display_palette.hpp"
#include <filesystem>
#include <fstream>
#include <iostream>
using namespace golgo13::native;
using namespace golgo13::decomp;
using golgo::host::AspectRatio;
namespace {
void require(bool value,const std::string& message){if(!value)throw std::runtime_error(message);}
std::vector<std::uint8_t> bytes(const std::filesystem::path& path){std::ifstream file(path,std::ios::binary);require(bool(file),"Missing composition assets");return {std::istreambuf_iterator<char>(file),std::istreambuf_iterator<char>()};}
void draw(std::vector<std::uint16_t>& pixels,unsigned width,const TileQuad& q,const std::array<std::uint16_t,32>& colors,const std::vector<std::uint8_t>& chr){
    require(q.width && q.height && q.x+q.width<=width && q.y+q.height<=240 && q.source_x+q.width<=8 && q.source_y+q.height<=8 && q.palette<8 && q.tile*16u+15<chr.size(),"Invalid composed tile rectangle");
    for(unsigned y=0;y<q.height;++y)for(unsigned x=0;x<q.width;++x){const auto at=q.tile*16+q.source_y+y;const unsigned shift=q.flip_x ? q.source_x+x : 7-q.source_x-x;
        const unsigned c=((chr[at]>>shift)&1)|(((chr[at+8]>>shift)&1)<<1);
        if(c || q.palette<4)pixels[(q.y+y)*width+q.x+x]=colors[c ? q.palette*4+c : 0];}
}
std::vector<std::uint16_t> render(const SideScrollFrame& frame,const NativeCartridgeImage& image){
    const unsigned width=frame.bands().front().view.layout.width;std::vector<std::uint16_t> pixels(width*240);
    for(const auto& band:frame.bands()){
        std::fill(pixels.begin()+band.first_row*width,pixels.begin()+band.end_row*width,band.colors[0]);
        for(const auto& q:band.background)draw(pixels,width,q,band.colors,image.character_data());
        for(const auto& q:band.overlay_background)draw(pixels,width,q,band.live_colors,image.character_data());
        for(const auto& q:band.sprites)draw(pixels,width,q,band.colors,image.character_data());
        for(const auto& q:band.overlay_sprites)draw(pixels,width,q,band.live_colors,image.character_data());
        for(const auto& q:band.hud)draw(pixels,width,q,band.live_colors,image.character_data());
    }return pixels;
}
std::shared_ptr<const NativeCartridgeImage> synthetic(){
    auto probe=test::tile_probe_assets();auto program=probe->program_data();
    const auto put=[&](unsigned at,unsigned value){program[6*16384+at-0x8000]=value;};
    const auto word=[&](unsigned at,unsigned value){put(at,value);put(at+1,value>>8);};
    word(0xa800,0xa900);word(0xa802,0xa940);word(0xa900,0xaa00);word(0xa940,0xaa10);
    for(unsigned i=0;i<2;++i){const unsigned at=0xaa00+16*i;put(at,1);put(at+1,0x11);put(at+2,0);put(at+3,i ? 4 : 2);put(at+4,i ? 0 : 32);put(at+5,0);}
    return std::make_shared<const NativeCartridgeImage>(std::move(program),probe->character_data());
}
SideScrollBand band(){SideScrollBand result;result.first_row=0;result.end_row=240;result.view.room=1;result.view.sidescroll=true;
    result.view.layout={427,0,true};result.background_valid=true;for(unsigned i=0;i<32;++i)result.colors[i]=i;return result;}
void isolated(){
    const auto image=synthetic();FrameDevices display;NativeMemoryBus bus(image,display);NativeMemoryState memory;memory.mapper.control=0x1c;memory.mapper.chr_one=1;require(bus.restore(memory),"Cannot stage composition mapping");
    const auto view=display.video_memory().read_view(bus);NativePpuRegisterState registers;registers.control=32;registers.mask=0x18;
    SceneController scene;SceneSnapshot state;state.phase_state.phase=GameplayPhase::RoomCode0;state.room.active_room=1;
    auto& actors=state.room_code_zero_action;actors.active_object_count=2;
    for(unsigned i=0;i<2;++i){actors.object_type_codes[i]=0x40+i;actors.object_byte_09[i]=1;actors.object_byte_0a[i]=44;actors.object_byte_0b[i]=100;}
    scene.restore(state);SideScrollSprites sprites;sprites.begin();sprites.freeze(scene);
    TileBand native;for(unsigned i=0;i<32;++i)native.colors[i]=i;std::array<std::uint8_t,256> oam{};
    auto output=band();TileQuad wall;wall.tile=0;wall.x=300;wall.y=101;wall.width=8;wall.height=8;output.background.push_back(wall);
    sprites.append(output,native,*image,view,registers,oam);
    require(output.sprites.size()==1 && output.sprites[0].x==300 && output.sprites[0].y==109 && output.sprites[0].height==8 && output.sprites[0].tile==3,
        "Behind-background priority or vertical run merge differs");
    // Changing live actor records after the snapshot must not move this frame.
    actors.object_byte_0a[0]=100;actors.object_byte_0a[1]=100;scene.restore(state);auto frozen=band();frozen.background.push_back(wall);
    sprites.append(frozen,native,*image,view,registers,oam);require(frozen.sprites[0].x==300,"Renderer observed post-update actors");
    auto shifted_program=image->program_data();shifted_program[6*16384+0xaa02-0x8000]=248;shifted_program[6*16384+0xaa04-0x8000]=0;
    NativeCartridgeImage shifted(std::move(shifted_program),image->character_data());actors.active_object_count=1;actors.object_byte_0a[0]=44;scene.restore(state);sprites.freeze(scene);
    memory.mapper.chr_zero=3;memory.mapper.chr_one=4;require(bus.restore(memory),"Cannot change composition CHR mapping");
    auto carry=band();sprites.append(carry,native,shifted,display.video_memory().read_view(bus),registers,oam);
    require(!carry.sprites.empty() && carry.sprites[0].x==301 && carry.sprites[0].y==93 && carry.sprites[0].tile==3*256+2,"Signed component offset, inherited Y carry or live CHR mapping differs");
    memory.mapper.chr_zero=0;memory.mapper.chr_one=1;require(bus.restore(memory),"Cannot restore composition CHR mapping");
    state.room_code_zero_action.active_object_count=0;scene.restore(state);sprites.freeze(scene);
    output=band();output.view.layout.native_x=85;
    TileQuad body;body.tile=0;body.x=120;body.y=120;body.width=8;body.height=1;body.palette=4;
    TileQuad hud=body;hud.x=14;hud.y=19;native.sprite_layers={{body,14,false},{hud,56,false}};
    sprites.append(output,native,*image,view,registers,oam);
    require(output.sprites.size()==1 && output.sprites[0].x==205 && output.hud.size()==1 && output.hud[0].x==14,"Native/HUD placement depends on camera");
    state.sprites.flight={1,24,24,false};scene.restore(state);sprites.freeze(scene);oam[0x3b]=120;
    output=band();output.view.layout.native_x=152;sprites.append(output,native,*image,view,registers,oam);
    require(output.sprites[0].x==24,"Flight artwork followed its native proxy");
    state.sprites.flight={};state.sprites.projectiles.room=1;state.sprites.projectiles.kind=ProjectileKind::Ground;
    state.sprites.projectiles.shots[2]={300,100,0,true};scene.restore(state);sprites.freeze(scene);native.sprite_layers.clear();
    output=band();sprites.append(output,native,*image,view,registers,oam);
    require(!output.sprites.empty() && output.sprites[0].x==300,"Virtual ground projectile has no artwork");
    state.room.chr_bank_zero=0;state.room.chr_bank_one=1;
    state.sprites.projectiles.shots[2].world_x=400;scene.restore(state);sprites.freeze(scene);
    memory.mapper.chr_zero=31;memory.mapper.chr_one=13;require(bus.restore(memory),"Cannot stage dialogue font pages");
    output=band();output.view.layout.native_x=85;output.view.dialogue=true;
    native.sprite_layers={{body,22,false}};
    sprites.append(output,native,*image,display.video_memory().read_view(bus),registers,oam);
    require(!output.sprites.empty() && output.sprites[0].x==400 && output.sprites[0].tile==0xbe &&
        output.overlay_sprites.size()==1 && output.overlay_sprites[0].x==205,
        "Dialogue lost retained room shot art or suppressed a reassigned live glyph slot");
    const auto layout=ActorSpriteLayout::ground(*image,0,0);require(layout && layout->size()==1 && layout->component(0).attributes==32 && !ActorSpriteLayout::ground(*image,2,0),"Immutable actor layout bounds/provenance differs");
    std::cout<<"Frozen actors, hidden-origin artwork, background occlusion, sprite priority, merged runs, fixed HUD, owned flight and virtual shot artwork passed\n";
}
void picture(const std::filesystem::path& path,const std::vector<std::uint16_t>& pixels,unsigned width){
    std::ofstream file(path,std::ios::binary);file<<"P6\n"<<width<<" 240\n255\n";for(auto index:pixels){const auto rgb=display_palette[index&511];const char value[]{char(rgb>>16),char(rgb>>8),char(rgb)};file.write(value,3);}require(bool(file),"Cannot retain composed picture");
}
void edge_fill(const NativeCartridgeImage& original) {
    auto chr = original.character_data();
    for (unsigned tile = 0; tile < chr.size(); tile += 16)
        for (unsigned y = 0; y < 8; ++y) { chr[tile+y] = 255; chr[tile+y+8] = 0; }
    auto image = std::make_shared<const NativeCartridgeImage>(original.program_data(), std::move(chr));
    for (const auto aspect : {AspectRatio::Wide16x9, AspectRatio::Wide21x9}) {
        for (unsigned masks = 0; masks < 4; ++masks) {
            std::vector<std::uint16_t> original_pixels;
            for (bool fill : {false, true}) {
                SceneSnapshot state;
                const auto* room = image->rooms().room(1);
                require(room && room->parameters, "Missing edge-policy room");
                state.phase_state.phase = GameplayPhase::RoomCode0;
                state.room.active_room = 1; state.room.coarse_scroll = 2; state.room.fine_scroll = 5;
                state.room.parameters.bytes = *room->parameters;
                state.room.palette_option_high = room->record.option_high;
                state.room.palette_option_low = room->record.option_low;
                SceneController scene; scene.restore(state);
                const auto view = SideScrollView::capture(aspect, scene, image->rooms(), 5);
                const unsigned left = view.layout.native_x;
                require(left > 8, "Edge test did not move the native pane inside the canvas");
                // One owned shot crosses the masked native strip; the other
                // is in the added scenery on its left. Neither uses native OAM.
                state.sprites.projectiles.room = 1; state.sprites.projectiles.camera = 517;
                state.sprites.projectiles.shots[2] = {519, 100, 0, true};
                state.sprites.projectiles.shots[3] = {view.world_left+2, 100, 0, true};
                scene.restore(state);
                auto devices = std::make_unique<FrameDevices>();
                NativeMemoryBus bus(image, *devices);
                auto video = devices->snapshot();
                video.registers.control = 32;
                video.registers.mask = 0x18 | ((masks & 1) ? 2 : 0) | ((masks & 2) ? 4 : 0);
                video.registers.fine_x = 5;
                video.video.palette.fill(0x0f); video.video.oam.fill(240);
                for (unsigned i = 2; i < 256; i += 4) video.video.oam[i] = 0;
                for (unsigned p = 0; p < 4; ++p) video.video.palette[p*4+1] = 0x21;
                video.video.palette[17] = 0x30;
                for (unsigned i = 0; i < 14; ++i) {
                    video.video.oam[i*4] = 8+16*i; video.video.oam[i*4+1] = 0xf7;
                    video.video.oam[i*4+2] = 3; video.video.oam[i*4+3] = 248;
                }
                video.video.oam[224] = 19; video.video.oam[225] = 2;
                video.video.oam[226] = 0; video.video.oam[227] = 14;
                require(devices->restore(video), "Cannot stage edge-policy video");
                SideScrollFrame frame(aspect); TileFrame native;
                devices->bind_scenery(image.get(), &scene); devices->configure_screen_fill(fill);
                devices->set_sidescroll_output(&frame); devices->set_tile_output(&native, false);
                devices->begin_frame(); frame.capture_sprites(scene); devices->finish_frame(bus);
                const auto pixels = render(frame, *image);
                const unsigned width = frame.bands().front().view.layout.width;
                const auto at = [&](unsigned x, unsigned y) { return pixels[y*width+x]; };
                const unsigned background = fill || (masks & 1) ? 0x21 : 0x0f;
                require(at(left+2, 80) == background, "Native background mask ignored Fill Screen or moved with the outer edge");
                require(at(left+2, 101) == (fill || (masks & 2) ? 0x30 : background), "Owned shot ignored the independent native sprite mask");
                require(at(2, 101) == 0x30 && at(left-2, 80) == 0x21, "Native mask clipped added scenery or its owned shot");
                require(at(left+248, 80) == (fill ? 0x21 : 0x0f), "Original right cover was not retained/removed by Fill Screen");
                require(at(14, 20) == 0x30, "Edge policy moved or masked the fixed HUD");
                require(std::all_of(devices->pixels().begin(), devices->pixels().end(), [](auto pixel) { return pixel == 0; }), "Edge composition enabled CPU color output");
                if (!fill) original_pixels = pixels;
                else for (unsigned y = 0; y < 240; ++y) for (unsigned x = 0; x < width; ++x) {
                    if ((x >= left && x < left+8) || (x >= left+248 && x < left+256)) continue;
                    require(pixels[y*width+x] == original_pixels[y*width+x], "Fill Screen changed unmasked world/HUD pixels");
                }
            }
        }
    }
    std::cout << "16 wide edge-policy contexts preserve independent masks, added scenery, owned shots, right covers and fixed HUD without CPU color output\n";
}
void captures(const std::shared_ptr<const NativeCartridgeImage>& image,const std::string& fixture,const std::filesystem::path& output){
    unsigned sprite_pixels=0,updates=0;std::array<bool,3> pictured{};
    for(const auto& capture:test::captured_checkpoints(fixture,image))for(const auto aspect:{AspectRatio::Wide16x9,AspectRatio::Wide21x9}){
        auto game=std::make_unique<FrameRuntime>(image),control=std::make_unique<FrameRuntime>(image);SideScrollFrame wide(aspect);TileFrame native;
        require(game->restore(capture.checkpoint) && control->restore(capture.checkpoint),"Cannot stage composed scene");game->set_sidescroll_output(&wide);game->set_tile_output(&native);
        for(unsigned tick=0;tick<16;++tick){const unsigned input=tick<8 ? 0 : 0x41;
            const auto a=game->update(input),b=control->update(input);require(a.status==NativeStepStatus::Advanced && b.status==a.status && game->memory().cpu_ram==control->memory().cpu_ram &&
                game->display().pixels()==control->display().pixels() && game->display().pcm()==control->display().pcm(),"Composed output changed native execution");
            require(wide.ready(),"Composed scene not published");const auto pixels=render(wide,*image);const unsigned width=wide.bands().front().view.layout.width;
            for(const auto& band:wide.bands())if(band.background_valid && !band.view.dialogue){
                for(const auto& source:native.bands())for(const auto& q:source.quads)if(q.palette>=4){
                    for(unsigned dy=0;dy<q.height;++dy)for(unsigned dx=0;dx<q.width;++dx){const unsigned x=q.x+dx,y=q.y+dy;const int destination=band.view.layout.native_x+int(x);
                        if(y<std::max(52u,band.first_row) || y>=std::min(208u,band.end_row) || x<16 || x>=232 || destination<0 || destination>=int(width))continue;
                        require(pixels[y*width+destination]==game->display().pixels()[y*256+x],"Composed native sprite differs: "+capture.name+" at "+std::to_string(x)+","+std::to_string(y));++sprite_pixels;
                    }
                }
                const auto phase=static_cast<unsigned>(game->session().scene().phase());
                if(phase>=3 && phase<=5 && !pictured[phase-3] && aspect==AspectRatio::Wide21x9){picture(output/("composed-mode-"+std::to_string(phase)+".ppm"),pixels,width);pictured[phase-3]=true;}
            }
            ++updates;
        }
        std::vector<std::uint8_t> a,b;std::string error;require(game->export_save(a,error) && control->export_save(b,error) && a==b,"Composed capture changed checkpoint bytes");
    }
    require(sprite_pixels>10000 && pictured[0] && pictured[1] && pictured[2],"Insufficient native sprite/mode coverage");
    std::cout<<sprite_pixels<<" native sprite pixels match across "<<updates<<" paired updates; RAM/pixels/PCM/checkpoints unchanged\n";
}
}
int main(int argc,char** argv){try{require(argc==4,"Expected assets/captures/output");std::filesystem::create_directories(argv[3]);isolated();auto image=std::make_shared<const NativeCartridgeImage>(bytes(std::filesystem::path(argv[1])/"prg.bin"),bytes(std::filesystem::path(argv[1])/"chr.bin"));edge_fill(*image);captures(image,argv[2],argv[3]);
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
