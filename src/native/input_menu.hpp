#pragma once
#include "input_profile.hpp"
#include "remaster_menu.hpp"
#include "settings_profile.hpp"
#include "frame_runtime.hpp"
#include "maze_overlay.hpp"

namespace golgo13::native {
enum MenuControl : unsigned { NavUp=1,NavDown=2,NavLeft=4,NavRight=8,NavAccept=16,NavBack=32,CancelCapture=64,ClearCapture=128 };
struct NativeMenuHost {
    virtual ~NativeMenuHost()=default;
    virtual bool keyboard_available() const=0;
    virtual std::string binding_name(InputBinding binding) const=0;
    virtual bool save_input(const InputProfile& profile,std::string& error)=0;
    virtual void request_quit()=0;
    virtual bool game_saves_available() const {return false;}
    virtual bool game_slot_exists(unsigned) const {return false;}
    virtual bool save_game(unsigned,std::string& error){error="UNAVAILABLE";return false;}
    virtual bool load_game(unsigned,std::string& error){error="UNAVAILABLE";return false;}
    virtual bool autosave_available() const {return false;}
    virtual bool can_resume_game() const {return true;}
    virtual bool window_modes_available() const {return false;}
    virtual unsigned display_modes() const {return 3;}
    virtual std::string display_setting_name() const {return "WINDOW MODE";}
    virtual std::string display_label(golgo::host::DisplayMode mode) const {
        return mode==golgo::host::DisplayMode::Windowed ? "WINDOWED" : mode==golgo::host::DisplayMode::Borderless ? "WINDOWED FULLSCREEN" : "FULLSCREEN";
    }
    virtual golgo::host::DisplayMode window_mode() const {return golgo::host::DisplayMode::Windowed;}
    virtual bool set_window_mode(golgo::host::DisplayMode,std::string& error){error="UNAVAILABLE";return false;}
    virtual bool framerate_available() const {return false;}
    virtual bool vsync_available() const {return false;}
    virtual bool set_vsync(bool,std::string& error){error="VSYNC UNAVAILABLE";return false;}
    virtual bool set_framerate(golgo::host::FrameRate,std::string& error){error="UNAVAILABLE";return false;}
    virtual bool act_selection_available() const {return false;}
    virtual bool start_game_act(unsigned,std::string& error){error="UNAVAILABLE";return false;}
    virtual bool maze_mode_available() const {return false;}
    virtual bool start_game_maze(golgo::host::MazeSelection,std::string& error){error="UNAVAILABLE";return false;}
    virtual void end_game_maze() {}
    virtual bool maze_run_finished() const {return false;}
    virtual bool content_settings_available() const {return false;}
    virtual bool decensor_available() const {return false;}
    virtual bool set_decensor(bool,std::string& error){error="UNAVAILABLE";return false;}
    virtual bool cheats_available() const {return false;}
    virtual bool audio_channels_available() const {return false;}
    virtual bool shaders_available() const {return false;}
    virtual std::vector<std::string> shader_files() const {return {};}
    virtual std::vector<std::string> shader_chain() const {return {};}
    virtual bool apply_shaders(const std::vector<std::string>& paths,std::string& error){
        if(paths.empty()){error.clear();return true;}error="SHADERS UNAVAILABLE";return false;
    }
    virtual bool audio_rendering_available() const {return false;}
    virtual bool set_audio_rendering(golgo::host::AudioRendering,std::string& error){error="AUDIO RENDERING UNAVAILABLE";return false;}
    virtual bool maze_turn_audio_available() const {return false;}
    virtual bool health_bar_available() const {return false;}
    virtual bool screen_fill_available() const {return false;}
    virtual bool aspect_available() const {return false;}
    virtual unsigned aspect_ratio_count() const {return 3;}
    virtual bool set_aspect(golgo::host::AspectRatio,std::string& error){error="WIDESCREEN UNAVAILABLE";return false;}
    virtual bool maze_3d_available() const {return false;}
    virtual bool set_maze_3d(bool,std::string& error){error="HARDWARE BACKEND UNAVAILABLE";return false;}
    virtual void set_maze_resolution(golgo::host::MazeRenderResolution) {}
    virtual bool maze_resolution_available() const {return false;}
    virtual unsigned maze_resolution_modes() const {return 4;}
    virtual golgo::host::MazeRenderResolution maze_resolution_value() const {return golgo::host::MazeRenderResolution::Standard480;}
    virtual bool maze_wall_memory_available() const {return false;}
    virtual bool maze_map_available() const {return false;}
    virtual MazeSurvey::Snapshot maze_map_state() const {return {};}
    virtual bool overworld_map_available() const {return false;}
    virtual OverworldSurvey::Snapshot overworld_map_state() const {return {};}
    virtual bool set_remember_maze_walls(bool,std::string& error){error="WALL MEMORY UNAVAILABLE";return false;}
    virtual bool set_health_bar(bool,std::string& error){error="HEALTH BAR UNAVAILABLE";return false;}
    virtual bool set_screen_fill(bool,std::string& error){error="SCREEN FILL UNAVAILABLE";return false;}
    virtual bool set_maze_turn_audio(bool,std::string& error){error="MAZE AUDIO UNAVAILABLE";return false;}
    virtual unsigned audio_channel_modes() const {return 4;}
    virtual bool set_audio_channels(golgo::host::AudioChannels,std::string& error){error="AUDIO OUTPUT UNAVAILABLE";return false;}
    virtual bool vibration_service_available() const {return false;}
    virtual bool vibration_available() const {return false;}
    virtual std::string vibration_unavailable_label() const {return "NO RUMBLE CONTROLLER";}
    virtual void set_vibration(bool) {}
    virtual void feedback(const decomp::GameplayEvents&) {}
    virtual bool difficulty_available() const {return false;}
    virtual bool set_difficulty(golgo::host::Difficulty,std::string& error){error="UNAVAILABLE";return false;}
    virtual bool challenge_active() const {return false;}
    virtual bool set_cheats(const golgo::host::CheatSettings&,std::string& error){error="UNAVAILABLE";return false;}
    virtual bool save_preferences(const NativeSettings& settings,std::string& error) {
        if(settings.vsync){error="VSYNC SETTINGS UNAVAILABLE";return false;}
        if(!settings.shaders.empty()){error="SHADER SETTINGS UNAVAILABLE";return false;}
        if(settings.audio_rendering!=golgo::host::AudioRendering::Nes){error="AUDIO RENDERING SETTINGS UNAVAILABLE";return false;}
        if(settings.aspect!=golgo::host::AspectRatio::Native){error="ASPECT SETTINGS UNAVAILABLE";return false;}
        if(settings.maze_3d){error="MAZE RENDER SETTINGS UNAVAILABLE";return false;}
        if(settings.window_mode!=golgo::host::DisplayMode::Windowed){error="WINDOW SETTINGS UNAVAILABLE";return false;}
        if(settings.framerate!=golgo::host::FrameRate::Default){error="FRAMERATE SETTINGS UNAVAILABLE";return false;}
        if(!settings.overworld_map){error="OVERWORLD SETTINGS UNAVAILABLE";return false;}
        if(settings.maze_map!=golgo::host::MazeMapDisplay::Overlay){error="MAP SETTINGS UNAVAILABLE";return false;}
        if(!settings.remember_maze_walls){error="WALL MEMORY SETTINGS UNAVAILABLE";return false;}
        if(settings.health_bar){error="HEALTH BAR SETTINGS UNAVAILABLE";return false;}
        if(settings.maze_turn_audio){error="MAZE AUDIO SETTINGS UNAVAILABLE";return false;}
        if(settings.audio_channels!=golgo::host::AudioChannels::Mono){error="AUDIO SETTINGS UNAVAILABLE";return false;}
        if(settings.vibration){error="VIBRATION SETTINGS UNAVAILABLE";return false;}
        if(settings.difficulty!=golgo::host::Difficulty::Normal){error="DIFFICULTY UNAVAILABLE";return false;}
        if(settings.cheats.health!=golgo::host::CounterCheat::Off || settings.cheats.bullets!=golgo::host::CounterCheat::Off ||
           settings.cheats.disable_passive_health_loss){error="GAMEPLAY SETTINGS UNAVAILABLE";return false;}
        if(settings.decensor){error="CONTENT SETTINGS UNAVAILABLE";return false;}
        if(settings.autosave!=golgo::host::AutosaveMode::Off){error="AUTOSAVE UNAVAILABLE";return false;}
        return save_input(settings.input,error);
    }
};

// The shared remaster menu owns navigation; the native adapter owns input
// profiles and capability admission. No emulated memory or device handles.
class NativeInputMenu final : private golgo::host::MenuServices {
public:
    NativeInputMenu(NativeMenuHost& host,InputProfile defaults);
    MappedInput sample(const PhysicalInput& input,unsigned navigation);
    std::uint8_t game_buttons(const MappedInput& input) {return mapper_.game_buttons(input,paused());}
    bool paused() const noexcept {return menu_.open() || map_open_ || host_.maze_run_finished();}
    bool map_open() const noexcept {return map_open_;}
    bool overworld_map_open() const noexcept {return map_open_ && world_map_open_;}
    const MapOverlay& map_overlay() const noexcept {return map_overlay_;}
    const golgo::host::RemasterMenu& view() const noexcept {return menu_;}
    const InputProfile& profile() const noexcept {return mapper_.profile();}
    bool restore_profile(const InputProfile& profile);
    bool restore_preferences(const NativeSettings& settings);
    void restore_decensor_preference(bool enabled);
    void restore_audio_preference(golgo::host::AudioChannels channels) noexcept {audio_channels_=channels;menu_.restore_audio_channels(channels);}
    void restore_maze_turn_audio_preference(bool enabled);
    // Called exactly once after each successful game update. No wall time is
    // counted while paused, stopped, disconnected, or waiting on VMU storage.
    void completed_update(const NativeFrameResult& result);
    void stopped(const std::string& message);
    void show_message(const std::string& message){menu_.show_message(message);}
    void release_inputs() noexcept {mapper_.suppress_until_release();}
private:
    NativeMenuHost& host_;
    InputProfile defaults_;
    InputMapper mapper_;
    golgo::host::RemasterMenu menu_;
    unsigned previous_navigation_=0,repeat_=0;
    bool connected_=false;
    std::uint32_t active_fraction_=0;
    golgo::host::AudioChannels audio_channels_=golgo::host::AudioChannels::Mono;
    golgo::host::AudioRendering audio_rendering_=golgo::host::AudioRendering::Nes;
    bool maze_turn_audio_=false;
    bool health_bar_=false;
    bool screen_fill_=true;
    golgo::host::AspectRatio aspect_=golgo::host::AspectRatio::Native;
    golgo::host::FrameRate framerate_=golgo::host::FrameRate::Default;
    bool vsync_=false;
    bool remember_maze_walls_=true;
    bool map_open_=false;
    bool world_map_open_=false;
    int map_pan_x_=0,map_pan_y_=0;
    MapOverlay map_overlay_;
    void close_map();
    bool toggle_map();
    bool supports(golgo::host::MenuFeature) const override;
    bool can_resume() const override {return host_.can_resume_game();}
    bool maze_challenge_active() const override {return host_.challenge_active();}
    void input_source(golgo::host::InputMode) override;
    std::string mapping_label(unsigned,bool) const override;
    void begin_mapping(unsigned,bool) override;
    void cancel_mapping() override;
    void reset_mappings() override;
    void persist(golgo::host::DisplayMode,golgo::host::AutosaveMode) override;
    void quit() override {host_.request_quit();}
    std::string slot_description(unsigned slot) const override {return slot_exists(slot) ? "SAVED GAME" : "EMPTY";}
    bool slot_exists(unsigned slot) const override {return host_.game_slot_exists(slot);}
    bool save(unsigned,std::string& error) override;
    bool load(unsigned,std::string& error) override;
    bool display(golgo::host::DisplayMode,std::string& error) override;
    unsigned display_modes() const override {return host_.display_modes();}
    std::string display_setting_name() const override {return host_.display_setting_name();}
    std::string display_label(golgo::host::DisplayMode mode) const override {return host_.display_label(mode);}
    bool start_act(unsigned,std::string& error) override;
    bool start_maze(golgo::host::MazeSelection,std::string& error) override;
    void end_maze() override;
    bool decensor_available() const override {return host_.decensor_available();}
    bool decensor_changed(bool,std::string& error) override;
    bool vibration_available() const override {return host_.vibration_available();}
    std::string vibration_unavailable_label() const override {return host_.vibration_unavailable_label();}
    void vibration_changed(bool) override;
    void cheats_changed(const golgo::host::CheatSettings&) override;
    void difficulty_changed(golgo::host::Difficulty) override;
    void screen_fill_changed(bool) override;
    bool maze_3d_changed(bool,std::string& error) override;
    void maze_resolution_changed(golgo::host::MazeRenderResolution) override;
    bool maze_resolution_available() const override {return host_.maze_resolution_available();}
    unsigned maze_resolution_modes() const override {return host_.maze_resolution_modes();}
    unsigned aspect_ratio_count() const override {return host_.aspect_ratio_count();}
    void aspect_changed(golgo::host::AspectRatio) override;
    void framerate_changed(golgo::host::FrameRate) override;
    void vsync_changed(bool) override;
    void audio_channels_changed(golgo::host::AudioChannels) override;
    void audio_rendering_changed(golgo::host::AudioRendering) override;
    void maze_turn_audio_changed(bool) override;
    void health_bar_changed(bool) override;
    void remember_maze_walls_changed(bool) override;
    void maze_map_changed(golgo::host::MazeMapDisplay) override;
    void overworld_map_changed(bool) override;
    unsigned audio_channel_modes() const override {return host_.audio_channel_modes();}
    std::vector<std::string> shader_files() const override {return host_.shader_files();}
    std::vector<std::string> shader_chain() const override {return host_.shader_chain();}
    bool shader_add(const std::string&,std::string& error) override;
    bool shader_edit(unsigned,int,std::string& error) override;
    void shaders_clear() override;
};
void draw_native_menu(std::array<std::uint32_t,256*240>& pixels,const golgo::host::RemasterMenu& menu,bool keyboard=true);
} // namespace golgo13::native
