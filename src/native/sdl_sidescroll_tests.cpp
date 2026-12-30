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
    SDL_SetRenderTarget(renderer,texture);SDL_RenderSetLogicalSize(renderer,0,0);SDL_RenderSetScale(renderer,1,1);SDL_RenderSetViewport(renderer,nullptr);SDL_RenderSetClipRect(renderer,nullptr);
    std::vector<std::uint32_t> pixels(width*height);require(SDL_RenderReadPixels(renderer,nullptr,SDL_PIXELFORMAT_ARGB8888,pixels.data(),width*4)==0,"Read composed GPU target");SDL_SetRenderTarget(renderer,nullptr);return pixels;
}
void image(const std::filesystem::path& path,const std::vector<std::uint32_t>& pixels,unsigned width){std::ofstream file(path,std::ios::binary);file<<"P6\n"<<width<<' '<<pixels.size()/width<<"\n255\n";
    for(auto rgb:pixels){const char value[]{char(rgb>>16),char(rgb>>8),char(rgb)};file.write(value,3);}require(bool(file),"Write composed GPU picture");}
void compare(const std::vector<std::uint32_t>& actual,const std::vector<std::uint32_t>& expected){require(actual.size()==expected.size(),"GPU target size differs");
    for(unsigned i=0;i<actual.size();++i)for(unsigned shift:{0,8,16}){const int a=(actual[i]>>shift)&255,b=(expected[i]>>shift)&255;
        require(std::abs(a-b)<=1,"Composed SDL pixel differs at "+std::to_string(i)+" actual="+std::to_string(actual[i])+" expected="+std::to_string(expected[i]));}}
