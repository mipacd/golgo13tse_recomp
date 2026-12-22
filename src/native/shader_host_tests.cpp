#define SDL_MAIN_HANDLED
#include "sdl_presenter.hpp"
#include "settings_profile.hpp"
#include "checkpoint_codec.hpp"
#include "capture_fixture.hpp"
#include <SDL.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>

using namespace golgo13::native;
using namespace golgo13::decomp;
using namespace golgo::host;
namespace {
void require(bool value,const std::string& why){if(!value)throw std::runtime_error(why+": "+SDL_GetError());}
std::vector<std::uint8_t> bytes(const std::string& path){std::ifstream file(path,std::ios::binary);require(bool(file),"Missing shader host assets");return {std::istreambuf_iterator<char>(file),std::istreambuf_iterator<char>()};}
void write(const std::filesystem::path& path,const std::string& text){std::ofstream file(path,std::ios::binary);file<<text;require(bool(file),"Cannot write private shader fixture");}
std::vector<std::uint8_t> save(const FrameRuntime& game){std::vector<std::uint8_t> value;std::string error;require(game.export_save(value,error),error);return value;}
std::vector<std::uint32_t> picture(SdlPresenter& presenter,const std::filesystem::path& path){
    presenter.save_frame(path.string());auto* bitmap=SDL_LoadBMP(path.string().c_str());require(bitmap,"Cannot read shader host BMP");
    auto* image=SDL_ConvertSurfaceFormat(bitmap,SDL_PIXELFORMAT_ARGB8888,0);SDL_FreeSurface(bitmap);require(image,"Cannot decode shader host BMP");
    std::vector<std::uint32_t> value(image->w*image->h);
    for(int y=0;y<image->h;++y){const auto* row=reinterpret_cast<const std::uint32_t*>(static_cast<const std::uint8_t*>(image->pixels)+y*image->pitch);for(int x=0;x<image->w;++x)value[y*image->w+x]=row[x]&0xFFFFFF;}
    SDL_FreeSurface(image);return value;
}
void fixtures(const std::filesystem::path& root){
    std::filesystem::create_directories(root);
    const std::string vertex="varying vec2 uv;\n#ifdef VERTEX\nattribute vec2 VertexCoord;attribute vec2 TexCoord;uniform mat4 MVPMatrix;void main(){gl_Position=MVPMatrix*vec4(VertexCoord,0.,1.);uv=TexCoord;}\n#else\nuniform sampler2D Texture;\n";
    write(root/"identity.glsl",vertex+"void main(){gl_FragColor=texture2D(Texture,uv);}\n#endif\n");
    write(root/"invert.glsl",vertex+"void main(){gl_FragColor=vec4(1.-texture2D(Texture,uv).rgb,1.);}\n#endif\n");
    write(root/"identity.glslp","shaders=1\nshader0=identity.glsl\nscale_type0=source\nscale0=1\n");
    write(root/"invert.glslp","shaders=1\nshader0=invert.glsl\nscale_type0=source\nscale0=1\n");
    write(root/"broken.glsl","this is not valid GLSL\n");
}
void checks(const std::shared_ptr<const NativeCartridgeImage>& assets,const std::string& captures,const std::filesystem::path& output){
    const auto root=output/"shaders";fixtures(root);
    const auto contexts=test::captured_checkpoints(captures,assets);unsigned scenes=0;std::uint64_t compared=0;
    for(auto aspect:{AspectRatio::Native,AspectRatio::Wide16x9,AspectRatio::Wide21x9}){
        const auto folder=output/std::to_string(unsigned(aspect));std::filesystem::create_directories(folder);
        NativeSettings settings;settings.aspect=aspect;settings.maze_3d=true;settings.shaders={"identity.glslp"};
        settings.audio_rendering=FrameRuntime::fm_audio_available() ? AudioRendering::Opl3 : AudioRendering::Nes;
        settings.input.keys[8]={BindingKind::Key,SDL_SCANCODE_ESCAPE};
        const auto config=folder/"settings.cfg";{std::ofstream file(config);require(write_native_settings(file,"SDL2",settings),"Cannot write shader startup preferences");}
        SdlPresenter presenter(true,false,config.string(),{},root.string());require(presenter.shaders_supported() && presenter.shader_passes()==1,"Native shader startup preference unavailable");
        auto game=std::make_unique<FrameRuntime>(assets);game->reset();presenter.attach_game(*game);
        for(const auto& context:contexts){
            require(game->restore(context.checkpoint),"Cannot restore annotated shader scene");
            const auto result=game->update(0);require(result.status==NativeStepStatus::Advanced,"Annotated shader scene unsupported");presenter.completed_update(result);
            const auto before=save(*game);std::string error;
            require(presenter.apply_shader_chain({"identity.glslp"},error),error);presenter.present(game->display());const auto identity=picture(presenter,folder/"identity.bmp");
            require(presenter.apply_shader_chain({"invert.glslp"},error),error);presenter.present(game->display());const auto inverted=picture(presenter,folder/"invert.bmp");
            require(presenter.apply_shader_chain({"invert.glslp","invert.glslp"},error) && presenter.shader_passes()==2,error);
            presenter.present(game->display());const auto twice=picture(presenter,folder/"twice.bmp");
            require(identity==twice,"Two native shader passes changed source colors/orientation");
            require(identity.size()==inverted.size(),"Shader changed output geometry");
            unsigned changed=0;for(std::size_t pixel=0;pixel<identity.size();++pixel){
                require(inverted[pixel]==identity[pixel] || inverted[pixel]==(identity[pixel]^0xFFFFFF),"Shader corrupted native content or unfiltered border");
                changed+=identity[pixel]!=inverted[pixel];
            }
            require(changed>identity.size()/4,"Shader failed to cover the game pane");
            require(!presenter.apply_shader_chain({"broken.glsl"},error) && presenter.shader_passes()==2,"Failed shader replaced active native chain");
            presenter.present(game->display());require(picture(presenter,folder/"rollback.bmp")==twice,"Failed shader changed native output");
            require(save(*game)==before,"Shader presentation changed game/PSG/FM continuation");
            compared+=identity.size()*3;++scenes;
        }
    }
    require(scenes==66,"Lost annotated/aspect shader host contexts");
    std::cout<<scenes<<" native shader host contexts, "<<compared<<" pixel comparisons; exact double inversion, rollback and unchanged game/PSG/FM saves\n";
}
}
int main(int argc,char** argv){try{
    require(argc==4,"Expected assets, captures and output");auto assets=std::make_shared<const NativeCartridgeImage>(bytes(std::string(argv[1])+"/prg.bin"),bytes(std::string(argv[1])+"/chr.bin"));
    checks(assets,argv[2],argv[3]);
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
