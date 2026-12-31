#define SDL_MAIN_HANDLED
#include "frame_runtime.hpp"
#include "rom_loader.hpp"
#include "display_palette.hpp"
#include "wave_file.hpp"
#ifdef GOLGO_PLATFORM_VITA
#include "vita_platform.hpp"
#endif
#ifdef GOLGO_NATIVE_SDL
#include "sdl_presenter.hpp"
#include "sdl_startup_error.hpp"
#include <SDL.h>
#endif
#include <chrono>
#include <cstdio>
#include <fstream>
#include <filesystem>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>
#ifndef GOLGO_VERSION
#define GOLGO_VERSION "development"
#endif

namespace {
std::vector<std::uint8_t> load(const std::string& path) {
    std::ifstream file(path,std::ios::binary);
    if (!file) throw std::runtime_error("cannot read "+path);
    return {std::istreambuf_iterator<char>(file),std::istreambuf_iterator<char>()};
}
void screenshot(const std::string& path,const golgo13::native::FrameDevices& display) {
    std::ofstream file(path,std::ios::binary);
    if (!file) throw std::runtime_error("cannot write "+path);
    file<<"P6\n256 240\n255\n";
    for(const auto index:display.pixels()) {
        const auto color=golgo13::native::display_palette[index&511];
        const char rgb[]{static_cast<char>(color>>16),static_cast<char>(color>>8),static_cast<char>(color)};
        file.write(rgb,3);
    }
}
}
int main(int argc,char** argv) {
    bool window=false,hidden=false;
    try {
        std::string assets,image,trace,wav_path,input_path,rom_path;
        unsigned frames=3600;bool demo=false,realtime=false,explicit_window=false,diagnostic=false,explicit_frames=false;
        for(int i=1;i<argc;++i) {
            const std::string arg=argv[i];
            if(arg=="--version"){std::printf("Golgo 13: Top Secret Episode %s\n",GOLGO_VERSION);return 0;}
            if(arg=="--help"){
                std::puts("Golgo 13: Top Secret Episode\nPlace golgo13tse.nes beside the executable and launch without arguments.\nOptional: decensor.ips and shaders/ beside the executable.\nDeveloper options: --rom FILE, --assets DIR, --headless, --frames N, --window, --hidden, --realtime, --demo-input, --input-config FILE, --trace FILE, --screenshot FILE.ppm, --audio-wav FILE.wav");
                return 0;
            }
            if(arg=="--assets" && i+1<argc){assets=argv[++i];diagnostic=true;}
            else if(arg=="--rom" && i+1<argc)rom_path=argv[++i];
            else if(arg=="--frames" && i+1<argc){frames=static_cast<unsigned>(std::stoul(argv[++i]));explicit_frames=true;diagnostic=true;}
            else if(arg=="--screenshot" && i+1<argc)image=argv[++i];
            else if(arg=="--trace" && i+1<argc)trace=argv[++i];
            else if(arg=="--audio-wav" && i+1<argc)wav_path=argv[++i];
            else if(arg=="--input-config" && i+1<argc)input_path=argv[++i];
            else if(arg=="--demo-input")demo=true;
            else if(arg=="--headless")diagnostic=true;
            else if(arg=="--window"){window=true;explicit_window=true;}
            else if(arg=="--hidden"){window=true;hidden=true;explicit_window=true;}
            else if(arg=="--realtime")realtime=true;
            else throw std::runtime_error("usage: golgo13 [--rom FILE | --assets DIR] [--headless] [--frames N] [--window|--hidden] [--realtime] [--demo-input] [--input-config FILE] [--trace FILE] [--screenshot FILE.ppm] [--audio-wav FILE.wav]");
        }
        if(!assets.empty() && !rom_path.empty())throw std::runtime_error("Choose either --rom or --assets.");
        diagnostic=diagnostic || demo || !image.empty() || !trace.empty() || !wav_path.empty();
#ifdef GOLGO_PLATFORM_VITA
        golgo13::native::vita::initialize();
        std::filesystem::path executable_directory="app0:/";
#else
        std::filesystem::path executable_directory=std::filesystem::absolute(argv[0]).parent_path();
#endif
#ifdef GOLGO_NATIVE_SDL
        SDL_SetMainReady();
        if(char* base=SDL_GetBasePath()){executable_directory=std::filesystem::u8path(base);SDL_free(base);}
        if(!diagnostic && !explicit_window){window=true;realtime=true;if(!explicit_frames)frames=0;}
#endif
#ifdef GOLGO_PLATFORM_VITA
        const auto cartridge_path=rom_path.empty() ? std::filesystem::path(golgo13::native::vita::rom_file) : std::filesystem::u8path(rom_path);
        if(!std::filesystem::exists(cartridge_path))throw std::runtime_error(
            "ROM not found.\n\nCopy your unmodified North American ROM to:\n"+
            cartridge_path.string()+"\n\nThen launch the game again.");
        const auto data=golgo13::native::load_cartridge_rom(cartridge_path);
#else
        const auto data=!assets.empty() ?
            std::make_shared<const golgo13::decomp::NativeCartridgeImage>(load(assets+"/prg.bin"),load(assets+"/chr.bin")) :
            golgo13::native::load_cartridge_rom(rom_path.empty() ? golgo13::native::find_cartridge_rom(executable_directory) : std::filesystem::u8path(rom_path));
#endif
#ifdef GOLGO_NATIVE_SDL
        std::unique_ptr<golgo13::native::SdlPresenter> presenter;
        if(window)presenter=std::make_unique<golgo13::native::SdlPresenter>(hidden,realtime,input_path);
#else
        if(window || realtime)throw std::runtime_error("This build has no SDL host; configure GOLGO_NATIVE_SDL=ON");
#endif
        auto runtime=std::make_unique<golgo13::native::FrameRuntime>(data);
        auto& game=*runtime;game.reset();
#ifdef GOLGO_NATIVE_SDL
        if(presenter)presenter->attach_game(game);
#endif
        std::unique_ptr<golgo13::native::WaveFile> wav;
        if(!wav_path.empty())wav=std::make_unique<golgo13::native::WaveFile>(wav_path,game.display().audio().state().sample_rate);
        std::ofstream log;if(!trace.empty()){log.open(trace);if(!log)throw std::runtime_error("cannot open trace");}
        const auto begin=std::chrono::steady_clock::now();
        golgo13::native::NativeFrameResult last;
        for(unsigned tick=0;tick<frames || (window && frames==0);) {
            unsigned due=1;std::uint8_t physical_buttons=0;
#ifdef GOLGO_NATIVE_SDL
            if(presenter) {
                const auto physical=presenter->input();if(physical.quit)break;
                if(physical.paused){presenter->updates_due(false);presenter->present(game.display(),true);presenter->wait_for_tick();continue;}
                physical_buttons=physical.buttons;
                if(realtime)due=presenter->updates_due(true);
            }
#endif
            for(unsigned update=0;update<due && (tick<frames || (window && frames==0));++update) {
            const auto& ram=game.memory().cpu_ram;
            auto held=physical_buttons;
#ifdef GOLGO_NATIVE_SDL
            if(presenter && !demo)held=presenter->buttons_for_update();
#endif
            // Sample physical controls once per host iteration. Development
            // controls remain indexed by game update, never display refresh.
            const std::uint8_t input=!demo ? held : ram[0xFB]==5 ? ((tick&7)==0 ? 8 : 0) :
                ram[0xFB]==3 ? ((tick&7)==0 ? ((ram[0x418]&15)==3 ? 2 : 1) : 0) : 0x81;
            try {last=game.update(input);}
            catch(const std::exception& error) {
#ifdef GOLGO_NATIVE_SDL
                if(presenter){std::fprintf(stderr,"Native game stopped: %s\n",error.what());presenter->game_stopped(error.what());break;}
#endif
                throw;
            }
            ++tick;
            if(log)log<<(tick-1)<<' '<<unsigned(last.route)<<' '<<unsigned(last.phase)<<' '<<unsigned(last.room)<<' '<<unsigned(ram[0x500])<<' '<<unsigned(ram[0x501])
                <<' '<<unsigned(ram[0x418])<<' '<<unsigned(ram[0x410])<<' '<<unsigned(ram[0x411])<<' '<<unsigned(ram[0x10B])<<' '<<unsigned(ram[0x10D])<<'\n';
            if(last.status!=golgo13::decomp::NativeStepStatus::Advanced) {
                std::fprintf(stderr,"Unsupported native frame %u: route=%u phase=%u room=%u engine_phase=%u X=%u\n",
                    tick-1,last.route,last.phase,last.room,ram[0x500],game.session().execution().cpu_x);
                if(!image.empty())screenshot(image,game.display());
#ifdef GOLGO_NATIVE_SDL
                if(presenter){presenter->game_stopped("UNSUPPORTED NATIVE FRAME / LOAD A SAVE");break;}
#endif
                return 2;
            }
#ifdef GOLGO_NATIVE_SDL
            if(presenter)presenter->completed_update(last);
#endif
            if(wav)wav->write(game.display().pcm().data(),game.display().pcm().size());
#ifdef GOLGO_NATIVE_SDL
            if(presenter && presenter->game_paused())break;
#endif
            }
#ifdef GOLGO_NATIVE_SDL
            if(presenter){presenter->present(game.display());if(realtime)presenter->wait_for_tick();}
#endif
        }
        const auto seconds=std::chrono::duration<double>(std::chrono::steady_clock::now()-begin).count();
        std::printf("Native frames=%llu elapsed=%.6f fps=%.2f route=%u phase=%u room=%u\n",
            static_cast<unsigned long long>(last.frame),seconds,last.frame/seconds,last.route,last.phase,last.room);
        std::printf("Native PSG samples=%llu waveform_events=%llu\n",
            static_cast<unsigned long long>(game.display().audio().state().samples),
            static_cast<unsigned long long>(game.display().audio().state().event_iterations));
#ifdef GOLGO_NATIVE_SDL
        if(presenter)std::printf("Native device audio frames=%llu\n",static_cast<unsigned long long>(presenter->audio_frames_submitted()));
        if(presenter)std::printf("Native display frames=%llu\n",static_cast<unsigned long long>(presenter->display_frames()));
#endif
        if(!image.empty())screenshot(image,game.display());
        if(wav)wav->finish();
        return 0;
    } catch(const std::exception& error) {
#ifdef GOLGO_PLATFORM_VITA
        golgo13::native::vita::log("[fatal] %s\n",error.what());
#endif
        std::fprintf(stderr,"%s\n",error.what());
#ifdef GOLGO_NATIVE_SDL
#ifdef GOLGO_PLATFORM_VITA
        if(!golgo13::native::show_startup_error(error.what(),"VITA gxm",true))
            golgo13::native::vita::log("[startup screen] %s\n",SDL_GetError());
#else
        if(window && !hidden)SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR,"Golgo 13",error.what(),nullptr);
#endif
#endif
        return 1;
    }
}
