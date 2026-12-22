#define SDL_MAIN_HANDLED
#include "sdl_presenter.hpp"
#include "settings_profile.hpp"
#include <SDL.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
using namespace golgo13::native;
using golgo::host::DisplayMode;
namespace {
void require(bool value,const char* why){if(!value)throw std::runtime_error(std::string(why)+": "+SDL_GetError());}
std::vector<std::uint8_t> load(const std::string& path){std::ifstream file(path,std::ios::binary);require(bool(file),"Missing assets");return {std::istreambuf_iterator<char>(file),std::istreambuf_iterator<char>()};}
SDL_Window* window(){for(unsigned id=1;id<4096;++id)if(auto* found=SDL_GetWindowFromID(id))return found;throw std::runtime_error("Missing window");}
DisplayMode mode(){const auto flags=SDL_GetWindowFlags(window());return (flags&SDL_WINDOW_FULLSCREEN_DESKTOP)==SDL_WINDOW_FULLSCREEN_DESKTOP ? DisplayMode::Borderless : flags&SDL_WINDOW_FULLSCREEN ? DisplayMode::Fullscreen : DisplayMode::Windowed;}
#if SDL_VERSION_ATLEAST(2,24,0)
struct Pad {
    int index=-1;SDL_Joystick* joystick=nullptr;
    Pad(){
        SDL_VirtualJoystickDesc d{};d.version=SDL_VIRTUAL_JOYSTICK_DESC_VERSION;d.type=SDL_JOYSTICK_TYPE_GAMECONTROLLER;
        d.naxes=SDL_CONTROLLER_AXIS_MAX;d.nbuttons=SDL_CONTROLLER_BUTTON_MAX;d.name="Golgo native display test";
        d.vendor_id=0x13;d.product_id=0x13;d.button_mask=(1u<<d.nbuttons)-1;d.axis_mask=(1u<<d.naxes)-1;
        index=SDL_JoystickAttachVirtualEx(&d);require(index>=0,"Virtual pad attach failed");joystick=SDL_JoystickOpen(index);
        require(joystick && SDL_IsGameController(index),"Virtual pad open failed");
        SDL_JoystickSetVirtualAxis(joystick,SDL_CONTROLLER_AXIS_TRIGGERLEFT,-32768);
        SDL_JoystickSetVirtualAxis(joystick,SDL_CONTROLLER_AXIS_TRIGGERRIGHT,-32768);
    }
    void press(SdlPresenter& host,SDL_GameControllerButton button){
        SDL_JoystickSetVirtualButton(joystick,button,1);SDL_JoystickUpdate();host.input();
        SDL_JoystickSetVirtualButton(joystick,button,0);SDL_JoystickUpdate();host.input();
    }
    ~Pad(){SDL_JoystickClose(joystick);SDL_JoystickDetachVirtual(index);}
};
void enter(SdlPresenter& host,Pad& pad){pad.press(host,SDL_CONTROLLER_BUTTON_GUIDE);pad.press(host,SDL_CONTROLLER_BUTTON_DPAD_DOWN);pad.press(host,SDL_CONTROLLER_BUTTON_DPAD_DOWN);pad.press(host,SDL_CONTROLLER_BUTTON_A);}
void check(const std::string& assets,const std::filesystem::path& output){
    std::filesystem::create_directories(output);const auto config=output/"display.cfg";std::filesystem::remove(config);
    auto image=std::make_shared<const golgo13::decomp::NativeCartridgeImage>(load(assets+"/prg.bin"),load(assets+"/chr.bin"));
    {
        SdlPresenter host(true,false,config.string());Pad pad;FrameRuntime game(image);game.reset();host.attach_game(game);host.input();
        SDL_SetWindowPosition(window(),32,40);SDL_SetWindowSize(window(),640,480);
        int x=0,y=0,w=0,h=0;SDL_GetWindowPosition(window(),&x,&y);SDL_GetWindowSize(window(),&w,&h);
        const auto result=game.update(0);host.completed_update(result);
        std::vector<std::uint8_t> before,after;std::string error;require(game.export_save(before,error),"Cannot save display control");
        enter(host,pad);
        for(auto expected:{DisplayMode::Borderless,DisplayMode::Fullscreen,DisplayMode::Windowed,DisplayMode::Borderless}){
            pad.press(host,SDL_CONTROLLER_BUTTON_A);require(mode()==expected,"Mode did not match SDL flags");
            require(SDL_GetWindowFlags(window())&SDL_WINDOW_HIDDEN,"Hidden mode switch exposed a window");
            std::ifstream input(config);NativeSettings settings;
            require(read_native_settings(input,"SDL2",settings,error) && settings.window_mode==expected,"Mode not persisted");
            host.present(game.display(),true);require(game.export_save(after,error) && before==after,"Display switch changed game save");
            if(expected==DisplayMode::Windowed){int nx=0,ny=0,nw=0,nh=0;SDL_GetWindowPosition(window(),&nx,&ny);SDL_GetWindowSize(window(),&nw,&nh);
                require(x==nx && y==ny && w==nw && h==nh,"Windowed geometry was lost");}
        }
    }
    {
        SdlPresenter host(true,false,config.string());Pad pad;FrameRuntime game(image);game.reset();host.attach_game(game);host.input();
        require(mode()==DisplayMode::Borderless,"Fresh host did not restore borderless mode");
        enter(host,pad);pad.press(host,SDL_CONTROLLER_BUTTON_A);require(mode()==DisplayMode::Fullscreen,"Restored menu and SDL flags disagree");
    }
    std::cout<<"SDL dummy display: three modes, window geometry, hidden flags, V14 persistence/fresh restore and exact paused saves passed\n";
}
#endif
}
int main(int argc,char** argv){
#if SDL_VERSION_ATLEAST(2,24,0)
    try{require(argc==3,"Expected assets/output");check(argv[1],argv[2]);}
    catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
#else
    return 77;
#endif
}
