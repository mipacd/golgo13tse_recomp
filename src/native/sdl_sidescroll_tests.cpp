#define SDL_MAIN_HANDLED
#include "sdl_sidescroll_renderer.hpp"
#include "sidescroll_test_renderer.hpp"
#include "sidescroll_capture_fixture.hpp"
#include <SDL.h>
#include <filesystem>
#include <fstream>
#include <iostream>
using namespace golgo13::native;
namespace {
void require(bool value,const std::string& message){if(!value)throw std::runtime_error(message+": "+SDL_GetError());}
std::vector<std::uint8_t> bytes(const std::filesystem::path& path){std::ifstream file(path,std::ios::binary);require(bool(file),"Missing SDL composition assets");return {std::istreambuf_iterator<char>(file),std::istreambuf_iterator<char>()};}
std::vector<std::uint32_t> read(SDL_Renderer* renderer,SDL_Texture* texture,unsigned width,unsigned height=240){
    SDL_SetRenderTarget(renderer,texture);SDL_RenderSetLogicalSize(renderer,0,0);SDL_RenderSetViewport(renderer,nullptr);SDL_RenderSetClipRect(renderer,nullptr);
    std::vector<std::uint32_t> pixels(width*height);require(SDL_RenderReadPixels(renderer,nullptr,SDL_PIXELFORMAT_ARGB8888,pixels.data(),width*4)==0,"Read composed GPU target");SDL_SetRenderTarget(renderer,nullptr);return pixels;
}
void image(const std::filesystem::path& path,const std::vector<std::uint32_t>& pixels,unsigned width){std::ofstream file(path,std::ios::binary);file<<"P6\n"<<width<<' '<<pixels.size()/width<<"\n255\n";
    for(auto rgb:pixels){const char value[]{char(rgb>>16),char(rgb>>8),char(rgb)};file.write(value,3);}require(bool(file),"Write composed GPU picture");}
void compare(const std::vector<std::uint32_t>& actual,const std::vector<std::uint32_t>& expected){require(actual.size()==expected.size(),"GPU target size differs");
    for(unsigned i=0;i<actual.size();++i)for(unsigned shift:{0,8,16}){const int a=(actual[i]>>shift)&255,b=(expected[i]>>shift)&255;
        require(std::abs(a-b)<=1,"Composed SDL pixel differs at "+std::to_string(i)+" actual="+std::to_string(actual[i])+" expected="+std::to_string(expected[i]));}}
void run(SDL_Renderer* renderer,const std::filesystem::path& assets,const std::string& fixture,const std::filesystem::path& output,const std::string& dialogue){
    using golgo::host::AspectRatio;auto cartridge=std::make_shared<const golgo13::decomp::NativeCartridgeImage>(bytes(assets/"prg.bin"),bytes(assets/"chr.bin"));
    SdlSideScrollRenderer gpu(renderer);require(gpu.stats().supported,"GPU target service unavailable");unsigned scenes=0,pixels=0;bool replaced=false;
    std::vector<std::uint32_t> unfilled;
    for(const auto& capture:test::sidescroll_checkpoints(fixture,dialogue,cartridge))for(const auto aspect:{AspectRatio::Wide16x9,AspectRatio::Wide21x9})for(bool fill:{false,true}){
        auto game=std::make_unique<FrameRuntime>(cartridge);SideScrollFrame wide(aspect);TileFrame native;game->set_sidescroll_output(&wide);game->set_tile_output(&native,false);
        require(game->restore(capture.checkpoint),"Cannot stage SDL wide scene");game->configure_health_bar(true);game->configure_screen_fill(fill);
        require(game->update(0).status==golgo13::decomp::NativeStepStatus::Advanced,"SDL wide update rejected");
        std::vector<std::uint8_t> before,after;std::string error;require(game->export_save(before,error),"Cannot save wide scene");
        SDL_SetRenderDrawColor(renderer,12,13,14,255);SDL_RenderSetLogicalSize(renderer,320,240);
        auto* target=gpu.draw(wide,*cartridge,game->display().health_bar().rectangles());
        if(!target){require(gpu.stats().error.empty(),"GPU composition submission failed");continue;}
        int logical_w=0,logical_h=0;SDL_RenderGetLogicalSize(renderer,&logical_w,&logical_h);Uint8 r,g,b,a;SDL_GetRenderDrawColor(renderer,&r,&g,&b,&a);
        require(SDL_GetRenderTarget(renderer)==nullptr && logical_w==320 && logical_h==240 && r==12 && g==13 && b==14,"GPU composition leaked renderer state");
        const auto actual=read(renderer,target,gpu.stats().width),expected=test::render_sidescroll(wide,cartridge->character_data(),game->display().health_bar().rectangles());
        image(output/("gpu-"+std::to_string(scenes)+".ppm"),actual,gpu.stats().width);image(output/("expected-"+std::to_string(scenes)+".ppm"),expected,gpu.stats().width);
        std::cout<<"Checking "<<capture.name<<" width="<<gpu.stats().width<<" fill="<<fill<<'\n';compare(actual,expected);
        if(!fill)unfilled=actual;
        else {
            require(unfilled.size()==actual.size(),"Fill Screen changed canvas dimensions");
            for(const auto& band:wide.bands())for(unsigned y=std::max(48u,band.first_row);y<band.end_row;++y)for(unsigned x=8;x<248;++x){
                const int at=band.view.layout.native_x+int(x);if(at<0 || at>=int(gpu.stats().width))continue;
                require(actual[y*gpu.stats().width+at]==unfilled[y*gpu.stats().width+at],"Fill Screen changed native interior/text pixels");
            }
        }
        require(game->export_save(after,error) && before==after,"GPU composition changed game state");
        require(std::all_of(game->display().pixels().begin(),game->display().pixels().end(),[](auto p){return p==0;}),"CPU color composition was enabled");
        image(output/("gpu-"+std::to_string(scenes)+".ppm"),actual,gpu.stats().width);image(output/("expected-"+std::to_string(scenes)+".ppm"),expected,gpu.stats().width);
        auto* physical=gpu.draw(wide,*cartridge,game->display().health_bar().rectangles(),640,480);require(physical,"Physical-size composition rejected");
        const auto physical_pixels=read(renderer,physical,640,480),physical_expected=test::render_sidescroll(wide,cartridge->character_data(),game->display().health_bar().rectangles(),640,480);
        image(output/("physical-"+std::to_string(scenes)+".ppm"),physical_pixels,640);image(output/("physical-expected-"+std::to_string(scenes)+".ppm"),physical_expected,640);
        compare(physical_pixels,physical_expected);
        pixels+=unsigned(actual.size()+physical_pixels.size());++scenes;
        if(!replaced){auto changed=cartridge->character_data();for(unsigned tile=0;tile<8192;++tile)for(unsigned y=0;y<8;++y)std::swap(changed[tile*16+y],changed[tile*16+y+8]);
            golgo13::decomp::NativeCartridgeImage replacement(cartridge->program_data(),std::move(changed));auto* updated=gpu.draw(wide,replacement,game->display().health_bar().rectangles());require(updated,"Changed CHR atlas rejected");
            compare(read(renderer,updated,gpu.stats().width),test::render_sidescroll(wide,replacement.character_data(),game->display().health_bar().rectangles()));replaced=true;}
    }
    require(scenes==24 && replaced,"Insufficient composed GPU contexts");std::cout<<scenes<<" composed SDL GPU contexts / "<<pixels<<" pixels match independent raster; renderer state, CHR replacement and game saves preserved\n";
}
}
int main(int argc,char** argv){SDL_SetMainReady();try{require(argc==5,"Expected assets/captures/output/dialogue");std::filesystem::create_directories(argv[3]);require(SDL_Init(SDL_INIT_VIDEO)==0,"SDL init failed");
    auto* window=SDL_CreateWindow("Native composition test",0,0,640,480,SDL_WINDOW_HIDDEN);require(window,"Hidden GPU window failed");
    auto* renderer=SDL_CreateRenderer(window,-1,SDL_RENDERER_ACCELERATED|SDL_RENDERER_TARGETTEXTURE);
    if(!renderer){SDL_DestroyWindow(window);SDL_Quit();std::cout<<"Accelerated renderer unavailable\n";return 77;}
    run(renderer,argv[1],argv[2],argv[3],argv[4]);SDL_DestroyRenderer(renderer);SDL_DestroyWindow(window);SDL_Quit();
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';SDL_Quit();return 1;}}
