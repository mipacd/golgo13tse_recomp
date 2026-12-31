#include "sdl_startup_error.hpp"
#include "sdl_renderer_setup.hpp"
#include "ui_font.hpp"
#include <SDL.h>
#include <memory>
#include <sstream>
#include <vector>

namespace golgo13::native {
namespace {
void text(StartupErrorPixels& pixels,unsigned y,const std::string& line,std::uint32_t color){
    unsigned x=24;
    for(char c:line){
        if(x+10>480 || y+14>272)break;
        const auto* glyph=ui_glyph(c);
        for(unsigned row=0;row<7;++row)for(unsigned col=0;col<5;++col)if(glyph[row]&(16>>col))
            for(unsigned dy=0;dy<2;++dy)for(unsigned dx=0;dx<2;++dx)
                pixels[(y+row*2+dy)*480+x+col*2+dx]=color;
        x+=12;
    }
}
struct Video {
    SDL_Window* window=nullptr;
    SDL_Renderer* renderer=nullptr;
    SDL_Texture* texture=nullptr;
    SDL_GameController* controller=nullptr;
    ~Video(){
        if(controller)SDL_GameControllerClose(controller);
        if(texture)SDL_DestroyTexture(texture);
        if(renderer)SDL_DestroyRenderer(renderer);
        if(window)SDL_DestroyWindow(window);
        SDL_QuitSubSystem(SDL_INIT_VIDEO|SDL_INIT_GAMECONTROLLER|SDL_INIT_TIMER);
    }
    void connect(){
        for(int i=0;!controller && i<SDL_NumJoysticks();++i)
            if(SDL_IsGameController(i))controller=SDL_GameControllerOpen(i);
    }
    bool pressed() const {
        const auto* keys=SDL_GetKeyboardState(nullptr);
        return keys[SDL_SCANCODE_RETURN] || keys[SDL_SCANCODE_ESCAPE] ||
            (controller && (SDL_GameControllerGetButton(controller,SDL_CONTROLLER_BUTTON_A) ||
                            SDL_GameControllerGetButton(controller,SDL_CONTROLLER_BUTTON_B)));
    }
};
}
void draw_startup_error(StartupErrorPixels& pixels,const std::string& message,bool controller){
    pixels.fill(0xff101a27);
    text(pixels,16,"GOLGO 13 - STARTUP ERROR",0xff88e6dd);
    std::vector<std::string> lines;
    std::istringstream paragraphs(message);std::string line;
    while(std::getline(paragraphs,line)){
        if(!line.empty() && line.back()=='\r')line.pop_back();
        while(line.size()>36){
            auto cut=line.find_last_of(" /",35);
            if(cut==std::string::npos || !cut)cut=36;
            else if(line[cut]=='/')++cut;
            lines.push_back(line.substr(0,cut));line.erase(0,cut);
            while(!line.empty() && line.front()==' ')line.erase(0,1);
        }
        lines.push_back(line);
    }
    if(lines.size()>9){lines.resize(9);lines.back()="...";}
    for(unsigned i=0;i<lines.size();++i)text(pixels,64+i*18,lines[i],0xfff3f6f9);
    text(pixels,244,controller ? "CROSS / CIRCLE: CLOSE" : "ENTER / ESC: CLOSE",0xffffde79);
}
bool show_startup_error(const std::string& message,const char* driver,bool fullscreen){
    SDL_SetMainReady();
    if(driver)SDL_SetHintWithPriority(SDL_HINT_RENDER_DRIVER,driver,SDL_HINT_OVERRIDE);
    if(!enable_sdl_frame_batching())return false;
    if(SDL_Init(SDL_INIT_VIDEO|SDL_INIT_GAMECONTROLLER|SDL_INIT_TIMER)!=0)return false;
    Video video;
    video.window=SDL_CreateWindow("Golgo 13 - Startup Error",SDL_WINDOWPOS_CENTERED,SDL_WINDOWPOS_CENTERED,
        960,544,fullscreen ? SDL_WINDOW_FULLSCREEN : SDL_WINDOW_SHOWN);
    if(!video.window)return false;
    video.renderer=SDL_CreateRenderer(video.window,-1,SDL_RENDERER_ACCELERATED);
    if(!video.renderer && !fullscreen)video.renderer=SDL_CreateRenderer(video.window,-1,SDL_RENDERER_SOFTWARE);
    if(!video.renderer)return false;
    SDL_RenderSetLogicalSize(video.renderer,480,272);
    video.texture=SDL_CreateTexture(video.renderer,SDL_PIXELFORMAT_ARGB8888,SDL_TEXTUREACCESS_STATIC,480,272);
    if(!video.texture)return false;
    SDL_SetTextureScaleMode(video.texture,SDL_ScaleModeNearest);
    auto pixels=std::make_unique<StartupErrorPixels>();
    draw_startup_error(*pixels,message,fullscreen);
    if(SDL_UpdateTexture(video.texture,nullptr,pixels->data(),480*sizeof(std::uint32_t))!=0)return false;
    video.connect();
    const auto opened=SDL_GetTicks();bool armed=false,done=false;
    while(!done){
        SDL_Event event{};
        while(SDL_PollEvent(&event)){
            if(event.type==SDL_QUIT)done=true;
            if(event.type==SDL_CONTROLLERDEVICEADDED && !video.controller)video.connect();
            if(event.type==SDL_CONTROLLERDEVICEREMOVED && video.controller &&
                event.cdevice.which==SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(video.controller))){
                SDL_GameControllerClose(video.controller);video.controller=nullptr;
            }
        }
        const bool pressed=video.pressed();
        // Launching from LiveArea can leave Cross held. Require a released
        // button after the first visible interval, then a new press to close.
        if(SDL_GetTicks()-opened>=300 && !pressed)armed=true;
        if(armed && pressed)done=true;
        SDL_SetRenderDrawColor(video.renderer,0,0,0,255);
        if(SDL_RenderClear(video.renderer)!=0 || SDL_RenderCopy(video.renderer,video.texture,nullptr,nullptr)!=0)return false;
        SDL_RenderPresent(video.renderer);SDL_Delay(16);
    }
    return true;
}
}
