#include "input_menu.hpp"
#include "gameplay_settings.hpp"
#include <algorithm>
#include <stdexcept>
#include <utility>

namespace golgo13::native {
using namespace golgo::host;
namespace {
bool unavailable(std::string& error){error="UNAVAILABLE";return false;}
[[noreturn]] void rejected_service(){throw std::logic_error("Disabled native menu service invoked");}
}
NativeInputMenu::NativeInputMenu(NativeMenuHost& host,InputProfile defaults)
    :host_(host),defaults_(defaults),mapper_(defaults),menu_(*this) {
    menu_.restore_input(static_cast<InputMode>(defaults.devices));
    menu_.restore_screen_fill(true);menu_.restore_overworld_map(true);
    if(host_.screen_fill_available()){std::string error;host_.set_screen_fill(true,error);}
    menu_.restore_maze_map(MazeMapDisplay::Overlay);
}
bool NativeInputMenu::restore_profile(const InputProfile& profile) {
    if(!mapper_.replace(profile))return false;
    menu_.restore_input(static_cast<InputMode>(profile.devices));return true;
}
bool NativeInputMenu::restore_preferences(const NativeSettings& settings) {
    if(static_cast<unsigned>(settings.aspect)>2)return false;
    if(static_cast<unsigned>(settings.audio_rendering)>2)return false;
    if(!valid_shader_selection(settings.shaders))return false;
    if(static_cast<unsigned>(settings.maze_resolution)>3)return false;
    if(static_cast<unsigned>(settings.autosave)>2 || !valid_cheats(settings.cheats) || static_cast<unsigned>(settings.difficulty)>2 || static_cast<unsigned>(settings.audio_channels)>3 || static_cast<unsigned>(settings.maze_map)>2 || static_cast<unsigned>(settings.framerate)>1 || static_cast<unsigned>(settings.window_mode)>2 || !restore_profile(settings.input))return false;
    menu_.restore_settings(DisplayMode::Windowed,settings.autosave);
    std::string error;
    if(host_.window_modes_available() && !display(settings.window_mode,error))menu_.show_message("WINDOW MODE REJECTED: "+error);
    if(host_.difficulty_available() && !host_.set_difficulty(settings.difficulty,error))return false;
    menu_.restore_gameplay(settings.difficulty,false);
    health_bar_changed(settings.health_bar);
    screen_fill_changed(settings.screen_fill);
    aspect_changed(host_.aspect_available() && static_cast<unsigned>(settings.aspect)<host_.aspect_ratio_count() ? settings.aspect : AspectRatio::Native);
    host_.set_maze_resolution(static_cast<unsigned>(settings.maze_resolution)<host_.maze_resolution_modes() ? settings.maze_resolution : MazeRenderResolution::Standard480);
    const bool maze_enabled=host_.maze_3d_available() && host_.set_maze_3d(settings.maze_3d,error) && settings.maze_3d;
    menu_.restore_maze_render(maze_enabled,host_.maze_resolution_value());
    if(host_.framerate_available())framerate_changed(settings.framerate);
    else {framerate_=FrameRate::Default;menu_.restore_framerate(framerate_);}
    if(host_.vsync_available())vsync_changed(settings.vsync);
    else {vsync_=false;menu_.restore_vsync(false);}
    remember_maze_walls_changed(settings.remember_maze_walls);
    close_map();menu_.restore_maze_map(settings.maze_map);
    menu_.restore_overworld_map(settings.overworld_map);
    if(host_.cheats_available() && !host_.set_cheats(settings.cheats,error))return false;
    menu_.restore_cheats(settings.cheats);
    if(host_.vibration_service_available())host_.set_vibration(settings.vibration);
    menu_.restore_vibration(settings.vibration);
    const auto channels=static_cast<unsigned>(settings.audio_channels)<host_.audio_channel_modes() ? settings.audio_channels : AudioChannels::Mono;
    if(host_.audio_channels_available() && !host_.set_audio_channels(channels,error))menu_.show_message("AUDIO SETTING REJECTED: "+error);
    else {audio_channels_=channels;menu_.restore_audio_channels(channels);}
    audio_rendering_changed(host_.audio_rendering_available() ? settings.audio_rendering : AudioRendering::Nes);
    if(!host_.apply_shaders(host_.shaders_available() ? settings.shaders : std::vector<std::string>{},error))
        menu_.show_message("SHADER SETTINGS REJECTED: "+error);
    restore_maze_turn_audio_preference(settings.maze_turn_audio);
    restore_decensor_preference(settings.decensor);active_fraction_=0;return true;
}
void NativeInputMenu::restore_decensor_preference(bool enabled) {
    std::string error;
    // Missing optional content starts with the original assets, without a popup.
    const bool wanted=enabled && host_.decensor_available();
    menu_.restore_decensor(host_.content_settings_available() && host_.set_decensor(wanted,error) && wanted);
}
void NativeInputMenu::restore_maze_turn_audio_preference(bool enabled) {
    std::string error;
    if(host_.maze_turn_audio_available() && !host_.set_maze_turn_audio(enabled,error))menu_.show_message("MAZE AUDIO REJECTED: "+error);
    else {maze_turn_audio_=enabled;menu_.restore_maze_turn_audio(enabled);}
}
void NativeInputMenu::completed_update(const NativeFrameResult& result) {
    if(result.status!=decomp::NativeStepStatus::Advanced || menu_.open() || map_open_)return;
    host_.feedback(result.events);
    active_fraction_+=10000000;
    const auto milliseconds=active_fraction_/600988;active_fraction_%=600988;
    menu_.tick(milliseconds);
    if(result.stage_completed)menu_.stage_cleared();
}
void NativeInputMenu::stopped(const std::string& message) {
    close_map();
    if(!menu_.open())menu_.input(MenuInput::Toggle);
    menu_.show_message("GAME STOPPED: "+message);mapper_.suppress_until_release();
}
bool NativeInputMenu::supports(MenuFeature feature) const {
    if(feature==MenuFeature::WindowMode)return host_.window_modes_available();
    if(feature==MenuFeature::FrameRate)return host_.framerate_available();
    if(feature==MenuFeature::VSync)return host_.vsync_available();
    if(feature==MenuFeature::SaveStates)return host_.game_saves_available();
    if(feature==MenuFeature::Autosave)return host_.autosave_available();
    if(feature==MenuFeature::StageSelect)return host_.act_selection_available();
    if(feature==MenuFeature::MazeMode)return host_.maze_mode_available();
    if(feature==MenuFeature::Decensor)return host_.content_settings_available();
    if(feature==MenuFeature::Cheats)return host_.cheats_available();
    if(feature==MenuFeature::Difficulty)return host_.difficulty_available();
    if(feature==MenuFeature::Vibration)return host_.vibration_service_available();
    if(feature==MenuFeature::AudioChannels)return host_.audio_channels_available();
    if(feature==MenuFeature::AudioRendering)return host_.audio_rendering_available();
    if(feature==MenuFeature::Shaders)return host_.shaders_available();
    if(feature==MenuFeature::MazeTurnAudio)return host_.maze_turn_audio_available();
    if(feature==MenuFeature::HealthBar)return host_.health_bar_available();
    if(feature==MenuFeature::ScreenFill)return host_.screen_fill_available();
    if(feature==MenuFeature::AspectRatio)return host_.aspect_available();
    if(feature==MenuFeature::Maze3D)return host_.maze_3d_available();
    if(feature==MenuFeature::MazeWallMemory)return host_.maze_wall_memory_available();
    if(feature==MenuFeature::MazeMap)return host_.maze_map_available();
    if(feature==MenuFeature::OverworldMap)return host_.overworld_map_available();
    return (feature==MenuFeature::InputSource || feature==MenuFeature::Keyboard) && host_.keyboard_available();
}
void NativeInputMenu::close_map() {
    if(!map_open_)return;
    map_open_=world_map_open_=false;map_pan_x_=map_pan_y_=0;repeat_=0;
    map_overlay_.clear();mapper_.suppress_until_release();
}
bool NativeInputMenu::toggle_map() {
    if(map_open_){close_map();return true;}
    if(!host_.can_resume_game() || host_.challenge_active())return false;
    if(host_.maze_map_available() && menu_.maze_map_display()!=MazeMapDisplay::Off) {
        auto state=host_.maze_map_state();
        if(state && state->available()){map_overlay_.update(std::move(state));map_open_=true;world_map_open_=false;}
    }
    if(!map_open_ && host_.overworld_map_available() && menu_.overworld_map_enabled()) {
        auto state=host_.overworld_map_state();
        if(state && state->available()){map_overlay_.update(std::move(state),0,0);map_open_=world_map_open_=true;map_pan_x_=map_pan_y_=0;}
    }
    if(!map_open_)return false;
    mapper_.suppress_until_release();repeat_=0;return true;
}
void NativeInputMenu::maze_map_changed(MazeMapDisplay mode) {
    if(mode==MazeMapDisplay::Off && !world_map_open_)close_map();
}
void NativeInputMenu::overworld_map_changed(bool enabled){if(!enabled && world_map_open_)close_map();}
MappedInput NativeInputMenu::sample(const PhysicalInput& physical,unsigned navigation) {
    if(host_.window_modes_available())menu_.sync_display(host_.window_mode());
    const auto edges=navigation&~previous_navigation_;
    const auto previous=previous_navigation_;previous_navigation_=navigation;
    const auto mapped=mapper_.sample(physical);
    const bool disconnected=connected_ && !physical.connected && mapper_.profile().devices!=InputDevices::Keyboard;
    connected_=physical.connected;
    if(map_open_) {
        if(!host_.can_resume_game() || host_.challenge_active())close_map();
        else if(world_map_open_) {
            auto state=host_.overworld_map_state();
            if(!host_.overworld_map_available() || !menu_.overworld_map_enabled() || !state || !state->available())close_map();
            else map_overlay_.update(std::move(state),map_pan_x_,map_pan_y_);
        } else {
            auto state=host_.maze_map_state();
            if(!host_.maze_map_available() || menu_.maze_map_display()==MazeMapDisplay::Off || !state || !state->available())close_map();
            else map_overlay_.update(std::move(state));
        }
    }
    if(mapper_.capturing()) {
        if(edges&CancelCapture){menu_.input(MenuInput::Back);return {};}
        const auto result=mapper_.poll_capture(physical,false,(edges&ClearCapture)!=0);
        if(result==CaptureResult::Captured || result==CaptureResult::Cleared) {
            menu_.mapping_finished(result==CaptureResult::Cleared ? "BINDING CLEARED" : "BINDING UPDATED");
        }
        if(result==CaptureResult::Rejected){menu_.input(MenuInput::Back);menu_.show_message("KEEP A MENU BINDING");}
        return {};
    }
    if(mapped.hit(InputAction::Menu)) {
        close_map();
        menu_.input(menu_.open() ? MenuInput::Back : MenuInput::Toggle);
        mapper_.suppress_until_release();repeat_=0;return {};
    }
    if((!physical.focused || disconnected) && !menu_.open()) {
        close_map();
        menu_.input(MenuInput::Toggle);mapper_.suppress_until_release();return {};
    }
    if(!menu_.open() && mapped.hit(InputAction::Map) && toggle_map())return {};
    const auto navigation_commands=[&]() {
        unsigned commands=edges;const unsigned directions=navigation&15;
        if(directions && (previous&15)==directions){++repeat_;if(repeat_>=18 && (repeat_-18)%5==0)commands|=directions;}
        else repeat_=0;
        return commands;
    };
    if(map_open_) {
        if(edges&NavBack)close_map();
        else if(world_map_open_) {
            const auto commands=navigation_commands();
            if(commands&NavAccept)map_pan_x_=map_pan_y_=0;
            else if(commands&NavUp)--map_pan_y_;
            else if(commands&NavDown)++map_pan_y_;
            else if(commands&NavLeft)--map_pan_x_;
            else if(commands&NavRight)++map_pan_x_;
            map_pan_x_=std::clamp(map_pan_x_,-4096,4096);map_pan_y_=std::clamp(map_pan_y_,-316,316);
            map_overlay_.update(host_.overworld_map_state(),map_pan_x_,map_pan_y_);
        }
        return {};
    }
    if(!menu_.open())return mapped;
    const auto commands=navigation_commands();
    if(physical.focused) {
        if(commands&NavBack)menu_.input(MenuInput::Back);
        else if(commands&NavUp)menu_.input(MenuInput::Up);
        else if(commands&NavDown)menu_.input(MenuInput::Down);
        else if(commands&NavLeft)menu_.input(MenuInput::Left);
        else if(commands&NavRight)menu_.input(MenuInput::Right);
        else if(commands&NavAccept)menu_.input(MenuInput::Accept);
    }
    if(!menu_.open())mapper_.suppress_until_release();
    return {};
}
void NativeInputMenu::input_source(InputMode mode) {
    auto profile=mapper_.profile();profile.devices=static_cast<InputDevices>(mode);mapper_.replace(profile);
}
std::string NativeInputMenu::mapping_label(unsigned action,bool controller) const {
    if(action>=input_action_count)return "UNBOUND";
    return host_.binding_name((controller ? mapper_.profile().controller : mapper_.profile().keys)[action]);
}
void NativeInputMenu::begin_mapping(unsigned action,bool controller) {
    mapper_.begin_capture(static_cast<InputAction>(action),controller);
}
void NativeInputMenu::cancel_mapping(){mapper_.poll_capture({},true);}
void NativeInputMenu::reset_mappings() {
    auto profile=defaults_;profile.devices=mapper_.profile().devices;mapper_.replace(profile);
}
void NativeInputMenu::persist(DisplayMode display_mode,AutosaveMode mode) {
    std::string error;if(!host_.save_preferences({mapper_.profile(),mode,menu_.decensor_enabled(),menu_.cheat_settings(),menu_.difficulty(),menu_.vibration_enabled(),menu_.audio_channels(),menu_.maze_turn_audio_enabled(),menu_.health_bar_enabled(),menu_.remember_maze_walls_enabled(),menu_.maze_map_display(),menu_.overworld_map_enabled(),menu_.screen_fill_enabled(),menu_.framerate(),display_mode,menu_.maze_3d_enabled(),menu_.maze_render_resolution(),aspect_,audio_rendering_,host_.shader_chain(),vsync_},error))menu_.show_message("SETTINGS SAVE FAILED: "+error);
}
bool NativeInputMenu::save(unsigned slot,std::string& e){return host_.save_game(slot,e);}
bool NativeInputMenu::load(unsigned slot,std::string& e){
    if(!host_.load_game(slot,e))return false;
    active_fraction_=0;mapper_.suppress_until_release();return true;
}
bool NativeInputMenu::display(DisplayMode mode,std::string& error){
    const bool result=host_.set_window_mode(mode,error);
    menu_.sync_display(host_.window_mode());
    menu_.restore_maze_render(menu_.maze_3d_enabled(),host_.maze_resolution_value());return result;
}
bool NativeInputMenu::start_act(unsigned index,std::string& error){
    if(!host_.start_game_act(index,error))return false;
    active_fraction_=0;mapper_.suppress_until_release();return true;
}
bool NativeInputMenu::start_maze(MazeSelection selection,std::string& error){
    if(!host_.start_game_maze(selection,error))return false;
    close_map();active_fraction_=0;mapper_.suppress_until_release();return true;
}
void NativeInputMenu::end_maze(){host_.end_game_maze();close_map();active_fraction_=0;mapper_.suppress_until_release();}
bool NativeInputMenu::decensor_changed(bool enabled,std::string& e){return host_.set_decensor(enabled,e);}
bool NativeInputMenu::shader_add(const std::string& path,std::string& error){
    auto next=host_.shader_chain();next.push_back(path);
    if(!valid_shader_selection(next)){error="SHADER CHAIN TOO LARGE";return false;}
    return host_.apply_shaders(next,error);
}
bool NativeInputMenu::shader_edit(unsigned index,int action,std::string& error){
    auto next=host_.shader_chain();
    if(index>=next.size()){error="SHADER IS NOT IN CHAIN";return false;}
    if(action==0 && index)std::swap(next[index],next[index-1]);
    else if(action==1 && index+1<next.size())std::swap(next[index],next[index+1]);
    else if(action==2)next.erase(next.begin()+index);
    else {error="SHADER IS ALREADY AT THAT END";return false;}
    return host_.apply_shaders(next,error);
}
void NativeInputMenu::vibration_changed(bool value){host_.set_vibration(value);}
void NativeInputMenu::cheats_changed(const CheatSettings& settings){
    std::string error;if(!host_.set_cheats(settings,error))menu_.show_message("CHEAT CHANGE FAILED: "+error);
}
void NativeInputMenu::difficulty_changed(Difficulty mode){
    std::string error;if(!host_.set_difficulty(mode,error))menu_.show_message("DIFFICULTY CHANGE FAILED: "+error);
}
bool NativeInputMenu::maze_3d_changed(bool enabled,std::string& error){
    return host_.maze_3d_available() && host_.set_maze_3d(enabled,error);
}
void NativeInputMenu::maze_resolution_changed(MazeRenderResolution resolution){
    host_.set_maze_resolution(resolution);menu_.restore_maze_render(menu_.maze_3d_enabled(),host_.maze_resolution_value());
}
void NativeInputMenu::screen_fill_changed(bool enabled){
    std::string error;
    if(host_.screen_fill_available() && !host_.set_screen_fill(enabled,error)){
        menu_.restore_screen_fill(screen_fill_);menu_.show_message("SCREEN FILL REJECTED: "+error);
    }else{screen_fill_=enabled;menu_.restore_screen_fill(enabled);}
}
void NativeInputMenu::aspect_changed(AspectRatio aspect){
    std::string error;
    if((aspect==AspectRatio::Native && !host_.aspect_available()) || host_.set_aspect(aspect,error))aspect_=aspect;
    else menu_.show_message("ASPECT SETTING REJECTED: "+error);
    menu_.restore_aspect(aspect_);
}
void NativeInputMenu::framerate_changed(FrameRate mode){
    std::string error;
    if(host_.set_framerate(mode,error)){framerate_=mode;menu_.restore_framerate(mode);}
    else {menu_.restore_framerate(framerate_);menu_.show_message("FRAMERATE CHANGE FAILED: "+error);}
}
void NativeInputMenu::vsync_changed(bool enabled){
    std::string error;
    if(host_.set_vsync(enabled,error))vsync_=enabled;
    else menu_.show_message("VSYNC CHANGE FAILED: "+error);
    menu_.restore_vsync(vsync_);
}
void NativeInputMenu::audio_channels_changed(AudioChannels mode){
    std::string error;
    if(!host_.set_audio_channels(mode,error)) {
        menu_.restore_audio_channels(audio_channels_);
        menu_.show_message("AUDIO SETTING REJECTED: "+error);
    } else audio_channels_=mode;
}
void NativeInputMenu::audio_rendering_changed(AudioRendering mode){
    std::string error;
    if(!host_.audio_rendering_available())mode=AudioRendering::Nes;
    else if(!host_.set_audio_rendering(mode,error)) {
        menu_.restore_audio_rendering(audio_rendering_);
        menu_.show_message("AUDIO RENDERING REJECTED: "+error);return;
    }
    audio_rendering_=mode;menu_.restore_audio_rendering(mode);
}
void NativeInputMenu::maze_turn_audio_changed(bool enabled) {
    std::string error;
    if(!host_.set_maze_turn_audio(enabled,error)) {
        menu_.restore_maze_turn_audio(maze_turn_audio_);menu_.show_message("MAZE AUDIO REJECTED: "+error);
    }else maze_turn_audio_=enabled;
}
void NativeInputMenu::health_bar_changed(bool enabled) {
    std::string error;
    if(host_.health_bar_available() && !host_.set_health_bar(enabled,error)) {
        menu_.restore_gameplay(menu_.difficulty(),health_bar_);menu_.show_message("HEALTH BAR REJECTED: "+error);
    } else {
        health_bar_=enabled;menu_.restore_gameplay(menu_.difficulty(),enabled);
    }
}
void NativeInputMenu::remember_maze_walls_changed(bool enabled) {
    std::string error;
    if(host_.maze_wall_memory_available() && !host_.set_remember_maze_walls(enabled,error)) {
        menu_.restore_remember_maze_walls(remember_maze_walls_);menu_.show_message("WALL MEMORY REJECTED: "+error);
    } else {
        remember_maze_walls_=enabled;menu_.restore_remember_maze_walls(enabled);
    }
}
void NativeInputMenu::shaders_clear(){std::string error;if(!host_.apply_shaders({},error))menu_.show_message("SHADER RESET FAILED: "+error);}
} // namespace golgo13::native
