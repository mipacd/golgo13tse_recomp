#include "input_profile.hpp"
#include "input_menu.hpp"
#include <iostream>
#include <sstream>
#include <stdexcept>
using namespace golgo13::native;
namespace {
void require(bool b,const char* why){if(!b)throw std::runtime_error(why);}
InputProfile profile() {
    InputProfile p;
    for(unsigned i=0;i<input_action_count;++i) {
        p.keys[i]={BindingKind::Key,static_cast<std::uint16_t>(10+i)};
        p.controller[i]={BindingKind::Button,static_cast<std::uint16_t>(i)};
    }
    return p;
}
void checks() {
    const auto defaults=profile();InputMapper map(defaults);PhysicalInput physical;
    for(unsigned action=0;action<8;++action) {
        physical={};map.sample(physical);physical.keys[10+action]=true;
        const auto input=map.sample(physical);
        require(input.pressed==(1u<<action) && map.game_buttons(input,false)==(1u<<action),
            "native NES input bit order incorrect");
        require(map.sample(physical).pressed==0,"held input repeated an edge");
    }
    auto p=defaults;p.devices=InputDevices::Controller;require(map.replace(p),"valid profile rejected");
    physical={};map.sample(physical);physical.keys[10]=true;physical.keys[19]=true;physical.keys[18]=true;
    auto input=map.sample(physical);
    require(input.held==(1u<<8) && input.hit(InputAction::Menu),"input-source preference blocks host settings or admits keyboard autofire");
    p.devices=InputDevices::Keyboard;require(map.replace(p),"keyboard profile rejected");
    physical={};map.sample(physical);physical.connected=true;physical.buttons[0]=true;
    require(map.game_buttons(map.sample(physical),false)==0,"disabled controller reached game");
    map.replace(defaults);physical={};map.sample(physical);
    physical.keys[19]=true;input=map.sample(physical);
    for(unsigned i=0;i<18;++i)require(map.game_buttons(input,false)==(i%6<3 ? 1 : 0),"native autofire pulses wrong bit/cadence");
    require(map.game_buttons(input,true)==0 && map.game_buttons(input,false)==1,"autofire did not reset at pause");
    physical.focused=false;require(map.sample(physical).held==0,"unfocused input reached game");
    physical={};physical.connected=true;physical.buttons[6]=true;
    map.begin_capture(InputAction::A,true);
    require(map.poll_capture(physical)==CaptureResult::Waiting,"capture retained accepting button");
    physical.buttons[6]=false;map.poll_capture(physical);physical.axes[2]=-20000;
    require(map.poll_capture(physical)==CaptureResult::Captured,"axis capture failed");
    require(map.profile().controller[0]==InputBinding{BindingKind::AxisNegative,2},"axis sign/id lost");
    require(map.sample(physical).held==0,"new binding leaked into gameplay");
    physical.axes[2]=0;map.sample(physical);physical.axes[2]=-20000;
    require(map.game_buttons(map.sample(physical),false)==1,"new axis binding not effective");
    physical.connected=false;require(map.sample(physical).held==0,"disconnected controller remains held");
    const auto before=map.profile().keys[0];map.begin_capture(InputAction::A,false);
    require(map.poll_capture(physical,true)==CaptureResult::Cancelled && map.profile().keys[0]==before,"cancel changed binding");
    map.begin_capture(InputAction::Autofire,false);map.poll_capture(physical);
    require(map.poll_capture(physical,false,true)==CaptureResult::Cleared &&
        map.profile().keys[9].kind==BindingKind::None,"optional autofire cannot be unbound");
    std::stringstream encoded;require(write_input_profile(encoded,"SDL2",map.profile()),"profile write failed");
    const auto text=encoded.str();InputProfile restored;std::string error;
    require(read_input_profile(encoded,"SDL2",restored,error) && restored.keys==map.profile().keys &&
        restored.controller==map.profile().controller,"profile roundtrip changed controls");
    for(const auto& broken:{text.substr(0,text.size()-5),text+"junk",std::string("GOLGO_NATIVE_INPUT 2 SDL2\n")}) {
        std::stringstream stream(broken);auto untouched=defaults;
        require(!read_input_profile(stream,"SDL2",untouched,error) && untouched.keys==defaults.keys,
            "invalid profile partially replaced controls");
    }
    std::stringstream foreign(text);require(!read_input_profile(foreign,"DREAMCAST",restored,error),"foreign platform profile admitted");
    p=defaults;p.controller[0]={BindingKind::Key,10};
    require(!map.replace(p),"keyboard code admitted as controller mapping");
    p=defaults;p.keys[0]={BindingKind::Key,512};require(!map.replace(p),"out-of-range key admitted");
    p=defaults;p.controller[0]={BindingKind::AxisPositive,16};require(!map.replace(p),"out-of-range axis admitted");
    // Duplicate/missing rows must not be interpreted as unbound defaults.
    auto duplicate=text;const auto at=duplicate.find("key 1 ");duplicate.replace(at,6,"key 0 ");
    std::stringstream bad(duplicate);require(!read_input_profile(bad,"SDL2",restored,error),"duplicate action admitted");
    p=defaults;p.controller[8]={};InputMapper last_menu(p);last_menu.begin_capture(InputAction::Menu,false);
    require(last_menu.poll_capture({},false,true)==CaptureResult::Rejected &&
        last_menu.profile().keys[8]==defaults.keys[8],"last menu binding could be cleared");
}
struct Host : NativeMenuHost {
    unsigned saves=0;bool quit=false,fail=false;
    bool keyboard_available() const override {return true;}
    std::string binding_name(InputBinding b) const override {return b.kind==BindingKind::None ? "UNBOUND" : "CONTROL "+std::to_string(b.code);}
    bool save_input(const InputProfile&,std::string& error) override {++saves;if(fail)error="READ ONLY";return !fail;}
    void request_quit() override {quit=true;}
};
struct DisplayHost final : Host {
    unsigned count=2;golgo::host::DisplayMode mode=golgo::host::DisplayMode::Windowed;
    bool window_modes_available() const override {return true;}
    unsigned display_modes() const override {return count;}
    std::string display_setting_name() const override {return "VIDEO OUTPUT";}
    std::string display_label(golgo::host::DisplayMode value) const override {return "OUTPUT "+std::to_string(static_cast<unsigned>(value));}
    golgo::host::DisplayMode window_mode() const override {return mode;}
    golgo::host::MazeRenderResolution maze_resolution_value() const override {
        return mode==golgo::host::DisplayMode::Fullscreen ? golgo::host::MazeRenderResolution::High720 : golgo::host::MazeRenderResolution::Standard480;
    }
    bool set_window_mode(golgo::host::DisplayMode value,std::string& error) override {
        if(fail || static_cast<unsigned>(value)>=count){error="UNAVAILABLE OUTPUT";return false;}
        mode=value;return true;
    }
    bool save_preferences(const NativeSettings&,std::string&) override {++saves;return true;}
};
void display_checks(){
    for(unsigned count:{2u,3u}){
        DisplayHost host;host.count=count;NativeInputMenu menu(host,profile());PhysicalInput physical;
        physical.keys[18]=true;menu.sample(physical,0);physical={};menu.sample(physical,0);
        const auto press=[&](unsigned key){menu.sample(physical,key);menu.sample(physical,0);};
        press(NavDown);press(NavDown);press(NavAccept);
        require(menu.view().rows()[0].label=="VIDEO OUTPUT" && menu.view().rows()[0].value=="OUTPUT 0","host output labels not delegated");
        for(unsigned n=1;n<=count*2;++n){press(NavRight);require(static_cast<unsigned>(host.mode)==n%count,"output cycle includes unsupported mode");
            require(menu.view().maze_render_resolution()==host.maze_resolution_value(),"maze output resolution label stale after display change");}
        press(NavLeft);require(static_cast<unsigned>(host.mode)==count-1,"reverse output cycle wrong");
        const auto before=host.mode;host.fail=true;press(NavRight);
        require(host.mode==before && menu.view().display_mode()==before,"failed output change did not retain actual mode");
    }
}
void menu_checks() {
    Host host;NativeInputMenu menu(host,profile());PhysicalInput physical;
    physical.keys[18]=true;menu.sample(physical,0);physical={};menu.sample(physical,0);
    require(menu.view().open(),"mapped menu button did not open native menu");
    require(!menu.view().rows()[1].enabled && !menu.view().rows()[6].enabled,"unported services are exposed as working");
    require(!menu.view().rows()[2].enabled && !menu.view().rows()[3].enabled &&
        !menu.view().rows()[5].enabled && !menu.view().rows()[8].enabled,"empty native feature groups can still be opened");
    const auto press=[&](unsigned key){menu.sample(physical,key);menu.sample(physical,0);};
    for(unsigned i=0;i<4;++i)press(NavDown);press(NavAccept);press(NavDown);press(NavAccept);press(NavAccept);
    require(menu.view().rows().size()==11 && !menu.view().rows()[10].enabled,"port-one mappings or map capability incorrect");
    press(NavAccept);require(menu.view().capturing_mapping(),"mapping capture not entered");
    physical.keys[42]=true;menu.sample(physical,0);physical={};menu.sample(physical,0);
    require(!menu.view().capturing_mapping() && menu.profile().keys[0]==InputBinding{BindingKind::Key,42} && host.saves==1,
        "native menu mapping was not saved");
    press(NavBack);press(NavBack);press(NavBack);press(NavAccept);
    require(!menu.view().open(),"resume did not close menu");
    physical.keys[42]=true;const auto input=menu.sample(physical,0);
    require(menu.game_buttons(input)==1,"native remapping did not reach port one");
    physical={};physical.connected=true;menu.sample(physical,0);physical.connected=false;menu.sample(physical,0);
    require(menu.view().open() && menu.game_buttons(input)==0,"disconnect did not pause native game input");
    std::array<std::uint32_t,256*240> pixels{};draw_native_menu(pixels,menu.view());
    require(pixels[0]==0xFF101A27 && std::any_of(pixels.begin(),pixels.end(),[](auto p){return p==0xFF88E6DD;}),
        "native menu surface has no readable title");
}
}
int main(){try{checks();menu_checks();display_checks();std::cout<<"Native input mapping, capture, autofire, profile and menu checks passed\n";}
    catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
