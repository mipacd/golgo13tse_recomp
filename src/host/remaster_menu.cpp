#include "remaster_menu.hpp"
#include <algorithm>
#include <chrono>

namespace golgo::host {
namespace {
using Rows = std::vector<MenuRow>;
const char* cheat_label(CounterCheat mode) {
    return mode == CounterCheat::Off ? "OFF" : mode == CounterCheat::Infinite ? "ON" : "NEVER ZERO";
}
}

void RemasterMenu::restore_settings(DisplayMode mode, AutosaveMode autosave) {
    display_ = mode;
    autosave_ = autosave;
    autosave_elapsed_ = 0;
}

std::string RemasterMenu::title() const {
    switch (page_) {
    case Page::Home: return "GOLGO 13 / REMASTER MENU";
    case Page::SaveLoad: return "SAVE / LOAD";
    case Page::Display: return "DISPLAY";
    case Page::Graphics: return "GRAPHICS";
    case Page::Shaders: return "SHADERS / ORDERED CHAIN";
    case Page::ShaderFiles: return "LOAD GLSL SHADER / PRESET";
    case Page::ShaderEntry: { const auto chain=services_.shader_chain(); return pending_shader_<chain.size() ? "SHADER / "+chain[pending_shader_] : "SHADER / UNAVAILABLE"; }
    case Page::Input: return "INPUT";
    case Page::MappingDevices: return "BUTTON MAPPING / NES PORT 1";
    case Page::KeyboardBindings: return "PLAYER 1 / KEYBOARD MAPPING";
    case Page::ControllerBindings: return "PLAYER 1 / CONTROLLER MAPPING";
    case Page::Audio: return "AUDIO";
    case Page::Stages: return "STAGE SELECT";
    case Page::MazeMode:return "MAZE MODE / NEW RUN";
    case Page::StockMazes:return "MAZE MODE / ORIGINAL ENTRANCES";
    case Page::MazePassword:return "MAZE MODE / ENTER PASSWORD";
    case Page::ConfirmMaze:return "START MAZE / REPLACE CURRENT GAME?";
    case Page::Cheats: return "CHEATS";
    case Page::Gameplay: return "GAMEPLAY";
    case Page::SaveSlots: return "SAVE GAME / 50 MANUAL SLOTS";
    case Page::LoadSlots: return "LOAD GAME / AUTOSAVE + 50 SLOTS";
    case Page::Confirm: return pending_save_ ? "OVERWRITE SAVE?" : "LOAD SAVE?";
    case Page::ConfirmAct: return "START ACT " + std::to_string(pending_act_ + 1) + " / NEW RUN?";
    }
    return {};
}

std::vector<MenuRow> RemasterMenu::rows() const {
    switch (page_) {
    case Page::Home:
        return {{"RESUME", "", services_.can_resume()}, {"SAVE / LOAD", "", services_.supports(MenuFeature::SaveStates)},
                {"DISPLAY", "", services_.supports(MenuFeature::WindowMode) || services_.supports(MenuFeature::FrameRate) || services_.supports(MenuFeature::AspectRatio)},
                {"GRAPHICS", "", services_.supports(MenuFeature::ScreenFill) || services_.supports(MenuFeature::Shaders) || services_.supports(MenuFeature::Maze3D)},
                {"INPUT", "", true}, {"AUDIO", "", services_.supports(MenuFeature::AudioChannels) || services_.supports(MenuFeature::AudioRendering) || services_.supports(MenuFeature::MazeTurnAudio)},
                {"STAGE SELECT", "", services_.supports(MenuFeature::StageSelect)}, {"CHEATS", "", services_.supports(MenuFeature::Cheats)},
                {"GAMEPLAY", "", services_.supports(MenuFeature::Difficulty) || services_.supports(MenuFeature::Maps) || services_.supports(MenuFeature::MazeMap) || services_.supports(MenuFeature::OverworldMap) || services_.supports(MenuFeature::MazeWallMemory) || services_.supports(MenuFeature::Decensor) || services_.supports(MenuFeature::HealthBar) || services_.supports(MenuFeature::MazeMode)}, {"QUIT GAME", "", true}};
    case Page::SaveLoad:
        return {{"SAVE GAME", "50 SLOTS", true}, {"LOAD GAME", "51 SLOTS", true},
                {"AUTOSAVE", autosave_ == AutosaveMode::Off ? "OFF" :
                 autosave_ == AutosaveMode::FiveMinutes ? "EVERY 5 MINUTES" : "ON STAGE CLEAR", services_.supports(MenuFeature::Autosave)}};
    case Page::Display:
        return {{services_.display_setting_name(), services_.display_label(display_), services_.supports(MenuFeature::WindowMode)},
                {"FRAMERATE", framerate_ == FrameRate::Default ? "DEFAULT" : "MATCH REFRESH", services_.supports(MenuFeature::FrameRate)},
                {"ASPECT RATIO", aspect_ == AspectRatio::Native ? "NATIVE" :
                    aspect_ == AspectRatio::Wide16x9 ? "16:9" : "21:9", services_.supports(MenuFeature::AspectRatio)},
                {"VSYNC",vsync_ ? "ON" : "OFF",services_.supports(MenuFeature::VSync)}};
    case Page::Graphics:
        return {{"FILL SCREEN", screen_fill_ ? "ON" : "OFF / ORIGINAL", services_.supports(MenuFeature::ScreenFill)},
                {"SHADERS",std::to_string(services_.shader_chain().size())+" LOADED",services_.supports(MenuFeature::Shaders)},
                {"3D RENDERED MAZES",maze_3d_ ? "ON" : "OFF",services_.supports(MenuFeature::Maze3D)},
                {"MAZE RENDER RESOLUTION",maze_resolution_==MazeRenderResolution::Portable240 ? "240P / PORTABLE" : maze_resolution_==MazeRenderResolution::Standard480 ? "480P" : maze_resolution_==MazeRenderResolution::High720 ? "720P" : "WINDOW",services_.supports(MenuFeature::Maze3D) && services_.maze_resolution_available()}};
    case Page::Shaders: {
        Rows result={{"ADD SHADER / PRESET","BROWSE SHADERS DIRECTORY",true},{"CLEAR CHAIN","OFF",true}};
        const auto chain=services_.shader_chain();
        for (unsigned i=0;i<chain.size();++i) result.push_back({std::to_string(i+1)+" / "+chain[i],"MOVE / REMOVE",true});
        return result;
    }
    case Page::ShaderFiles: {
        Rows result; for (const auto& file:services_.shader_files()) result.push_back({file,"APPEND TO CHAIN",true});
        if (result.empty()) result.push_back({"NO GLSL SHADERS FOUND","COPY GLSL/GLSLP FILES INTO SHADERS",false});
        return result;
    }
    case Page::ShaderEntry:
        return {{"MOVE UP","",pending_shader_>0},{"MOVE DOWN","",pending_shader_+1<services_.shader_chain().size()},{"REMOVE","",true}};
    case Page::Input:
        return {{"INPUT SOURCE", input_mode_ == InputMode::Automatic ? "KEYBOARD + CONTROLLER" :
                 input_mode_ == InputMode::Keyboard ? "KEYBOARD ONLY" : "CONTROLLER ONLY", services_.supports(MenuFeature::InputSource)},
                {"BUTTON MAPPING", "CONFIGURE PLAYER 1", true},
                {"VIBRATION", !services_.supports(MenuFeature::Vibration) ? "UNAVAILABLE" : services_.vibration_available() ? (vibration_ ? "ON" : "OFF") : services_.vibration_unavailable_label(), services_.supports(MenuFeature::Vibration) && services_.vibration_available()}};
    case Page::MappingDevices:
        return {{"KEYBOARD", "CONFIGURE", services_.supports(MenuFeature::Keyboard)}, {"CONTROLLER", "CONFIGURE", true},
                {"RESET PLAYER 1 MAPPINGS", "RESTORE DEFAULTS", true}};
    case Page::KeyboardBindings:
    case Page::ControllerBindings: {
        static const char* names[]={"NES A","NES B","NES SELECT","NES START","NES UP","NES DOWN","NES LEFT","NES RIGHT","REMASTER MENU","AUTOFIRE (HOLD A)","MAP (OVERWORLD / MAZE)"};
        Rows result;
        for (unsigned i=0;i<11;++i) result.push_back({names[i],services_.mapping_label(i,page_==Page::ControllerBindings),i!=10 || services_.supports(MenuFeature::Maps) || services_.supports(MenuFeature::MazeMap) || services_.supports(MenuFeature::OverworldMap)});
        return result;
    }
    case Page::Audio:
        return {{"CHANNELS", std::string(audio_channel_label(audio_channels_))+services_.audio_status(), services_.supports(MenuFeature::AudioChannels)},
                {"AUDIO RENDERING",audio_rendering_label(audio_rendering_),services_.supports(MenuFeature::AudioRendering)},
                {"FIX MAZE TURN AUDIO",maze_turn_audio_ ? "ON" : "OFF / ORIGINAL",services_.supports(MenuFeature::MazeTurnAudio)}};
    case Page::Stages: {
        Rows result;
        for (unsigned i = 0; i < acts.size(); ++i)
            result.push_back({"ACT " + std::to_string(i + 1), acts[i].title, true});
        return result;
    }
    case Page::Cheats:
        if(services_.maze_challenge_active())return {{"INFINITE HEALTH","OFF / CHALLENGE LOCKED",false},{"INFINITE BULLETS","OFF / CHALLENGE LOCKED",false},{"DISABLE PASSIVE HEALTH LOSS","OFF / CHALLENGE LOCKED",false}};
        return {{"INFINITE HEALTH", cheat_label(cheats_.health), true},
                {"INFINITE BULLETS", cheat_label(cheats_.bullets), true},
                {"DISABLE PASSIVE HEALTH LOSS", cheats_.disable_passive_health_loss ? "ON" : "OFF", true}};
    case Page::Gameplay:
        return {{"DIFFICULTY",difficulty_==Difficulty::Easy ? "EASY" : difficulty_==Difficulty::Hard ? "HARD" : "NORMAL",services_.supports(MenuFeature::Difficulty)},
                {"MAZE MAP", services_.maze_challenge_active() ? "OFF / CHALLENGE LOCKED" : maze_map_==MazeMapDisplay::Off ? "OFF" : maze_map_==MazeMapDisplay::Overlay ? "OVERLAY / USE MAP BUTTON" : "RIGHT SIDEBAR / OVERLAY AT NATIVE",!services_.maze_challenge_active() && (services_.supports(MenuFeature::Maps) || services_.supports(MenuFeature::MazeMap))},
                {"OVERWORLD MAP OVERLAY", overworld_map_ ? "ON / USE MAP BUTTON" : "OFF", services_.supports(MenuFeature::Maps) || services_.supports(MenuFeature::OverworldMap)},
                {"REMEMBER DESTROYED MAZE WALLS", services_.maze_challenge_active() ? "ON / CHALLENGE LOCKED" : remember_maze_walls_ ? "ON" : "OFF / ORIGINAL",!services_.maze_challenge_active() && services_.supports(MenuFeature::MazeWallMemory)},
                {"DECENSOR", !services_.supports(MenuFeature::Decensor) ? "UNAVAILABLE" : services_.decensor_available() ? (decensor_ ? "ON" : "OFF") : "DECENSOR.IPS REQUIRED / RESTART AFTER ADDING", services_.supports(MenuFeature::Decensor) && services_.decensor_available()}, {"HEALTH BAR",health_bar_ ? "ON" : "OFF",services_.supports(MenuFeature::HealthBar)},
                {"MAZE MODE", "STOCK / GENERATED / PASSWORD",services_.supports(MenuFeature::MazeMode)}};
    case Page::MazeMode:
        return {{"CHALLENGE MODE",maze_selection_.challenge ? "ON / NO CHEATS OR MAP / WALL MEMORY ON" : "OFF",true},
                {"ORIGINAL MAZES","CHOOSE AN ORIGINAL ENTRANCE",true},
                {"GENERATED / EASY","1 FLOOR / 1 ZONE / 6 X 6",true},{"GENERATED / NORMAL","2 FLOORS / 3 ZONES / 8 X 8",true},
                {"GENERATED / HARD","3 FLOORS / 6 ZONES / WEAVING PATHS",true},{"ENTER PASSWORD","SAME MAZE / NEW RUN",true},
                {"RETURN TO TITLE","END CURRENT RUN",true}};
    case Page::StockMazes: {
        Rows result;for(unsigned i=0;i<18;++i)result.push_back({"ORIGINAL MAZE ENTRANCE "+std::to_string(i+1),"ORIGINAL LAYOUT AND CONNECTED FLOORS",true});return result;
    }
    case Page::MazePassword: {
        Rows result={{"DIFFICULTY LETTER",maze_code_.substr(0,1),true}};
        constexpr unsigned positions[]{2,3,4,6,7,8};
        for(unsigned i=0;i<6;++i)result.push_back({"PASSWORD SYMBOL "+std::to_string(i+1),maze_code_.substr(positions[i],1),true});
        result.push_back({"START THIS MAZE",maze_code_,true});return result;
    }
    case Page::ConfirmMaze:
        return {{"CANCEL","KEEP CURRENT GAME",true},{"START MAZE",maze_password(maze_selection_)+(maze_selection_.challenge ? " / CHALLENGE ON" : " / CHALLENGE OFF"),true}};
    case Page::SaveSlots:
    case Page::LoadSlots: {
        Rows result;
        for (unsigned slot = page_ == Page::SaveSlots ? 1 : 0; slot <= 50; ++slot) {
            result.push_back({slot ? "SLOT " + std::to_string(slot) : "AUTOSAVE",
                services_.slot_description(slot), page_ == Page::SaveSlots || services_.slot_exists(slot)});
        }
        return result;
    }
    case Page::Confirm:
        return {{"CANCEL", "", true},
                {pending_save_ ? "OVERWRITE" : "LOAD", pending_slot_ ? "SLOT " + std::to_string(pending_slot_) : "AUTOSAVE", true}};
    case Page::ConfirmAct:
        return {{"CANCEL", "KEEP CURRENT GAME", true},
                {"START ACT " + std::to_string(pending_act_ + 1), "RESET CURRENT PROGRESS", true}};
    }
    return {};
}

void RemasterMenu::enter(Page page) { page_ = page; selected_ = 0; message_.clear(); }
void RemasterMenu::back() {
    if (page_ == Page::Home) open_ = false;
    else if (page_ == Page::ConfirmAct) { enter(Page::Stages); selected_ = pending_act_; }
    else if (page_ == Page::Confirm) enter(pending_save_ ? Page::SaveSlots : Page::LoadSlots);
    else if (page_ == Page::SaveSlots || page_ == Page::LoadSlots) enter(Page::SaveLoad);
    else if (page_ == Page::MappingDevices) { enter(Page::Input); selected_=1; }
    else if (page_ == Page::KeyboardBindings || page_ == Page::ControllerBindings) enter(Page::MappingDevices);
    else if (page_==Page::Shaders) { enter(Page::Graphics); selected_=1; }
    else if (page_==Page::ShaderFiles || page_==Page::ShaderEntry) enter(Page::Shaders);
    else if(page_==Page::MazeMode){enter(Page::Gameplay);selected_=6;}
    else if(page_==Page::StockMazes || page_==Page::MazePassword || page_==Page::ConfirmMaze)enter(Page::MazeMode);
    else enter(Page::Home);
}

void RemasterMenu::input(MenuInput input) {
    if (capturing_) {
        if (input==MenuInput::Back || input==MenuInput::Toggle) { services_.cancel_mapping(); capturing_=false; message_="MAPPING CANCELLED"; }
        return;
    }
    if (input == MenuInput::Toggle) { open_ = !open_; return; }
    if (!open_) return;
    if (input == MenuInput::Back) { back(); return; }
    const auto count = static_cast<unsigned>(rows().size());
    if (!count) return;
    if (input == MenuInput::Up) selected_ = (selected_ + count - 1) % count;
    else if (input == MenuInput::Down) selected_ = (selected_ + 1) % count;
    else if (input == MenuInput::Accept || input == MenuInput::Right || input == MenuInput::Left) {
        if(page_==Page::MazePassword && selected_<7) {
            if(input==MenuInput::Accept){++selected_;return;}
            const char* symbols=selected_ ? "0123456789ABCDEFGHJKMNPQRSTVWXYZ" : "ENH";
            constexpr unsigned positions[]{0,2,3,4,6,7,8};auto& c=maze_code_[positions[selected_]];
            const std::string choices=symbols;const auto at=choices.find(c);c=choices[(at+choices.size()+(input==MenuInput::Left ? -1 : 1))%choices.size()];return;
        }
        if(page_==Page::MazeMode && selected_==0){maze_selection_.challenge=!maze_selection_.challenge;return;}
        if(services_.maze_challenge_active() && (page_==Page::Cheats || (page_==Page::Gameplay && (selected_==1 || selected_==3)))){message_="LOCKED FOR THIS CHALLENGE RUN";return;}
        if(!rows()[selected_].enabled){message_="OPTION UNAVAILABLE";return;}
        if (input != MenuInput::Accept && page_ != Page::Display && page_ != Page::SaveLoad && page_ != Page::Input && page_ != Page::Cheats && page_ != Page::Graphics && page_ != Page::Audio && page_ != Page::Gameplay) return;
        if(page_==Page::Gameplay && selected_==0){difficulty_=static_cast<Difficulty>((static_cast<unsigned>(difficulty_)+(input==MenuInput::Left ? 2 : 1))%3);services_.difficulty_changed(difficulty_);services_.persist(display_,autosave_);return;}
        if(page_==Page::Gameplay && selected_==5){health_bar_=!health_bar_;services_.health_bar_changed(health_bar_);services_.persist(display_,autosave_);return;}
        if (page_==Page::Gameplay && selected_==1) {
            maze_map_=static_cast<MazeMapDisplay>((static_cast<int>(maze_map_)+(input==MenuInput::Left ? 2 : 1))%3);
            services_.maze_map_changed(maze_map_);services_.persist(display_,autosave_);return;
        }
        if (page_==Page::Gameplay && selected_==2) {
            overworld_map_=!overworld_map_;services_.overworld_map_changed(overworld_map_);
            services_.persist(display_,autosave_);return;
        }
        if (page_==Page::Gameplay && selected_==4) {
            if(!services_.decensor_available()){message_="PLACE DECENSOR.IPS BESIDE THE GAME / RESTART";return;}
            std::string error;
            if (services_.decensor_changed(!decensor_,error)) {
                decensor_=!decensor_; services_.persist(display_,autosave_);
                message_="DECENSOR CONTENT UPDATED / SCENE TEXT APPLIES AS SCENES LOAD";
            } else message_="DECENSOR CHANGE FAILED: "+error;
            return;
        }
        if (page_==Page::Gameplay && selected_==3) {
            remember_maze_walls_=!remember_maze_walls_;
            services_.remember_maze_walls_changed(remember_maze_walls_);
            services_.persist(display_,autosave_);return;
        }
        if (page_ == Page::Audio && selected_ == 2) {
            maze_turn_audio_=!maze_turn_audio_;services_.maze_turn_audio_changed(maze_turn_audio_);
            services_.persist(display_,autosave_);return;
        }
        if (page_==Page::Audio && selected_==1) {
            audio_rendering_=static_cast<AudioRendering>((static_cast<int>(audio_rendering_)+(input==MenuInput::Left ? 2 : 1))%3);
            services_.audio_rendering_changed(audio_rendering_);services_.persist(display_,autosave_);return;
        }
        if (page_ == Page::Audio && selected_ == 0) {
            const unsigned count=std::clamp(services_.audio_channel_modes(),1u,4u);
            audio_channels_=static_cast<AudioChannels>((static_cast<unsigned>(audio_channels_)+(input==MenuInput::Left ? count-1 : 1))%count);
            services_.audio_channels_changed(audio_channels_);
            services_.persist(display_,autosave_); return;
        }
        if (page_ == Page::Graphics && selected_ == 2) {
            if (services_.maze_3d_changed(!maze_3d_,message_)) {maze_3d_=!maze_3d_;services_.persist(display_,autosave_);}
            return;
        }
        if (page_ == Page::Graphics && selected_ == 3) {
            const unsigned modes=std::clamp(services_.maze_resolution_modes(),1u,4u);
            maze_resolution_=static_cast<MazeRenderResolution>((static_cast<unsigned>(maze_resolution_)+(input==MenuInput::Left ? modes-1 : 1))%modes);
            services_.maze_resolution_changed(maze_resolution_);services_.persist(display_,autosave_);return;
        }
        if (page_ == Page::Graphics && selected_ == 0) {
            screen_fill_ = !screen_fill_;
            services_.screen_fill_changed(screen_fill_);
            services_.persist(display_, autosave_);
            return;
        }
        if (page_ == Page::Display && selected_ == 2) {
            const unsigned count=services_.aspect_ratio_count();
            aspect_ = static_cast<AspectRatio>((static_cast<unsigned>(aspect_) + (input == MenuInput::Left ? count-1 : 1)) % count);
            services_.aspect_changed(aspect_);
            services_.persist(display_, autosave_);
            return;
        }
        if (page_ == Page::Cheats) {
            if (selected_ < 2) {
                auto& mode = selected_ == 0 ? cheats_.health : cheats_.bullets;
                mode = static_cast<CounterCheat>((static_cast<int>(mode) + (input == MenuInput::Left ? 2 : 1)) % 3);
            } else cheats_.disable_passive_health_loss = !cheats_.disable_passive_health_loss;
            services_.cheats_changed(cheats_);
            services_.persist(display_, autosave_);
            return;
        }
        if (page_ == Page::Input && selected_ == 0) {
            input_mode_ = static_cast<InputMode>((static_cast<int>(input_mode_) + (input == MenuInput::Left ? 2 : 1)) % 3);
            services_.input_source(input_mode_);
            services_.persist(display_, autosave_);
            return;
        }
        if (page_==Page::Input && selected_==2) {
            if(!services_.vibration_available()){message_="CONNECT A RUMBLE DEVICE TO PLAYER 1";return;}
            vibration_=!vibration_; services_.vibration_changed(vibration_);
            services_.persist(display_,autosave_); return;
        }
        if (input == MenuInput::Left && page_ == Page::Display && selected_ == 0) {
            const auto count=std::clamp(services_.display_modes(),1u,3u);
            const auto previous = static_cast<DisplayMode>((static_cast<unsigned>(display_) + count-1) % count);
            std::string error;
            if (services_.display(previous, error)) {
                display_ = previous; services_.persist(display_, autosave_);
            } else message_ = "DISPLAY CHANGE FAILED: " + error;
            return;
        }
        if (input == MenuInput::Left && page_ == Page::SaveLoad && selected_ == 2) {
            autosave_ = static_cast<AutosaveMode>((static_cast<int>(autosave_) + 2) % 3);
            autosave_elapsed_ = 0;
            services_.persist(display_, autosave_);
            return;
        }
        activate();
    }
}

void RemasterMenu::mapping_finished(const std::string& result) {
    if (!capturing_) return;
    capturing_=false; message_=result; services_.persist(display_,autosave_);
}

bool RemasterMenu::transfer(bool save, unsigned slot) {
    std::string error;
    const bool ok = save ? services_.save(slot, error) : services_.load(slot, error);
    message_ = ok ? (save ? "GAME SAVED" : "GAME LOADED") : "FAILED: " + error;
    if (ok) { if (slot) manual_slot_ = slot; autosave_elapsed_ = 0; }
    return ok;
}

void RemasterMenu::activate() {
    const auto list = rows();
    if (list.empty()) return;
    if (selected_>=list.size()) selected_=0;
    if (!list[selected_].enabled) {
        message_ = (page_ == Page::LoadSlots) ? "THIS SLOT IS EMPTY" : "OPTION UNAVAILABLE";
        return;
    }
    switch (page_) {
    case Page::Gameplay:
        if(selected_==6)enter(Page::MazeMode);
        break;
    case Page::MazeMode:
        if(selected_==1)enter(Page::StockMazes);
        else if(selected_>=2 && selected_<=4){
            maze_selection_.stock=-1;maze_selection_.difficulty=static_cast<MazeDifficulty>(selected_-2);
            maze_selection_.generation=3;
            maze_selection_.seed=(static_cast<std::uint32_t>(std::chrono::steady_clock::now().time_since_epoch().count())^(++next_maze_seed_*2654435761u))&0xffffff;
            enter(Page::ConfirmMaze);
        } else if(selected_==5)enter(Page::MazePassword);
        else if(selected_==6){services_.end_maze();enter(Page::Home);open_=false;}
        break;
    case Page::StockMazes:
        maze_selection_.stock=static_cast<int>(selected_);maze_selection_.difficulty=MazeDifficulty::Normal;enter(Page::ConfirmMaze);break;
    case Page::MazePassword: {
        MazeSelection selection;
        if(!parse_maze_password(maze_code_,selection)){message_="INVALID PASSWORD / CHECK ALL SEVEN SYMBOLS";break;}
        selection.challenge=maze_selection_.challenge;maze_selection_=selection;enter(Page::ConfirmMaze);break;
    }
    case Page::ConfirmMaze:
        if(!selected_)back();else {
            std::string error;if(services_.start_maze(maze_selection_,error)){autosave_elapsed_=0;enter(Page::Home);open_=false;}
            else message_="MAZE START FAILED: "+error;
        }
        break;
    case Page::Graphics:
        if (selected_==1) enter(Page::Shaders);
        break;
    case Page::Shaders:
        if (selected_==0) enter(Page::ShaderFiles);
        else if (selected_==1) { services_.shaders_clear(); services_.persist(display_,autosave_); message_="SHADERS CLEARED"; }
        else { pending_shader_=selected_-2; enter(Page::ShaderEntry); }
        break;
    case Page::ShaderFiles: {
        std::string error;
        if (services_.shader_add(list[selected_].label,error)) { services_.persist(display_,autosave_); enter(Page::Shaders); }
        else message_="SHADER LOAD FAILED: "+error;
        break;
    }
    case Page::ShaderEntry: {
        std::string error;
        if (services_.shader_edit(pending_shader_,static_cast<int>(selected_),error)) { services_.persist(display_,autosave_); enter(Page::Shaders); }
        else message_="SHADER CHANGE FAILED: "+error;
        break;
    }
    case Page::Input:
        if (selected_==1) enter(Page::MappingDevices);
        break;
    case Page::MappingDevices:
        if (selected_<2) enter(selected_ ? Page::ControllerBindings : Page::KeyboardBindings);
        else { services_.reset_mappings(); services_.persist(display_,autosave_); message_="PLAYER 1 MAPPINGS RESET"; }
        break;
    case Page::KeyboardBindings:
    case Page::ControllerBindings:
        capturing_=true; services_.begin_mapping(selected_,page_==Page::ControllerBindings);
        message_="RELEASE INPUTS, THEN PRESS A NEW INPUT / ESC CANCEL / DELETE CLEAR";
        break;
    case Page::Home:
        if (selected_ == 0) open_ = false;
        else if (selected_ == 9) services_.quit();
        else enter(static_cast<Page>(selected_));
        break;
    case Page::SaveLoad:
        if (selected_ == 0) enter(Page::SaveSlots);
        else if (selected_ == 1) enter(Page::LoadSlots);
        else if (selected_ == 2) {
            autosave_ = static_cast<AutosaveMode>((static_cast<int>(autosave_) + 1) % 3);
            autosave_elapsed_ = 0;
            services_.persist(display_, autosave_);
        }
        break;
    case Page::Display: {
        if(selected_==3){
            vsync_=!vsync_;services_.vsync_changed(vsync_);services_.persist(display_,autosave_);break;
        }
        if (selected_==1) {
            framerate_=framerate_==FrameRate::Default ? FrameRate::MatchRefresh : FrameRate::Default;
            services_.framerate_changed(framerate_); services_.persist(display_,autosave_); break;
        }
        const auto count=std::clamp(services_.display_modes(),1u,3u);
        auto next = static_cast<DisplayMode>((static_cast<unsigned>(display_) + 1) % count);
        std::string error;
        if (services_.display(next, error)) { display_ = next; services_.persist(display_, autosave_); }
        else message_ = "DISPLAY CHANGE FAILED: " + error;
        break;
    }
    case Page::SaveSlots:
    case Page::LoadSlots:
        pending_save_ = page_ == Page::SaveSlots;
        pending_slot_ = selected_ + (pending_save_ ? 1 : 0);
        if (!pending_save_ || services_.slot_exists(pending_slot_)) enter(Page::Confirm);
        else transfer(true, pending_slot_);
        break;
    case Page::Confirm:
        if (selected_ == 0) back();
        else {
            const bool saved = pending_save_;
            const bool ok = transfer(saved, pending_slot_);
            const auto result = message_;
            enter(saved ? Page::SaveSlots : Page::LoadSlots);
            message_ = result;
            if (ok) selected_ = pending_slot_ - (saved ? 1 : 0);
        }
        break;
    case Page::Stages:
        pending_act_ = selected_;
        enter(Page::ConfirmAct);
        break;
    case Page::ConfirmAct:
        if (selected_ == 0) back();
        else {
            std::string error;
            if (services_.start_act(pending_act_, error)) {
                autosave_elapsed_ = 0;
                enter(Page::Home);
                open_ = false;
            } else message_ = "START FAILED: " + error;
        }
        break;
    default: break;
    }
}

bool RemasterMenu::quick_state(bool save) {
    if (save && services_.slot_exists(manual_slot_)) {
        pending_save_ = true; pending_slot_ = manual_slot_;
        enter(Page::Confirm); open_ = true;
        return false;
    }
    return transfer(save, manual_slot_);
}

void RemasterMenu::tick(std::uint64_t active_milliseconds) {
    if (autosave_ != AutosaveMode::FiveMinutes || open_) return;
    autosave_elapsed_ += active_milliseconds;
    if (autosave_elapsed_ >= 300000) {
        transfer(true, 0);
        // A failed write must not retry every rendered frame.
        autosave_elapsed_ = 0;
    }
}

void RemasterMenu::stage_cleared() {
    if (autosave_ == AutosaveMode::StageClear && !open_) transfer(true, 0);
}
} // namespace golgo::host
