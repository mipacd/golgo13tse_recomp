#define SDL_MAIN_HANDLED
#include "sdl_maze_renderer.hpp"
#include "capture_fixture.hpp"
#include "sdl_presenter.hpp"
#include "settings_profile.hpp"
#include <SDL.h>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
using namespace golgo13::native;
namespace {
void require(bool ok,const char* text){if(!ok)throw std::runtime_error(std::string(text)+": "+SDL_GetError());}
std::vector<std::uint8_t> load(const std::string& path){std::ifstream file(path,std::ios::binary);require(bool(file),"Missing assets");return {std::istreambuf_iterator<char>(file),std::istreambuf_iterator<char>()};}
void software(){
    auto* surface=SDL_CreateRGBSurfaceWithFormat(0,320,240,32,SDL_PIXELFORMAT_ARGB8888);require(surface,"Software surface");
    auto* renderer=SDL_CreateSoftwareRenderer(surface);require(renderer,"Software renderer");
    {
        SdlMazeRenderer maze(renderer);require(!maze.stats().supported,"Software 3D exposed");
        golgo::host::MazeSceneInput scene;scene.active=true;
        require(!maze.draw(scene,{}, {},0,golgo::host::MazeRenderResolution::Portable240,{},{}),"Software maze rasterization used");
    }
    SDL_DestroyRenderer(renderer);SDL_FreeSurface(surface);
    std::cout<<"Software renderer rejects 3D maze submission\n";
}
void gpu(SDL_Renderer* renderer,const std::string& assets,const std::string& fixture,const std::string& output){
    using namespace golgo::host;
    auto image=std::make_shared<const golgo13::decomp::NativeCartridgeImage>(load(assets+"/prg.bin"),load(assets+"/chr.bin"));
    SdlMazeRenderer maze(renderer);require(maze.stats().supported,"Acceleration capability changed");
    std::filesystem::create_directories(output);
    SDL_RenderSetLogicalSize(renderer,320,240);SDL_SetRenderDrawColor(renderer,11,22,33,255);
    const SDL_Rect clip{3,4,310,230};SDL_RenderSetClipRect(renderer,&clip);
    unsigned contexts=0,draws=0;
    for(const auto& capture:test::captured_checkpoints(fixture,image)){
        if(capture.checkpoint.session.scene.opening.prg_bank_shadow!=4)continue;
        auto game=std::make_unique<FrameRuntime>(image);require(game->restore(capture.checkpoint),"Restore capture");
        TileFrame frame;frame.capture_sprite_layers(true);game->set_tile_output(&frame,true);
        for(unsigned step=0;step<8;++step){
            require(game->update(0).status==golgo13::decomp::NativeStepStatus::Advanced,"Maze advance");
            const auto scene=game->maze_scene(frame);if(!scene.active)continue;
            const auto overlay=maze_sprite_overlay(frame,image->character_data(),maze_sprite_policy(game->session().scene().maze().state()));
            std::vector<std::uint8_t> before,after;std::string error;
            require(game->export_save(before,error),"Save before render");const auto pcm=game->display().pcm();
            for(unsigned quality=0;quality<4;++quality){
                auto* texture=maze.draw(scene,overlay,image->character_data(),step,static_cast<MazeRenderResolution>(quality),{},{});
                require(texture && maze.stats().active && maze.stats().triangles,"Missing GPU picture");
                require(SDL_GetRenderTarget(renderer)==nullptr,"Render target leaked");
                int w=0,h=0;SDL_RenderGetLogicalSize(renderer,&w,&h);require(w==320 && h==240,"Logical size leaked");
                SDL_Rect actual{};SDL_RenderGetClipRect(renderer,&actual);
                require(SDL_RenderIsClipEnabled(renderer) && actual.x==clip.x && actual.y==clip.y && actual.w==clip.w && actual.h==clip.h,"Clip leaked");
                Uint8 r,g,b,a;SDL_GetRenderDrawColor(renderer,&r,&g,&b,&a);require(r==11 && g==22 && b==33,"Draw color leaked");
                int width=0,height=0;SDL_QueryTexture(texture,nullptr,nullptr,&width,&height);
                require(height==(quality<3 ? 240*(quality+1) : 480) && width==height*4/3,"Quality target size differs");
                if(step==0 && quality==1){
                    auto* surface=SDL_CreateRGBSurfaceWithFormat(0,width,height,32,SDL_PIXELFORMAT_ARGB8888);require(surface,"Capture surface");
                    SDL_SetRenderTarget(renderer,texture);SDL_RenderSetLogicalSize(renderer,0,0);SDL_RenderSetClipRect(renderer,nullptr);
                    require(SDL_RenderReadPixels(renderer,nullptr,SDL_PIXELFORMAT_ARGB8888,surface->pixels,surface->pitch)==0,"GPU capture");
                    const auto* pixels=static_cast<const std::uint32_t*>(surface->pixels);unsigned colored=0;
                    for(int y=0;y<height;++y)for(int x=0;x<width;++x)colored+=(pixels[y*(surface->pitch/4)+x]&0xFFFFFF)!=0;
                    require(colored>unsigned(width*height/8),"GPU picture is empty");
                    require(SDL_SaveBMP(surface,(output+"/maze-"+std::to_string(contexts)+".bmp").c_str())==0,"Save GPU picture");
                    SDL_FreeSurface(surface);SDL_SetRenderTarget(renderer,nullptr);SDL_RenderSetLogicalSize(renderer,320,240);SDL_RenderSetClipRect(renderer,&clip);
                }
                ++draws;
            }
            require(game->export_save(after,error) && before==after && pcm==game->display().pcm(),"GPU presentation advanced game/audio");
        }
        maze.reset();++contexts;
    }
    require(contexts==7 && draws,"GPU maze coverage missing");
    std::cout<<contexts<<" captured contexts, "<<draws<<" hardware draws, four resolutions, renderer-state restoration and exact game/audio preservation\n";
}
void host(const std::string& assets,const std::string& fixture,const std::string& output){
    auto image=std::make_shared<const golgo13::decomp::NativeCartridgeImage>(load(assets+"/prg.bin"),load(assets+"/chr.bin"));
    const auto config=output+"/host.cfg";
    NativeSettings settings;settings.input.keys[8]={BindingKind::Key,SDL_SCANCODE_ESCAPE};settings.maze_3d=true;
    {std::ofstream file(config);require(write_native_settings(file,"SDL2",settings),"Write host preferences");}
    SdlPresenter presenter(true,false,config);auto game=std::make_unique<FrameRuntime>(image);
    const auto captures=test::captured_checkpoints(fixture,image);
    const auto captured=std::find_if(captures.begin(),captures.end(),[](const auto& c){return c.checkpoint.session.scene.opening.prg_bank_shadow==4;});
    require(captured!=captures.end() && game->restore(captured->checkpoint),"Host restore maze");presenter.attach_game(*game);
    const auto result=game->update(0);presenter.completed_update(result);presenter.present(game->display());
    require(presenter.maze_render_stats().supported && presenter.maze_render_stats().active,"Saved 3D setting did not reach host renderer");
    std::vector<std::uint8_t> before,after;std::string error;require(game->export_save(before,error),"Host save");
    presenter.present(game->display());presenter.save_frame(output+"/host.bmp");
    require(game->export_save(after,error) && before==after,"Extra 3D host presentation advanced simulation");
    std::cout<<"Native SDL host restores V15 3D preference, renders GPU maze, saves picture and preserves paused game state\n";
}
}
int main(int argc,char** argv){
    SDL_SetMainReady();
    try{
        require(SDL_Init(SDL_INIT_VIDEO)==0,"SDL init");software();
        if(argc==2 && std::string(argv[1])=="--software"){SDL_Quit();return 0;}
        require(argc==4,"Expected assets/fixture/output");
        auto* window=SDL_CreateWindow("Native GPU maze test",0,0,640,480,SDL_WINDOW_HIDDEN);require(window,"Hidden GPU window");
        auto* renderer=SDL_CreateRenderer(window,-1,SDL_RENDERER_ACCELERATED|SDL_RENDERER_TARGETTEXTURE);
        if(!renderer){SDL_DestroyWindow(window);SDL_Quit();std::cout<<"Accelerated renderer unavailable\n";return 77;}
        gpu(renderer,argv[1],argv[2],argv[3]);SDL_DestroyRenderer(renderer);SDL_DestroyWindow(window);SDL_Quit();
        host(argv[1],argv[2],argv[3]);
    }catch(const std::exception& error){std::cerr<<error.what()<<'\n';SDL_Quit();return 1;}
}
