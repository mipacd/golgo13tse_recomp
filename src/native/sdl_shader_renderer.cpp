#include "sdl_shader_renderer.hpp"

namespace golgo13::native {
SdlShaderRenderer::SdlShaderRenderer(SDL_Renderer* renderer):renderer_(renderer){pipeline_.initialize(renderer);}
bool SdlShaderRenderer::copy(SDL_Texture* input,SDL_FRect pane,std::string& error){
    int width=0,height=0;
    if(!input || SDL_GetRenderTarget(renderer_) || SDL_QueryTexture(input,nullptr,nullptr,&width,&height)!=0){error="INVALID COPY TARGET";return false;}
    return pipeline_.copy(input,width,height,error,{pane.x,pane.y,pane.w,pane.h,golgo::host::ShaderCoordinates::LogicalSDL});
}
bool SdlShaderRenderer::draw(SDL_Texture* input,SDL_FRect pane,std::uint64_t frame,std::string& error){
    if(!passes()){error.clear();return true;}
    int width=0,height=0,logical_width=0,logical_height=0;
    if(!input || SDL_GetRenderTarget(renderer_) || SDL_QueryTexture(input,nullptr,nullptr,&width,&height)!=0){error="INVALID SHADER PRESENTATION TARGET";return false;}
    SDL_RenderGetLogicalSize(renderer_,&logical_width,&logical_height);
    if(logical_width<=0 || logical_height<=0){error="SHADER REQUIRES A LOGICAL VIEWPORT";return false;}
    // Retain the caller's exact SDL letterbox/high-DPI transform; replacing it
    // with an integer sub-viewport rounds centered 16:9/21:9 edges incorrectly.
    return pipeline_.draw(input,width,height,frame,error,
        {pane.x,pane.y,pane.w,pane.h,golgo::host::ShaderCoordinates::LogicalSDL});
}
} // namespace golgo13::native
