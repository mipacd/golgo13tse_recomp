#define SDL_MAIN_HANDLED
#include "sdl_renderer_setup.hpp"
#include <SDL_opengl.h>
#include <array>
#include <iostream>
#include <stdexcept>

namespace {
void require(bool value,const char* message){if(!value)throw std::runtime_error(message);}
template<class T>T proc(const char* name){const auto p=SDL_GL_GetProcAddress(name);require(p,"Missing OpenGL test entry point");return reinterpret_cast<T>(p);}
using ClearColor=void (APIENTRY *)(GLfloat,GLfloat,GLfloat,GLfloat);
using Clear=void (APIENTRY *)(GLbitfield);
using ReadPixels=void (APIENTRY *)(GLint,GLint,GLsizei,GLsizei,GLenum,GLenum,void*);
void check(SDL_Window* window,bool batch){
    // Reproduce Vita's explicit driver selection using a desktop GPU backend
    // that lets the test observe the backbuffer without flushing SDL's queue.
    SDL_SetHintWithPriority(SDL_HINT_RENDER_DRIVER,"opengl",SDL_HINT_OVERRIDE);
    SDL_SetHintWithPriority(SDL_HINT_RENDER_BATCHING,"0",SDL_HINT_OVERRIDE);
    if(batch)require(golgo13::native::enable_sdl_frame_batching(),"Batching policy was not applied");
    auto* renderer=SDL_CreateRenderer(window,-1,SDL_RENDERER_ACCELERATED);
    require(renderer,"Explicit OpenGL renderer creation failed");
    try {
        const auto clear_color=proc<ClearColor>("glClearColor");
        const auto read=proc<ReadPixels>("glReadPixels");
        const auto clear=proc<Clear>("glClear");
        clear_color(1,0,0,1);clear(GL_COLOR_BUFFER_BIT);
        SDL_SetRenderDrawColor(renderer,0,255,0,255);
        require(SDL_RenderClear(renderer)==0,"Could not enqueue test clear");
        std::array<unsigned char,4> pixel{};read(32,32,1,1,GL_RGBA,GL_UNSIGNED_BYTE,pixel.data());
        require(batch ? pixel[0]>240 && pixel[1]<10 : pixel[0]<10 && pixel[1]>240,
            "Renderer did not defer/immediately execute commands as expected");
        require(SDL_RenderFlush(renderer)==0,"Could not flush queued test frame");
        read(32,32,1,1,GL_RGBA,GL_UNSIGNED_BYTE,pixel.data());
        require(pixel[0]<10 && pixel[1]>240,"Deferred GPU clear did not execute on flush");
    }catch(...){SDL_DestroyRenderer(renderer);throw;}
    SDL_DestroyRenderer(renderer);
}
}
int main(){
    SDL_SetMainReady();
    if(SDL_Init(SDL_INIT_VIDEO)!=0){std::cout<<"GPU video unavailable\n";return 77;}
    bool available=false;for(int i=0;i<SDL_GetNumRenderDrivers();++i){SDL_RendererInfo info{};SDL_GetRenderDriverInfo(i,&info);if(std::string(info.name)=="opengl")available=true;}
    if(!available){SDL_Quit();std::cout<<"OpenGL batching probe unavailable\n";return 77;}
    auto* window=SDL_CreateWindow("SDL batching regression",0,0,64,64,SDL_WINDOW_HIDDEN|SDL_WINDOW_OPENGL);
    if(!window){SDL_Quit();std::cout<<"Hidden OpenGL window unavailable\n";return 77;}
    int result=0;
    try{check(window,false);check(window,true);std::cout<<"Explicit renderer commands execute individually without batching, remain queued with Vita policy, and flush correctly\n";}
    catch(const std::exception& error){std::cerr<<error.what()<<": "<<SDL_GetError()<<'\n';result=1;}
    SDL_DestroyWindow(window);SDL_Quit();return result;
}
