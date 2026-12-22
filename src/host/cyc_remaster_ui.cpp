// SDL adapter for the portable menu. It owns presentation and disk paths;
// the NESRecomp host owns machine snapshots, input latching and pause timing.
#include "remaster_menu.hpp"
#include "cyc_overworld_map.hpp"
#include "cyc_maze_map.hpp"
#include "cyc_maze_walls.hpp"
#include "stage_progress.hpp"
#include "edge_fill.hpp"
#include "refresh_presenter.hpp"
#include "input_feedback.hpp"
#include "decensor.hpp"
#include "cyc_state.h"
#ifndef GOLGO_LOW_POWER
#include "shader_pipeline.hpp"
#endif
#include "maze_hardware_renderer.hpp"
#include "maze_turn_audio.hpp"
#include "cyc_maze_audio.hpp"
#ifndef GOLGO_LOW_POWER
#include "cyc_fm_audio.hpp"
#endif
#include "cyc_maze_mode.hpp"
#include "cyc_render.h"
#include "cyc_core.h"
#include "cpu6502.h" // Existing trusted post-RTS observation hook; no CPU execution here.
#include "cyc_ui.h"
#include "cyc_settings.h"
#include "cyc_overlay.h"
#include "cyc_tcp.h"
#include <SDL.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <memory>
#include <iomanip>

namespace {
using namespace golgo::host;
AudioRendering current_audio_rendering() {
#ifdef GOLGO_LOW_POWER
    return AudioRendering::Nes;
#else
    return audio_rendering();
#endif
}
namespace fs = std::filesystem;
constexpr int canvas_width = 640, canvas_height = 480;
FrameAccumulator frame_clock;
FrameInterpolator frame_images;
FrameRate frame_rate=FrameRate::Default;
std::uint64_t presentation_count=0,interpolated_count=0;
double display_hz=60.0;
bool frame_clock_active=false;
AudioChannels audio_channels=AudioChannels::Mono;
AudioExpander audio_expander;

bool smooth_maze_turn_audio=false;
bool health_bar_enabled=false;
SDL_Texture* health_bar_texture=nullptr;

int audio_stream_channels=0,audio_sample_rate=0;
std::uint64_t audio_output_frames=0;
unsigned audio_distinct_channels=0;
std::array<int,8> audio_peaks{};
bool vsync_requested=false,vsync_active=false;
Uint64 frame_sample_counter=0;
#ifndef GOLGO_LOW_POWER
std::unique_ptr<ShaderPipeline> shader_pipeline;
#endif
std::unique_ptr<MazeHardwareRenderer> maze_renderer;
fs::path shader_directory;
std::vector<std::string> selected_shaders;
CycBinding autofire_binding{};
CycBinding map_binding{SDL_SCANCODE_TAB,CYC_PAD_BUTTON(SDL_CONTROLLER_BUTTON_LEFTSTICK)};
bool map_enabled=true,map_open=false,map_held=false;
bool maze_overlay=false;
MazeMapDisplay maze_display=MazeMapDisplay::Overlay;
SDL_Texture* maze_sidebar_texture=nullptr;
int maze_sidebar_width=0;
std::vector<std::uint32_t> maze_sidebar_pixels;
bool map_overlay_open() {return map_open || maze_overlay;}
int map_pan_x=0,map_pan_y=0;
constexpr unsigned mapping_count=11;
AutofireButton autofire_button;
bool autofire_held=false,capture_armed=false,mapping_release=false;
std::uint64_t autofire_ticks=0,autofire_on_ticks=0;
int capture_action=-1;
bool capture_controller=false;
CycBinding& mapping(unsigned action) {
    // Eight NES inputs, the host menu, optional autofire and overworld map. Port two is
    // deliberately outside this single-player settings interface.
    extern CycUiHost* mapping_host();
    auto& bind=mapping_host()->settings->bind;
    return action<8 ? bind.button[0][action] : action==8 ? bind.shortcut[CYC_SC_MENU] : action==9 ? autofire_binding : map_binding;
}
void clear_shortcut_conflicts(CycBindings& bindings) {
    for (unsigned i=0;i<mapping_count;++i) for (auto& shortcut:bindings.shortcut) {
        if (&shortcut==&mapping(i)) continue;
        if (mapping(i).key && shortcut.key==mapping(i).key) shortcut.key=0;
        if (mapping(i).pad && shortcut.pad==mapping(i).pad) shortcut.pad=0;
    }
}

class WindowServices final : public MenuServices {
public:
#ifdef GOLGO_LOW_POWER
    bool supports(MenuFeature feature) const override {
        return feature!=MenuFeature::Shaders && feature!=MenuFeature::AudioRendering;
    }
#endif
    CycUiHost host{};
    SDL_Window* window = nullptr;
    SDL_Renderer* renderer = nullptr;
    fs::path directory;
    bool writable = false;
    InputMode input_mode = InputMode::Automatic;

