#define SDL_MAIN_HANDLED
#include "sdl_presenter.hpp"
#include "display_palette.hpp"
#include "input_menu.hpp"
#include "save_files.hpp"
#include "content_assets.hpp"
#include "gameplay_settings.hpp"
#include "feedback_output.hpp"
#include "maze_run_overlay.hpp"
#include "refresh_presenter.hpp"
#include "sdl_maze_renderer.hpp"
#include "sdl_sidescroll_renderer.hpp"
#include "sdl_texture_history.hpp"
#include "host_capabilities.hpp"
#include "sdl_input_defaults.hpp"
#include "sdl_renderer_setup.hpp"
#ifdef GOLGO_PLATFORM_VITA
#include "vita_platform.hpp"
#endif
#ifdef GOLGO_NATIVE_SHADERS
#include "sdl_shader_renderer.hpp"
#endif
#include <SDL.h>
#include <algorithm>
#include <array>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <stdexcept>

namespace golgo13::native {
namespace {
InputProfile defaults() {
    return sdl_input_defaults(!host_capabilities().keyboard);
}
}
struct SdlPresenter::Impl : NativeMenuHost {
    SDL_Window* window=nullptr;
    SDL_Renderer* renderer=nullptr;
    SDL_Texture* texture=nullptr;
    SDL_Texture* displayed_texture=nullptr;
    std::unique_ptr<SdlMazeRenderer> maze_renderer;
    std::unique_ptr<SdlSideScrollRenderer> wide_renderer;
    std::unique_ptr<SdlTextureHistory> wide_history;
#ifdef GOLGO_NATIVE_SHADERS
    std::unique_ptr<SdlShaderRenderer> shader_renderer;
    std::filesystem::path shader_directory;
    std::vector<std::string> selected_shaders;
    std::uint64_t shader_last_frame=0,shader_scene=~std::uint64_t(0);
    bool shader_output_available=true;
#endif
    SideScrollFrame wide_frame;
    MazeMapOverlay sidebar;
    golgo::host::AspectRatio aspect=golgo::host::AspectRatio::Native;
    std::uint64_t wide_last_frame=0;
    bool displayed_wide=false;
    TileFrame maze_tiles;
    bool maze_3d=false;
    golgo::host::MazeRenderResolution maze_resolution=golgo::host::MazeRenderResolution::Standard480;
    std::uint64_t game_frame=0;
    SDL_GameController* controller=nullptr;
    SDL_AudioDeviceID audio=0;
    SDL_AudioSpec audio_format{};
    golgo::host::AudioExpander audio_expander;
    golgo::host::AudioChannels channel_layout=golgo::host::AudioChannels::Mono;
    golgo::host::AudioRendering audio_rendering=golgo::host::AudioRendering::Nes;
    bool audio_started=false;
    bool audio_muted=false,focused=true,quit_requested=false;
    std::filesystem::path profile_path;
    std::filesystem::path patch_path;
    bool startup_decensor=false;
    bool startup_maze_turn_audio=false;
    golgo::host::CheatSettings startup_cheats{};
    golgo::host::Difficulty startup_difficulty=golgo::host::Difficulty::Normal;
    FeedbackOutput feedback_output;
    std::unique_ptr<NativeInputMenu> menu;
    std::unique_ptr<NativeFileSaves> saves;
    FrameRuntime* game=nullptr;
    MazeRunOverlay run_overlay;
    bool failed=false;
    std::string failure;
    std::uint64_t audio_frames=0;
    std::array<std::uint32_t,256*240> pixels{};
    std::uint64_t deadline=0,frequency=0;
    bool paced=false,hidden=false,vsync_supported=false,vsync=false;
    double refresh_hz=60;
    golgo::host::FrameRate framerate=golgo::host::FrameRate::Default;
    golgo::host::FrameAccumulator clock;
    golgo::host::FrameInterpolator interpolation;
    std::uint64_t sample_time=0,last_picture=0,presented=0;
    MappedInput sampled_input{};
    std::uint16_t pending_buttons=0;
    struct WindowPlacement {int x=0,y=0,width=960,height=720;bool maximized=false,valid=false;} placement;
    bool window_modes_available() const override {return window && host_capabilities().window_modes;}
    std::string display_setting_name() const override {return host_capabilities().window_modes ? "WINDOW MODE" : "DISPLAY";}
    std::string display_label(golgo::host::DisplayMode mode) const override {
        if(!host_capabilities().window_modes)return "960 X 544";
        return NativeMenuHost::display_label(mode);
    }
    unsigned aspect_ratio_count() const override {return host_capabilities().aspects;}
    golgo::host::DisplayMode window_mode() const override {
        const auto flags=SDL_GetWindowFlags(window);
        return (flags&SDL_WINDOW_FULLSCREEN_DESKTOP)==SDL_WINDOW_FULLSCREEN_DESKTOP ? golgo::host::DisplayMode::Borderless :
            flags&SDL_WINDOW_FULLSCREEN ? golgo::host::DisplayMode::Fullscreen : golgo::host::DisplayMode::Windowed;
    }
    void invalidate_presentation() {
        clock={};interpolation.reset();last_picture=0;sample_time=0;deadline=SDL_GetPerformanceCounter();
        if(maze_renderer)maze_renderer->reset();displayed_texture=texture;
        maze_tiles.begin();
        if(wide_history)wide_history->reset();wide_last_frame=0;displayed_wide=false;
#ifdef GOLGO_NATIVE_SHADERS
        if(shader_renderer)shader_renderer->reset_temporal();shader_last_frame=0;
#endif
    }
    int canvas_width() const {return aspect==golgo::host::AspectRatio::Native ? 320 : aspect==golgo::host::AspectRatio::Wide16x9 ? 427 : 560;}
    void blit(){
        int logical_w=0,logical_h=0;SDL_RenderGetLogicalSize(renderer,&logical_w,&logical_h);
        if(logical_w!=canvas_width() || logical_h!=240)SDL_RenderSetLogicalSize(renderer,canvas_width(),240);
        const bool direct=host_capabilities().direct_widescreen && aspect!=golgo::host::AspectRatio::Native &&
            game && !failed && !menu->view().open() && !menu->map_open();
        if(direct)displayed_wide=wide_renderer->draw_to_window(wide_frame,game->active_assets(),game->display().health_bar().rectangles());
        const SDL_FRect pane{(canvas_width()-320)/2.f,0,320,240};
        const SDL_FRect destination=displayed_wide ? SDL_FRect{0,0,float(canvas_width()),240} : pane;
        if(!direct || !displayed_wide){
            SDL_SetRenderDrawColor(renderer,0,0,0,255);SDL_RenderClear(renderer);
            if(SDL_RenderCopyF(renderer,displayed_texture ? displayed_texture : texture,nullptr,&destination)!=0)throw std::runtime_error(SDL_GetError());
        }
        if(game && aspect!=golgo::host::AspectRatio::Native && !failed && !menu->view().open() && !menu->map_open() &&
            menu->view().maze_map_display()==golgo::host::MazeMapDisplay::Sidebar && !challenge_active()){
            const auto* run=game->maze_run_selection();
            sidebar.update_sidebar(game->maze_map_state(),(canvas_width()-320)/2,run ? golgo::host::maze_password(*run) : std::string{});
            for(const auto& q:sidebar.rectangles()){
                SDL_SetRenderDrawColor(renderer,(q.color>>16)&255,(q.color>>8)&255,q.color&255,255);
                const SDL_FRect rect{(canvas_width()+320)/2.f+q.x,float(q.y),float(q.width),float(q.height)};
                SDL_RenderFillRectF(renderer,&rect);
            }
        }else sidebar.clear();
#ifdef GOLGO_NATIVE_SHADERS
        if(shader_renderer && shader_renderer->supported() && shader_output_available) {
            std::string error;
            const bool filtered=shader_renderer->passes() && !failed && !menu->view().open() && !menu->map_open();
            const bool drawn=filtered ? shader_renderer->draw(displayed_texture ? displayed_texture : texture,destination,game_frame,error) :
                shader_renderer->copy(displayed_texture ? displayed_texture : texture,destination,error);
            if(!drawn) {
                std::fprintf(stderr,"[native shaders] Disabling failed chain: %s\n",error.c_str());
                golgo::host::ShaderPlan empty;std::string ignored;shader_renderer->load(empty,ignored);selected_shaders.clear();
                if(!filtered)shader_output_available=false;
                menu->show_message("SHADER OUTPUT DISABLED: "+error);
            }
        }
#endif
    }
    bool shaders_available() const override {
#ifdef GOLGO_NATIVE_SHADERS
        return shader_renderer && shader_renderer->supported() && shader_output_available;
#else
        return false;
#endif
    }
    std::vector<std::string> shader_files() const override {
#ifdef GOLGO_NATIVE_SHADERS
        return shaders_available() ? golgo::host::shader_catalog(shader_directory) : std::vector<std::string>{};
#else
        return {};
#endif
    }
    std::vector<std::string> shader_chain() const override {
#ifdef GOLGO_NATIVE_SHADERS
        return selected_shaders;
#else
        return {};
#endif
    }
    bool apply_shaders(const std::vector<std::string>& paths,std::string& error) override {
#ifdef GOLGO_NATIVE_SHADERS
        if(!valid_shader_selection(paths)){error="INVALID SHADER SELECTION";return false;}
        golgo::host::ShaderPlan plan;
        if(!golgo::host::load_shader_plan(shader_directory,paths,plan,error) || !shader_renderer->load(plan,error))return false;
        selected_shaders=paths;return true;
#else
        if(paths.empty()){error.clear();return true;}error="FILTERS EXCLUDED FROM THIS BUILD";return false;
#endif
    }
    bool aspect_available() const override {return wide_renderer && wide_renderer->stats().supported;}
    bool set_aspect(golgo::host::AspectRatio value,std::string& error) override {
        if(static_cast<unsigned>(value)>=aspect_ratio_count() || (value!=golgo::host::AspectRatio::Native && !aspect_available())){error="ASPECT RATIO UNAVAILABLE";return false;}
        if(game && !game->configure_actor_viewport(static_cast<decomp::ViewportAspect>(value))){error="NATIVE UPDATE IN PROGRESS";return false;}
        aspect=value;wide_frame.set_aspect(value);
        if(game)game->set_sidescroll_output(value==golgo::host::AspectRatio::Native ? nullptr : &wide_frame,!host_capabilities().direct_widescreen);
        invalidate_presentation();return true;
    }
    bool rebuild_texture(std::string& error) {
        auto* next=SDL_CreateTexture(renderer,SDL_PIXELFORMAT_ARGB8888,SDL_TEXTUREACCESS_STREAMING,256,240);
        if(!next){error=SDL_GetError();return false;}
        SDL_DestroyTexture(texture);texture=next;displayed_texture=next;return true;
    }
    void restore_placement() {
        if(!placement.valid)return;
        if(placement.maximized)SDL_MaximizeWindow(window);
        else {
            SDL_RestoreWindow(window);SDL_SetWindowPosition(window,placement.x,placement.y);
            SDL_SetWindowSize(window,placement.width,placement.height);
        }
        if(hidden)SDL_HideWindow(window);
    }
    bool set_window_mode(golgo::host::DisplayMode mode,std::string& error) override {
        using golgo::host::DisplayMode;
        if(static_cast<unsigned>(mode)>2 || !window){error="WINDOW MODE UNAVAILABLE";return false;}
        const auto previous=window_mode();if(mode==previous)return true;
        if(previous==DisplayMode::Windowed){
            SDL_GetWindowPosition(window,&placement.x,&placement.y);SDL_GetWindowSize(window,&placement.width,&placement.height);
            placement.maximized=(SDL_GetWindowFlags(window)&SDL_WINDOW_MAXIMIZED)!=0;placement.valid=true;
        }
        SDL_DisplayMode prior_mode{};
        if(SDL_GetWindowDisplayMode(window,&prior_mode)!=0){error=SDL_GetError();return false;}
        if(mode==DisplayMode::Fullscreen){
            SDL_DisplayMode desktop{};const int display=SDL_GetWindowDisplayIndex(window);
            if(display<0 || SDL_GetCurrentDisplayMode(display,&desktop)!=0 || SDL_SetWindowDisplayMode(window,&desktop)!=0){
                error=SDL_GetError();return false;
            }
        }
        const auto flags=[](DisplayMode value)->Uint32{return value==DisplayMode::Borderless ? SDL_WINDOW_FULLSCREEN_DESKTOP :
            value==DisplayMode::Fullscreen ? SDL_WINDOW_FULLSCREEN : 0;};
        const bool switched=SDL_SetWindowFullscreen(window,flags(mode))==0;
        if(!switched)error=SDL_GetError();
        if(hidden)SDL_HideWindow(window);
        if(switched && window_mode()==mode && rebuild_texture(error)){
            if(mode==DisplayMode::Windowed)restore_placement();
            SDL_RenderSetLogicalSize(renderer,320,240);refresh_display();invalidate_presentation();return true;
        }
        if(error.empty())error="WINDOW MODE NOT APPLIED";
        // Retain the failure diagnostic while restoring the previous host
        // state. The menu queries actual flags even if rollback also fails.
        SDL_SetWindowFullscreen(window,flags(previous));SDL_SetWindowDisplayMode(window,&prior_mode);
        if(previous==DisplayMode::Windowed)restore_placement();
        if(hidden)SDL_HideWindow(window);
        refresh_display();invalidate_presentation();return false;
    }
    bool framerate_available() const override {return host_capabilities().match_refresh;}
    bool vsync_available() const override {return vsync_supported;}
    bool set_vsync(bool enabled,std::string& error) override {
        if(enabled && !vsync_supported){error="VSYNC UNAVAILABLE";return false;}
        // Hidden/unpaced capture jobs must not wait for a physical refresh.
        if(vsync_supported && SDL_RenderSetVSync(renderer,paced && !hidden && enabled ? 1 : 0)!=0){
            error=SDL_GetError();return false;
        }
        vsync=enabled;invalidate_presentation();return true;
    }
    void refresh_display() {
        SDL_DisplayMode mode{};const int display=SDL_GetWindowDisplayIndex(window);
        refresh_hz=display>=0 && SDL_GetCurrentDisplayMode(display,&mode)==0 && mode.refresh_rate>0 ? mode.refresh_rate : 60;
    }
    bool set_framerate(golgo::host::FrameRate mode,std::string& error) override {
        if(static_cast<unsigned>(mode)>1){error="INVALID FRAMERATE";return false;}
        framerate=mode;refresh_display();invalidate_presentation();return true;
    }
    void mute_audio() {
        if(audio && !audio_muted){SDL_PauseAudioDevice(audio,1);SDL_ClearQueuedAudio(audio);audio_started=false;audio_muted=true;audio_expander.reset();}
    }
    void submit_audio(const FrameDevices& frame) {
        if(!audio)return;
        audio_muted=false;
        if(static_cast<unsigned>(audio_format.freq)!=frame.audio().state().sample_rate)
            throw std::logic_error("Native audio/device sample-rate mismatch");
        if(SDL_GetQueuedAudioSize(audio)>static_cast<unsigned>(audio_format.freq)*audio_format.channels*sizeof(std::int16_t)/4) {
            SDL_PauseAudioDevice(audio,1);SDL_ClearQueuedAudio(audio);audio_started=false;audio_expander.reset();
        }
        std::size_t samples=0;
        const auto* pcm=audio_expander.process(frame.pcm().data(),frame.pcm().size(),samples);
        if(SDL_QueueAudio(audio,pcm,static_cast<Uint32>(samples*sizeof(std::int16_t)))!=0)throw std::runtime_error(SDL_GetError());
        audio_frames+=frame.pcm().size();
        if(!audio_started && SDL_GetQueuedAudioSize(audio)>=audio_format.samples*2u*audio_format.channels*sizeof(std::int16_t)) {
            SDL_PauseAudioDevice(audio,0);audio_started=true;
        }
    }
    void game_picture(const FrameDevices& frame) {
        for(unsigned i=0;i<pixels.size();++i)pixels[i]=display_palette[frame.pixels()[i]&511];
        frame.health_bar().paint(pixels);
        if(game){run_overlay.update(*game,false);run_overlay.paint(pixels);}
    }
    bool keyboard_available() const override {return host_capabilities().keyboard;}
    unsigned audio_channel_modes() const override {return host_capabilities().audio_layouts;}
    bool audio_channels_available() const override {return audio!=0;}
    bool audio_rendering_available() const override {return FrameRuntime::fm_audio_available();}
    bool set_audio_rendering(golgo::host::AudioRendering mode,std::string& error) override {
        if(game && !game->configure_audio_rendering(mode,error))return false;
        audio_rendering=mode;
        if(audio){SDL_ClearQueuedAudio(audio);audio_started=false;}
        return true;
    }
    bool maze_turn_audio_available() const override {return game!=nullptr;}
    bool health_bar_available() const override {return game!=nullptr;}
    bool screen_fill_available() const override {return game!=nullptr;}
    bool maze_3d_available() const override {return host_capabilities().maze_3d && maze_renderer && maze_renderer->stats().supported;}
    bool maze_resolution_available() const override {return maze_3d_available();}
    unsigned maze_resolution_modes() const override {return host_capabilities().maze_resolutions;}
    golgo::host::MazeRenderResolution maze_resolution_value() const override {return maze_resolution;}
    bool set_maze_3d(bool enabled,std::string& error) override {
        if(enabled && !maze_3d_available()){error="3D MAZES REQUIRE HARDWARE RENDERING";return false;}
        maze_3d=enabled;maze_tiles.capture_sprite_layers(enabled);
        if(game)game->set_tile_output(enabled ? &maze_tiles : nullptr,true);
        invalidate_presentation();return true;
    }
    void set_maze_resolution(golgo::host::MazeRenderResolution value) override {
        maze_resolution=static_cast<unsigned>(value)<maze_resolution_modes() ? value : golgo::host::MazeRenderResolution::Standard480;invalidate_presentation();
    }
    bool maze_wall_memory_available() const override {return game!=nullptr;}
    bool maze_map_available() const override {return game!=nullptr;}
    MazeSurvey::Snapshot maze_map_state() const override {return game ? game->maze_map_state() : MazeSurvey::Snapshot{};}
    bool overworld_map_available() const override {return game!=nullptr;}
    OverworldSurvey::Snapshot overworld_map_state() const override {return game ? game->overworld_map_state() : OverworldSurvey::Snapshot{};}
    bool set_remember_maze_walls(bool enabled,std::string& error) override {
        if(!game || !game->configure_remember_maze_walls(enabled)){error="NATIVE UPDATE IN PROGRESS";return false;}
        return true;
    }
    bool set_health_bar(bool enabled,std::string& error) override {
        if(!game || !game->configure_health_bar(enabled)){error="NATIVE UPDATE IN PROGRESS";return false;}
        return true;
    }
    bool set_screen_fill(bool enabled,std::string& error) override {
        if(!game || !game->configure_screen_fill(enabled)){error="NATIVE UPDATE IN PROGRESS";return false;}
        return true;
    }
    bool set_maze_turn_audio(bool enabled,std::string& error) override {
        if(!game || !game->configure_maze_turn_audio(enabled)){error="NATIVE UPDATE IN PROGRESS";return false;}
        return true;
    }
    bool set_audio_channels(golgo::host::AudioChannels layout,std::string& error) override {
        if(static_cast<unsigned>(layout)>=audio_channel_modes() || !audio){error="OUTPUT DEVICE UNAVAILABLE";return false;}
        if(layout==channel_layout)return true;
        const auto old=audio_format;
        SDL_PauseAudioDevice(audio,1);SDL_CloseAudioDevice(audio);audio=0;
        SDL_AudioSpec desired=old;
        desired.channels=static_cast<Uint8>(golgo::host::audio_channel_count(layout));
        audio=SDL_OpenAudioDevice(nullptr,0,&desired,&audio_format,0);
        audio_started=false;audio_muted=true;
        if(!audio) {
            error=SDL_GetError();desired=old;
            audio=SDL_OpenAudioDevice(nullptr,0,&desired,&audio_format,0);
            audio_expander.reset();return false;
        }
        channel_layout=layout;audio_expander.configure(audio_format.freq,audio_format.channels);return true;
    }
    bool vibration_service_available() const override {return true;}
    bool vibration_available() const override {
#if SDL_VERSION_ATLEAST(2,0,18)
        return controller && SDL_GameControllerGetAttached(controller) && SDL_GameControllerHasRumble(controller);
#else
        return false;
#endif
    }
    void stop_feedback() {
        if(feedback_output.cancel() && controller)SDL_GameControllerRumble(controller,0,0,0);
    }
    void output_feedback(bool blocked) {
        const auto command=feedback_output.poll(SDL_GetTicks64(),vibration_available(),blocked);
        if(command && controller)SDL_GameControllerRumble(controller,command->low,command->high,command->milliseconds);
    }
    void set_vibration(bool enabled) override {feedback_output.enabled(enabled);output_feedback(false);}
    void feedback(const decomp::GameplayEvents& events) override {feedback_output.submit(events);}
    void request_quit() override {stop_feedback();quit_requested=true;}
    bool game_saves_available() const override {return bool(saves);}
    bool autosave_available() const override {return bool(saves);}
    bool can_resume_game() const override {return !failed && (!game || (game->can_continue() && !game->maze_run_finished()));}
    bool maze_mode_available() const override {return game!=nullptr;}
    bool maze_run_finished() const override {return game && game->maze_run_finished();}
    bool start_game_maze(golgo::host::MazeSelection selection,std::string& error) override {
        stop_feedback();audio_expander.reset();
        if(!game){error="GAME NOT ATTACHED";return false;}
        if(!game->start_maze_run(selection,error))return false;
        invalidate_presentation();
        failed=false;failure.clear();
        if(audio){SDL_PauseAudioDevice(audio,1);SDL_ClearQueuedAudio(audio);audio_started=false;audio_muted=true;}
        deadline=SDL_GetPerformanceCounter();return true;
    }
    void end_game_maze() override {
        stop_feedback();audio_expander.reset();if(game)game->reset();failed=false;failure.clear();
        invalidate_presentation();
        if(audio){SDL_PauseAudioDevice(audio,1);SDL_ClearQueuedAudio(audio);audio_started=false;audio_muted=true;}
        deadline=SDL_GetPerformanceCounter();
    }
    bool act_selection_available() const override {return game!=nullptr;}
    bool content_settings_available() const override {return game!=nullptr;}
    bool decensor_available() const override {return game && game->decensor_available();}
    bool cheats_available() const override {return game!=nullptr;}
    bool difficulty_available() const override {return game!=nullptr;}
    bool set_difficulty(golgo::host::Difficulty mode,std::string& error) override {
        if(!game || static_cast<unsigned>(mode)>2){error="INVALID DIFFICULTY";return false;}
        auto rules=game->gameplay_rules();rules.difficulty=static_cast<decomp::Difficulty>(mode);
        if(!game->configure_gameplay_rules(rules)){error="NATIVE UPDATE IN PROGRESS";return false;}return true;
    }
    bool challenge_active() const override {return game && game->gameplay_rules().challenge;}
    bool set_cheats(const golgo::host::CheatSettings& settings,std::string& error) override {
        if(!game || !valid_cheats(settings) || !game->configure_gameplay_rules(gameplay_rules_for(settings,challenge_active(),
            static_cast<golgo::host::Difficulty>(game->gameplay_rules().difficulty)))){error="GAMEPLAY SETTINGS REJECTED";return false;}
        return true;
    }
    bool set_decensor(bool enabled,std::string& error) override {
        if(!game){error="GAME NOT ATTACHED";return false;}
        if(!game->set_decensor(enabled,error))return false;
        invalidate_presentation();return true;
    }
    bool start_game_act(unsigned index,std::string& error) override {
        stop_feedback();
        audio_expander.reset();
        if(!game){error="GAME NOT ATTACHED";return false;}
        if(!game->start_act(index,error))return false;
        invalidate_presentation();
        failed=false;failure.clear();
        if(audio){SDL_PauseAudioDevice(audio,1);SDL_ClearQueuedAudio(audio);audio_started=false;audio_muted=true;}
        deadline=SDL_GetPerformanceCounter();return true;
    }
    bool game_slot_exists(unsigned slot) const override {return saves && saves->exists(slot);}
    bool save_game(unsigned slot,std::string& error) override {
        stop_feedback();
        audio_expander.reset();
        if(!saves){error="GAME NOT ATTACHED";return false;}
        if(audio){SDL_PauseAudioDevice(audio,1);SDL_ClearQueuedAudio(audio);audio_started=false;audio_muted=true;}
        return saves->save(slot,error);
    }
    bool load_game(unsigned slot,std::string& error) override {
        stop_feedback();
        audio_expander.reset();
        if(!saves){error="GAME NOT ATTACHED";return false;}
        if(!saves->load(slot,error))return false;
        invalidate_presentation();
        failed=false;failure.clear();
        if(audio){SDL_PauseAudioDevice(audio,1);SDL_ClearQueuedAudio(audio);audio_started=false;audio_muted=true;}
        return true;
    }
    std::string binding_name(InputBinding binding) const override {
        const char* label=nullptr;
        switch(binding.kind) {
        case BindingKind::None:return "UNBOUND";
        case BindingKind::Key:
            label=SDL_GetScancodeName(static_cast<SDL_Scancode>(binding.code));
            return label && *label ? label : "KEY "+std::to_string(binding.code);
        case BindingKind::Button:
            switch(binding.code) {
#ifdef GOLGO_PLATFORM_VITA
            case SDL_CONTROLLER_BUTTON_A:return "CROSS";
            case SDL_CONTROLLER_BUTTON_B:return "CIRCLE";
            case SDL_CONTROLLER_BUTTON_X:return "SQUARE";
            case SDL_CONTROLLER_BUTTON_Y:return "TRIANGLE";
#endif
            case SDL_CONTROLLER_BUTTON_DPAD_UP:return "DPAD UP";
            case SDL_CONTROLLER_BUTTON_DPAD_DOWN:return "DPAD DOWN";
            case SDL_CONTROLLER_BUTTON_DPAD_LEFT:return "DPAD LEFT";
            case SDL_CONTROLLER_BUTTON_DPAD_RIGHT:return "DPAD RIGHT";
            case SDL_CONTROLLER_BUTTON_LEFTSHOULDER:return "LEFT SHOULDER";
            case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER:return "RIGHT SHOULDER";
            case SDL_CONTROLLER_BUTTON_LEFTSTICK:return "LEFT STICK PRESS";
            case SDL_CONTROLLER_BUTTON_RIGHTSTICK:return "RIGHT STICK PRESS";
            default:break;
            }
            label=SDL_GameControllerGetStringForButton(static_cast<SDL_GameControllerButton>(binding.code));
            return label && *label ? label : "BUTTON "+std::to_string(binding.code+1);
        case BindingKind::AxisNegative:
        case BindingKind::AxisPositive:
            label=SDL_GameControllerGetStringForAxis(static_cast<SDL_GameControllerAxis>(binding.code));
            return std::string(label && *label ? label : "AXIS "+std::to_string(binding.code))+ (binding.kind==BindingKind::AxisPositive ? " +" : " -");
        }
        return "UNBOUND";
    }
    bool save_input(const InputProfile& profile,std::string& error) override {
        return save_preferences({profile,menu ? menu->view().autosave_mode() : golgo::host::AutosaveMode::Off,
            menu && menu->view().decensor_enabled(),menu ? menu->view().cheat_settings() : golgo::host::CheatSettings{},
            menu ? menu->view().difficulty() : golgo::host::Difficulty::Normal,feedback_output.enabled(),
            menu ? menu->view().audio_channels() : golgo::host::AudioChannels::Mono,menu && menu->view().maze_turn_audio_enabled(),menu && menu->view().health_bar_enabled(),!menu || menu->view().remember_maze_walls_enabled(),menu ? menu->view().maze_map_display() : golgo::host::MazeMapDisplay::Overlay,!menu || menu->view().overworld_map_enabled(),!menu || menu->view().screen_fill_enabled(),framerate,window_mode(),maze_3d,maze_resolution,aspect,audio_rendering,shader_chain(),vsync},error);
    }
    bool save_preferences(const NativeSettings& settings,std::string& error) override {
        auto temporary=profile_path;temporary+=".tmp";
        auto backup=profile_path;backup+=".bak";
        {std::ofstream file(temporary,std::ios::binary|std::ios::trunc);
            if(!file || !write_native_settings(file,"SDL2",settings)){error="CANNOT WRITE CONFIGURATION";return false;}
            file.flush();if(!file){error="CANNOT FLUSH CONFIGURATION";return false;}}
        std::error_code failure;
        const bool existed=std::filesystem::exists(profile_path,failure);
        if(failure){error="CANNOT CHECK CONFIGURATION";return false;}
        if(existed) {
            std::filesystem::remove(backup,failure);
            if(!failure)std::filesystem::rename(profile_path,backup,failure);
            if(failure){error="CANNOT BACK UP CONFIGURATION";return false;}
        }
        std::filesystem::rename(temporary,profile_path,failure);
        if(failure) {
            if(existed){std::error_code rollback;std::filesystem::rename(backup,profile_path,rollback);}
            error="CANNOT REPLACE CONFIGURATION";return false;
        }
        if(existed)std::filesystem::remove(backup,failure);
        return true;
    }
    ~Impl() {
        if(audio)SDL_CloseAudioDevice(audio);
        stop_feedback();
        if(controller)SDL_GameControllerClose(controller);
#ifdef GOLGO_NATIVE_SHADERS
        shader_renderer.reset();
#endif
        wide_history.reset();wide_renderer.reset();maze_renderer.reset();SDL_DestroyTexture(texture);SDL_DestroyRenderer(renderer);SDL_DestroyWindow(window);SDL_Quit();
    }
};
SdlPresenter::SdlPresenter(bool hidden,bool sound,const std::string& input_path,const std::string& content_path,const std::string& shader_path):impl_(std::make_unique<Impl>()) {
    SDL_SetMainReady();
#ifdef GOLGO_PLATFORM_VITA
    SDL_SetHint(SDL_HINT_RENDER_DRIVER,"VITA gxm");
    if(!enable_sdl_frame_batching())throw std::runtime_error("Vita requires SDL frame batching");
    SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS,"0");
    SDL_LogSetOutputFunction([](void*,int category,SDL_LogPriority priority,const char* message){
        if(priority>=SDL_LOG_PRIORITY_ERROR)vita::log("[SDL %d/%d] %s\n",category,int(priority),message);
    },nullptr);
#endif
    if(SDL_Init(SDL_INIT_VIDEO|SDL_INIT_GAMECONTROLLER|SDL_INIT_TIMER)!=0)throw std::runtime_error(SDL_GetError());
    auto& p=*impl_;
    p.paced=sound;p.hidden=hidden;
    p.window=SDL_CreateWindow("Golgo 13: Top Secret Episode",SDL_WINDOWPOS_CENTERED,SDL_WINDOWPOS_CENTERED,
        960,host_capabilities().window_modes ? 720 : 544,(hidden ? SDL_WINDOW_HIDDEN : SDL_WINDOW_SHOWN)|
        (host_capabilities().window_modes ? SDL_WINDOW_RESIZABLE : SDL_WINDOW_FULLSCREEN));
    if(!p.window)throw std::runtime_error(SDL_GetError());
#ifdef GOLGO_NATIVE_SHADERS
    // Prefer the interoperable backend unless the user explicitly chose one.
    const auto* driver=SDL_GetHint(SDL_HINT_RENDER_DRIVER);
    if(!driver || !*driver)for(int index=0;index<SDL_GetNumRenderDrivers();++index){
        SDL_RendererInfo info{};SDL_GetRenderDriverInfo(index,&info);
        if(info.name && std::string(info.name)=="opengl"){p.renderer=SDL_CreateRenderer(p.window,index,SDL_RENDERER_ACCELERATED);break;}
    }
#endif
    if(!p.renderer)p.renderer=SDL_CreateRenderer(p.window,-1,SDL_RENDERER_ACCELERATED);
    if(!p.renderer && host_capabilities().window_modes)p.renderer=SDL_CreateRenderer(p.window,-1,SDL_RENDERER_SOFTWARE);
    if(!p.renderer)throw std::runtime_error(SDL_GetError());
#ifdef GOLGO_NATIVE_SHADERS
    p.shader_renderer=std::make_unique<SdlShaderRenderer>(p.renderer);
#endif
    if(host_capabilities().maze_3d)p.maze_renderer=std::make_unique<SdlMazeRenderer>(p.renderer);
    p.wide_renderer=std::make_unique<SdlSideScrollRenderer>(p.renderer);
    p.wide_history=std::make_unique<SdlTextureHistory>(p.renderer);
    // Software is allowed for the original tile image. No software 3D path is
    // exposed; the maze adapter explicitly requires acceleration.
    // The original 256-pixel image is presented in a centered 4:3 pane.
    SDL_RenderSetLogicalSize(p.renderer,320,240);
    p.texture=SDL_CreateTexture(p.renderer,SDL_PIXELFORMAT_ARGB8888,SDL_TEXTUREACCESS_STREAMING,256,240);
    if(!p.texture)throw std::runtime_error(SDL_GetError());
    p.displayed_texture=p.texture;
    p.frequency=SDL_GetPerformanceFrequency();p.deadline=SDL_GetPerformanceCounter();
    p.vsync_supported=SDL_RenderSetVSync(p.renderer,1)==0 && SDL_RenderSetVSync(p.renderer,0)==0;
    p.refresh_display();
    p.menu=std::make_unique<NativeInputMenu>(p,defaults());
#ifdef GOLGO_PLATFORM_VITA
    NativeSettings initial;initial.input=defaults();initial.vsync=true;
    p.menu->restore_preferences(initial);
#endif
    char* content_base=SDL_GetBasePath();
    p.patch_path=std::filesystem::path(content_base ? content_base : ".")/"decensor.ips";SDL_free(content_base);
#ifdef GOLGO_NATIVE_SHADERS
    char* shader_base=SDL_GetBasePath();
    p.shader_directory=shader_path.empty() ? std::filesystem::path(shader_base ? shader_base : ".")/"shaders" : std::filesystem::path(shader_path);
    SDL_free(shader_base);
#endif
    if(!content_path.empty())p.patch_path=content_path;
    if(!input_path.empty())p.profile_path=input_path;
#ifdef GOLGO_PLATFORM_VITA
    else p.profile_path=std::filesystem::path(vita::data_directory)/"native-input.cfg";
    p.patch_path="app0:/decensor.ips";
#else
    else {
        char* base=SDL_GetBasePath();p.profile_path=std::filesystem::path(base ? base : ".")/"native-input.cfg";SDL_free(base);
    }
#endif
    for(unsigned attempt=0;attempt<2;++attempt) {
        auto source=p.profile_path;if(attempt)source+=".bak";
        std::ifstream settings(source,std::ios::binary|std::ios::ate);if(!settings)continue;
        const auto bytes=settings.tellg();settings.seekg(0);NativeSettings profile;std::string error;
        bool valid=bytes>0 && bytes<=8192 && read_native_settings(settings,"SDL2",profile,error);
#ifdef GOLGO_PLATFORM_VITA
        if(valid){
            migrate_vita_input(profile.input);
        }
#endif
        if(!valid || !p.menu->restore_preferences(profile))
            std::fprintf(stderr,"[native input] Ignoring invalid configuration: %s\n",source.string().c_str());
        else {p.startup_decensor=profile.decensor;p.startup_cheats=profile.cheats;p.startup_difficulty=profile.difficulty;p.startup_maze_turn_audio=profile.maze_turn_audio;break;}
    }
    // Audio belongs to the paced interactive host. An unpaced capture/benchmark
    // must not queue many seconds of sound behind the current game frame.
    if(sound) {
        if(SDL_InitSubSystem(SDL_INIT_AUDIO)==0) {
            SDL_AudioSpec desired{};desired.freq=44100;desired.format=AUDIO_S16SYS;desired.channels=1;desired.samples=1024;
            p.audio=SDL_OpenAudioDevice(nullptr,0,&desired,&p.audio_format,0);
        }
        if(!p.audio)std::fprintf(stderr,"[native audio] Output device unavailable: %s\n",SDL_GetError());
    }
    if(p.audio)p.audio_expander.configure(p.audio_format.freq,p.audio_format.channels);
    // Input preferences were read before the output device existed. Apply its
    // layout now; the fixed game sample rate and PSG state never change here.
    if(p.audio && p.menu->view().audio_channels()!=golgo::host::AudioChannels::Mono) {
        std::string error;
        if(!p.set_audio_channels(p.menu->view().audio_channels(),error)) {
            p.menu->restore_audio_preference(p.channel_layout);
            std::fprintf(stderr,"[native audio] Layout unavailable: %s\n",error.c_str());
        }
    }
}
SdlPresenter::~SdlPresenter()=default;
void SdlPresenter::attach_game(FrameRuntime& game) {
    impl_->game=&game;
    std::string audio_error;
    if(!impl_->set_audio_rendering(impl_->audio_rendering,audio_error))throw std::runtime_error(audio_error);
    std::string aspect_error;
    if(!impl_->set_aspect(impl_->aspect,aspect_error))throw std::runtime_error(aspect_error);
    if(impl_->maze_3d)game.set_tile_output(&impl_->maze_tiles,true);
    impl_->saves=std::make_unique<NativeFileSaves>(game,impl_->profile_path.parent_path()/"native-saves");
    std::vector<std::uint8_t> patch;std::string error;
    if(read_decensor_file(impl_->patch_path.string(),patch,error))game.prepare_decensor(patch,error);
    impl_->menu->restore_decensor_preference(impl_->startup_decensor);
    impl_->menu->restore_maze_turn_audio_preference(impl_->startup_maze_turn_audio);
    game.configure_health_bar(impl_->menu->view().health_bar_enabled());
    game.configure_screen_fill(impl_->menu->view().screen_fill_enabled());
    game.configure_remember_maze_walls(impl_->menu->view().remember_maze_walls_enabled());
    game.configure_gameplay_rules(gameplay_rules_for(impl_->startup_cheats,false,impl_->startup_difficulty));
}
void SdlPresenter::completed_update(const NativeFrameResult& result){
    auto& p=*impl_;p.menu->completed_update(result);
    if(result.status!=decomp::NativeStepStatus::Advanced || !p.game || p.failed)return;
    p.game_frame=result.frame;
#ifdef GOLGO_NATIVE_SHADERS
    const std::uint64_t shader_scene=(std::uint64_t(result.route)<<16)|(std::uint64_t(result.phase)<<8)|result.room;
    if(result.frame!=p.shader_last_frame+1 || shader_scene!=p.shader_scene)p.shader_renderer->reset_temporal();
    p.shader_scene=shader_scene;p.shader_last_frame=result.frame;
#endif
    if(p.aspect!=golgo::host::AspectRatio::Native && p.framerate==golgo::host::FrameRate::MatchRefresh){
        p.displayed_texture=p.texture;p.displayed_wide=false;
        if(auto* canvas=p.wide_renderer->draw(p.wide_frame,p.game->active_assets(),p.game->display().health_bar().rectangles())){
            const auto width=p.wide_frame.bands().front().view.layout.width;
            const std::uint64_t scene=(std::uint64_t(result.route)<<16)|(std::uint64_t(result.phase)<<8)|result.room;
            if(result.frame!=p.wide_last_frame+1)p.wide_history->reset();
            if(!p.wide_history->push(canvas,width,240,scene))throw std::runtime_error(SDL_GetError());
        }else p.wide_history->reset();
        p.wide_last_frame=result.frame;
    }
    if(p.menu->paused()){p.mute_audio();p.interpolation.reset();return;}
    p.submit_audio(p.game->display());
    if(p.paced && p.framerate==golgo::host::FrameRate::MatchRefresh){
        if(result.frame!=p.last_picture+1)p.interpolation.reset();
        p.game_picture(p.game->display());
        const std::uint64_t scene=(std::uint64_t(result.route)<<16)|(std::uint64_t(result.phase)<<8)|result.room;
        p.interpolation.push(p.pixels.data(),256,240,scene);p.last_picture=result.frame;
    }
}
void SdlPresenter::game_stopped(const std::string& message) {
    impl_->stop_feedback();
    impl_->audio_expander.reset();
    impl_->failed=true;impl_->failure=message;impl_->menu->stopped(message);
    if(impl_->audio){SDL_PauseAudioDevice(impl_->audio,1);SDL_ClearQueuedAudio(impl_->audio);impl_->audio_started=false;impl_->audio_muted=true;}
}
HostInput SdlPresenter::input() {
    auto& p=*impl_;HostInput result;
    SDL_Event event;
    while(SDL_PollEvent(&event)) {
        if(event.type==SDL_QUIT)result.quit=true;
        if(event.type==SDL_RENDER_DEVICE_RESET){
            std::string error;if(!p.rebuild_texture(error))throw std::runtime_error(error);
            p.invalidate_presentation();
#ifdef GOLGO_NATIVE_SHADERS
            const auto shaders=p.selected_shaders;p.shader_renderer=std::make_unique<SdlShaderRenderer>(p.renderer);p.selected_shaders.clear();p.shader_output_available=true;
            if(!p.apply_shaders(shaders,error))p.menu->show_message("SHADERS RESET: "+error);
#endif
        }
        if(event.type==SDL_WINDOWEVENT && event.window.windowID==SDL_GetWindowID(p.window)) {
            if(event.window.event==SDL_WINDOWEVENT_MOVED || event.window.event==SDL_WINDOWEVENT_DISPLAY_CHANGED)p.refresh_display();
            if(event.window.event==SDL_WINDOWEVENT_FOCUS_LOST)p.focused=false;
            if(event.window.event==SDL_WINDOWEVENT_FOCUS_GAINED)p.focused=true;
        }
        if(event.type==SDL_CONTROLLERDEVICEREMOVED && p.controller && !SDL_GameControllerGetAttached(p.controller)) {
            p.stop_feedback();
            SDL_GameControllerClose(p.controller);p.controller=nullptr;
        }
    }
    if(!p.controller)for(int i=0;i<SDL_NumJoysticks();++i)
        if(SDL_IsGameController(i)){p.controller=SDL_GameControllerOpen(i);if(p.controller)break;}
    PhysicalInput physical;physical.focused=p.focused;physical.connected=p.controller!=nullptr;
    int count=0;const auto* keys=SDL_GetKeyboardState(&count);
    std::copy_n(keys,std::min<unsigned>(physical.keys.size(),count),physical.keys.begin());
    if(p.controller) {
        for(unsigned i=0;i<std::min<unsigned>(physical.buttons.size(),SDL_CONTROLLER_BUTTON_MAX);++i)
            physical.buttons[i]=SDL_GameControllerGetButton(p.controller,static_cast<SDL_GameControllerButton>(i))!=0;
        for(unsigned i=0;i<std::min<unsigned>(physical.axes.size(),SDL_CONTROLLER_AXIS_MAX);++i)
            physical.axes[i]=SDL_GameControllerGetAxis(p.controller,static_cast<SDL_GameControllerAxis>(i));
    }
    unsigned navigation=0;
    if(keys[SDL_SCANCODE_UP] || physical.buttons[SDL_CONTROLLER_BUTTON_DPAD_UP] || physical.axes[SDL_CONTROLLER_AXIS_LEFTY]<-8192)navigation|=NavUp;
    if(keys[SDL_SCANCODE_DOWN] || physical.buttons[SDL_CONTROLLER_BUTTON_DPAD_DOWN] || physical.axes[SDL_CONTROLLER_AXIS_LEFTY]>8192)navigation|=NavDown;
    if(keys[SDL_SCANCODE_LEFT] || physical.buttons[SDL_CONTROLLER_BUTTON_DPAD_LEFT] || physical.axes[SDL_CONTROLLER_AXIS_LEFTX]<-8192)navigation|=NavLeft;
    if(keys[SDL_SCANCODE_RIGHT] || physical.buttons[SDL_CONTROLLER_BUTTON_DPAD_RIGHT] || physical.axes[SDL_CONTROLLER_AXIS_LEFTX]>8192)navigation|=NavRight;
    if(keys[SDL_SCANCODE_RETURN] || keys[SDL_SCANCODE_KP_ENTER] || physical.buttons[SDL_CONTROLLER_BUTTON_A])navigation|=NavAccept;
    // The mapped menu action already handles Escape. Adding it here after
    // opening creates a fresh Back edge on the next poll while it is held.
    if(keys[SDL_SCANCODE_BACKSPACE] || physical.buttons[SDL_CONTROLLER_BUTTON_B])navigation|=NavBack;
    if(keys[SDL_SCANCODE_ESCAPE])navigation|=CancelCapture;
    if(keys[SDL_SCANCODE_DELETE])navigation|=ClearCapture;
    const auto mapped=p.menu->sample(physical,navigation);
    p.output_feedback(!physical.focused || p.failed || p.menu->paused());
    if(p.failed && (!p.menu->view().open() || p.menu->view().message().empty()))p.menu->stopped(p.failure);
    result.paused=p.failed || p.menu->paused();
    p.sampled_input=mapped;
    if(result.paused){p.pending_buttons=0;p.menu->game_buttons(mapped);}
    else p.pending_buttons|=mapped.pressed&0x2FF; // NES buttons and optional autofire.
    result.buttons=result.paused ? 0 : static_cast<std::uint8_t>(mapped.held);
    result.map_pressed=mapped.hit(InputAction::Map);result.quit=result.quit || p.quit_requested;
    return result;
}
void SdlPresenter::present(const FrameDevices& frame,bool paused) {
    auto& p=*impl_;
    p.output_feedback(paused || p.failed || p.menu->paused() || !p.focused);
    const bool blocked=paused || p.menu->paused();
    if(blocked){p.mute_audio();p.interpolation.reset();p.wide_history->reset();p.last_picture=0;}
#ifdef GOLGO_NATIVE_SHADERS
    if(blocked)p.shader_renderer->reset_temporal();
#endif
    if(p.menu->view().open())draw_native_menu(p.pixels,p.menu->view());
    else if(p.menu->map_open())p.menu->map_overlay().paint(p.pixels);
    else if(frame.native_pixels_ready()) {
        p.game_picture(frame);
    }
    if(p.menu->map_open() && p.game){p.run_overlay.update(*p.game,true);p.run_overlay.paint(p.pixels);}
    const bool smooth=!blocked && p.paced && p.framerate==golgo::host::FrameRate::MatchRefresh;
    const double since=p.sample_time ? double(SDL_GetPerformanceCounter()-p.sample_time)/p.frequency : 0;
    if(p.menu->view().open() || p.menu->map_open() || frame.native_pixels_ready()){
        const auto* picture=p.interpolation.present(p.pixels.data(),p.clock.alpha(since),smooth);
        if(SDL_UpdateTexture(p.texture,nullptr,picture,256*sizeof(std::uint32_t))!=0)throw std::runtime_error(SDL_GetError());
    }
    p.displayed_texture=p.texture;
    p.displayed_wide=false;
    if(!host_capabilities().direct_widescreen && p.aspect!=golgo::host::AspectRatio::Native && p.game && !p.menu->view().open() && !p.menu->map_open() && !p.failed){
        SDL_Texture* canvas=p.wide_history->present(p.clock.alpha(since),smooth);
        if(!canvas)canvas=p.wide_renderer->draw(p.wide_frame,p.game->active_assets(),frame.health_bar().rectangles());
        if(canvas){p.displayed_texture=canvas;p.displayed_wide=true;}
    }
    if(p.maze_3d && p.game && !p.menu->view().open() && !p.menu->map_open() && !p.failed){
        const auto input=p.game->maze_scene(p.maze_tiles);
        if(input.active){
            const auto artwork=maze_sprite_overlay(p.maze_tiles,p.game->active_assets().character_data(),
                maze_sprite_policy(p.game->session().scene().maze().state()));
            if(auto* rendered=p.maze_renderer->draw(input,artwork,p.game->active_assets().character_data(),p.game_frame,
                p.maze_resolution,frame.health_bar().rectangles(),p.run_overlay.rectangles()))p.displayed_texture=rendered;
        }else p.maze_renderer->reset();
    }
    p.blit();SDL_RenderPresent(p.renderer);
    ++p.presented;
}
void SdlPresenter::save_frame(const std::string& path) {
    auto& p=*impl_;int width=0,height=0;SDL_GetRendererOutputSize(p.renderer,&width,&height);
    SDL_Surface* surface=SDL_CreateRGBSurfaceWithFormat(0,width,height,32,SDL_PIXELFORMAT_ARGB8888);
    if(!surface)throw std::runtime_error(SDL_GetError());
    p.blit();
    const int read=SDL_RenderReadPixels(p.renderer,nullptr,surface->format->format,surface->pixels,surface->pitch);
    SDL_RenderPresent(p.renderer);
    const int saved=read ? -1 : SDL_SaveBMP(surface,path.c_str());SDL_FreeSurface(surface);
    if(read || saved)throw std::runtime_error(SDL_GetError());
}
std::uint64_t SdlPresenter::audio_frames_submitted() const noexcept {return impl_->audio_frames;}
unsigned SdlPresenter::audio_channel_count() const noexcept {return impl_->audio ? impl_->audio_format.channels : 0;}
bool SdlPresenter::shaders_supported() const noexcept {return impl_->shaders_available();}
bool SdlPresenter::apply_shader_chain(const std::vector<std::string>& paths,std::string& error){return impl_->apply_shaders(paths,error);}
unsigned SdlPresenter::shader_passes() const noexcept {
#ifdef GOLGO_NATIVE_SHADERS
    return impl_->shader_renderer ? impl_->shader_renderer->passes() : 0;
#else
    return 0;
#endif
}
const SdlMazeStats& SdlPresenter::maze_render_stats() const noexcept {static const SdlMazeStats unavailable{};return impl_->maze_renderer ? impl_->maze_renderer->stats() : unavailable;}
const SdlSideScrollStats& SdlPresenter::sidescroll_render_stats() const noexcept {return impl_->wide_renderer->stats();}
bool SdlPresenter::match_refresh() const noexcept {return impl_->framerate==golgo::host::FrameRate::MatchRefresh;}
bool SdlPresenter::game_paused() const noexcept {return impl_->failed || impl_->menu->paused();}
std::uint8_t SdlPresenter::buttons_for_update() {
    auto& p=*impl_;auto input=p.sampled_input;input.held|=p.pending_buttons;p.pending_buttons=0;
    return p.menu->game_buttons(input);
}
std::uint64_t SdlPresenter::display_frames() const noexcept {return impl_->presented;}
unsigned SdlPresenter::updates_due(bool active) {
    auto& p=*impl_;const auto now=SDL_GetPerformanceCounter();
    const double elapsed=p.sample_time ? double(now-p.sample_time)/p.frequency : 0;
    p.sample_time=now;
    return static_cast<unsigned>(p.clock.advance(elapsed,10000.0/600988,active));
}
void SdlPresenter::wait_for_tick() {
    auto& p=*impl_;
    // The original game tick is independent of monitor refresh. A lagging host
    // receives a fresh deadline rather than accelerating the simulation.
    if(p.paced && !p.hidden && p.vsync)return; // SDL_RenderPresent waits for VSync.
    const auto step=static_cast<std::uint64_t>(p.frequency/(match_refresh() ? p.refresh_hz : 60.0988));
    p.deadline+=step;
    auto now=SDL_GetPerformanceCounter();
    if(now>p.deadline+step*3){p.deadline=now;return;}
    while(now<p.deadline){SDL_Delay(1);now=SDL_GetPerformanceCounter();}
}
} // namespace golgo13::native
