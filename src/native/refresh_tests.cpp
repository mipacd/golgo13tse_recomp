#include "refresh_presenter.hpp"
#include "input_menu.hpp"
#include <cmath>
#include <iostream>
#include <stdexcept>
using namespace golgo13::native;
using namespace golgo::host;
namespace {
void require(bool value,const char* why){if(!value)throw std::runtime_error(why);}
void clocks(){
    constexpr double step=10000.0/600988;
    for(double hz:{50.0,59.94,60.0,75.0,120.0,144.0,240.0,360.0}){
        FrameAccumulator clock;unsigned updates=clock.advance(0,step,true),repeats=0,catchups=0;
        const unsigned displays=static_cast<unsigned>(hz*120);
        for(unsigned i=0;i<displays;++i){
            const auto due=clock.advance(1/hz,step,true);
            updates+=due;repeats+=due==0;catchups+=due>1;
            const unsigned expected=1+static_cast<unsigned>(std::floor((i+1)/hz/step+1e-7));
            require(updates==expected && clock.alpha()>=0 && clock.alpha()<=1,"Display refresh changed game cadence");
        }
        if(hz>61)require(repeats,"Fast monitor advanced game every refresh");
        if(hz<60)require(catchups,"Slow monitor lost fixed game updates");
        require(clock.advance(100,step,false)==0 && clock.alpha()==0,"Pause accumulated elapsed game time");
        require(clock.advance(100,step,true)==1,"Resume caught up paused time");
        require(clock.advance(-1,step,true)==1 && clock.advance(1,step,true)==1,"Clock jump/stall did not reset safely");
    }
}
struct Host final : NativeMenuHost {
    bool fail=false,fail_sync=false,sync=false;FrameRate mode=FrameRate::Default;NativeSettings saved;
    bool vsync_available() const override{return true;}
    bool set_vsync(bool value,std::string& error) override{if(fail_sync){error="SYNC FAILURE";return false;}sync=value;return true;}
    bool keyboard_available() const override{return true;}
    bool framerate_available() const override{return true;}
    bool set_framerate(FrameRate value,std::string& error) override{if(fail){error="VSYNC FAILURE";return false;}mode=value;return true;}
    std::string binding_name(InputBinding) const override{return "KEY";}
    bool save_input(const InputProfile&,std::string&) override{return true;}
    bool save_preferences(const NativeSettings& value,std::string&) override{saved=value;return true;}
    void request_quit() override{}
};
void menu(){
    Host host;InputProfile profile;profile.keys[8]={BindingKind::Key,18};NativeInputMenu menu(host,profile);
    PhysicalInput input;input.keys[18]=true;menu.sample(input,0);input={};menu.sample(input,0);
    const auto press=[&](unsigned key){menu.sample(input,key);menu.sample(input,0);};
    press(NavDown);press(NavDown);press(NavAccept);press(NavDown);
    require(menu.view().rows()[1].label=="FRAMERATE" && menu.view().rows()[1].enabled,"Native refresh menu unavailable");
    press(NavAccept);require(host.mode==FrameRate::MatchRefresh && host.saved.framerate==host.mode,"Refresh selection did not apply/persist");
    host.fail=true;press(NavAccept);
    require(menu.view().framerate()==FrameRate::MatchRefresh && host.saved.framerate==host.mode,"Rejected VSync did not roll back");
    host.fail=false;press(NavDown);press(NavDown);
    require(menu.view().rows()[3].label=="VSYNC" && menu.view().rows()[3].enabled,"VSync row unavailable");
    press(NavAccept);require(host.sync && host.saved.vsync && menu.view().vsync_enabled(),"VSync did not apply/persist");
    require(host.mode==FrameRate::MatchRefresh,"VSync changed interpolation mode");
    host.fail_sync=true;press(NavAccept);
    require(host.sync && host.saved.vsync && menu.view().vsync_enabled(),"Failed VSync change lost the active preference");
    host.fail_sync=false;press(NavAccept);require(!host.sync && !host.saved.vsync,"VSync did not switch off independently");
    host.fail=false;auto restored=host.saved;restored.framerate=FrameRate::Default;
    require(menu.restore_preferences(restored) && host.mode==FrameRate::Default,"Refresh settings did not restore");
    restored.framerate=FrameRate::MatchRefresh;
    require(menu.restore_preferences(restored) && host.mode==FrameRate::MatchRefresh && menu.view().framerate()==host.mode,
        "Restored refresh host and menu disagree");
    restored.vsync=true;restored.framerate=FrameRate::Default;
    require(menu.restore_preferences(restored) && host.sync && menu.view().vsync_enabled() && host.mode==FrameRate::Default,
        "Default framerate with VSync did not restore independently");
}
void interpolation(){
    FrameInterpolator images;const std::uint32_t a[]{0xFF000000,0xFFFF0000},b[]{0xFFFFFFFF,0xFF0000FF};
    images.push(a,2,1,1);images.push(b,2,1,1);
    const auto* blend=images.present(b,0.5,true);
    require(blend[0]==0xFF808080 && blend[1]==0xFF800080 && images.blended(),"Temporal blending differs");
    require(images.present(b,0,false)==b,"Default rendering was interpolated");
    images.push(a,2,1,2);require(images.present(a,0.5,true)==a,"Scene cut retained old image");
    images.reset();require(images.present(b,0.5,true)==b,"Pause/load retained image history");
}
struct WindowHost final : NativeMenuHost {
    bool fail=false,partial=false;DisplayMode actual=DisplayMode::Windowed;NativeSettings saved;
    bool keyboard_available() const override{return true;}
    bool window_modes_available() const override{return true;}
    DisplayMode window_mode() const override{return actual;}
    bool set_window_mode(DisplayMode mode,std::string& error) override{if(fail){if(partial)actual=mode;error="MODE FAILURE";return false;}actual=mode;return true;}
    std::string binding_name(InputBinding) const override{return "KEY";}
    bool save_input(const InputProfile&,std::string&) override{return true;}
    bool save_preferences(const NativeSettings& settings,std::string&) override{saved=settings;return true;}
    void request_quit() override{}
};
void window_menu(){
    WindowHost host;InputProfile profile;profile.keys[8]={BindingKind::Key,18};NativeInputMenu menu(host,profile);
    PhysicalInput input;input.keys[18]=true;menu.sample(input,0);input={};menu.sample(input,0);
    const auto press=[&](unsigned key){menu.sample(input,key);menu.sample(input,0);};
    press(NavDown);press(NavDown);press(NavAccept);press(NavAccept);
    require(host.actual==DisplayMode::Borderless && host.saved.window_mode==host.actual && menu.view().display_mode()==host.actual,
        "Window mode menu did not apply/persist");
    host.fail=true;press(NavAccept);
    require(host.actual==DisplayMode::Borderless && host.saved.window_mode==host.actual && menu.view().display_mode()==host.actual,
        "Window mode failure changed selection or saved preference");
    host.partial=true;press(NavAccept);
    require(host.actual==DisplayMode::Fullscreen && menu.view().display_mode()==host.actual && host.saved.window_mode==DisplayMode::Borderless,
        "Partial window failure hid actual mode or overwrote preference");
    host.fail=false;press(NavAccept);require(host.actual==DisplayMode::Windowed,"Partial failure did not recover");
    press(NavAccept);press(NavAccept);require(host.actual==DisplayMode::Fullscreen,"Fullscreen selection failed");
    press(NavAccept);require(host.actual==DisplayMode::Windowed,"Windowed selection failed");
    auto settings=host.saved;settings.window_mode=DisplayMode::Fullscreen;
    require(menu.restore_preferences(settings) && menu.view().display_mode()==host.actual && host.actual==settings.window_mode,
        "Restored window preference disagrees with host");
}
}
int main(){try{clocks();menu();interpolation();window_menu();std::cout<<"50..360 Hz fixed cadence, pause/stalls, interpolation cuts, window/refresh persistence and rollback passed\n";}
catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
