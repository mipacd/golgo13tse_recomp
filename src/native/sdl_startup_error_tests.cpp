#define SDL_MAIN_HANDLED
#include "sdl_startup_error.hpp"
#include <SDL.h>
#include <algorithm>
#include <iostream>
#include <memory>
#include <stdexcept>
using namespace golgo13::native;
namespace {
void require(bool value,const char* message){if(!value)throw std::runtime_error(std::string(message)+": "+SDL_GetError());}
struct Button {SDL_Joystick* joystick;Uint8 down;};
Uint32 button(Uint32,void* context){auto& b=*static_cast<Button*>(context);SDL_JoystickSetVirtualButton(b.joystick,SDL_CONTROLLER_BUTTON_A,b.down);return 0;}
Uint32 timeout(Uint32,void*){SDL_Event event{};event.type=SDL_QUIT;SDL_PushEvent(&event);return 0;}
}
int main(int argc,char** argv){try{
    SDL_SetMainReady();
    require(SDL_Init(SDL_INIT_VIDEO|SDL_INIT_GAMECONTROLLER|SDL_INIT_TIMER)==0,"Initialize ROM-free test");
    const std::string message="ROM not found.\n\nCopy your unmodified North American ROM to:\nux0:data/Golgo13Recomp/golgo13tse.nes\n\nThen launch the game again.";
    auto pixels=std::make_unique<StartupErrorPixels>();draw_startup_error(*pixels,message,true);
    require(std::count(pixels->begin(),pixels->end(),0xff88e6dd)>200,"Error title is missing");
    require(std::count(pixels->begin()+128*480,pixels->begin()+172*480,0xfff3f6f9)>200,"ROM path is missing");
    require(std::count(pixels->begin()+244*480,pixels->end(),0xffffde79)>200,"Dismiss prompt is missing");
    if(argc==2){
        auto* surface=SDL_CreateRGBSurfaceWithFormatFrom(pixels->data(),480,272,32,480*4,SDL_PIXELFORMAT_ARGB8888);
        require(surface,"Create error screen preview");const int result=SDL_SaveBMP(surface,argv[1]);SDL_FreeSurface(surface);
        require(result==0,"Save error screen preview");
    }
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS,"1");
    const int device=SDL_JoystickAttachVirtual(SDL_JOYSTICK_TYPE_GAMECONTROLLER,0,SDL_CONTROLLER_BUTTON_MAX,0);
    require(device>=0 && SDL_IsGameController(device),"Create virtual controller");
    auto* joystick=SDL_JoystickOpen(device);require(joystick,"Open virtual controller");
    require(SDL_JoystickSetVirtualButton(joystick,SDL_CONTROLLER_BUTTON_A,1)==0,"Hold launch button");
    SDL_JoystickUpdate();
    Button release{joystick,0},press{joystick,1};
    const auto a=SDL_AddTimer(450,button,&release),b=SDL_AddTimer(650,button,&press),guard=SDL_AddTimer(3000,timeout,nullptr);
    require(a && b && guard,"Schedule controller input");
    const auto started=SDL_GetTicks();
    const bool shown=show_startup_error(message);
    const auto elapsed=SDL_GetTicks()-started;
    SDL_RemoveTimer(a);SDL_RemoveTimer(b);SDL_RemoveTimer(guard);
    require(shown,"Render the error screen without a ROM");
    require(elapsed>=600 && elapsed<2500,"Screen closed on held launch button or failed to accept fresh input");
    SDL_JoystickClose(joystick);SDL_JoystickDetachVirtual(device);SDL_Quit();
    std::cout<<"ROM-free startup image and SDL window; held launch button ignored, fresh controller press closes screen\n";
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';SDL_Quit();return 1;}}
