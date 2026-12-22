#include "tile_probe_scene.hpp"
#include "tile_test_renderer.hpp"
#include "display_palette.hpp"
#include <fstream>
#include <iostream>
int main(int argc,char** argv) {
    try {
        if(argc!=2)throw std::runtime_error("Expected reference PPM path");
        auto image=golgo13::native::test::tile_probe_assets();
        golgo13::native::FrameDevices display;golgo13::native::TileFrame frame;
        golgo13::native::test::tile_probe_scene(display,frame,image,true);
        golgo13::native::test::verify_tiles(frame,image->character_data(),display.pixels());
        std::ofstream output(argv[1],std::ios::binary);output<<"P6\n256 240\n255\n";
        for(auto index:display.pixels()) {
            const auto color=golgo13::native::display_palette[index];
            const char rgb[]{char(color>>16),char(color>>8),char(color)};output.write(rgb,3);
        }
        if(!output)throw std::runtime_error("Cannot write reference PPM");
        std::cout<<"Synthetic GPU sampling reference: four bands, CHR pages, clipped tiles and flipped sprites\n";
    }catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
}