void lazy_native(const std::shared_ptr<const golgo13::decomp::NativeCartridgeImage>& cartridge,const std::vector<test::CapturedScene>& captures){
    unsigned skipped=0,native=0;
    for(const auto& capture:captures)for(bool fill:{false,true}){
        auto reference=std::make_unique<FrameRuntime>(cartridge),fast=std::make_unique<FrameRuntime>(cartridge);
        SideScrollFrame a(golgo::host::AspectRatio::Wide16x9),b(golgo::host::AspectRatio::Wide16x9);
        reference->set_sidescroll_output(&a);fast->set_sidescroll_output(&b,false);
        require(reference->restore(capture.checkpoint) && fast->restore(capture.checkpoint),"Restore lazy native comparison");
        reference->configure_screen_fill(fill);fast->configure_screen_fill(fill);
        require(reference->update(0).status==fast->update(0).status,"Lazy native policy changed game status");
        std::array<std::uint16_t,256*240> rebuilt{};
        raster_native_tiles(b.native_frame(),cartridge->character_data(),rebuilt);
        require(rebuilt==reference->display().pixels(),"Captured native fallback differs from original rasterizer");
        if(b.extended_ready()){
            require(!fast->display().native_pixels_ready() && fast->display().native_raster_rows()==0,"Wide frame still rasterized native pixels");++skipped;
        }else{require(fast->display().native_pixels_ready() && fast->display().pixels()==reference->display().pixels(),"Native mode lost its software picture");++native;}
        std::vector<std::uint8_t> old_save,new_save;std::string error;
        require(reference->export_save(old_save,error) && fast->export_save(new_save,error) && old_save==new_save,"Lazy raster policy changed saved game state");
    }
    require(skipped && native,"Lazy raster test omitted wide or native modes");
}
void run(SDL_Renderer* renderer,const std::filesystem::path& assets,const std::string& fixture,const std::filesystem::path& output,const std::string& dialogue){
    using golgo::host::AspectRatio;auto cartridge=std::make_shared<const golgo13::decomp::NativeCartridgeImage>(bytes(assets/"prg.bin"),bytes(assets/"chr.bin"));
    SdlSideScrollRenderer gpu(renderer);require(gpu.stats().supported,"GPU target service unavailable");unsigned scenes=0,pixels=0;bool replaced=false;
    lazy_native(cartridge,test::sidescroll_checkpoints(fixture,dialogue,cartridge));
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
        // The Vita path batches tiles on an integer canvas before one display
        // copy. Check its pixels and repeated frames.
        SDL_SetWindowSize(SDL_RenderGetWindow(renderer),wide.bands().front().view.layout.width,240);
        SDL_RenderSetLogicalSize(renderer,wide.bands().front().view.layout.width,240);
        for(unsigned repeat=0;repeat<3;++repeat){
            SDL_SetRenderDrawColor(renderer,0,0,0,255);SDL_RenderClear(renderer);
            require(gpu.draw_to_window(wide,*cartridge,game->display().health_bar().rectangles()),"Direct window draw rejected");
            require(gpu.stats().copies>0 && (!repeat || gpu.stats().decoded_tiles==0),"Direct tile copies did not reuse immutable cached tiles");
            require(SDL_GetRenderTarget(renderer)==nullptr,"Direct window draw switched render targets");
            std::vector<std::uint32_t> direct(expected.size());
            require(SDL_RenderReadPixels(renderer,nullptr,SDL_PIXELFORMAT_ARGB8888,direct.data(),gpu.stats().width*4)==0,"Read direct window");
            image(output/("direct-"+std::to_string(scenes)+".ppm"),direct,gpu.stats().width);
            compare(direct,expected);
        }
        if(!scenes){
            // Enough palette variants to exercise bounded cache rollover,
            // without changing the game's state or proprietary fixture data.
            for(unsigned variant=0;variant<64;++variant){
                SideScrollFrame tinted(aspect);
                const_cast<std::vector<SideScrollBand>&>(tinted.bands())=wide.bands();
                tinted.complete();
                for(const auto& view:tinted.bands()){
                    auto& owned=const_cast<SideScrollBand&>(view); // mutable copy owned by this test
                    for(auto& color:owned.colors)color=(color+variant*17)&511;
                    for(auto& color:owned.live_colors)color=(color+variant*17)&511;
                }
                SDL_SetRenderDrawColor(renderer,0,0,0,255);SDL_RenderClear(renderer);
                require(gpu.draw_to_window(tinted,*cartridge,game->display().health_bar().rectangles()),"Palette cache rollover rejected a frame");
                std::vector<std::uint32_t> tint(expected.size());
                require(SDL_RenderReadPixels(renderer,nullptr,SDL_PIXELFORMAT_ARGB8888,tint.data(),gpu.stats().width*4)==0,"Read palette cache variant");
                compare(tint,test::render_sidescroll(tinted,cartridge->character_data(),game->display().health_bar().rectangles()));
            }
        }
        pixels+=unsigned(actual.size()+physical_pixels.size());++scenes;
        if(!replaced){auto changed=cartridge->character_data();for(unsigned tile=0;tile<8192;++tile)for(unsigned y=0;y<8;++y)std::swap(changed[tile*16+y],changed[tile*16+y+8]);
            golgo13::decomp::NativeCartridgeImage replacement(cartridge->program_data(),std::move(changed));auto* updated=gpu.draw(wide,replacement,game->display().health_bar().rectangles());require(updated,"Changed CHR atlas rejected");
            const auto replacement_expected=test::render_sidescroll(wide,replacement.character_data(),game->display().health_bar().rectangles());
            compare(read(renderer,updated,gpu.stats().width),replacement_expected);
            SDL_SetRenderDrawColor(renderer,0,0,0,255);SDL_RenderClear(renderer);
            require(gpu.draw_to_window(wide,replacement,game->display().health_bar().rectangles()) && gpu.stats().decoded_tiles>0,"Direct cache retained replaced CHR data");
            std::vector<std::uint32_t> replacement_direct(replacement_expected.size());
            require(SDL_RenderReadPixels(renderer,nullptr,SDL_PIXELFORMAT_ARGB8888,replacement_direct.data(),gpu.stats().width*4)==0,"Read replacement direct tiles");
            compare(replacement_direct,replacement_expected);replaced=true;}
    }
    // Test fractional display scaling after the integer-canvas contexts, so
    // host window resize events cannot interfere with their target readbacks.
    SDL_SetWindowSize(SDL_RenderGetWindow(renderer),960,544);
    for(const auto& capture:test::sidescroll_checkpoints(fixture,dialogue,cartridge)){
        auto game=std::make_unique<FrameRuntime>(cartridge);SideScrollFrame wide(AspectRatio::Wide16x9);
        game->set_sidescroll_output(&wide);require(game->restore(capture.checkpoint),"Restore Vita-size scene");
        game->configure_screen_fill(true);game->configure_health_bar(true);game->update(0);
        if(!wide.extended_ready())continue;
        const auto expected=test::render_sidescroll(wide,cartridge->character_data(),game->display().health_bar().rectangles());
        // Use the same final display transform on an independently rasterized
        // picture. No tile boundary should introduce a fractional crack.
        const int width=wide.bands().front().view.layout.width;
        SDL_RenderSetLogicalSize(renderer,width,240);
        require(gpu.draw_to_window(wide,*cartridge,game->display().health_bar().rectangles()),"Vita-size window draw rejected");
        std::vector<std::uint32_t> scaled(960*544),reference(scaled.size());
        require(SDL_RenderReadPixels(renderer,nullptr,SDL_PIXELFORMAT_ARGB8888,scaled.data(),960*4)==0,"Read Vita-size canvas");
        auto* raster=SDL_CreateTexture(renderer,SDL_PIXELFORMAT_ARGB8888,SDL_TEXTUREACCESS_STATIC,width,240);
        require(raster,"Create independent scaled reference");
        require(SDL_UpdateTexture(raster,nullptr,expected.data(),width*4)==0,"Upload independent scaled reference");
        SDL_SetRenderDrawColor(renderer,0,0,0,255);SDL_RenderClear(renderer);
        const SDL_FRect destination{0,0,float(width),240};
        require(SDL_RenderCopyF(renderer,raster,nullptr,&destination)==0,"Scale independent reference");
        require(SDL_RenderReadPixels(renderer,nullptr,SDL_PIXELFORMAT_ARGB8888,reference.data(),960*4)==0,"Read scaled reference");
        SDL_DestroyTexture(raster);compare(scaled,reference);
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
