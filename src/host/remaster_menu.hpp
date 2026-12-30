#pragma once

#include <cstdint>
#include <string>
#include <vector>
#include "cheats.hpp"
#include "stage_select.hpp"
#include "screen_layout.hpp"
#include "audio_expander.hpp"
#include "fm_music.hpp"
#include "maze_map.hpp"
#include "maze_scene.hpp"
#include "maze_mode.hpp"
#include "difficulty.hpp"

namespace golgo::host {

enum class MenuInput { Toggle, Back, Up, Down, Left, Right, Accept };
enum class DisplayMode { Windowed, Borderless, Fullscreen };
enum class AutosaveMode { Off, FiveMinutes, StageClear };
enum class InputMode { Automatic, Keyboard, Controller };
enum class FrameRate { Default, MatchRefresh };
enum class MenuFeature { SaveStates, Shaders, Maze3D, AudioRendering, AudioChannels, Keyboard, InputSource, FrameRate, VSync,
    WindowMode,AspectRatio,ScreenFill,StageSelect,Cheats,Difficulty,Maps,MazeWallMemory,MazeTurnAudio,HealthBar,MazeMode,Vibration,Decensor,Autosave,MazeMap,OverworldMap };
struct MenuRow {
    std::string label;
    std::string value;
    bool enabled = false;
};

// No SDL or machine addresses: another platform can supply these services.
class MenuServices {
public:
    virtual bool supports(MenuFeature) const {return true;}
    virtual bool can_resume() const {return true;}
    virtual unsigned aspect_ratio_count() const {return 3;}
    virtual void difficulty_changed(Difficulty) {}
    virtual void health_bar_changed(bool) {}
    virtual bool start_maze(MazeSelection,std::string& error) {error="MAZE MODE UNAVAILABLE";return false;}
    virtual bool maze_challenge_active() const {return false;}
    virtual void end_maze() {}
    virtual ~MenuServices() = default;
    virtual std::string slot_description(unsigned slot) const = 0;
    virtual bool slot_exists(unsigned slot) const = 0;
    virtual bool save(unsigned slot, std::string& error) = 0;
    virtual bool load(unsigned slot, std::string& error) = 0;
    virtual bool display(DisplayMode mode, std::string& error) = 0;
    virtual std::string display_setting_name() const {return "WINDOW MODE";}
    virtual unsigned display_modes() const {return 3;}
    virtual std::string display_label(DisplayMode mode) const {
        return mode==DisplayMode::Windowed ? "WINDOWED" : mode==DisplayMode::Borderless ? "WINDOWED FULLSCREEN" : "FULLSCREEN";
    }
    virtual void persist(DisplayMode mode, AutosaveMode autosave) = 0;
    virtual void input_source(InputMode mode) = 0;
    virtual void cheats_changed(const CheatSettings& settings) = 0;
    virtual void screen_fill_changed(bool enabled) = 0;
    virtual void aspect_changed(AspectRatio aspect) = 0;
    virtual void framerate_changed(FrameRate mode) = 0;
    virtual void vsync_changed(bool) {}
    virtual void audio_channels_changed(AudioChannels mode) = 0;
    virtual unsigned audio_channel_modes() const {return 4;}
    virtual void audio_rendering_changed(AudioRendering) {}
    virtual std::string audio_status() const { return {}; }
    virtual void maze_turn_audio_changed(bool) {}
    virtual std::string mapping_label(unsigned action, bool controller) const = 0;
    virtual void begin_mapping(unsigned action, bool controller) = 0;
    virtual void cancel_mapping() = 0;
    virtual void reset_mappings() = 0;
    virtual void overworld_map_changed(bool) {}
    virtual void maze_map_changed(MazeMapDisplay) {}
    virtual void remember_maze_walls_changed(bool) {}
    virtual bool maze_3d_changed(bool, std::string& error) { error="HARDWARE BACKEND UNAVAILABLE";return false; }
    virtual void maze_resolution_changed(MazeRenderResolution) {}
    virtual bool maze_resolution_available() const {return true;}
    virtual unsigned maze_resolution_modes() const {return 4;}
    virtual void vibration_changed(bool enabled) = 0;
    virtual bool vibration_available() const {return true;}
    virtual std::string vibration_unavailable_label() const {return "NO RUMBLE PACK";}
    virtual bool decensor_changed(bool enabled,std::string& error) = 0;
    virtual bool decensor_available() const {return true;}
    virtual std::vector<std::string> shader_files() const = 0;
    virtual std::vector<std::string> shader_chain() const = 0;
    virtual bool shader_add(const std::string& path,std::string& error) = 0;
    virtual bool shader_edit(unsigned index,int action,std::string& error) = 0;
    virtual void shaders_clear() = 0;
    virtual bool start_act(unsigned index, std::string& error) = 0;
    virtual void quit() = 0;
};

class RemasterMenu {
public:
    explicit RemasterMenu(MenuServices& services) : services_(services) {}
    void input(MenuInput input);
    void tick(std::uint64_t active_milliseconds);
    void restore_settings(DisplayMode mode, AutosaveMode autosave);
    void stage_cleared();
    bool quick_state(bool save);
    bool open() const { return open_; }
    unsigned selected() const { return selected_; }
    unsigned manual_slot() const { return manual_slot_; }
    AutosaveMode autosave_mode() const { return autosave_; }
    void sync_display(DisplayMode mode) { display_ = mode; }
    DisplayMode display_mode() const noexcept {return display_;}
    void restore_input(InputMode mode) { input_mode_ = mode; }
    void restore_cheats(const CheatSettings& settings) { cheats_ = settings; }
    const CheatSettings& cheat_settings() const noexcept {return cheats_;}
    void restore_screen_fill(bool enabled) { screen_fill_ = enabled; }
    void restore_aspect(AspectRatio aspect) { aspect_ = aspect; }
    void restore_framerate(FrameRate mode) { framerate_ = mode; }
    FrameRate framerate() const noexcept {return framerate_;}
    void restore_vsync(bool enabled) {vsync_=enabled;}
    bool vsync_enabled() const noexcept {return vsync_;}
    void restore_audio_channels(AudioChannels mode) { audio_channels_ = mode; }
    AudioChannels audio_channels() const noexcept {return audio_channels_;}
    void restore_audio_rendering(AudioRendering mode) {audio_rendering_=mode;}
    AudioRendering audio_rendering() const noexcept {return audio_rendering_;}
    void restore_maze_turn_audio(bool value) {maze_turn_audio_=value;}
    bool maze_turn_audio_enabled() const noexcept {return maze_turn_audio_;}
    void restore_vibration(bool enabled) { vibration_=enabled; }
    bool vibration_enabled() const noexcept {return vibration_;}
    void restore_gameplay(Difficulty mode,bool bar) {difficulty_=mode;health_bar_=bar;}
    Difficulty difficulty() const noexcept {return difficulty_;}
    bool health_bar_enabled() const noexcept {return health_bar_;}
    bool screen_fill_enabled() const noexcept {return screen_fill_;}
    void restore_decensor(bool enabled) { decensor_=enabled; }
    bool decensor_enabled() const noexcept {return decensor_;}
    void restore_overworld_map(bool enabled) { overworld_map_=enabled; }
    bool overworld_map_enabled() const noexcept {return overworld_map_;}
    void restore_maze_map(MazeMapDisplay mode) { maze_map_=mode; }
    MazeMapDisplay maze_map_display() const noexcept {return maze_map_;}
    void restore_remember_maze_walls(bool value) {remember_maze_walls_=value;}
    bool remember_maze_walls_enabled() const noexcept {return remember_maze_walls_;}
    void restore_maze_render(bool enabled,MazeRenderResolution resolution) {maze_3d_=enabled;maze_resolution_=resolution;}
    bool maze_3d_enabled() const noexcept {return maze_3d_;}
    MazeRenderResolution maze_render_resolution() const noexcept {return maze_resolution_;}
    bool capturing_mapping() const { return capturing_; }
    void mapping_finished(const std::string& result);
    std::string title() const;
    std::vector<MenuRow> rows() const;
    const std::string& message() const { return message_; }
    void show_message(const std::string& text) {message_=text;}

private:
    enum class Page { Home, SaveLoad, Display, Graphics, Input, Audio,
                      Stages, Cheats, Gameplay, SaveSlots, LoadSlots, Confirm, ConfirmAct,
                      MappingDevices, KeyboardBindings, ControllerBindings,
                      Shaders, ShaderFiles, ShaderEntry, MazeMode, StockMazes, MazePassword, ConfirmMaze };
    void activate();
    void enter(Page page);
    void back();
    bool transfer(bool save, unsigned slot);
    MenuServices& services_;
    Page page_ = Page::Home;
    bool open_ = false;
    unsigned selected_ = 0;
    unsigned manual_slot_ = 1;
    unsigned pending_slot_ = 1;
    bool pending_save_ = true;
    unsigned pending_act_ = 0;
    unsigned pending_shader_=0;
    MazeSelection maze_selection_;
    std::string maze_code_="N-000-000";
    std::uint32_t next_maze_seed_=0;
    DisplayMode display_ = DisplayMode::Windowed;
    AutosaveMode autosave_ = AutosaveMode::Off;
    InputMode input_mode_ = InputMode::Automatic;
    CheatSettings cheats_;
    bool screen_fill_ = true;
    AspectRatio aspect_ = AspectRatio::Native;
    FrameRate framerate_ = FrameRate::Default;
    bool vsync_=false;
    AudioChannels audio_channels_ = AudioChannels::Mono;
    AudioRendering audio_rendering_=AudioRendering::Nes;
    bool maze_turn_audio_=false;
    bool vibration_=false, capturing_=false;
    bool decensor_=false;
    bool overworld_map_=true;
    MazeMapDisplay maze_map_=MazeMapDisplay::Overlay;
    bool maze_3d_=false;
    bool remember_maze_walls_=true;
    Difficulty difficulty_=Difficulty::Normal;
    bool health_bar_=false;
    MazeRenderResolution maze_resolution_=MazeRenderResolution::Standard480;
    std::uint64_t autosave_elapsed_ = 0;
    std::string message_;
};
} // namespace golgo::host
