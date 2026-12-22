#include "../src/host/shader_pipeline.hpp"
#include <SDL.h>
#include <cstdlib>
#include <iostream>
#include <fstream>
#include <vector>
using namespace golgo::host;
void check(bool value,const std::string& why) { if (!value) { std::cerr<<why<<": "<<SDL_GetError()<<'\n'; std::exit(1); } }
const std::string vertex="varying vec2 uv;\n#ifdef VERTEX\nattribute vec2 VertexCoord;attribute vec2 TexCoord;uniform mat4 MVPMatrix;void main(){gl_Position=MVPMatrix*vec4(VertexCoord,0.,1.);uv=TexCoord;}\n#else\nuniform sampler2D Texture;\n";
int main(int argc,char** argv) {
    check(SDL_Init(SDL_INIT_VIDEO)==0,"SDL init");
    auto* window=SDL_CreateWindow("Hidden shader verification",0,0,96,64,SDL_WINDOW_HIDDEN);
    check(window,"hidden window"); SDL_Renderer* renderer=nullptr;
    for (int i=0;i<SDL_GetNumRenderDrivers();++i) { SDL_RendererInfo info; SDL_GetRenderDriverInfo(i,&info); if (std::string(info.name)=="opengl") renderer=SDL_CreateRenderer(window,i,SDL_RENDERER_ACCELERATED); }
    check(renderer,"OpenGL renderer");
    SDL_RenderSetLogicalSize(renderer,3,2); auto* texture=SDL_CreateTexture(renderer,SDL_PIXELFORMAT_ARGB8888,SDL_TEXTUREACCESS_STREAMING,3,2);
    check(texture,"source texture"); const std::uint32_t pixels[]={0xFFFF0000,0xFF00FF00,0xFF0000FF,0xFFFFFFFF,0xFF000000,0xFF80A0C0}; SDL_UpdateTexture(texture,nullptr,pixels,12);
    {
        ShaderPipeline pipeline; pipeline.initialize(renderer); check(pipeline.supported(),"GLSL capabilities");
        const auto render=[&](std::uint64_t frame) {
            SDL_SetRenderDrawColor(renderer,0,0,0,255); SDL_RenderClear(renderer); SDL_RenderCopy(renderer,texture,nullptr,nullptr);
            std::string error; if (pipeline.passes()) check(pipeline.draw(texture,3,2,frame,error),error);
            SDL_RenderFlush(renderer); std::vector<std::uint32_t> result(96*64); check(SDL_RenderReadPixels(renderer,nullptr,SDL_PIXELFORMAT_ARGB8888,result.data(),96*4)==0,"GPU readback");
            return result;
        };
        const auto base=render(1); std::string error; ShaderPlan plan;
        ShaderPass pass; pass.x=pass.y={ShaderScaleKind::Viewport,1}; pass.source=vertex+"void main(){gl_FragColor=texture2D(Texture,uv);}\n#endif\n"; plan.passes={pass};
        check(pipeline.load(plan,error),error); const auto identity=render(2); check(base==identity,"identity shader must preserve orientation/colors/viewport");
        pass.source=vertex+"void main(){gl_FragColor=vec4(1.-texture2D(Texture,uv).rgb,1.);}\n#endif\n"; plan.passes={pass};
        check(pipeline.load(plan,error),error); const auto inverted=render(3);
        for (std::size_t i=0;i<base.size();++i) check((inverted[i]&0xFFFFFF)==((~base[i])&0xFFFFFF),"actual shader execution");
        plan.passes={pass,pass}; plan.passes[0].x=plan.passes[0].y={ShaderScaleKind::Source,2};
        check(pipeline.load(plan,error),error); check(render(4)==base,"two-pass inversion and declared scaling");
        plan.passes[0].source="this is not valid GLSL"; check(!pipeline.load(plan,error) && pipeline.passes()==2,"failed shader rolls back whole chain"); check(render(4)==base,"failed shader preserves previous output");
        pipeline.clear(); check(render(5)==base,"clear restores exact stock renderer");
        pass.source=vertex+"void main(){gl_FragColor=texture2D(Texture,uv)*2.;}\n#endif\n";
        auto halve=pass; halve.source=vertex+"void main(){gl_FragColor=texture2D(Texture,uv)*.5;}\n#endif\n";
        pass.framebuffer=ShaderFramebuffer::Float16; plan.passes={pass,halve};
        check(pipeline.load(plan,error),error); check(render(6)==base,"floating-point target retains values above one");
        pass.source=vertex+"void main(){gl_FragColor=texture2D(Texture,uv);}\n#endif\n"; pass.framebuffer=ShaderFramebuffer::SRGB8;
        auto identity_pass=pass; identity_pass.framebuffer=ShaderFramebuffer::RGBA8; plan.passes={pass,identity_pass};
        check(pipeline.load(plan,error),error); const auto gamma=render(7);
        for (std::size_t i=0;i<base.size();++i) for (int shift:{0,8,16}) check(std::abs(int((gamma[i]>>shift)&255)-int((base[i]>>shift)&255))<=1,"sRGB target roundtrip");
        pass.framebuffer=ShaderFramebuffer::RGBA8;
        pass.source=vertex+"uniform sampler2D PrevTexture;void main(){gl_FragColor=texture2D(PrevTexture,uv);}\n#endif\n"; plan.passes={pass};
        check(pipeline.load(plan,error),error); check(render(10)==base,"first temporal source");
        const std::uint32_t green[]={0xFF00FF00,0xFF00FF00,0xFF00FF00,0xFF00FF00,0xFF00FF00,0xFF00FF00}; SDL_UpdateTexture(texture,nullptr,green,12);
        check(render(11)==base && render(11)==base,"Prev texture is stable across repeated display frames");
        SDL_UpdateTexture(texture,nullptr,pixels,12);
        pass.source=vertex+"uniform sampler2D OrigTexture;void main(){gl_FragColor=texture2D(OrigTexture,uv);}\n#endif\n"; plan.passes={plan.passes[0],pass};
        check(pipeline.load(plan,error),error); check(render(12)==base,"original texture in later pass");
        if (argc>2) {
            const std::filesystem::path fixture=argv[2]; std::filesystem::create_directories(fixture);
            unsigned char bmp[58]{}; bmp[0]='B';bmp[1]='M';bmp[2]=58;bmp[10]=54;bmp[14]=40;bmp[18]=1;bmp[22]=1;bmp[26]=1;bmp[28]=24;bmp[34]=4;bmp[54]=128;bmp[55]=64;bmp[56]=32;
            const auto path=fixture/"lookup.bmp"; std::ofstream file(path,std::ios::binary);file.write(reinterpret_cast<char*>(bmp),sizeof(bmp));file.close();
            pass.source=vertex+"uniform sampler2D LUT;void main(){gl_FragColor=texture2D(LUT,vec2(.5));}\n#endif\n";
            pass.lookup_indices={0}; plan.passes={pass}; plan.lookups={{"LUT",path,false,false,"clamp_to_edge"}}; check(pipeline.load(plan,error),error);
            for (const auto color:render(13)) check((color&0xFFFFFF)==0x204080,"external lookup texture binding");
            plan.lookups.clear();
        }
        if (argc>1) {
            for (const auto& name:{"scanlines.glslp","sharp-bilinear.glslp","color-bleed.glslp","bleed-and-scanlines.glslp"}) {
                ShaderPlan bundle; check(load_shader_plan(argv[1],{name},bundle,error),error); check(pipeline.load(bundle,error),error); render(6);
            }
        }
        pipeline.clear();
        // SDL must still draw its UI normally after custom GL interoperation.
        render(7); SDL_SetRenderDrawColor(renderer,10,20,30,255); SDL_Rect rectangle{0,0,1,1}; SDL_RenderFillRect(renderer,&rectangle); SDL_RenderFlush(renderer);
        std::uint32_t ui=0; SDL_Rect point{0,0,1,1}; check(SDL_RenderReadPixels(renderer,&point,SDL_PIXELFORMAT_ARGB8888,&ui,4)==0 && (ui&0xFFFFFF)==0x0A141E,"SDL UI state restoration");
    }
    SDL_DestroyTexture(texture); SDL_DestroyRenderer(renderer); SDL_DestroyWindow(window); SDL_Quit();
    std::cout<<"Real hidden OpenGL: identity, exact colors/orientation, multipass scaling, rollback, bundled GLSL and SDL state passed\n";
}
