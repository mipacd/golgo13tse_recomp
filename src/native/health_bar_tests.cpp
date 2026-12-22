#include "frame_runtime.hpp"
#include "checkpoint_codec.hpp"
#include "input_menu.hpp"
#include <algorithm>
#include <fstream>
#include <iostream>
#include <stdexcept>

using namespace golgo13::native;
using namespace golgo13::decomp;
namespace {
void require(bool value,const char* message){if(!value)throw std::runtime_error(message);}
std::vector<std::uint8_t> load(const std::string& path){std::ifstream file(path,std::ios::binary);require(bool(file),"Missing assets");return {std::istreambuf_iterator<char>(file),std::istreambuf_iterator<char>()};}
void model() {
    FrameDevices hidden;hidden.configure_health_bar(true);hidden.finish_health_bar(200,2,19);
    require(hidden.health_bar().rectangles().empty(),"Bar appeared over a hidden counter during scene setup");
    HealthBarOverlay bar;
    std::array<std::uint32_t,256*240> pixels{};
    for(unsigned value:{0u,1u,50u,51u,100u,101u,199u,200u,400u,65535u}) {
        bar.begin();bar.complete(static_cast<std::uint16_t>(value),true);pixels.fill(0x12345678);bar.paint(pixels);
        const unsigned hp=value&0x8000 ? 0 : std::min(value,200u),filled=hp*85/200;
        const auto expected=hp>100 ? 0xff32bd54u : hp>50 ? 0xffe9bd32u : 0xffd63b35u;
        for(unsigned y=0;y<240;++y)for(unsigned x=0;x<256;++x) {
            const bool inside=x>=14 && x<99 && y>=19 && y<29;
            require(pixels[y*256+x]==(inside ? (x<14+filled ? expected : 0xff252b30u) : 0x12345678u),"Health color/extent or clipping changed");
        }
    }
    for(unsigned route=0;route<8;++route)for(unsigned phase=0;phase<64;++phase) {
        const bool expected=((route==0 || route==6) && phase>=3 && phase<=5) || (route==2 && phase>=16 && phase<=19) ||
            (route==4 && phase==32) || (route==5 && phase==4);
        require(HealthBarOverlay::gameplay(route,phase)==expected,"HUD shown in non-gameplay context");
    }
    bar.complete(200,false);require(bar.rectangles().empty(),"Hidden bar retained draw commands");
    // Sprite ink must come from the completed band's original health OAM,
    // including its CHR page, row clipping and mask, never bright background.
    std::vector<std::uint8_t> prg(131072),chr(131072);std::fill_n(chr.begin(),8,0xff);
    auto image=std::make_shared<const NativeCartridgeImage>(prg,chr);
    FrameDevices devices;NativeMemoryBus bus(image,devices);NativePpuMemory memory;
    NativePpuRegisterState registers;registers.mask=16;
    std::array<std::uint8_t,256> oam{};for(unsigned i=0;i<64;++i)oam[i*4]=240;
    oam[56*4]=19;oam[56*4+3]=16;
    std::array<std::uint16_t,32> colors{};colors[17]=0x30;
    bar.begin();bar.capture(memory.read_view(bus),registers,oam,colors,0,24);
    bar.capture(memory.read_view(bus),registers,oam,colors,24,240);bar.complete(200,true);bar.paint(pixels);
    require(pixels[20*256+16]==0xffffffff && pixels[19*256+15]==0xff000000 &&
        pixels[27*256+23]==0xffffffff,"Original glyph or outline missing across bands");
    colors[17]=0;
    bar.begin();bar.capture(memory.read_view(bus),registers,oam,colors,0,240);bar.complete(200,true);bar.paint(pixels);
    require(pixels[20*256+16]==0xffffffff,"Gray pan/zoom counter ink disappeared behind bar");
    bar.begin();registers.mask=0;bar.capture(memory.read_view(bus),registers,oam,colors,0,240);bar.complete(200,true);bar.paint(pixels);
    require(pixels[20*256+16]==0xff32bd54,"Masked sprite leaked into bar");
}
struct Host final : NativeMenuHost {
    bool enabled=false,fail=false;unsigned saves=0;NativeSettings saved;
    bool keyboard_available() const override{return true;}
    std::string binding_name(InputBinding) const override{return "KEY";}
    bool save_input(const InputProfile&,std::string&) override{return true;}
    bool save_preferences(const NativeSettings& value,std::string&) override{saved=value;++saves;return true;}
    bool health_bar_available() const override{return true;}
    bool set_health_bar(bool value,std::string& error) override{if(fail){error="TEST FAILURE";return false;}enabled=value;return true;}
    void request_quit() override{}
};
void runtime(const std::string& assets) {
    auto image=std::make_shared<const NativeCartridgeImage>(load(assets+"/prg.bin"),load(assets+"/chr.bin"));
    auto base=std::make_unique<FrameRuntime>(image),enhanced=std::make_unique<FrameRuntime>(image);
    TileFrame tiles;enhanced->set_tile_output(&tiles,false);
    base->reset();enhanced->reset();enhanced->configure_health_bar(true);
    unsigned visible=0,ink=0;
    for(unsigned i=0;i<3000;++i) {
        const auto& ram=base->memory().cpu_ram;
        const std::uint8_t input=ram[0xFB]==5 ? ((i&7)==0 ? 8 : 0) :
            ram[0xFB]==3 ? ((i&7)==0 ? ((ram[0x418]&15)==3 ? 2 : 1) : 0) : 0x81;
        const auto a=base->update(input),b=enhanced->update(input);
        require(a.status==NativeStepStatus::Advanced && b.status==a.status,"Native HUD route stopped");
        require(base->display().pcm()==enhanced->display().pcm(),"Health bar changed PCM");
        if(!enhanced->display().health_bar().rectangles().empty()) {
            ++visible;for(const auto& rect:enhanced->display().health_bar().rectangles())if(rect.color==0xffffffff)++ink;
        }
        if(i%97==0 || i==2999) {
            std::vector<std::uint8_t> first,second;std::string error;
            require(base->export_save(first,error) && enhanced->export_save(second,error) && first==second,"Health bar changed serialized gameplay/device state");
        }
    }
    require(visible>100 && ink>100,"Connected ground HUD did not show original counter ink");
    const auto state=enhanced->checkpoint();require(bool(state),"Missing HUD checkpoint");
    require(enhanced->restore(*state) && enhanced->health_bar_enabled() && enhanced->display().health_bar().rectangles().empty(),"Restore retained stale overlay or lost preference");
    enhanced->update(0);require(!enhanced->display().health_bar().rectangles().empty(),"Restore did not rebuild overlay");
    enhanced->configure_health_bar(false);require(enhanced->display().health_bar().rectangles().empty(),"Disable did not hide overlay");
    enhanced->reset();require(!enhanced->health_bar_enabled(),"Reset changed disabled preference");
    std::cout<<"Connected native HUD: "<<visible<<" visible frames, "<<ink<<" white runs; gameplay/PCM/checkpoints unchanged\n";
}
void menu() {
    Host host;InputProfile profile;profile.keys[8]={BindingKind::Key,18};NativeInputMenu menu(host,profile);
    PhysicalInput input;input.keys[18]=true;menu.sample(input,0);input={};menu.sample(input,0);
    const auto press=[&](unsigned control){menu.sample(input,control);menu.sample(input,0);};
    for(unsigned i=0;i<8;++i)press(NavDown);press(NavAccept);
    for(unsigned i=0;i<5;++i)press(NavDown);
    require(menu.view().rows()[5].label=="HEALTH BAR" && menu.view().rows()[5].enabled,"Native bar menu unavailable");
    press(NavAccept);require(host.enabled && menu.view().health_bar_enabled() && host.saves==1 && host.saved.health_bar,"Native bar toggle/persistence failed");
    host.fail=true;press(NavAccept);require(host.enabled && menu.view().health_bar_enabled() && host.saved.health_bar,"Rejected toggle changed preference");
    host.fail=false;press(NavAccept);require(!host.enabled && !menu.view().health_bar_enabled() && !host.saved.health_bar,"Bar did not turn Off");
    auto settings=host.saved;settings.health_bar=true;
    require(menu.restore_preferences(settings) && host.enabled && menu.view().health_bar_enabled(),"Stored bar preference did not apply");
}
}
int main(int argc,char** argv){try{require(argc==2,"Expected assets");model();menu();runtime(argv[1]);}
catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