    fs::path path(unsigned slot) const {
        char file[40];
        if (!slot) return directory / "autosave.cycstate";
        std::snprintf(file, sizeof(file), "slot-%02u.cycstate", slot);
        return directory / file;
    }
    bool slot_exists(unsigned slot) const override {
        std::error_code error;
        return fs::is_regular_file(path(slot), error);
    }
    std::string slot_description(unsigned slot) const override {
        if (!slot_exists(slot)) return "EMPTY";
        std::error_code error;
        const auto stamp = fs::last_write_time(path(slot), error);
        if (error) return "SAVED";
        const auto system = std::chrono::time_point_cast<std::chrono::system_clock::duration>(
            stamp - fs::file_time_type::clock::now() + std::chrono::system_clock::now());
        const auto time = std::chrono::system_clock::to_time_t(system);
        const auto* local = std::localtime(&time);
        char text[40] = "SAVED";
        if (local) std::strftime(text, sizeof(text), "%Y-%m-%d %H:%M:%S", local);
        return text;
    }
    bool save(unsigned slot, std::string& error) override {
        if (!writable) { error = "SAVE DIRECTORY UNAVAILABLE"; return false; }
        char detail[256]{};
        const bool ok = host.save_file && host.save_file(path(slot).string().c_str(), detail, sizeof(detail));
        if (!ok) error = detail[0] ? detail : "SAVE SERVICE UNAVAILABLE";
        return ok;
    }
    bool load(unsigned slot, std::string& error) override {
        if (!slot_exists(slot)) { error = "THIS SLOT IS EMPTY"; return false; }
        char detail[256]{};
        const bool ok = host.load_file && host.load_file(path(slot).string().c_str(), detail, sizeof(detail));
        if (!ok) error = detail[0] ? detail : "LOAD SERVICE UNAVAILABLE";
        return ok;
    }
    bool display(DisplayMode mode, std::string& error) override {
        const auto flags = mode == DisplayMode::Fullscreen ? SDL_WINDOW_FULLSCREEN :
                           mode == DisplayMode::Borderless ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0;
        if (SDL_SetWindowFullscreen(window, flags) != 0) { error = SDL_GetError(); return false; }
        host.settings->fullscreen = static_cast<int>(mode);
        host.apply();
        return true;
    }
    void persist(DisplayMode mode, AutosaveMode autosave) override {
        // Presentation preferences live beside the slots, outside the executable
        // directory. Machine state files use the host's atomic snapshot writer.
        if (!writable) return;
        std::ofstream config(directory / "remaster.ini");
        if (config) config << "Fullscreen " << static_cast<int>(mode) << '\n'
                           << "Autosave " << static_cast<int>(autosave) << '\n'
                           << "InputMode " << static_cast<int>(input_mode) << '\n'
                           << "HealthCheat " << static_cast<int>(runtime_cheats().health) << '\n'
                           << "BulletsCheat " << static_cast<int>(runtime_cheats().bullets) << '\n'
                           << "NoPassiveDrain " << runtime_cheats().disable_passive_health_loss << '\n'
                           << "FillScreen " << screen_fill_enabled() << '\n'
                           << "AspectRatio " << static_cast<int>(aspect_ratio()) << '\n'
                           << "FrameRate " << static_cast<int>(frame_rate) << '\n'
                           << "AudioChannels " << static_cast<int>(audio_channels) << '\n';
        if (config) config << "SmoothMazeTurnAudio " << smooth_maze_turn_audio << '\n';
        if (config) config << "AudioRendering " << static_cast<int>(current_audio_rendering()) << '\n';
        if (config) config << "Decensor " << decensor_enabled() << '\n';
        if (config) {
            config << "Vibration " << vibration_enabled() << '\n';
            config << "ExplicitDirections " << host.settings->bind.explicit_directions[0] << '\n';
            config << "OverworldMap " << map_enabled << '\n';
            config << "MazeMap " << static_cast<int>(maze_display) << '\n';
            config << "RememberDestroyedMazeWalls " << remember_maze_walls_preference() << '\n';
            config << "Maze3D " << maze_renderer->enabled() << '\n';
            config << "MazeRenderResolution " << static_cast<int>(maze_renderer->resolution()) << '\n';
            for (unsigned i=0;i<mapping_count;++i) config << "MapKey" << i << ' ' << mapping(i).key << '\n' << "MapPad" << i << ' ' << mapping(i).pad << '\n';
            for (const auto& shader:selected_shaders) config<<"Shader "<<std::quoted(shader)<<'\n';
        }
        if(config) config << "Difficulty " << static_cast<int>(runtime_difficulty()) << std::endl << "HealthBar " << health_bar_enabled << std::endl;
        host.save();
    }
    void quit() override { host.quit(); }
    void difficulty_changed(Difficulty mode) override {set_difficulty(mode);}
    void health_bar_changed(bool value) override {health_bar_enabled=value;}
    void overworld_map_changed(bool enabled) override {map_enabled=enabled;if (!enabled) map_open=false;}
    void maze_map_changed(MazeMapDisplay mode) override {maze_display=mode;maze_overlay=false;}
    void remember_maze_walls_changed(bool value) override {set_remember_maze_walls(value);}
    bool maze_3d_changed(bool enabled,std::string& error) override {
        if (!maze_renderer->enable(enabled,error)) return false;
#ifndef GOLGO_LOW_POWER
        shader_pipeline->reset_temporal();
#endif
        return true;
    }
    void maze_resolution_changed(MazeRenderResolution value) override {
        maze_renderer->resolution(value);
#ifndef GOLGO_LOW_POWER
        shader_pipeline->reset_temporal();
#endif
    }
    void cheats_changed(const CheatSettings& settings) override { set_runtime_cheats(settings); }
    void screen_fill_changed(bool enabled) override { set_screen_fill(enabled); }
    void aspect_changed(AspectRatio aspect) override { set_aspect_ratio(aspect); }
    void framerate_changed(FrameRate mode) override { frame_rate=mode; frame_images.reset(); }
    void audio_channels_changed(AudioChannels mode) override { audio_channels=mode; }
#ifndef GOLGO_LOW_POWER
    void audio_rendering_changed(AudioRendering mode) override {set_audio_rendering(mode);}
#endif
    void maze_turn_audio_changed(bool value) override {smooth_maze_turn_audio=value;set_maze_audio_correction(value);}
    std::string mapping_label(unsigned action,bool controller) const override {
        char name[128]; const auto& bind=mapping(action);
        if (controller) cyc_pad_text(bind.pad,name,sizeof(name)); else cyc_key_text(bind.key,name,sizeof(name));
        return name;
    }
    void begin_mapping(unsigned action,bool controller) override {
        capture_action=static_cast<int>(action); capture_controller=controller;
        capture_armed=false; mapping_release=true;
    }
    void cancel_mapping() override { capture_action=-1; capture_armed=false; mapping_release=true; }
    void reset_mappings() override {
        CycBindings defaults; cyc_bindings_default(&defaults);
        for (unsigned i=0;i<8;++i) host.settings->bind.button[0][i]=defaults.button[0][i];
        host.settings->bind.shortcut[CYC_SC_MENU]=defaults.shortcut[CYC_SC_MENU];
        host.settings->bind.explicit_directions[0]=false; autofire_binding={};
        map_binding={SDL_SCANCODE_TAB,CYC_PAD_BUTTON(SDL_CONTROLLER_BUTTON_LEFTSTICK)};
        clear_shortcut_conflicts(host.settings->bind);
        mapping_release=true;
    }
    void vibration_changed(bool enabled) override { set_vibration(enabled); }
    bool decensor_changed(bool enabled,std::string& error) override {
        if(maze_run().active){error="END THE MAZE RUN BEFORE CHANGING ROM CONTENT";return false;}
        if (!set_decensor(enabled,error)) return false;
        frame_images.reset(); return true;
    }
    bool decensor_available() const override {std::error_code error;return decensor_ready() && fs::is_regular_file(shader_directory.parent_path()/"decensor.ips",error);}
#ifndef GOLGO_LOW_POWER
    std::vector<std::string> shader_files() const override { return shader_catalog(shader_directory); }
    std::vector<std::string> shader_chain() const override { return selected_shaders; }
    bool apply_shaders(const std::vector<std::string>& paths,std::string& error) {
        ShaderPlan plan;
        if (!load_shader_plan(shader_directory,paths,plan,error) || !shader_pipeline->load(plan,error)) return false;
        selected_shaders=paths; return true;
    }
    bool shader_add(const std::string& path,std::string& error) override {
        auto next=selected_shaders; next.push_back(path); return apply_shaders(next,error);
    }
    bool shader_edit(unsigned index,int action,std::string& error) override {
        auto next=selected_shaders;
        if (index>=next.size()) { error="SHADER IS NOT IN CHAIN"; return false; }
        if (action==0 && index) std::swap(next[index],next[index-1]);
        else if (action==1 && index+1<next.size()) std::swap(next[index],next[index+1]);
        else if (action==2) next.erase(next.begin()+index);
        else { error="SHADER IS ALREADY AT THAT END"; return false; }
        return apply_shaders(next,error);
    }
    void shaders_clear() override { shader_pipeline->clear(); selected_shaders.clear(); }
#else
    std::vector<std::string> shader_files() const override {return {};}
    std::vector<std::string> shader_chain() const override {return {};}
    bool apply_shaders(const std::vector<std::string>&,std::string& error) {error="FILTERS EXCLUDED FROM THIS BUILD";return false;}
    bool shader_add(const std::string&,std::string& error) override {return apply_shaders({},error);}
    bool shader_edit(unsigned,int,std::string& error) override {return apply_shaders({},error);}
    void shaders_clear() override {}
#endif
    std::string audio_status() const override {
        if (!audio_sample_rate) return {};
        if (!audio_stream_channels) return " (NO DEVICE)";
        return audio_stream_channels==audio_channel_count(audio_channels) ? "" : audio_stream_channels==1 ? " (MONO OUTPUT)" : " (STEREO OUTPUT)";
    }
    bool start_act(unsigned index, std::string& error) override {
        leave_maze_mode();
        return golgo::host::start_act(index, host.restart_machine, error);
    }
    bool start_maze(MazeSelection selection,std::string& error) override {
        map_open=maze_overlay=false;return start_maze_mode(selection,host.restart_machine,error);
    }
    bool maze_challenge_active() const override {return maze_challenge();}
    void end_maze() override {leave_maze_mode();char error[256]{};host.restart_machine(error,sizeof(error));}
    void input_source(InputMode mode) override {
        input_mode = mode;
        host.settings->bind.source[0] = mode == InputMode::Automatic ? 3 : mode == InputMode::Keyboard ? 1 : 2;
    }
};

WindowServices services;
CycUiHost* mapping_host() { return &services.host; }
std::unique_ptr<RemasterMenu> menu;
SDL_Texture* texture = nullptr;
std::array<std::uint32_t, canvas_width * canvas_height> pixels;
std::string toast;
std::uint64_t toast_until = 0;
bool frame_advanced = false;
std::uint64_t last_render = 0;
int persisted_fullscreen = 0;
StageProgress frame_start;
bool stage_observer_supported = false;
bool stage_completion_pending = false;
void (*previous_rts_observer)() = nullptr;

bool stage_code_matches() {
    // Fixed-bank $D379, including the flag-gated INC $0100 and end pose.
    static constexpr std::uint8_t code[] = {
        0xA6,0x36,0xBD,0x7A,0xF7,0x29,0x40,0xF0,0x07,0x8A,0x48,0x20,0x40,0xD7,0x68,0xAA,
        0xBD,0x7A,0xF7,0x29,0x80,0xF0,0x03,0xEE,0x00,0x01,0xA9,0xA1,0x8D,0x38,0x02,
        0xA9,0x10,0x8D,0x3B,0x02,0xA9,0x00,0x85,0x33,0x85,0x34,0x60};
    for (unsigned i = 0; i < sizeof(code); ++i) {
        std::uint8_t byte = 0;
        if (!cyc_debug_peek(static_cast<std::uint16_t>(0xD379+i), &byte) || byte != code[i]) return false;
    }
    // The unique JSR $D32D returns to $CB17, before the rest of the frame
    // can initialize the next room and replace phase/pose work.
    static constexpr std::uint8_t call[] = {0x20,0x2D,0xD3};
    for (unsigned i = 0; i < sizeof(call); ++i) {
        std::uint8_t byte = 0;
        if (!cyc_debug_peek(static_cast<std::uint16_t>(0xCB14+i), &byte) || byte != call[i]) return false;
    }
    return true;
}

StageProgress sample_stage_progress() {
    // Only this adapter knows the original layout. The menu sees a typed event.
    const auto* ram = cyc_cpu_ram();
    StageProgress state;
    state.phase = ram[0x14]; state.scene_step = ram[0x30];
    state.program_bank = ram[0xFB]; state.variant = ram[0x100];
    state.player_tile = ram[0x238]; state.player_x = ram[0x23B];
    state.scene_work_a = ram[0x33]; state.scene_work_b = ram[0x34];
    cyc_debug_peek(static_cast<std::uint16_t>(0xF77A + ram[0x36]), &state.scene_flags);
    return state;
}

void observe_scene_return() {
    if (stage_observer_supported && cpu.pc == 0xCB17 &&
        completed_stage(frame_start, sample_stage_progress())) stage_completion_pending = true;
    if (previous_rts_observer) previous_rts_observer();
}

void text(int x, int y, const std::string& value, std::uint32_t color, int scale = 2) {
    cyc_overlay_text(pixels.data(), canvas_width, canvas_height, x, y, scale, color, value.c_str());
}
void panel(int x, int y, int w, int h, std::uint32_t color) {
    for (int row = std::max(0, y); row < std::min(canvas_height, y+h); ++row)
        std::fill(pixels.begin()+row*canvas_width+std::max(0,x),
                  pixels.begin()+row*canvas_width+std::min(canvas_width,x+w), color);
}
void draw_health_bar() {
    if(!health_bar_enabled || menu->open() || map_overlay_open() || maze_run().finished)return;
    const auto* r=cyc_cpu_ram();const unsigned bank=r[0xfb],phase=r[0x14];
    const bool gameplay=((bank==0 || bank==6) && phase>=3 && phase<=5) || (bank==2 && phase>=0x10 && phase<=0x13) || (bank==4 && phase==0x20) || (bank==5 && phase==4);
    if(!gameplay)return;
    int width=0,height=0;const auto* original=cyc_render_present(&width,&height);const auto* picture=present_screen(original,width,height);
    if(!picture || height!=240)return;
    const auto layout=current_screen_layout();const int origin=layout.extended ? 0 : layout.native_x;
    const unsigned health=r[0x39]&128 ? 0 : r[0x38]+256u*r[0x39],filled=health_bar_width(health);
    std::array<std::uint32_t,85*10> bar;bar.fill(0xff252b30);
    for(unsigned y=0;y<10;++y)for(unsigned x=0;x<filled;++x)bar[y*85+x]=0xff000000|health_bar_color(health);
    // Reuse the counter glyphs above the bar. The composed frame already
    // anchors side-scroll HUD glyphs at the left, independently of the camera.
    std::array<bool,85*10> glyphs{};
    for(int y=1;y<9;++y)for(int x=2;x<50;++x){const auto color=picture[(19+y)*width+origin+14+x];glyphs[y*85+x]=((color>>16)&255)>190 && ((color>>8)&255)>190 && (color&255)>190;}
    for(int y=0;y<10;++y)for(int x=0;x<85;++x){bool border=false;for(int dy=-1;dy<=1;++dy)for(int dx=-1;dx<=1;++dx)if(x+dx>=0 && x+dx<85 && y+dy>=0 && y+dy<10)border|=glyphs[(y+dy)*85+x+dx];if(border)bar[y*85+x]=glyphs[y*85+x] ? 0xffffffff : 0xff000000;}
    if(!health_bar_texture)health_bar_texture=SDL_CreateTexture(services.renderer,SDL_PIXELFORMAT_ARGB8888,SDL_TEXTUREACCESS_STREAMING,85,10);
    if(health_bar_texture){SDL_UpdateTexture(health_bar_texture,nullptr,bar.data(),85*4);const SDL_Rect destination{origin+14,19,85,10};SDL_RenderCopy(services.renderer,health_bar_texture,nullptr,&destination);}
}
void tcp_status(int id, const char*) {
    if (!menu) { cyc_tcp_err(id, "menu unavailable"); return; }
    char title[256], message[700], fields[1200];
    cyc_tcp_quote(menu->title().c_str(), title, sizeof(title));
    cyc_tcp_quote(menu->message().c_str(), message, sizeof(message));
    std::snprintf(fields, sizeof(fields), "\"open\":%s,\"title\":%s,\"selected\":%u,\"slot\":%u,\"fullscreen\":%d,\"message\":%s,\"autosave\":%d,\"stage_supported\":%s,\"cheats\":{\"health\":%d,\"bullets\":%d,\"no_passive\":%s}",
        menu->open() ? "true" : "false", title, menu->selected(), menu->manual_slot(), services.host.settings->fullscreen, message,
        static_cast<int>(menu->autosave_mode()), stage_observer_supported ? "true" : "false",
        static_cast<int>(runtime_cheats().health), static_cast<int>(runtime_cheats().bullets),
        runtime_cheats().disable_passive_health_loss ? "true" : "false");
    const auto layout = current_screen_layout();
    const std::string response = std::string(fields) + ",\"fill_screen\":" +
        (screen_fill_enabled() ? "true" : "false") + ",\"aspect_ratio\":" +
        std::to_string(static_cast<int>(aspect_ratio())) + ",\"native_x\":" +
        std::to_string(layout.native_x) + ",\"extended\":" + (layout.extended ? "true" : "false") +
        ",\"match_refresh\":" + (frame_rate==FrameRate::MatchRefresh ? "true" : "false") +
        ",\"refresh_hz\":" + std::to_string(display_hz) +
        ",\"vsync_requested\":" + (vsync_requested ? "true" : "false") +
        ",\"vsync\":" + (vsync_active ? "true" : "false") +
        ",\"presentations\":" + std::to_string(presentation_count) +
        ",\"interpolated\":" + std::to_string(interpolated_count);
    const std::string audio_response=response + ",\"audio_channels\":" + std::to_string(audio_channel_count(audio_channels)) +
        ",\"audio_stream_channels\":" + std::to_string(audio_stream_channels) + ",\"audio_sample_rate\":" + std::to_string(audio_sample_rate) +
        ",\"audio_frames\":" + std::to_string(audio_output_frames) + ",\"audio_distinct\":" + std::to_string(audio_distinct_channels)+
        ",\"smooth_maze_turn_audio\":"+(smooth_maze_turn_audio ? "true" : "false")+",\"maze_audio_corrected_restarts\":"+std::to_string(maze_audio_corrected_restarts())+
        ",\"audio_rendering\":"+std::to_string(static_cast<int>(current_audio_rendering()))+
#ifndef GOLGO_LOW_POWER
        ",\"fm_samples\":"+std::to_string(fm_generated_samples())+",\"fm_peak\":"+std::to_string(fm_peak())+",\"fm_driver_ticks\":"+std::to_string(fm_driver_ticks());
#else
        ",\"fm_samples\":0,\"fm_peak\":0,\"fm_driver_ticks\":0";
#endif
    std::string peaks="[";
    for (int channel=0;channel<audio_stream_channels;++channel) peaks+=(channel ? "," : "")+std::to_string(audio_peaks[channel]);
    std::string input_response=audio_response+",\"audio_peaks\":"+peaks+"]"+
        ",\"vibration\":"+(vibration_enabled() ? "true" : "false")+
        ",\"capturing\":"+(menu->capturing_mapping() ? "true" : "false")+",\"mappings\":[";
    for (unsigned i=0;i<mapping_count;++i) input_response+=(i ? "," : "")+std::string("[")+std::to_string(mapping(i).key)+","+std::to_string(mapping(i).pad)+"]";
    input_response+="],\"decensor\":"+std::string(decensor_enabled() ? "true" : "false")+
        ",\"decensor_ready\":"+(decensor_ready() ? "true" : "false")+
        ",\"content_crc32\":"+std::to_string(decensor_payload_crc())+
        ",\"compiled_prg_eligible\":"+(decensor_compiled_prg() ? "true" : "false")+
        ",\"autofire_ticks\":"+std::to_string(autofire_ticks)+",\"autofire_on_ticks\":"+std::to_string(autofire_on_ticks)+",\"feedback_counts\":[";
    for (unsigned i=0;i<4;++i) input_response+=(i ? "," : "")+std::to_string(feedback_count(static_cast<FeedbackEvent>(i)));
#ifndef GOLGO_LOW_POWER
    input_response+="],\"shader_supported\":"+std::string(shader_pipeline && shader_pipeline->supported() ? "true" : "false")+
        ",\"shader_passes\":"+std::to_string(shader_pipeline ? shader_pipeline->passes() : 0)+",\"shader_chain\":[";
#else
    input_response+="],\"shader_supported\":false,\"shader_passes\":0,\"shader_chain\":[";
#endif
    for (unsigned i=0;i<selected_shaders.size();++i) { char quoted[2048]; cyc_tcp_quote(selected_shaders[i].c_str(),quoted,sizeof(quoted)); input_response+=(i ? "," : "")+std::string(quoted); }
    const auto& atlas=overworld_map();
    input_response+="],\"map_enabled\":"+std::string(map_enabled ? "true" : "false")+",\"map_open\":"+(map_open ? "true" : "false")+
        ",\"map_available\":"+(atlas.available() ? "true" : "false")+",\"map_area\":"+std::to_string(atlas.current_area())+
        ",\"map_cell\":"+std::to_string(atlas.current_cell())+",\"map_rooms\":[";
    for (unsigned i=0;i<atlas.rooms().size();++i) {
        const auto& room=atlas.rooms()[i];
        input_response+=(i ? "," : "")+std::string("{\"area\":")+std::to_string(room.area)+",\"room\":"+std::to_string(room.room)+
            ",\"cells\":"+std::to_string(room.cells)+",\"discovered\":"+std::to_string(room.discovered)+",\"x\":"+std::to_string(room.x)+",\"y\":"+std::to_string(room.y)+",\"compact\":"+(room.compact ? "true" : "false")+"}";
    }
    input_response+="],\"map_links\":[";
    for (unsigned i=0;i<atlas.connections().size();++i) {
        const auto& link=atlas.connections()[i];
        input_response+=(i ? "," : "")+std::string("{\"from\":")+std::to_string(link.from)+",\"to\":"+std::to_string(link.to)+",\"direction\":"+std::to_string(static_cast<unsigned>(link.direction))+",\"maze\":"+(link.maze ? "true" : "false")+"}";
    }
    const auto* floor=maze_map().current_floor();
    input_response+="],\"maze_map_mode\":"+std::to_string(static_cast<int>(maze_display))+",\"maze_map_available\":"+(maze_map().available() ? "true" : "false")+
        ",\"maze_map_overlay\":"+(maze_overlay ? "true" : "false")+",\"maze_map_sidebar\":"+(!maze_challenge() && maze_display==MazeMapDisplay::Sidebar && aspect_ratio()!=AspectRatio::Native && maze_map().available() ? "true" : "false")+
        ",\"maze_map_x\":"+std::to_string(maze_map().x())+",\"maze_map_y\":"+std::to_string(maze_map().y())+",\"maze_map_facing\":"+std::to_string(maze_map().facing())+
        ",\"maze_map_floor\":"+std::to_string(floor ? floor->identity : 0)+",\"maze_map_floors\":"+std::to_string(maze_map().floors().size())+",\"maze_map_cells\":[";
    if (floor) for (unsigned i=0;i<floor->cells.size();++i) {
        const auto& cell=floor->cells[i];if (i) input_response+=",";
        input_response+="["+std::to_string(cell.explored)+","+std::to_string(cell.geometry);
        for (auto feature:cell.features) input_response+=","+std::to_string(feature);
        input_response+="]";
    }
    const auto& render=maze_renderer->stats();
    input_response+="],\"maze_map_edges\":[";
    if (floor) for (unsigned i=0;i<floor->cells.size();++i) {
        const auto& cell=floor->cells[i];input_response+=(i ? "," : "")+std::string("[")+std::to_string(cell.known_edges)+","+std::to_string(cell.passages)+"]";
    }
    input_response+="],\"maze_3d_enabled\":"+std::string(maze_renderer->enabled() ? "true" : "false")+
        ",\"maze_3d_supported\":"+(render.supported ? "true" : "false")+",\"maze_3d_active\":"+(render.active ? "true" : "false")+
        ",\"maze_render_resolution\":"+std::to_string(static_cast<int>(maze_renderer->resolution()))+
        ",\"maze_render_width\":"+std::to_string(render.width)+",\"maze_render_height\":"+std::to_string(render.height)+
        ",\"maze_render_triangles\":"+std::to_string(render.triangles)+",\"maze_laser_beams\":"+std::to_string(render.laser_beams)+
        ",\"maze_fall_active\":"+(render.fall_active ? "true" : "false")+",\"maze_fall_landing\":"+(render.fall_landing ? "true" : "false")+",\"maze_fall_travel\":"+std::to_string(render.fall_travel)+
        ",\"remember_maze_walls\":"+(remember_maze_walls_enabled() ? "true" : "false")+",\"destroyed_maze_walls\":"+std::to_string(destroyed_maze_walls().size());
    const auto& run=maze_run();
    input_response+=",\"difficulty\":"+std::to_string(static_cast<unsigned>(runtime_difficulty()))+",\"health_bar\":"+(health_bar_enabled ? "true" : "false");
    input_response+=",\"maze_run_active\":"+std::string(run.active ? "true" : "false")+",\"maze_run_entered\":"+(run.entered ? "true" : "false")+
        ",\"maze_run_finished\":"+(run.finished ? "true" : "false")+",\"maze_run_won\":"+(run.won ? "true" : "false")+
        ",\"maze_run_challenge\":"+(run.selection.challenge ? "true" : "false")+",\"maze_run_frames\":"+std::to_string(run.frames)+
        ",\"maze_run_seed\":"+std::to_string(run.selection.seed)+",\"maze_run_password\":\""+maze_password(run.selection)+"\"";
    input_response+=",\"maze_zones\":[";
    unsigned zone_index=0;
    for(const auto& zone:maze_run_definition().floors) {
        input_response+=(zone_index++ ? "," : "")+std::string("{\"level\":")+std::to_string(zone.level)+",\"segment\":"+std::to_string(zone.segment)+",\"portals\":[";
        unsigned portal_index=0;
        for(const auto& p:zone.portals)input_response+=(portal_index++ ? "," : "")+std::string("[")+std::to_string(p.x)+","+std::to_string(p.y)+","+std::to_string(p.facing)+","+std::to_string(static_cast<unsigned>(p.kind))+","+std::to_string(p.destination)+","+std::to_string(p.target_x)+","+std::to_string(p.target_y)+","+std::to_string(p.target_facing)+"]";
        input_response+="],\"encounters\":[";
        unsigned encounter_index=0;
        for(const auto& e:zone.encounters)input_response+=(encounter_index++ ? "," : "")+std::string("[")+std::to_string(e.x)+","+std::to_string(e.y)+","+std::to_string(e.facing)+","+std::to_string(e.type)+"]";
        input_response+="]}";
    }
    input_response+="]";
    cyc_tcp_ok(id,input_response.c_str());
}
}

