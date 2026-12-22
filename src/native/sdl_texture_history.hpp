#pragma once
#include <SDL.h>
#include <algorithm>
#include <cstdint>
#include <utility>

namespace golgo13::native {
// GPU-only counterpart of FrameInterpolator. Each simulation update freezes
// its canvas; extra display refreshes blend those textures without readback or
// game updates. Scene cuts, loads, pause and size changes discard the history.
class SdlTextureHistory {
    SDL_Renderer* renderer_;
    SDL_Texture *previous_=nullptr,*current_=nullptr,*output_=nullptr;
    unsigned width_=0,height_=0,count_=0;
    std::uint64_t scene_=0;
    struct State {
        SDL_Renderer* r;SDL_Texture* target;SDL_Rect viewport,clip;
        int width,height;float sx,sy;SDL_bool integer,clipping;
        Uint8 red,green,blue,alpha;SDL_BlendMode blend;
        explicit State(SDL_Renderer* value):r(value),target(SDL_GetRenderTarget(r)){
            SDL_RenderGetLogicalSize(r,&width,&height);SDL_RenderGetScale(r,&sx,&sy);
            integer=SDL_RenderGetIntegerScale(r);SDL_RenderGetViewport(r,&viewport);
            clipping=SDL_RenderIsClipEnabled(r);SDL_RenderGetClipRect(r,&clip);
            SDL_GetRenderDrawColor(r,&red,&green,&blue,&alpha);SDL_GetRenderDrawBlendMode(r,&blend);
        }
        ~State(){SDL_SetRenderTarget(r,target);SDL_RenderSetLogicalSize(r,width,height);
            SDL_RenderSetIntegerScale(r,integer);SDL_RenderSetScale(r,sx,sy);
            SDL_RenderSetViewport(r,&viewport);SDL_RenderSetClipRect(r,clipping ? &clip : nullptr);
            SDL_SetRenderDrawColor(r,red,green,blue,alpha);SDL_SetRenderDrawBlendMode(r,blend);}
    };
    bool target(SDL_Texture* texture){
        if(SDL_SetRenderTarget(renderer_,texture)!=0)return false;
        SDL_RenderSetLogicalSize(renderer_,0,0);SDL_RenderSetIntegerScale(renderer_,SDL_FALSE);
        SDL_RenderSetScale(renderer_,1,1);SDL_RenderSetViewport(renderer_,nullptr);SDL_RenderSetClipRect(renderer_,nullptr);
        return true;
    }
    SDL_Texture* allocate(){
        auto* texture=SDL_CreateTexture(renderer_,SDL_PIXELFORMAT_ARGB8888,SDL_TEXTUREACCESS_TARGET,width_,height_);
        if(texture){SDL_SetTextureBlendMode(texture,SDL_BLENDMODE_NONE);SDL_SetTextureScaleMode(texture,SDL_ScaleModeNearest);}
        return texture;
    }
public:
    explicit SdlTextureHistory(SDL_Renderer* renderer):renderer_(renderer){}
    ~SdlTextureHistory(){reset();}
    SdlTextureHistory(const SdlTextureHistory&)=delete;
    SdlTextureHistory& operator=(const SdlTextureHistory&)=delete;
    void reset(){SDL_DestroyTexture(previous_);SDL_DestroyTexture(current_);SDL_DestroyTexture(output_);
        previous_=current_=output_=nullptr;width_=height_=count_=0;}
    bool push(SDL_Texture* texture,unsigned width,unsigned height,std::uint64_t scene){
        if(width_!=width || height_!=height || scene_!=scene)reset();
        width_=width;height_=height;scene_=scene;
        if(!current_)current_=allocate();
        if(!previous_)previous_=allocate();
        if(!current_ || !previous_)return false;
        std::swap(previous_,current_);State state(renderer_);
        if(!target(current_) || SDL_RenderCopy(renderer_,texture,nullptr,nullptr)!=0)return false;
        count_=std::min(2u,count_+1);return true;
    }
    SDL_Texture* present(double alpha,bool smooth){
        if(!count_)return nullptr;
        if(!smooth || count_<2)return current_;
        const auto weight=static_cast<Uint8>(std::clamp(alpha,0.0,1.0)*255+.5);
        if(!weight)return previous_;
        if(weight==255)return current_;
        if(!output_)output_=allocate();
        if(!output_)return nullptr;
        State state(renderer_);if(!target(output_))return nullptr;
        if(SDL_RenderCopy(renderer_,previous_,nullptr,nullptr)!=0)return nullptr;
        SDL_SetTextureBlendMode(current_,SDL_BLENDMODE_BLEND);SDL_SetTextureAlphaMod(current_,weight);
        const int result=SDL_RenderCopy(renderer_,current_,nullptr,nullptr);
        SDL_SetTextureAlphaMod(current_,255);SDL_SetTextureBlendMode(current_,SDL_BLENDMODE_NONE);
        return result==0 ? output_ : nullptr;
    }
};
}
