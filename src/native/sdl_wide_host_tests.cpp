#define SDL_MAIN_HANDLED
#include "sdl_presenter.hpp"
#include "sdl_sidescroll_renderer.hpp"
#include "sdl_texture_history.hpp"
#include "sidescroll_capture_fixture.hpp"
#include "sidescroll_test_renderer.hpp"
#include "settings_profile.hpp"
#include <SDL.h>
#include <filesystem>
#include <fstream>
#include <iostream>
using namespace golgo13::native;
namespace {
void require(bool ok,const char* why){if(!ok)throw std::runtime_error(std::string(why)+": "+SDL_GetError());}
std::vector<std::uint8_t> load(const std::string& path){std::ifstream f(path,std::ios::binary);require(bool(f),"Missing assets");return {std::istreambuf_iterator<char>(f),std::istreambuf_iterator<char>()};}
SDL_Window* window(){for(unsigned id=1;id<8192;++id)if(auto* w=SDL_GetWindowFromID(id))return w;throw std::runtime_error("Missing window");}
std::vector<std::uint32_t> read_bmp(const std::string& path,unsigned width,unsigned height){
    auto* bmp=SDL_LoadBMP(path.c_str());require(bmp,"Read host image");auto* surface=SDL_ConvertSurfaceFormat(bmp,SDL_PIXELFORMAT_ARGB8888,0);SDL_FreeSurface(bmp);
    require(surface && unsigned(surface->w)==width && unsigned(surface->h)==height,"Host image size differs");
    std::vector<std::uint32_t> result(width*height);
    for(unsigned y=0;y<height;++y)std::copy_n(reinterpret_cast<const std::uint32_t*>(static_cast<const std::uint8_t*>(surface->pixels)+y*surface->pitch),width,result.begin()+y*width);
    SDL_FreeSurface(surface);return result;
}
void compare(const std::vector<std::uint32_t>& a,const std::vector<std::uint32_t>& b){require(a.size()==b.size(),"Host picture length differs");
    for(unsigned i=0;i<a.size();++i)for(unsigned shift:{0,8,16})if(std::abs(int((a[i]>>shift)&255)-int((b[i]>>shift)&255))>1)
        throw std::runtime_error("Host pixel differs at "+std::to_string(i)+" actual="+std::to_string(a[i])+" expected="+std::to_string(b[i]));}
void history(SDL_Renderer* renderer){
    auto* source=SDL_CreateTexture(renderer,SDL_PIXELFORMAT_ARGB8888,SDL_TEXTUREACCESS_TARGET,4,4);require(source,"History source");
    SdlTextureHistory frames(renderer);
    const auto push=[&](Uint8 red,std::uint64_t scene){SDL_SetRenderTarget(renderer,source);SDL_SetRenderDrawColor(renderer,red,0,0,255);SDL_RenderClear(renderer);SDL_SetRenderTarget(renderer,nullptr);require(frames.push(source,4,4,scene),"History push");};
    push(20,1);push(220,1);
    for(double alpha:{0.,.25,.5,.75,1.}){
        auto* picture=frames.present(alpha,true);require(picture,"History blend");SDL_SetRenderTarget(renderer,picture);
        std::uint32_t pixels[16]{};require(SDL_RenderReadPixels(renderer,nullptr,SDL_PIXELFORMAT_ARGB8888,pixels,16)==0,"History read");
        for(auto pixel:pixels)require(std::abs(int((pixel>>16)&255)-int(20+200*alpha))<=1,"History temporal color differs");SDL_SetRenderTarget(renderer,nullptr);
    }
    push(80,2);auto* picture=frames.present(.5,true);SDL_SetRenderTarget(renderer,picture);std::uint32_t pixels[16]{};
    require(SDL_RenderReadPixels(renderer,nullptr,SDL_PIXELFORMAT_ARGB8888,pixels,16)==0 && ((pixels[0]>>16)&255)==80,"History blended across scene cut");
    SDL_SetRenderTarget(renderer,nullptr);frames.reset();require(!frames.present(.5,true),"History survived reset");SDL_DestroyTexture(source);
}
void run(const std::string& assets,const std::string& fixture,const std::string& dialogue,const std::string& output){
    namespace fs=std::filesystem;using golgo::host::AspectRatio;fs::create_directories(output);
    auto image=std::make_shared<const golgo13::decomp::NativeCartridgeImage>(load(assets+"/prg.bin"),load(assets+"/chr.bin"));
    const auto captures=test::sidescroll_checkpoints(fixture,dialogue,image);unsigned extended=0,centered=0;
    for(auto aspect:{AspectRatio::Wide16x9,AspectRatio::Wide21x9}){
        const unsigned width=aspect==AspectRatio::Wide16x9 ? 427 : 560,physical_width=width*2;
        const auto config=output+"/host-"+std::to_string(width)+".cfg";
        NativeSettings settings;settings.input.keys[8]={BindingKind::Key,SDL_SCANCODE_ESCAPE};settings.aspect=aspect;settings.health_bar=true;
        {std::ofstream f(config);require(write_native_settings(f,"SDL2",settings),"Write wide settings");}
        SdlPresenter host(true,false,config);auto game=std::make_unique<FrameRuntime>(image);game->reset();host.attach_game(*game);
        require(host.sidescroll_render_stats().supported,"Hardware widescreen unsupported");
        SDL_SetWindowSize(window(),physical_width,480);host.input();history(SDL_GetRenderer(window()));
        for(const auto& capture:captures)for(bool fill:{false,true}){
            auto reference=std::make_unique<FrameRuntime>(image);SideScrollFrame commands(aspect);
            reference->set_sidescroll_output(&commands);
            require(game->restore(capture.checkpoint) && reference->restore(capture.checkpoint),"Restore host context");
            reference->configure_actor_viewport(static_cast<golgo13::decomp::ViewportAspect>(aspect));
            game->configure_health_bar(true);reference->configure_health_bar(true);
            game->configure_screen_fill(fill);reference->configure_screen_fill(fill);
            const auto result=game->update(0),control=reference->update(0);require(result.status==control.status,"Host changed update status");host.completed_update(result);
            std::vector<std::uint8_t> before,after;std::string error;require(game->export_save(before,error),"Save host control");
            host.present(game->display());host.present(game->display());const auto path=output+"/host.bmp";host.save_frame(path);
            require(game->export_save(after,error) && before==after,"Extra host presentation changed game");
            const bool wide=commands.ready() && !commands.bands().empty() && std::all_of(commands.bands().begin(),commands.bands().end(),[](const auto& b){return b.background_valid && b.view.layout.extended;});
            std::vector<std::uint32_t> expected;
            if(wide){expected=test::render_sidescroll(commands,image->character_data(),reference->display().health_bar().rectangles(),physical_width,480);++extended;}
            else {
                std::array<std::uint32_t,256*240> native{};for(unsigned i=0;i<native.size();++i)native[i]=display_palette[reference->display().pixels()[i]&511];reference->display().health_bar().paint(native);
                expected.assign(physical_width*480,0xff000000);
                for(unsigned y=0;y<480;++y)for(unsigned x=0;x<640;++x)expected[y*physical_width+(width-320)+x]=native[(y/2)*256+unsigned((x+.5)*256/640)];++centered;
            }
            try {compare(read_bmp(path,physical_width,480),expected);}
            catch(const std::exception& failure){
                std::cerr<<"Context "<<capture.name<<" aspect="<<unsigned(aspect)<<" fill="<<fill<<" wide="<<wide<<'\n';
                auto* surface=SDL_CreateRGBSurfaceWithFormatFrom(expected.data(),physical_width,480,32,physical_width*4,SDL_PIXELFORMAT_ARGB8888);
                if(surface){SDL_SaveBMP(surface,(output+"/expected.bmp").c_str());SDL_FreeSurface(surface);}throw;
            }
        }
    }
    require(extended==24 && centered>0,"Missing wide/native scene coverage");
    const auto maze=std::find_if(captures.begin(),captures.end(),[](const auto& c){return c.checkpoint.session.scene.opening.prg_bank_shadow==4;});
    require(maze!=captures.end(),"Missing sidebar fixture");
    for(auto aspect:{AspectRatio::Wide16x9,AspectRatio::Wide21x9}){
        const unsigned width=aspect==AspectRatio::Wide16x9 ? 427 : 560;
        const auto config=output+"/sidebar.cfg";NativeSettings settings;settings.input.keys[8]={BindingKind::Key,SDL_SCANCODE_ESCAPE};settings.aspect=aspect;settings.maze_map=golgo::host::MazeMapDisplay::Sidebar;
        {std::ofstream f(config);require(write_native_settings(f,"SDL2",settings),"Write sidebar settings");}
        SdlPresenter host(true,false,config);auto game=std::make_unique<FrameRuntime>(image);require(game->restore(maze->checkpoint),"Restore sidebar maze");host.attach_game(*game);
        SDL_SetWindowSize(window(),width*2,480);host.input();host.completed_update(game->update(0));
        const auto check=[&](bool visible){host.present(game->display());const auto path=output+"/sidebar.bmp";host.save_frame(path);const auto pixels=read_bmp(path,width*2,480);
            bool red=false;for(unsigned y=0;y<480;++y)for(unsigned x=width+320;x<width*2;++x)red=red || (pixels[y*width*2+x]&0xffffff)==0xff3939;
            require(red==visible,"Sidebar visibility/player arrow differs");};
        check(true);auto rules=game->gameplay_rules();rules.challenge=true;require(game->configure_gameplay_rules(rules),"Challenge policy rejected");check(false);
    }
    std::cout<<"Native SDL host: "<<extended<<" wide and "<<centered<<" centered contexts; V16 preference, Fill Screen, dialogue, HUD, GPU history and unchanged presentation saves passed\n";
}
}
int main(int argc,char** argv){try{require(argc==5,"Expected assets/fixture/dialogue/output");run(argv[1],argv[2],argv[3],argv[4]);}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
