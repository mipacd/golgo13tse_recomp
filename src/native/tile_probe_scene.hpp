#pragma once
// Diagnostic scene only; no commercial assets, CPU execution or game state.
// Both the desktop reference and the optional KOS probe use this exact input.
#include "frame_runtime.hpp"
#include <stdexcept>
#include <utility>

namespace golgo13::native::test {
inline std::shared_ptr<const decomp::NativeCartridgeImage> tile_probe_assets() {
    std::vector<std::uint8_t> program(131072),characters(131072);
    for(unsigned tile=0;tile<8192;++tile)for(unsigned y=0;y<8;++y)for(unsigned x=0;x<8;++x) {
        unsigned color=1;
        switch(tile%8) {
        case 0:color=1+((tile/8)%3);break; // Adjacent flat tiles expose edge bleed.
        case 1:color=1+x%3;break;
        case 2:color=1+y%3;break;
        case 3:color=1+(x+y)%3;break;
        case 4:color=((x+y)&1) ? 0 : 3;break;
        case 5:color=x==0 || x==7 || y==0 || y==7 ? 2 : 1;break;
        case 6:color=(x<4) ? 3 : 0;break;
        case 7:color=x==y ? 1 : 2;break;
        }
        characters[tile*16+y]|=(color&1)<<(7-x);
        characters[tile*16+y+8]|=((color>>1)&1)<<(7-x);
    }
    return std::make_shared<const decomp::NativeCartridgeImage>(std::move(program),std::move(characters));
}
inline void tile_probe_scene(FrameDevices& display,TileFrame& tiles,
    std::shared_ptr<const decomp::NativeCartridgeImage> image,bool retain_pixels) {
    decomp::NativeMemoryBus bus(std::move(image),display);
    decomp::NativePpuMemoryState video;
    for(unsigned table=0;table<2;++table) {
        for(unsigned y=0;y<30;++y)for(unsigned x=0;x<32;++x)
            video.nametables[table*1024+y*32+x]=static_cast<std::uint8_t>(x+3*y+table*73);
        for(unsigned i=960;i<1024;++i)video.nametables[table*1024+i]=0xe4;
    }
    constexpr std::uint8_t colors[]{0x16,0x2a,0x22};
    for(unsigned group=0;group<8;++group)for(unsigned c=0;c<4;++c)
        video.palette[group*4+c]=c ? colors[(c-1+group)%3] : 0x0f;
    for(unsigned i=0;i<64;++i)video.oam[i*4]=240;
    for(unsigned band=0;band<4;++band)for(unsigned i=0;i<8;++i) {
        const unsigned slot=band*8+i;
        video.oam[slot*4]=static_cast<std::uint8_t>(band*60+11+(i/4)*20);
        video.oam[slot*4+1]=static_cast<std::uint8_t>(1+i*17);
        video.oam[slot*4+2]=static_cast<std::uint8_t>((i&3)*64+(i&3));
        video.oam[slot*4+3]=static_cast<std::uint8_t>(9+i*29);
    }
    decomp::NativePpuRegisterState registers;registers.mask=0x1e;
    display.set_tile_output(&tiles,retain_pixels);
    if(!display.restore_video(video,registers))throw std::runtime_error("Invalid probe video");
    display.begin_frame();
    constexpr unsigned offsets[]{0,1,3,7};
    for(unsigned band=0;band<4;++band) {
        auto memory=bus.snapshot();memory.mapper.control=0x1e;
        memory.mapper.chr_zero=static_cast<std::uint8_t>(band*10);
        memory.mapper.chr_one=static_cast<std::uint8_t>(band*10+1);
        if(!bus.restore(memory))throw std::runtime_error("Invalid probe mapper");
        bus.read(0x2002);bus.write(0x2000,static_cast<std::uint8_t>((band&1) ? 0x28 : 0x10));
        bus.write(0x2005,static_cast<std::uint8_t>(offsets[band]));
        bus.write(0x2005,static_cast<std::uint8_t>(offsets[3-band]));
        display.present_background_band(bus,{band*60,(band+1)*60,decomp::BackgroundSource::Scroll});
    }
    display.finish_frame(bus);
}
} // namespace golgo13::native::test