extern "C" bool cyc_ui_init(SDL_Window* window, SDL_Renderer* renderer, const CycUiHost* host) {
    initialize_maze_mode();
    services.host = *host; services.window = window; services.renderer = renderer;
    initialize_maze_audio_trace();
#ifndef GOLGO_LOW_POWER
    initialize_fm_audio();
#endif
    char* base=SDL_GetBasePath(); shader_directory=fs::u8path(base ? base : ".")/"shaders"; if (base) SDL_free(base);
    if (const auto* directory=std::getenv("GOLGO13_SHADER_DIR")) shader_directory=fs::u8path(directory);
#ifndef GOLGO_LOW_POWER
    shader_pipeline=std::make_unique<ShaderPipeline>(); shader_pipeline->initialize(renderer);
#endif
    maze_renderer=std::make_unique<MazeHardwareRenderer>(renderer);
    std::vector<std::string> stored_shaders;
    const char* override_directory = std::getenv("GOLGO13_SAVE_DIR");
    char* preferred = override_directory ? nullptr : SDL_GetPrefPath("Golgo13TSE", "WindowsPreview");
    if (override_directory || preferred) {
        services.directory = override_directory ? fs::u8path(override_directory) : fs::u8path(preferred) / "saves";
        if (preferred) SDL_free(preferred);
        std::error_code error;
        fs::create_directories(services.directory, error);
        services.writable = !error;
    }
    menu = std::make_unique<RemasterMenu>(services);
    int fullscreen = host->settings->fullscreen, autosave = 0, input_mode = 0;
    bool edge_fill = true;
    int aspect = 0, framerate = 0, audio_layout = 0, decensor=0;
    bool has_screen_fill = false;
    CheatSettings cheats;
    std::ifstream config;
    if (services.writable) config.open(services.directory / "remaster.ini");
    std::string key; int value;
    while (config >> key) {
        if (key=="Shader") { std::string path; if (!(config>>std::quoted(path))) break; stored_shaders.push_back(path); continue; }
        if (!(config>>value)) break;
        if (key == "Fullscreen" && value >= 0 && value <= 2) fullscreen = value;
        if (key == "Autosave" && value >= 0 && value <= 2) autosave = value;
        if (key == "InputMode" && value >= 0 && value <= 2) input_mode = value;
        if (key == "HealthCheat" && value >= 0 && value <= 2) cheats.health = static_cast<CounterCheat>(value);
        if (key == "BulletsCheat" && value >= 0 && value <= 2) cheats.bullets = static_cast<CounterCheat>(value);
        if (key == "NoPassiveDrain" && (value == 0 || value == 1)) cheats.disable_passive_health_loss = value != 0;
        if (key == "FillRightEdge" && !has_screen_fill && (value == 0 || value == 1)) edge_fill = value != 0;
        if (key == "FillScreen" && (value == 0 || value == 1)) { edge_fill = value != 0; has_screen_fill = true; }
        if (key == "AspectRatio" && value >= 0 && value <= 2) aspect = value;
        if (key == "FrameRate" && (value==0 || value==1)) framerate=value;
        if (key == "AudioChannels" && value>=0 && value<=3) audio_layout=value;
        if (key == "SmoothMazeTurnAudio" && (value==0 || value==1)) smooth_maze_turn_audio=value!=0;
#ifndef GOLGO_LOW_POWER
        if (key == "AudioRendering" && value>=0 && value<=2) set_audio_rendering(static_cast<AudioRendering>(value));
#endif
        if (key == "Difficulty" && value>=0 && value<=2) set_difficulty(static_cast<Difficulty>(value));
        if (key == "HealthBar" && (value==0 || value==1)) health_bar_enabled=value!=0;
        if (key == "Decensor" && (value==0 || value==1)) decensor=value;
        if (key == "OverworldMap" && (value==0 || value==1)) map_enabled=value!=0;
        if (key == "MazeMap" && value>=0 && value<=2) maze_display=static_cast<MazeMapDisplay>(value);
        if (key == "RememberDestroyedMazeWalls" && (value==0 || value==1)) set_remember_maze_walls(value!=0);
        if (key == "Maze3D" && value==1) {std::string ignored;maze_renderer->enable(true,ignored);}
        if (key == "MazeRenderResolution" && value>=0 && value<=3) maze_renderer->resolution(static_cast<MazeRenderResolution>(value));
        if (key == "Vibration" && (value==0 || value==1)) set_vibration(value!=0);
        if (key == "ExplicitDirections" && (value==0 || value==1)) host->settings->bind.explicit_directions[0]=value!=0;
        for (unsigned i=0;i<mapping_count;++i) {
            if (key=="MapKey"+std::to_string(i) && value>=0 && value<SDL_NUM_SCANCODES) mapping(i).key=value;
            if (key=="MapPad"+std::to_string(i) && (value==0 || (value>=1 && value<=SDL_CONTROLLER_BUTTON_MAX) || (value>=100 && value<100+SDL_CONTROLLER_AXIS_MAX*2))) mapping(i).pad=value;
        }
    }
    std::string error;
    if (initialize_decensor((shader_directory.parent_path()/"decensor.ips").u8string(),error) && decensor) services.decensor_changed(true,error);
    menu->restore_decensor(decensor_enabled());
    menu->restore_overworld_map(map_enabled);
    menu->restore_gameplay(runtime_difficulty(),health_bar_enabled);
    menu->restore_maze_map(maze_display);
    menu->restore_remember_maze_walls(remember_maze_walls_preference());
    menu->restore_maze_render(maze_renderer->enabled(),maze_renderer->resolution());
#ifndef GOLGO_LOW_POWER
    if (!stored_shaders.empty() && !services.apply_shaders(stored_shaders,error)) { toast="SHADER LOAD FAILED: "+error; toast_until=SDL_GetTicks64()+5000; }
#endif
    clear_shortcut_conflicts(host->settings->bind);
    if (!services.display(static_cast<DisplayMode>(fullscreen), error)) fullscreen = host->settings->fullscreen;
    menu->restore_settings(static_cast<DisplayMode>(fullscreen), static_cast<AutosaveMode>(autosave));
    services.input_source(static_cast<InputMode>(input_mode));
    menu->restore_input(static_cast<InputMode>(input_mode));
    set_runtime_cheats(cheats);
    menu->restore_cheats(cheats);
    initialize_edge_capture();
    set_screen_fill(edge_fill);
    set_aspect_ratio(static_cast<AspectRatio>(aspect));
    menu->restore_screen_fill(edge_fill);
    menu->restore_aspect(static_cast<AspectRatio>(aspect));
    services.framerate_changed(static_cast<FrameRate>(framerate));
    menu->restore_framerate(static_cast<FrameRate>(framerate));
    services.audio_channels_changed(static_cast<AudioChannels>(audio_layout));
    menu->restore_audio_channels(static_cast<AudioChannels>(audio_layout));
    menu->restore_audio_rendering(current_audio_rendering());
    menu->restore_maze_turn_audio(smooth_maze_turn_audio);set_maze_audio_correction(smooth_maze_turn_audio);
    menu->restore_vibration(vibration_enabled());
    stage_observer_supported = stage_code_matches();
    persisted_fullscreen = fullscreen;
    texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, canvas_width, canvas_height);
    if (!texture) { menu.reset(); return false; }
    previous_rts_observer = cyc_cpu_rts_observer;
    cyc_cpu_rts_observer = observe_scene_return;
    SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND);
    SDL_SetTextureScaleMode(texture, SDL_ScaleModeNearest);
    cyc_tcp_register("remaster", "project menu state", tcp_status);
    last_render = SDL_GetTicks64();
    std::printf("[golgo remaster] saves: %s\n", services.directory.string().c_str());
    return true;
}
extern "C" void cyc_ui_shutdown() {
    leave_maze_mode();cyc_state_set_prg_identity(nullptr);
    shutdown_maze_audio_trace();
#ifndef GOLGO_LOW_POWER
    shutdown_fm_audio();
    shader_pipeline.reset();
#endif
    SDL_DestroyTexture(maze_sidebar_texture);maze_sidebar_texture=nullptr;maze_sidebar_width=0;
    maze_renderer.reset();selected_shaders.clear();
    cyc_state_set_prg_compatibility(nullptr);
    if (cyc_cpu_rts_observer == observe_scene_return) cyc_cpu_rts_observer = previous_rts_observer;
    SDL_DestroyTexture(texture); texture = nullptr; menu.reset();
    SDL_DestroyTexture(health_bar_texture);health_bar_texture=nullptr;
}
extern "C" void cyc_ui_draw_shaders(SDL_Texture* input,int width,int height) {
    if (maze_renderer) if (auto* rendered=maze_renderer->draw(input,width,height,static_cast<std::uint64_t>(services.host.frames_done()))) {
        const SDL_Rect destination{0,0,width,height};SDL_RenderCopy(services.renderer,rendered,nullptr,&destination);
        input=rendered;SDL_QueryTexture(input,nullptr,nullptr,&width,&height);
    }
#ifndef GOLGO_LOW_POWER
    if (!shader_pipeline || !shader_pipeline->passes()) return;
    std::string error;
    if (!shader_pipeline->draw(input,width,height,static_cast<std::uint64_t>(services.host.frames_done()),error)) {
        toast="SHADER OUTPUT FAILED: "+error; toast_until=SDL_GetTicks64()+5000;
        shader_pipeline->clear(); selected_shaders.clear();
    }
#endif
}
extern "C" void cyc_ui_shader_reset_history() {
#ifndef GOLGO_LOW_POWER
    if (shader_pipeline) shader_pipeline->reset_temporal();
#endif
    if (maze_renderer) maze_renderer->reset_camera();
}
// The host uses this as its pause predicate for both project overlays.
extern "C" bool cyc_ui_menu_open() { return maze_run().finished || map_overlay_open() || (menu && menu->open()); }
extern "C" const std::uint32_t* cyc_ui_present(const std::uint32_t* original,int* width,int* height) {
    return present_screen(original,*width,*height);
}
extern "C" bool cyc_ui_match_refresh() { return frame_rate==FrameRate::MatchRefresh; }
extern "C" int cyc_ui_audio_channels() { return audio_channel_count(audio_channels); }
extern "C" void cyc_ui_audio_configure(int sample_rate,int stream_channels) {
    audio_sample_rate=sample_rate; audio_stream_channels=stream_channels;
    audio_output_frames=0; audio_distinct_channels=0; audio_peaks={};
    audio_expander.configure(sample_rate,stream_channels);
#ifndef GOLGO_LOW_POWER
    configure_fm_audio(sample_rate);
#endif
    reset_maze_audio_correction();
}
extern "C" void cyc_ui_audio_reset() { audio_expander.reset();reset_maze_audio_correction(); }
extern "C" const std::int16_t* cyc_ui_audio_mix(const std::int16_t* mono,std::size_t frames,std::size_t* samples) {
    const auto* output=audio_expander.process(mono,frames,*samples);
    audio_output_frames+=frames;
    for (std::size_t i=0;i<frames;++i) for (int channel=0;channel<audio_stream_channels;++channel) {
        const int value=output[i*audio_stream_channels+channel];
        audio_peaks[channel]=std::max(audio_peaks[channel],std::abs(value));
        if (value!=output[i*audio_stream_channels]) audio_distinct_channels|=1u<<channel;
    }
    return output;
}
extern "C" bool cyc_ui_vsync(bool enabled) {
    if (enabled==vsync_requested) return vsync_active;
    vsync_requested=enabled;
    vsync_active=false;
#if SDL_VERSION_ATLEAST(2,0,18)
    // Dummy/offscreen drivers have no physical refresh to synchronize with.
    // Some report success for this call without blocking RenderPresent.
    const char* driver=SDL_GetCurrentVideoDriver();
    if (driver && (std::strcmp(driver,"dummy")==0 || std::strcmp(driver,"offscreen")==0)) return false;
    const int result=SDL_RenderSetVSync(services.renderer,enabled ? 1 : 0);
    vsync_active=enabled && result==0;
    if (result!=0 && enabled) SDL_Log("VSync unavailable; using display-rate pacing: %s",SDL_GetError());
#endif
    return vsync_active;
}
extern "C" double cyc_ui_refresh_seconds() {
    // Query the current window's display, including after a move/fullscreen
    // change. A dummy-driver override makes high-refresh timing testable.
    SDL_DisplayMode mode{};
    const int display=SDL_GetWindowDisplayIndex(services.window);
    display_hz=display>=0 && SDL_GetCurrentDisplayMode(display,&mode)==0 && mode.refresh_rate>0 ? mode.refresh_rate : 60.0;
    const char* driver=SDL_GetCurrentVideoDriver();
    const char* test=std::getenv("GOLGO13_TEST_REFRESH_HZ");
    if (test && driver && (!std::strcmp(driver,"dummy") || !std::strcmp(driver,"offscreen"))) {
        const double hz=std::strtod(test,nullptr);
        if (hz>=20 && hz<=1000) display_hz=hz;
    }
    return 1.0/display_hz;
}
extern "C" int cyc_ui_frame_updates(double elapsed,double step,bool active,bool reset) {
    frame_sample_counter=SDL_GetPerformanceCounter();
    frame_clock_active=active;
    if (reset || !active) frame_images.reset();
    return frame_clock.advance(elapsed,step,active,reset);
}
extern "C" const std::uint32_t* cyc_ui_display_picture(const std::uint32_t* latest,bool smooth) {
    ++presentation_count;
    // Sample at composition time, not before the variable-cost CPU update.
    const double since_sample=static_cast<double>(SDL_GetPerformanceCounter()-frame_sample_counter)/SDL_GetPerformanceFrequency();
    const auto* result=frame_images.present(latest,frame_clock.alpha(since_sample),smooth);
    if (frame_images.blended()) ++interpolated_count;
    return result;
}
extern "C" const std::uint32_t* cyc_ui_latest_picture(int* width,int* height) {
    return frame_images.latest(*width,*height);
}
extern "C" void cyc_ui_toggle_menu() { if (map_overlay_open()) {map_open=maze_overlay=false;mapping_release=true;return;} if (menu) menu->input(MenuInput::Toggle); }
extern "C" void cyc_ui_nav(int input, bool) {
    if (maze_overlay) {if (input==CYC_UI_BACK || input==CYC_UI_TOGGLE) {maze_overlay=false;mapping_release=true;}return;}
    if (map_open) {
        if (input==CYC_UI_BACK || input==CYC_UI_TOGGLE) {map_open=false;mapping_release=true;}
        else if (input==CYC_UI_UP) --map_pan_y;
        else if (input==CYC_UI_DOWN) ++map_pan_y;
        else if (input==CYC_UI_LEFT) --map_pan_x;
        else if (input==CYC_UI_RIGHT) ++map_pan_x;
        else if (input==CYC_UI_ACCEPT) map_pan_x=map_pan_y=0;
        map_pan_x=std::clamp(map_pan_x,-4096,4096);map_pan_y=std::clamp(map_pan_y,-316,316);
        return;
    }
    if (menu && input >= 0 && input <= 6) menu->input(static_cast<MenuInput>(input));
}
extern "C" void cyc_ui_process_event(const SDL_Event*) {}
extern "C" bool cyc_ui_capture_event(const SDL_Event* event) {
    if (!menu || !menu->open()) return false;
    const bool input=event->type==SDL_KEYDOWN || event->type==SDL_KEYUP || event->type==SDL_CONTROLLERBUTTONDOWN || event->type==SDL_CONTROLLERBUTTONUP || event->type==SDL_CONTROLLERAXISMOTION;
    if (!menu->capturing_mapping()) return mapping_release && input;
    if (event->type==SDL_KEYDOWN && event->key.keysym.scancode==SDL_SCANCODE_ESCAPE) {
        menu->input(MenuInput::Back); return true;
    }
    if (!capture_armed) return input;
    int value=-1;
    if (event->type==SDL_KEYDOWN && !event->key.repeat) {
        const auto key=event->key.keysym.scancode;
        if (key==SDL_SCANCODE_DELETE || key==SDL_SCANCODE_BACKSPACE) value=0;
        else if (!capture_controller && key!=SDL_SCANCODE_F10) value=key;
    } else if (capture_controller && event->type==SDL_CONTROLLERBUTTONDOWN) value=CYC_PAD_BUTTON(event->cbutton.button);
    else if (capture_controller && event->type==SDL_CONTROLLERAXISMOTION && std::abs(int(event->caxis.value))>=20000) value=CYC_PAD_AXIS(event->caxis.axis,event->caxis.value>0);
    if (value<0) return input;
    auto& binds=services.host.settings->bind;
    // A physical input has one meaning. Move conflicting bindings instead of
    // silently firing two NES buttons or an unrelated host shortcut together.
    if (value) {
        for (unsigned i=0;i<mapping_count;++i) {
            auto& previous=capture_controller ? mapping(i).pad : mapping(i).key;
            if (previous==value) previous=0;
        }
        for (auto& shortcut:binds.shortcut) {
            auto& previous=capture_controller ? shortcut.pad : shortcut.key;
            if (previous==value) previous=0;
        }
    }
    auto& destination=capture_controller ? mapping(capture_action).pad : mapping(capture_action).key;
    destination=value;
    // Explicit controller directions disable the additional implicit stick;
    // all four direction bindings remain editable as buttons or axes.
    if (capture_controller && ((capture_action>=4 && capture_action<8) || CYC_PAD_IS_AXIS(value))) binds.explicit_directions[0]=true;
    capture_action=-1; capture_armed=false; mapping_release=true;
    menu->mapping_finished(value ? "MAPPING SAVED / CONFLICTING INPUT MOVED" : "BINDING CLEARED");
    return true;
}
extern "C" bool cyc_ui_filter_input(const CycInputFrame* frame,CycInputState* state) {
    bool neutral=true;
    for (int i=0;i<frame->key_count;++i) if (frame->keys[i]) neutral=false;
    for (int p=0;p<frame->pad_count;++p) {
        if (frame->pad_buttons[p]) neutral=false;
        for (int a=0;a<CYC_INPUT_PAD_AXES;++a) if (std::abs(int(frame->pad_axes[p][a]))>=16384) neutral=false;
    }
    if (neutral) { mapping_release=false; if (capture_action>=0) capture_armed=true; }
    const bool blocked=capture_action>=0 || mapping_release;
    const bool map_down=cyc_input_binding_down(&map_binding,frame,state->player_pad[0],services.host.settings->bind.source[0]);
    if (!blocked && !maze_run().finished && !maze_challenge() && map_down && !map_held && menu && !menu->open()) {
        if (map_overlay_open()) {map_open=maze_overlay=false;mapping_release=true;}
        else if (!maze_challenge() && maze_display!=MazeMapDisplay::Off && maze_map().available()) maze_overlay=true;
        else if (map_enabled && overworld_map().available()) {map_open=true;map_pan_x=map_pan_y=0;}
    }
    map_held=map_down;
    autofire_held=!blocked && cyc_input_binding_down(&autofire_binding,frame,state->player_pad[0],services.host.settings->bind.source[0]);
    if (blocked) { std::fill(std::begin(state->buttons),std::end(state->buttons),0); std::fill(std::begin(state->shortcut),std::end(state->shortcut),false); }
    return blocked;
}
extern "C" std::uint8_t cyc_ui_player_input(std::uint8_t buttons,bool blocked) {
    const bool stop=blocked || mapping_release || capture_action>=0;
    const auto result=autofire_button.apply(buttons,autofire_held,stop);
    if (autofire_held && !stop) { ++autofire_ticks; if (result&0x80) ++autofire_on_ticks; }
    return result;
}
extern "C" bool cyc_ui_autofire_down() { return autofire_held; }
extern "C" bool cyc_ui_feedback(std::uint16_t* low,std::uint16_t* high,unsigned* milliseconds) {
    const auto pulse=take_feedback(); *low=pulse.low; *high=pulse.high; *milliseconds=pulse.milliseconds;
    return pulse.milliseconds!=0;
}
extern "C" bool cyc_ui_vibration_enabled() { return vibration_enabled(); }
extern "C" void cyc_ui_feedback_stop() { clear_feedback(); }
extern "C" void cyc_ui_input_reset() { autofire_button=AutofireButton{}; }
extern "C" void cyc_ui_set_toast(const char* title, const char* body) {
    if (!title) return;
    toast = title;
    if (body && *body) toast += ": " + std::string(body);
    toast_until = SDL_GetTicks64() + 1500;
}
extern "C" void cyc_ui_frame_begin() {
    if (cpu.power_on) initialize_edge_capture();
    if (cpu.power_on) observe_overworld_frame(true);
    begin_screen_frame();
    seed_empty_cheat_counters();
    stage_completion_pending = false;
    if (stage_observer_supported) frame_start = sample_stage_progress();
}
extern "C" void cyc_ui_frame_done() {
    observe_difficulty();
    observe_maze_mode();
    observe_destroyed_maze_walls();
    observe_maze_frame();
    observe_overworld_frame(false);
    frame_advanced = true;
    if (frame_rate==FrameRate::MatchRefresh) {
        int width=0,height=0;
        const auto* native=cyc_render_present(&width,&height);
        const auto* picture=present_screen(native,width,height);
        const auto* ram=cyc_cpu_ram();
        const auto scene=std::uint64_t(ram[0x17]) | std::uint64_t(ram[0x14])<<8 |
            std::uint64_t(ram[0xFB])<<16 | std::uint64_t(static_cast<int>(aspect_ratio()))<<24;
        frame_images.push(picture,width,height,scene);
    }
    if (menu && stage_completion_pending) {
        menu->stage_cleared();
        if (menu->autosave_mode() == AutosaveMode::StageClear) {
            toast = menu->message(); toast_until = SDL_GetTicks64() + 2500;
        }
    }
}
extern "C" bool cyc_ui_quick_state(bool save) {
    const bool ok = menu && menu->quick_state(save);
    if (menu && !menu->open()) { toast = menu->message(); toast_until = SDL_GetTicks64() + 2500; }
    return ok;
}
extern "C" void cyc_ui_render() {
    if (!menu || !texture) return;
    if(maze_challenge())map_open=maze_overlay=false;
    const auto now = SDL_GetTicks64();
    // F11 is a host shortcut. Keep its result in the project's preference file
    // and reflect it in the menu rather than displaying a stale selector.
    if (services.host.settings->fullscreen != persisted_fullscreen) {
        persisted_fullscreen = services.host.settings->fullscreen;
        menu->sync_display(static_cast<DisplayMode>(persisted_fullscreen));
        services.persist(static_cast<DisplayMode>(persisted_fullscreen), menu->autosave_mode());
    }
    const auto previous_message = menu->message();
    menu->tick(!map_overlay_open() && (frame_rate==FrameRate::MatchRefresh ? frame_clock_active : frame_advanced) ? now - last_render : 0);
    if (!menu->open() && menu->message() != previous_message) {
        toast = menu->message(); toast_until = now + 2500;
    }
    frame_advanced = false; last_render = now;
    const bool open = menu->open();
    if (!maze_challenge() && !open && !map_overlay_open() && maze_display==MazeMapDisplay::Sidebar && aspect_ratio()!=AspectRatio::Native && maze_map().available()) {
        const auto layout=current_screen_layout();
        const int left=layout.native_x+256,sidebar=layout.width-left;
        if (sidebar>=40) {
            if (!maze_sidebar_texture || maze_sidebar_width!=sidebar) {
                SDL_DestroyTexture(maze_sidebar_texture);maze_sidebar_texture=SDL_CreateTexture(services.renderer,SDL_PIXELFORMAT_ARGB8888,SDL_TEXTUREACCESS_STREAMING,sidebar,240);maze_sidebar_width=sidebar;
                if (maze_sidebar_texture) SDL_SetTextureScaleMode(maze_sidebar_texture,SDL_ScaleModeNearest);
            }
            auto& side=maze_sidebar_pixels;side.assign(static_cast<unsigned>(sidebar)*240,0xff101923);
            const auto label=[&](int y,const char* value,std::uint32_t color){cyc_overlay_text(side.data(),sidebar,240,4,y,1,color,value);};
            label(6,"MAZE MAP",0x67d8c8);
            label(18,maze_zone_label().c_str(),0xb3c8d6);
            if(maze_run().active){label(228,"PASSWORD",0xb3c8d6);label(235,maze_password(maze_run().selection).c_str(),0xffc574);}
            paint_maze_map(maze_map(),side.data(),sidebar,240,4,32,sidebar-8,138);
            label(180,"YOU",0xff3939);label(190,"DOOR",0xffc574);label(200,"STAIRS",0x67d8c8);label(210,"TRAP",0xff963d);label(220,"ENEMY",0xed68df);
            if (maze_sidebar_texture) {
                SDL_UpdateTexture(maze_sidebar_texture,nullptr,side.data(),sidebar*4);
                const SDL_Rect destination{left,0,sidebar,240};SDL_RenderCopy(services.renderer,maze_sidebar_texture,nullptr,&destination);
            }
        }
    }
    draw_health_bar();
    if (!open && !map_overlay_open() && now >= toast_until && !maze_run().active) return;
    pixels.fill(open || map_overlay_open() || maze_run().finished ? 0xFA101923u : 0u);
    if(maze_run().finished && !open) {
        const auto& run=maze_run();text(40,80,run.won ? "MAZE COMPLETE" : "MAZE RUN ENDED",0x67d8c8);
        text(40,140,"TOTAL TIME  "+maze_time(run.frames),0xf0f5fa);
        text(40,190,std::string("CHALLENGE MODE  ")+(run.selection.challenge ? "ON" : "OFF"),0xf0f5fa);
        text(40,240,"PASSWORD  "+maze_password(run.selection),0xffc574);
        text(40,310,"PASSWORD REPEATS THIS MAZE WITH A NEW TIMER",0xaebfce,1);
        text(40,350,"MENU: NEW MAZE OR RETURN TO TITLE",0xaebfce,1);
    } else if (maze_overlay) {
        text(24,22,"MAZE MAP / PAUSED",0x67d8c8);
        if(maze_run().active)text(24,46,"PASSWORD  "+maze_password(maze_run().selection),0xffc574,3);
        paint_maze_map(maze_map(),pixels.data(),canvas_width,canvas_height,24,70,592,320);
        text(24,410,"RED ARROW: YOU / FACING   WHITE: WALL   GOLD: DOOR",0xaebfce,1);
        text(24,428,"TEAL STEPS: STAIRS   ORANGE X: TRAP   PINK: ENEMY",0xaebfce,1);
        text(24,446,"FEATURES SHOW THEIR LAST OBSERVED VIEW",0xaebfce,1);
        text(24,466,"MAP BUTTON / BACK / MENU: CLOSE",0xaebfce,1);
    } else if (map_open) {
        text(24,22,"OVERWORLD MAP / PAUSED",0x67d8c8);
        text(24,46,"SCHEMATIC CONNECTIONS / ONLY VISITED SECTIONS ARE SHOWN",0xaebfce,1);
        const auto& atlas=overworld_map();const auto* current=atlas.find(atlas.current_area());
        constexpr int size=24;
        const int focus_x=current ? current->x+static_cast<int>(atlas.current_cell()) : 0;
        const int focus_y=current ? current->y : 0;
        const auto px=[&](int x){return 310+(x-focus_x-map_pan_x)*size;};
        const auto py=[&](int y){return 220+(y-focus_y-map_pan_y)*size;};
        // Clip all graph drawing to the map panel, keeping labels and controls
        // readable even for a long campaign with many connected rooms.
        const auto rect=[&](int x,int y,int w,int h,std::uint32_t color){
            const int right=std::min(624,x+w),bottom=std::min(414,y+h);x=std::max(16,x);y=std::max(70,y);
            if (right>x && bottom>y) panel(x,y,right-x,bottom-y,color);
        };
        for (const auto& link:atlas.connections()) {
            const auto* a=atlas.find(link.from);const auto* b=atlas.find(link.to);if (!a || !b) continue;
            const int ax=px(a->x+link.from_cell)+size/2,ay=py(a->y)+size/2;
            const int bx=px(b->x+link.to_cell)+size/2,by=py(b->y)+size/2;
            const auto color=link.maze ? 0xffffc574u : 0xff79c8b4u;
            rect(ax-1,std::min(ay,by),2,std::abs(by-ay)+1,color);
            rect(std::min(ax,bx),by-1,std::abs(bx-ax)+1,2,color);
            if (link.maze) rect(ax-3,(ay+by)/2-3,6,6,color);
        }
        for (const auto& room:atlas.rooms()) {
            for (unsigned cell=0;cell<room.cells;++cell) if (room.discovered&(1u<<cell)) {
                const int x=px(room.x+cell),y=py(room.y);
                rect(x,y,size,size,0xff78afc4);rect(x+1,y+1,size-2,size-2,room.compact ? 0xff536d9c : 0xff24475c);
                if (cell && (room.discovered&(1u<<(cell-1)))) rect(x-2,y+5,4,size-10,0xff24475c);
            }
        }
        // Portal markers remain visible over room borders, including a maze
        // whose exit returns to the same overworld section as its entrance.
        for (const auto& link:atlas.connections()) if (link.maze) {
            for (unsigned end=0;end<2;++end) {
                const auto* room=atlas.find(end ? link.to : link.from);if (!room) continue;
                const int cell=end ? link.to_cell : link.from_cell;
                rect(px(room->x+cell)+size/2-3,py(room->y)+size-2,6,6,0xffffc574);
            }
        }
        if (current) {
            const int x=px(current->x+static_cast<int>(atlas.current_cell()))+3+static_cast<int>(atlas.player_fraction()*(size-6));
            const int y=py(current->y)+size/2;rect(x-3,y-3,7,7,0xffff3939);
        }
        text(24,430,"RED: YOU   BLUE: SCENE ROOM   GOLD LINK: VIA MAZE",0xaebfce,1);
        text(24,450,"ARROWS / D-PAD: PAN   ENTER / A: CENTER",0xaebfce,1);
        text(24,466,"MAP BUTTON / BACK / MENU: CLOSE",0xaebfce,1);
    } else if (open) {
        text(24, 22, menu->title(), 0x67d8c8,3);
        const auto rows = menu->rows();
        constexpr unsigned visible = 5;
        const unsigned first = menu->selected() >= visible ? menu->selected() - visible + 1 : 0;
        for (unsigned i = first; i < std::min<unsigned>(static_cast<unsigned>(rows.size()), first + visible); ++i) {
            const int y = 60 + static_cast<int>(i-first) * 64;
            const auto& row = rows[i];
            if (i == menu->selected()) panel(18, y-5, 604, 62, 0xff263f50);
            const auto label=row.label.size()>46 ? row.label.substr(0,43)+"..." : row.label;
            text(28, y, (i == menu->selected() ? "> " : "  ") + label,
                 row.enabled ? 0xf0f5fa : 0x8493a1,3);
            std::string remaining=row.value;
            for(unsigned line=0;line<2 && !remaining.empty();++line){
                unsigned length=static_cast<unsigned>(std::min<std::size_t>(46,remaining.size()));
                if(remaining.size()>length){const auto space=remaining.rfind(' ',length);if(space!=std::string::npos && space>20)length=static_cast<unsigned>(space);}
                auto value=remaining.substr(0,length);remaining.erase(0,length);while(!remaining.empty() && remaining.front()==' ')remaining.erase(0,1);
                if(line==1 && !remaining.empty())value=value.substr(0,43)+"...";
                text(44,y+21+line*19,value,row.enabled ? 0x67d8c8 : 0x70808e,3);
            }
        }
        text(24, 384, std::to_string(menu->selected()+1) + " / " + std::to_string(rows.size()), 0x8a9eae, 3);
        // Wrap long errors inside the panel rather than hiding their ending.
        const auto& message = menu->message();
        for (unsigned line = 0; line < 2 && line*48 < message.size(); ++line)
            text(24, 404+line*19, message.substr(line*48, 48), 0xffc574, 3);
        text(24, 446, "ARROWS / D-PAD: MOVE  ENTER / A: SELECT", 0xaebfce, 3);
        text(24, 465, "BACKSPACE / B: BACK", 0xaebfce, 3);
    } else if(now<toast_until) {
        panel(12, 12, 616, 30, 0xee101923);
        text(22, 23, toast.substr(0, 74), 0x67d8c8, 1);
    }
    if(maze_run().active && !maze_run().finished && !open && !map_overlay_open()) {
        for(const auto& offset:std::array<std::array<int,2>,4>{{{{-1,0}},{{1,0}},{{0,-1}},{{0,1}}}})
            text(272+offset[0],448+offset[1],maze_time(maze_run().frames),0x000000,3);
        text(272,448,maze_time(maze_run().frames),0xf0f5fa,3);
    }
    SDL_UpdateTexture(texture, nullptr, pixels.data(), canvas_width * 4);
    int logical_w, logical_h;
    SDL_RenderGetLogicalSize(services.renderer, &logical_w, &logical_h);
    const auto integer_scale=SDL_RenderGetIntegerScale(services.renderer);
    // The menu must fit even in a small game window. Integer game scaling
    // would otherwise force this 640x480 panel beyond a 256x240/560x240 window.
    SDL_RenderSetIntegerScale(services.renderer,SDL_FALSE);
    SDL_RenderSetLogicalSize(services.renderer, canvas_width, canvas_height);
    SDL_RenderCopy(services.renderer, texture, nullptr, nullptr);
    SDL_RenderSetLogicalSize(services.renderer, logical_w, logical_h);
    SDL_RenderSetIntegerScale(services.renderer,integer_scale);
}
