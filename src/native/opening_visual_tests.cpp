#include "frame_runtime.hpp"
#include "display_palette.hpp"
#include "tile_test_renderer.hpp"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
using namespace golgo13::native;
using namespace golgo13::decomp;
namespace {
void require(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
std::vector<std::uint8_t> read(const std::filesystem::path& path){
    std::ifstream f(path,std::ios::binary);require(bool(f),"Missing opening assets");
    return {std::istreambuf_iterator<char>(f),std::istreambuf_iterator<char>()};
}
void picture(const std::filesystem::path& path,const FrameDevices& display){
    std::ofstream f(path,std::ios::binary);f<<"P6\n256 240\n255\n";
    for(auto pixel:display.pixels()){
        const auto c=display_palette[pixel&511];const char rgb[]{char(c>>16),char(c>>8),char(c)};f.write(rgb,3);
    }
    require(bool(f),"Cannot write opening picture");
}
void palette_checks(){
    const auto blue=display_palette[0x0c],sky=display_palette[0x21],red=display_palette[7];
    require((blue&255)>((blue>>8)&255)+10 && ((blue>>8)&255)>((blue>>16)&255),
        "Helicopter color $0C must be blue-teal, not green");
    require((sky&255)>((sky>>8)&255) && ((sky>>8)&255)>((sky>>16)&255),"Sky hue is not blue");
    require(((red>>16)&255)>((red>>8)&255)*3 && ((red>>8)&255)>(red&255),"Brick hue is not red");
    for(unsigned emphasis=0;emphasis<8;++emphasis){
        require(display_palette[(emphasis<<6)|0x0f]==0xff000000,"Emphasis made black visible");
        for(unsigned i=0;i<64;++i)require((display_palette[(emphasis<<6)|i]>>24)==255,"Nonopaque display color");
    }
    for(unsigned i:{0u,16u,32u,48u}){
        const auto c=display_palette[i];require((c&255)==((c>>8)&255) && (c&255)==((c>>16)&255),"Neutral gray acquired a tint");
    }
}
void opening_checks(const std::filesystem::path& root,const std::filesystem::path& output){
    const auto assets=std::make_shared<const NativeCartridgeImage>(read(root/"prg.bin"),read(root/"chr.bin"));
    auto game=std::make_unique<FrameRuntime>(assets);TileFrame tiles;game->set_tile_output(&tiles,true);game->reset();
    std::filesystem::create_directories(output);
    for(unsigned tick=0;tick<6000;++tick){
        require(game->update(0).status==NativeStepStatus::Advanced,"Opening did not advance");
        if(tick==999){
            require(game->memory().cpu_ram[0x151]==0x0c,"Intro ROM palette index changed");
            unsigned blue_pixels=0;
            for(unsigned y=79;y<105;++y)for(unsigned x=33;x<90;++x)
                blue_pixels+=game->display().pixels()[y*256+x]==0x0c;
            require(blue_pixels>100,"Helicopter no longer uses its original blue-teal color");
            test::verify_tiles(tiles,assets->character_data(),game->display().pixels());
            picture(output/"helicopter.ppm",game->display());
        }
    }
    const auto state=*game->checkpoint();
    require(state.session.scene.opening.opening_oam[0]==0x8a && (state.devices.registers.control&32),"Title marker mode differs");
    const auto render=[&](std::uint8_t bank){
        FrameDevices display;NativeMemoryBus bus(assets,display);auto memory=state.memory;memory.mapper.chr_one=bank;
        require(bus.restore(memory) && display.restore(state.devices),"Cannot render title control image");
        display.begin_frame();display.finish_frame(bus);return display.pixels();
    };
    const auto portrait=render(14),font=render(13);unsigned repaired=0;
    for(unsigned y=0;y<240;++y)for(unsigned x=0;x<256;++x){
        const auto at=y*256+x;
        require(game->display().pixels()[at]==(y<162 ? portrait[at] : font[at]),"Power-on title portrait/text split differs");
        if(y>=148 && y<162 && portrait[at]!=font[at])++repaired;
    }
    require(repaired>100,"Title lower-face negative control is ineffective");
    test::verify_tiles(tiles,assets->character_data(),game->display().pixels());
    picture(output/"title.ppm",game->display());
    std::cout<<"Power-on helicopter palette, title lower portrait, text and GPU tile commands passed; repaired pixels="<<repaired<<'\n';
}
}
int main(int argc,char** argv){try{
    palette_checks();
    if(argc==3)opening_checks(argv[1],argv[2]);else require(argc==1,"Expected assets/output or no arguments");
    std::cout<<"NTSC display hue, gray, black and emphasis checks passed\n";
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
