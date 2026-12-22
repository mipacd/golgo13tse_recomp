#define SDL_MAIN_HANDLED
#include "sdl_shader_renderer.hpp"
#include <SDL_opengl.h>
#include <algorithm>
#include <cmath>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <vector>
using namespace golgo13::native;
using namespace golgo::host;
namespace {
void require(bool value,const std::string& why){if(!value)throw std::runtime_error(why+": "+SDL_GetError());}
const std::string vertex="varying vec2 uv;\n#ifdef VERTEX\nattribute vec2 VertexCoord;attribute vec2 TexCoord;uniform mat4 MVPMatrix;void main(){gl_Position=MVPMatrix*vec4(VertexCoord,0.,1.);uv=TexCoord;}\n#else\nuniform sampler2D Texture;\n";
ShaderPlan identity(){ShaderPlan plan;ShaderPass pass;pass.x=pass.y={ShaderScaleKind::Source,1};pass.source=vertex+"void main(){gl_FragColor=texture2D(Texture,uv);}\n#endif\n";plan.passes={pass};return plan;}
void checks(SDL_Window* window,SDL_Renderer* renderer){
    SdlShaderRenderer shaders(renderer);require(shaders.supported(),"Native GLSL unsupported");
    std::string error;require(shaders.load(identity(),error),error);
    unsigned cases=0;std::uint64_t nearest_ties=0,independent_pixels=0;
    for(auto size:{SDL_Point{960,720},SDL_Point{1280,720},SDL_Point{640,480},SDL_Point{854,480},SDL_Point{1138,480}}){
        SDL_SetWindowSize(window,size.x,size.y);SDL_PumpEvents();
        // GLX can defer resizing the back buffer until a swap, even though
        // SDL already reports the new window dimensions. Readback before that
        // swap samples outside the old drawable on Mesa/Xvfb.
        SDL_RenderPresent(renderer);SDL_PumpEvents();
        for(unsigned canvas:{320u,427u,560u})for(bool wide:{false,true})for(bool target:{false,true}){
            const unsigned source_width=wide ? canvas : 256,source_height=240;
            auto* source=SDL_CreateTexture(renderer,SDL_PIXELFORMAT_ARGB8888,SDL_TEXTUREACCESS_STREAMING,source_width,source_height);
            require(source,"Cannot allocate native shader source");
            std::vector<std::uint32_t> pixels(source_width*source_height);
            for(unsigned y=0;y<source_height;++y)for(unsigned x=0;x<source_width;++x)
                pixels[y*source_width+x]=0xFF000000u|((x*43u+y*17u)&255)<<16|((y*61u)&255)<<8|((x*19u)&255);
            require(SDL_UpdateTexture(source,nullptr,pixels.data(),source_width*4)==0,"Cannot upload shader fixture");
            SDL_Texture* input=source,*rendered=nullptr;
            if(target){
                rendered=SDL_CreateTexture(renderer,SDL_PIXELFORMAT_ARGB8888,SDL_TEXTUREACCESS_TARGET,source_width,source_height);
                require(rendered && SDL_SetRenderTarget(renderer,rendered)==0,"Cannot allocate shader RTT source");
                SDL_RenderSetLogicalSize(renderer,0,0);SDL_RenderSetViewport(renderer,nullptr);SDL_RenderSetScale(renderer,1,1);
                require(SDL_RenderCopy(renderer,source,nullptr,nullptr)==0 && SDL_SetRenderTarget(renderer,nullptr)==0,"Cannot compose shader RTT source");input=rendered;
            }
            const SDL_FRect pane{wide ? 0.f : (canvas-320)/2.f,0,wide ? float(canvas) : 320.f,240};
            const auto draw=[&](bool filtered){
                SDL_RenderSetLogicalSize(renderer,canvas,240);SDL_SetRenderDrawColor(renderer,19,37,61,255);SDL_RenderClear(renderer);
                require(SDL_RenderCopyF(renderer,input,nullptr,&pane)==0,"Cannot draw native shader pane");
                if(filtered)require(shaders.draw(input,pane,cases,error),error);
                else require(shaders.copy(input,pane,error),error);
                int w=0,h=0;SDL_GetRendererOutputSize(renderer,&w,&h);std::vector<std::uint32_t> raw(w*h),result(w*h);
                using ReadPixels=void (APIENTRY*)(GLint,GLint,GLsizei,GLsizei,GLenum,GLenum,void*);
                const auto read=reinterpret_cast<ReadPixels>(SDL_GL_GetProcAddress("glReadPixels"));require(read,"Missing GPU readback");
                SDL_RenderFlush(renderer);read(0,0,w,h,GL_BGRA,GL_UNSIGNED_BYTE,raw.data());
                for(int y=0;y<h;++y)for(int x=0;x<w;++x)result[y*w+x]=raw[(h-1-y)*w+x]|0xFF000000u;
                return result;
            };
            const auto original=draw(false);
            using GetInteger=void (APIENTRY*)(GLenum,GLint*);const auto get_integer=reinterpret_cast<GetInteger>(SDL_GL_GetProcAddress("glGetIntegerv"));
            GLint viewport[4]{};get_integer(GL_VIEWPORT,viewport);
            int output_w=0,output_h=0;SDL_GetRendererOutputSize(renderer,&output_w,&output_h);
            const auto filtered=draw(true);
            {
                // NEAREST sampling has two valid adjacent texels at an exact
                // texel edge. SDL and custom GL vertex arithmetic can choose
                // opposite sides there. Admit only that independently computed
                // tie, with exact source colors; no general pixel/color budget.
                float sx=1,sy=1;SDL_RenderGetScale(renderer,&sx,&sy);
                const double left=viewport[0]+double(pane.x)*sx;
                const double top=output_h-viewport[1]-viewport[3]+double(pane.y)*sy;
                const double width=double(pane.w)*sx,height=double(pane.h)*sy;
                const auto tie=[&](std::size_t at){
                    const double x=((at%output_w)+.5-left)*source_width/width;
                    const double y=((at/output_w)+.5-top)*source_height/height;
                    if(x<0 || y<0 || x>=source_width || y>=source_height)return false;
                    const bool xt=std::abs(x-std::round(x))<.0001,yt=std::abs(y-std::round(y))<.0001;
                    if(!xt && !yt)return false;
                    bool a=false,b=false;
                    for(int dx=0;dx<(xt ? 2 : 1);++dx)for(int dy=0;dy<(yt ? 2 : 1);++dy){
                        const int sx=xt ? static_cast<int>(std::round(x))-dx : static_cast<int>(std::floor(x));
                        const int sy=yt ? static_cast<int>(std::round(y))-dy : static_cast<int>(std::floor(y));
                        if(sx<0 || sy<0 || sx>=int(source_width) || sy>=int(source_height))continue;
                        const auto color=pixels[sy*source_width+sx];a|=original[at]==color;b|=filtered[at]==color;
                    }
                    return a && b;
                };
                const auto expected=[&](std::size_t at){
                    const double px=(at%output_w)+.5,py=(at/output_w)+.5;
                    const double view_top=output_h-viewport[1]-viewport[3];
                    if(px<viewport[0] || px>=viewport[0]+viewport[2] || py<view_top || py>=view_top+viewport[3] ||
                        px<left || px>=left+width || py<top || py>=top+height)return 0xFF13253Du;
                    const auto x=static_cast<unsigned>((px-left)*source_width/width),y=static_cast<unsigned>((py-top)*source_height/height);
                    return pixels[std::min(y,source_height-1)*source_width+std::min(x,source_width-1)];
                };
                unsigned mismatches=0;std::size_t first=0;for(std::size_t i=0;i<original.size();++i){
                    const auto reference=expected(i);if(original[i]==reference && filtered[i]==reference)continue;
                    if(tie(i)){++nearest_ties;continue;}if(!mismatches)first=i;++mismatches;
                }
                if(mismatches){
                std::cerr<<size.x<<'x'<<size.y<<" canvas="<<canvas<<" wide="<<wide<<" RTT="<<target<<" differences="<<mismatches<<" first="<<first<<" expected="<<std::hex<<original[first]<<" actual="<<filtered[first]<<std::dec<<'\n';
                SDL_Rect sdl_view{};float sx=0,sy=0;SDL_RenderGetViewport(renderer,&sdl_view);SDL_RenderGetScale(renderer,&sx,&sy);
                std::cerr<<"GL viewport "<<viewport[0]<<','<<viewport[1]<<','<<viewport[2]<<','<<viewport[3]<<" SDL viewport "<<sdl_view.x<<','<<sdl_view.y<<','<<sdl_view.w<<','<<sdl_view.h<<" scale "<<sx<<','<<sy<<" pane "<<pane.x<<','<<pane.y<<','<<pane.w<<','<<pane.h<<'\n';
                throw std::runtime_error("Identity shader changed native pane pixels/orientation/borders");
                }
                independent_pixels+=original.size()*2;
            }
            SDL_DestroyTexture(rendered);SDL_DestroyTexture(source);++cases;
        }
    }
    std::cout<<cases<<" native GLSL identity cases: "<<independent_pixels<<" CPU sampling comparisons; source/RTT, aspect, window size, pane and borders passed; "<<nearest_ties<<" independently verified exact-edge NEAREST ties\n";
}
}
int main(){SDL_Window* window=nullptr;SDL_Renderer* renderer=nullptr;try{
    require(SDL_Init(SDL_INIT_VIDEO)==0,"Cannot initialize shader test SDL");
    window=SDL_CreateWindow("Hidden native shader verification",0,0,960,720,SDL_WINDOW_HIDDEN|SDL_WINDOW_RESIZABLE);require(window,"Cannot create shader test window");
    for(int i=0;i<SDL_GetNumRenderDrivers();++i){SDL_RendererInfo info;SDL_GetRenderDriverInfo(i,&info);if(std::string(info.name)=="opengl"){renderer=SDL_CreateRenderer(window,i,SDL_RENDERER_ACCELERATED);break;}}
    require(renderer,"Cannot create OpenGL shader renderer");checks(window,renderer);
    SDL_DestroyRenderer(renderer);SDL_DestroyWindow(window);SDL_Quit();
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';if(renderer)SDL_DestroyRenderer(renderer);if(window)SDL_DestroyWindow(window);SDL_Quit();return 1;}}
