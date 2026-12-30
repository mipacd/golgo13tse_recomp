#include "frame_runtime.hpp"
#include "display_palette.hpp"
#include "test_route_input.hpp"
#include "tile_test_renderer.hpp"
#include <filesystem>
#include <fstream>
#include <iostream>
using namespace golgo13::native;
using namespace golgo13::decomp;
namespace {
void require(bool value,const char* reason){if(!value)throw std::runtime_error(reason);}
std::vector<std::uint8_t> bytes(const std::filesystem::path& path){
    std::ifstream file(path,std::ios::binary);require(bool(file),"Missing death/retry assets");
    return {std::istreambuf_iterator<char>(file),std::istreambuf_iterator<char>()};
}
void save(const std::filesystem::path& path,FrameRuntime& game){
    std::vector<std::uint8_t> data;std::string error;require(game.export_save(data,error),"Cannot retain retry checkpoint");
    std::ofstream file(path,std::ios::binary);file.write(reinterpret_cast<const char*>(data.data()),data.size());require(bool(file),"Cannot write retry checkpoint");
}
void image(const std::filesystem::path& path,const FrameDevices& display){
    std::ofstream file(path,std::ios::binary);file<<"P6\n256 240\n255\n";
    for(auto pixel:display.pixels()){
        const auto color=display_palette[pixel&511];const char rgb[]{char(color>>16),char(color>>8),char(color)};file.write(rgb,3);
    }
    require(bool(file),"Cannot write retry picture");
}
std::array<std::uint16_t,256*240> static_picture(const std::shared_ptr<const NativeCartridgeImage>& assets,
    const FrameCheckpoint& state,std::uint8_t chr,std::optional<std::uint8_t> control={}){
    auto display=std::make_unique<FrameDevices>();NativeMemoryBus bus(assets,*display);
    auto memory=state.memory;memory.mapper.chr_one=chr;
    auto devices=state.devices;if(control)devices.registers.control=*control;
    require(bus.restore(memory) && display->restore(devices),"Cannot stage independent bank picture");
    display->begin_frame();display->finish_frame(bus);return display->pixels();
}
void title_picture(const std::shared_ptr<const NativeCartridgeImage>& assets,FrameRuntime& game,const TileFrame& tiles){
    const auto state=*game.checkpoint();
    require(state.session.scene.opening.opening_oam[0]==0x8a && state.memory.mapper.chr_one==13,
        "Unexpected original title marker/font bank");
    const auto picture=static_picture(assets,state,14),font=static_picture(assets,state,13);
    unsigned different_above=0,different_below=0;
    for(unsigned y=0;y<240;++y)for(unsigned x=0;x<256;++x){
        const auto at=y*256+x;
        require(game.display().pixels()[at]==(y<162 ? picture[at] : font[at]),"Title artwork/font raster boundary differs");
        if(picture[at]!=font[at]){if(y<162)++different_above;else ++different_below;}
    }
    require(different_above>1000 && different_below>1000,"Title-bank negative control is ineffective");
    test::verify_tiles(tiles,assets->character_data(),game.display().pixels());
}
void pause_picture(const std::shared_ptr<const NativeCartridgeImage>& assets,FrameRuntime& game,const TileFrame& tiles){
    const auto state=*game.checkpoint();
    require(state.memory.cpu_ram[0x200]==0x3e && state.memory.mapper.chr_one==13,"Unexpected original pause marker/font bank");
    const auto sky=static_picture(assets,state,3,0x10),portrait=static_picture(assets,state,14,0x10),font=static_picture(assets,state,13);
    unsigned different_top=0,different_middle=0;
    for(unsigned y=0;y<240;++y)for(unsigned x=0;x<256;++x){
        const auto at=y*256+x;const auto expected=y<64 ? sky[at] : y<168 ? portrait[at] : font[at];
        require(game.display().pixels()[at]==expected,"Pause sky/portrait/font bands differ");
        if(y<63 && sky[at]!=font[at])++different_top;
        if(y>=63 && y<166 && portrait[at]!=font[at])++different_middle;
    }
    require(different_top>1000 && different_middle>1000,"Pause-bank negative controls are ineffective");
    test::verify_tiles(tiles,assets->character_data(),game.display().pixels());
}
}
int main(int argc,char** argv){try{
    require(argc==3,"Expected assets/output");const std::filesystem::path root=argv[1],output=argv[2];
    std::filesystem::create_directories(output);
    const auto assets=std::make_shared<const NativeCartridgeImage>(bytes(root/"prg.bin"),bytes(root/"chr.bin"));
    // These are BIT $2002 / BVS / BIT $2002 / BVC, testing bit six.
    for(const unsigned offset:{0x02eeu,0x05dfu,0x0473u}){
        const auto& prg=assets->program_data();const auto at=5*16384+offset;
        const std::array<std::uint8_t,10> expected{0x2c,2,0x20,0x70,0xfb,0x2c,2,0x20,0x50,0xfb};
        require(std::equal(expected.begin(),expected.end(),prg.begin()+at),"Opening wait provenance differs");
    }
    const std::array<std::uint8_t,10> pause_wait{0x2c,2,0x20,0x70,0xfb,0x2c,2,0x20,0x50,0xfb};
    require(std::equal(pause_wait.begin(),pause_wait.end(),assets->program_data().begin()+16384+0x83),"Pause wait provenance differs");
    require(PauseDisplayLayout::sky_end(62)==64 && PauseDisplayLayout::portrait_end(62)==168,"Pause raster settling rows differ");
    require(SpriteRasterLayout::after_sprite_delay(138,9,14)==162 && SpriteRasterLayout::after_sprite_delay(255,34)==240,
        "Opening display split overflowed");
    // The title marker's only opaque row is row 6 of its lower 8x8 tile.
    // Check the ROM data independently of the native band's row calculation.
    for(unsigned row=0;row<16;++row){
        const auto at=15*4096+(0xf6+row/8)*16+row%8;
        const auto opaque=assets->character_data()[at]|assets->character_data()[at+8];
        require(opaque==(row==14 ? 255 : 0),"Title sprite-zero marker provenance differs");
    }
    auto game=std::make_unique<FrameRuntime>(assets),replay=std::make_unique<FrameRuntime>(assets);TileFrame tiles;
    game->set_tile_output(&tiles,false);game->reset();std::string error;require(game->start_act(0,error),"Cannot start original Act 1");
    bool ground=false;
    for(unsigned tick=0;tick<4096;++tick){
        require(game->update(test::campaign_input(game->session().scene(),tick)).status==NativeStepStatus::Advanced,"Native entry stopped");
        if(game->session().scene().opening().state().prg_bank_shadow==0 && game->session().scene().phase()==GameplayPhase::RoomCode0){ground=true;break;}
    }
    require(ground,"Ground gameplay not reached");
    bool death=false,title=false,replaying=false;unsigned replayed=0,elapsed=0;
    for(;elapsed<55000;++elapsed){
        require(game->update(0).status==NativeStepStatus::Advanced,"Native death continuation stopped");
        if(replaying){
            require(replay->update(0).status==NativeStepStatus::Advanced && game->memory().cpu_ram==replay->memory().cpu_ram &&
                game->display().pixels()==replay->display().pixels() && game->display().pcm()==replay->display().pcm(),"Death continuation diverged");++replayed;
        }
        const auto& scene=game->session().scene();
        if(!death && scene.vitals().state().health==0){
            death=true;game->set_tile_output(&tiles,true);
            save(output/"before-death.g13s",*game);
        }
        if(death && !replaying){
            // Wait until the first retained-pixel update has completed.
            if(scene.vitals().state().fade_step>=2){
                std::vector<std::uint8_t> data;require(game->export_save(data,error) && replay->import_save(data,error),"Death save failed");replaying=true;
            }
        }
        if(scene.opening().state().prg_bank_shadow==5 && scene.opening().state().frame_index==0x28){
            title=true;title_picture(assets,*game,tiles);save(output/"death-title.g13s",*game);image(output/"death-title.ppm",game->display());break;
        }
    }
    require(death && title && replayed>400,"Original health depletion/death/title route was not completed");
    bool retried=false;
    for(unsigned tick=0;tick<4096;++tick){
        const auto input=static_cast<std::uint8_t>((tick&7)==0 ? 8 : 0);
        require(game->update(input).status==NativeStepStatus::Advanced && replay->update(input).status==NativeStepStatus::Advanced &&
            game->memory().cpu_ram==replay->memory().cpu_ram && game->display().pixels()==replay->display().pixels() &&
            game->display().pcm()==replay->display().pcm(),"Start/retry continuation diverged");++replayed;
        const auto& scene=game->session().scene();
        if(scene.opening().state().prg_bank_shadow==0 && scene.phase()==GameplayPhase::RoomCode0 && scene.rooms().state().active_room==1){
            retried=true;save(output/"retried.g13s",*game);image(output/"retried.ppm",game->display());break;
        }
    }
    require(retried && game->session().scene().vitals().state().health==200,"Original checkpoint retry not reached");
    std::vector<std::uint8_t> a,b;require(game->export_save(a,error) && replay->export_save(b,error) && a==b,"Retry final save differs");
    const auto step=[&](std::uint8_t input){
        require(game->update(input).status==NativeStepStatus::Advanced && replay->update(input).status==NativeStepStatus::Advanced &&
            game->memory().cpu_ram==replay->memory().cpu_ram && game->display().pixels()==replay->display().pixels() &&
            game->display().pcm()==replay->display().pcm(),"Pause/restore/resume continuation diverged");++replayed;
    };
    // Holding Start through a retried scene enters the original pause mode.
    for(unsigned tick=0;tick<40;++tick)step(8);
    for(unsigned tick=0;tick<64;++tick)step(0);
    require(game->session().scene().opening().state().prg_bank_shadow==1 && game->session().scene().pause().state().frame_index==2,
        "Held Start did not reach original pause");
    pause_picture(assets,*game,tiles);save(output/"paused.g13s",*game);image(output/"paused.ppm",game->display());
    require(game->export_save(a,error) && replay->import_save(a,error),"Paused portable save did not restore");
    const auto paused_health=game->session().scene().vitals().state().health;
    for(unsigned tick=0;tick<256;++tick)step(0);
    require(game->session().scene().vitals().state().health==paused_health,"Original pause depleted health");
    step(8);
    bool resumed=false;
    for(unsigned tick=0;tick<256;++tick){
        step(0);
        if(game->session().scene().opening().state().prg_bank_shadow==0 && game->session().scene().phase()==GameplayPhase::RoomCode0)resumed=true;
    }
    require(resumed,"Start did not resume original gameplay");
    require(game->export_save(a,error) && replay->export_save(b,error) && a==b,"Pause resume final saves differ");
    save(output/"pause-resumed.g13s",*game);image(output/"pause-resumed.ppm",game->display());
    std::cout<<elapsed+1<<" idle native updates reach death/title without health edits; "<<replayed<<" exact replay updates complete Start/checkpoint retry, original pause, paused save/load and resume\n";
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
