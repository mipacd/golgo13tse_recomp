#pragma once
#include "input_menu.hpp"
#include "frame_runtime.hpp"
#include "sidescroll_frame.hpp"
#include "feedback_output.hpp"
#include <dc/maple/controller.h>
#include <dc/video.h>

namespace golgo13::dreamcast {
native::InputProfile default_input_profile();
native::PhysicalInput physical_input(const cont_state_t* state);
unsigned menu_navigation(const cont_state_t* state);
class InputHost final : public native::NativeMenuHost {
public:
    ~InputHost() override;
    bool vibration_service_available() const override {return true;}
    bool vibration_available() const override;
    std::string vibration_unavailable_label() const override {return "NO RUMBLE PACK";}
    void set_vibration(bool enabled) override;
    void feedback(const decomp::GameplayEvents& events) override;
    void output_feedback(bool blocked);
    void stop_feedback();
    void attach_game(native::FrameRuntime& game){game_=&game;refresh_saves();}
    void refresh_saves();
    bool take_game_loaded(){const bool loaded=game_loaded_;game_loaded_=false;return loaded;}
    bool game_saves_available() const override;
    bool game_slot_exists(unsigned slot) const override;
    bool save_game(unsigned slot,std::string& error) override;
    bool load_game(unsigned slot,std::string& error) override;
    bool autosave_available() const override {return game_saves_available();}
    bool can_resume_game() const override {return game_ && game_->can_continue() && !game_->maze_run_finished();}
    bool maze_mode_available() const override {return game_!=nullptr;}
    bool maze_run_finished() const override {return game_ && game_->maze_run_finished();}
    bool start_game_maze(golgo::host::MazeSelection,std::string& error) override;
    void end_game_maze() override;
    bool act_selection_available() const override {return game_!=nullptr;}
    bool start_game_act(unsigned index,std::string& error) override;
    bool content_settings_available() const override {return game_!=nullptr;}
    bool decensor_available() const override {return game_ && game_->decensor_available();}
    bool set_decensor(bool enabled,std::string& error) override;
    bool cheats_available() const override {return game_!=nullptr;}
    bool difficulty_available() const override {return game_!=nullptr;}
    bool set_difficulty(golgo::host::Difficulty,std::string& error) override;
    bool challenge_active() const override {return game_ && game_->gameplay_rules().challenge;}
    bool set_cheats(const golgo::host::CheatSettings& settings,std::string& error) override;
    bool take_content_changed(){const bool changed=content_changed_;content_changed_=false;return changed;}
    bool save_preferences(const native::NativeSettings& settings,std::string& error) override;
    // The host stops its device stream during synchronous VMU writes.
    void before_save(void (*callback)(void*),void* context){before_save_=callback;save_context_=context;}
    bool running() const noexcept {return running_;}
    bool load_settings(native::NativeSettings& settings);
    bool keyboard_available() const override {return false;}
    void audio_service(bool (*configure)(void*,golgo::host::AudioChannels,std::string&),void* context) {audio_configure_=configure;audio_context_=context;}
    bool audio_channels_available() const override {return audio_configure_!=nullptr;}
    bool maze_turn_audio_available() const override {return game_!=nullptr;}
    bool health_bar_available() const override {return game_!=nullptr;}
    bool screen_fill_available() const override {return game_!=nullptr;}
    void aspect_service(native::SideScrollFrame& frame){sidescroll_=&frame;}
    void video_service(bool (*configure)(void*,golgo::host::DisplayMode,std::string&),void* context){video_configure_=configure;video_context_=context;}
    bool window_modes_available() const override {return video_configure_!=nullptr;}
    unsigned display_modes() const override {return vid_check_cable()==CT_VGA ? 3 : 2;}
    std::string display_setting_name() const override {return "VIDEO OUTPUT";}
    std::string display_label(golgo::host::DisplayMode mode) const override {
        if(mode==golgo::host::DisplayMode::Fullscreen)return "720P / DREAMHAL VGA";
        return std::string(vid_check_cable()==CT_VGA ? "480P / " : "480I / ")+
            (mode==golgo::host::DisplayMode::Windowed ? "4:3" : "16:9 ANAMORPHIC");
    }
    golgo::host::DisplayMode window_mode() const override {return display_;}
    bool set_window_mode(golgo::host::DisplayMode mode,std::string& error) override {
        if(!video_configure_ || static_cast<unsigned>(mode)>=display_modes()){error="VIDEO MODE UNAVAILABLE";return false;}
        if(!video_configure_(video_context_,mode,error))return false;
        display_=mode;return true;
    }
    bool aspect_available() const override {return game_ && sidescroll_;}
    bool set_aspect(golgo::host::AspectRatio aspect,std::string& error) override {
        if(!aspect_available() || static_cast<unsigned>(aspect)>2 || !game_->configure_actor_viewport(static_cast<decomp::ViewportAspect>(aspect))){error="NATIVE VIEWPORT UNAVAILABLE";return false;}
        sidescroll_->set_aspect(aspect);game_->set_sidescroll_output(aspect==golgo::host::AspectRatio::Native ? nullptr : sidescroll_);aspect_=aspect;return true;
    }
    void maze_service(bool (*configure)(void*,bool,std::string&),void* context){maze_configure_=configure;maze_context_=context;}
    bool maze_3d_available() const override {return maze_configure_!=nullptr;}
    golgo::host::MazeRenderResolution maze_resolution_value() const override {
        return display_==golgo::host::DisplayMode::Fullscreen ? golgo::host::MazeRenderResolution::High720 : golgo::host::MazeRenderResolution::Standard480;
    }
    bool set_maze_3d(bool enabled,std::string& error) override {
        if(!maze_configure_ || !maze_configure_(maze_context_,enabled,error))return false;
        maze_3d_=enabled;return true;
    }
    bool maze_wall_memory_available() const override {return game_!=nullptr;}
    bool maze_map_available() const override {return game_!=nullptr;}
    native::MazeSurvey::Snapshot maze_map_state() const override {return game_ ? game_->maze_map_state() : native::MazeSurvey::Snapshot{};}
    bool overworld_map_available() const override {return game_!=nullptr;}
    native::OverworldSurvey::Snapshot overworld_map_state() const override {return game_ ? game_->overworld_map_state() : native::OverworldSurvey::Snapshot{};}
    bool set_remember_maze_walls(bool enabled,std::string& error) override {
        if(!game_ || !game_->configure_remember_maze_walls(enabled)){error="NATIVE UPDATE IN PROGRESS";return false;}
        return true;
    }
    bool set_health_bar(bool enabled,std::string& error) override {
        if(!game_ || !game_->configure_health_bar(enabled)){error="NATIVE UPDATE IN PROGRESS";return false;}
        return true;
    }
    bool set_screen_fill(bool enabled,std::string& error) override {
        if(!game_ || !game_->configure_screen_fill(enabled)){error="NATIVE UPDATE IN PROGRESS";return false;}
        return true;
    }
    bool set_maze_turn_audio(bool,std::string& error) override;
    unsigned audio_channel_modes() const override {return 2;}
    bool set_audio_channels(golgo::host::AudioChannels,std::string& error) override;
    std::string binding_name(native::InputBinding binding) const override;
    bool save_input(const native::InputProfile& profile,std::string& error) override;
    void request_quit() override {stop_feedback();running_=false;}
private:
    golgo::host::DisplayMode display_=golgo::host::DisplayMode::Windowed;
    bool (*video_configure_)(void*,golgo::host::DisplayMode,std::string&)=nullptr;
    void* video_context_=nullptr;
    bool running_=true;
    native::SideScrollFrame* sidescroll_=nullptr;
    golgo::host::AspectRatio aspect_=golgo::host::AspectRatio::Native;
    bool maze_3d_=false;
    bool (*maze_configure_)(void*,bool,std::string&)=nullptr;
    void* maze_context_=nullptr;
    bool (*audio_configure_)(void*,golgo::host::AudioChannels,std::string&)=nullptr;
    void* audio_context_=nullptr;
    golgo::host::AudioChannels audio_channels_=golgo::host::AudioChannels::Mono;
    bool profile_checked_=false;
    native::FrameRuntime* game_=nullptr;
    std::array<bool,51> slot_cache_{};
    bool game_loaded_=false;
    bool content_changed_=false;
    bool decensor_=false;
    golgo::host::CheatSettings cheats_{};
    golgo::host::Difficulty difficulty_=golgo::host::Difficulty::Normal;
    native::FeedbackOutput feedback_output_;
    std::optional<golgo::host::FeedbackPulse> feedback_command_;
    golgo::host::AutosaveMode autosave_=golgo::host::AutosaveMode::Off;
    golgo::host::MazeMapDisplay maze_map_=golgo::host::MazeMapDisplay::Overlay;
    bool overworld_map_=true;
    void (*before_save_)(void*)=nullptr;
    void* save_context_=nullptr;
};
} // namespace golgo13::dreamcast
