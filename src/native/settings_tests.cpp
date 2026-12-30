#include "input_menu.hpp"
#include "console_policy.hpp"
#include "host_capabilities.hpp"
#include <iostream>
#include <sstream>
#include <stdexcept>
using namespace golgo13::native;
using namespace golgo::host;
namespace {
void require(bool v,const char* message){if(!v)throw std::runtime_error(message);}
InputProfile defaults(){InputProfile p;p.keys[8]={BindingKind::Key,18};return p;}
struct Host final : NativeMenuHost {
    unsigned settings=0,autosaves=0;bool failed=false,aspect_service=false,aspect_failure=false,fm_service=false,fm_failure=false;
    AudioRendering rendering=AudioRendering::Nes;
    bool shader_service=false,shader_failure=false;std::vector<std::string> shaders;
    bool shaders_available() const override{return shader_service;}
    std::vector<std::string> shader_files() const override{return {"a.glsl","b.glslp"};}
    std::vector<std::string> shader_chain() const override{return shaders;}
    bool apply_shaders(const std::vector<std::string>& value,std::string& error) override {
        if(!value.empty() && shader_failure){error="SHADER COMPILE FAILED";return false;}shaders=value;return true;
    }
    bool audio_rendering_available() const override{return fm_service;}
    bool set_audio_rendering(AudioRendering value,std::string& error) override{if(fm_failure){error="FM LOST";return false;}rendering=value;return true;}
    AspectRatio aspect=AspectRatio::Native;NativeSettings last;
    bool aspect_available() const override{return aspect_service;}
    bool set_aspect(AspectRatio value,std::string& error) override{if(aspect_failure){error="GPU LOST";return false;}aspect=value;return true;}
    bool keyboard_available() const override{return true;}
    std::string binding_name(InputBinding) const override{return "CONTROL";}
    bool save_input(const InputProfile&,std::string&) override{return true;}
    bool save_preferences(const NativeSettings& value,std::string&) override{last=value;++settings;return true;}
    bool game_saves_available() const override{return true;}
    bool autosave_available() const override{return true;}
    bool save_game(unsigned slot,std::string& error) override {require(slot==0,"autosave used manual slot");++autosaves;if(failed)error="CARD FULL";return !failed;}
    void request_quit() override{}
};
struct FixedMazeHost final : NativeMenuHost {
    bool enabled=false;NativeSettings saved;
    bool keyboard_available() const override{return true;}
    std::string binding_name(InputBinding) const override{return "CONTROL";}
    bool save_input(const InputProfile&,std::string&) override{return true;}
    bool save_preferences(const NativeSettings& settings,std::string&) override{saved=settings;return true;}
    bool maze_3d_available() const override{return true;}
    bool set_maze_3d(bool value,std::string&) override{enabled=value;return true;}
    void request_quit() override{}
};
void fixed_maze_quality(){
    FixedMazeHost host;NativeInputMenu menu(host,defaults());NativeSettings settings;
    settings.input=defaults();settings.maze_3d=true;settings.maze_resolution=MazeRenderResolution::High720;
    require(menu.restore_preferences(settings) && host.enabled && menu.view().maze_3d_enabled() &&
        menu.view().maze_render_resolution()==MazeRenderResolution::Standard480,"Fixed-resolution host misreported saved quality");
    PhysicalInput input;menu.sample(input,0);input.keys[18]=true;menu.sample(input,0);input={};menu.sample(input,0);
    const auto press=[&](unsigned key){menu.sample(input,key);menu.sample(input,0);};
    press(NavDown);press(NavDown);press(NavDown);press(NavAccept);
    require(menu.view().rows().size()==4 && menu.view().rows()[2].enabled && !menu.view().rows()[3].enabled,
        "Fixed-resolution GPU host exposed an unsupported quality selector");
    press(NavDown);press(NavDown);press(NavAccept);
    require(!host.enabled && !menu.view().maze_3d_enabled() && !host.saved.maze_3d &&
        host.saved.maze_resolution==MazeRenderResolution::Standard480,"Native GPU toggle/persistence differs from effective quality");
}
struct VitaHost final : NativeMenuHost {
    AspectRatio aspect=AspectRatio::Native;
    AudioChannels channels=AudioChannels::Mono;
    MazeRenderResolution resolution=MazeRenderResolution::Standard480;
    unsigned aspect_ratio_count() const override{return vita_capabilities().aspects;}
    unsigned audio_channel_modes() const override{return vita_capabilities().audio_layouts;}
    unsigned maze_resolution_modes() const override{return vita_capabilities().maze_resolutions;}
    bool aspect_available() const override{return true;}
    bool screen_fill_available() const override{return true;}
    bool set_screen_fill(bool,std::string&) override{return true;}
    bool audio_channels_available() const override{return true;}
    bool maze_resolution_available() const override{return vita_capabilities().maze_3d;}
    bool maze_3d_available() const override{return vita_capabilities().maze_3d;}
    bool set_aspect(AspectRatio value,std::string&) override{aspect=value;return true;}
    bool set_audio_channels(AudioChannels value,std::string&) override{channels=value;return true;}
    void set_maze_resolution(MazeRenderResolution value) override{resolution=value;}
    MazeRenderResolution maze_resolution_value() const override{return resolution;}
    bool set_maze_3d(bool,std::string&) override{return true;}
    bool keyboard_available() const override{return false;}
    std::string binding_name(InputBinding) const override{return "CONTROL";}
    bool save_input(const InputProfile&,std::string&) override{return true;}
    void request_quit() override{}
};
void vita_settings(){
    VitaHost host;NativeInputMenu menu(host,defaults());NativeSettings settings;settings.input=defaults();
    settings.aspect=AspectRatio::Wide21x9;settings.audio_channels=AudioChannels::Surround71;
    settings.maze_resolution=MazeRenderResolution::High720;
    settings.maze_3d=true;
    require(menu.restore_preferences(settings) && host.aspect==AspectRatio::Native && host.channels==AudioChannels::Mono &&
        host.resolution==MazeRenderResolution::Standard480 && !menu.view().maze_3d_enabled(),"Vita accepted unsupported desktop settings");
    PhysicalInput input;menu.sample(input,0);input.keys[18]=true;menu.sample(input,0);input={};menu.sample(input,0);
    const auto press=[&](unsigned key){menu.sample(input,key);menu.sample(input,0);};
    // Display page: window and refresh entries remain unavailable; aspect cycles only Native/16:9.
    press(NavDown);press(NavDown);press(NavAccept);
    require(!menu.view().rows()[0].enabled && !menu.view().rows()[1].enabled,"Vita exposed window/refresh controls");
    press(NavDown);press(NavDown);
    for(unsigned i=0;i<4;++i){press(NavAccept);require(static_cast<unsigned>(host.aspect)==(i+1)%2,"Vita aspect cycle differs from Native/16:9");}
    press(NavBack);for(unsigned i=0;i<3;++i)press(NavDown);press(NavAccept);press(NavDown);press(NavDown);press(NavDown);
    require(!menu.view().rows()[2].enabled && !menu.view().rows()[3].enabled,"Vita exposed disabled 3D maze options");
    press(NavAccept);require(host.resolution==MazeRenderResolution::Standard480,"Disabled Vita maze quality changed");
    press(NavBack);for(unsigned i=0;i<5;++i)press(NavDown);press(NavAccept);
    for(unsigned i=0;i<4;++i){press(NavAccept);require(static_cast<unsigned>(host.channels)==(i+1)%2,"Vita audio cycle differs from Mono/Stereo");}
}
void checks() {
    {
        Host host;host.shader_service=true;NativeInputMenu menu(host,defaults());NativeSettings settings;settings.input=defaults();settings.shaders={"a.glsl","b.glslp"};
        require(menu.restore_preferences(settings) && host.shaders==settings.shaders,"Shader preference did not restore");
        PhysicalInput input;menu.sample(input,0);input.keys[18]=true;menu.sample(input,0);input={};menu.sample(input,0);
        const auto press=[&](unsigned key){menu.sample(input,key);menu.sample(input,0);};
        for(unsigned i=0;i<3;++i)press(NavDown);press(NavAccept);press(NavDown);press(NavAccept);
        require(menu.view().rows().size()==4,"Shader chain menu not connected");
        press(NavDown);press(NavDown);press(NavAccept);press(NavDown);press(NavAccept);
        require(host.shaders==std::vector<std::string>{"b.glslp","a.glsl"} && host.last.shaders==host.shaders,"Shader reorder did not apply/persist");
        press(NavDown);press(NavDown);press(NavAccept);press(NavDown);press(NavDown);press(NavAccept);
        require(host.shaders==std::vector<std::string>{"a.glsl"} && host.last.shaders==host.shaders,"Shader remove did not apply/persist");
        press(NavDown);press(NavAccept);require(host.shaders.empty() && host.last.shaders.empty(),"Shader clear did not persist");
        press(NavUp);press(NavAccept);press(NavAccept);require(host.shaders==std::vector<std::string>{"a.glsl"},"Shader add did not apply");
        const auto writes=host.settings;host.shader_failure=true;press(NavAccept);press(NavDown);press(NavAccept);
        require(host.shaders==std::vector<std::string>{"a.glsl"} && host.settings==writes && menu.view().message().find("COMPILE FAILED")!=std::string::npos,"Rejected shader changed the active/persisted chain");
        Host reduced;NativeInputMenu limited(reduced,defaults());require(limited.restore_preferences(settings) && reduced.shaders.empty(),"Reduced host retained unsupported shader chain");
    }
    {
        Host host;host.fm_service=true;NativeInputMenu menu(host,defaults());NativeSettings settings;settings.input=defaults();settings.audio_rendering=AudioRendering::Ym2612;
        require(menu.restore_preferences(settings) && host.rendering==AudioRendering::Ym2612 && menu.view().audio_rendering()==AudioRendering::Ym2612,"FM preference did not restore");
        PhysicalInput input;menu.sample(input,0);input.keys[18]=true;menu.sample(input,0);input={};menu.sample(input,0);
        const auto press=[&](unsigned key){menu.sample(input,key);menu.sample(input,0);};
        for(unsigned i=0;i<5;++i)press(NavDown);press(NavAccept);press(NavDown);
        require(menu.view().rows()[1].enabled && menu.view().rows()[1].value=="YM2612","FM menu unavailable");
        press(NavAccept);require(host.rendering==AudioRendering::Opl3 && host.last.audio_rendering==AudioRendering::Opl3,"FM menu did not apply/persist");
        host.fm_failure=true;press(NavAccept);require(menu.view().audio_rendering()==AudioRendering::Opl3 && host.last.audio_rendering==AudioRendering::Opl3,"Failed FM change was persisted");
        Host reduced;NativeInputMenu limited(reduced,defaults());require(limited.restore_preferences(settings) && limited.view().audio_rendering()==AudioRendering::Nes,"Reduced host retained unsupported FM preference");
    }
    {
        Host host;host.aspect_service=true;NativeInputMenu menu(host,defaults());NativeSettings settings;settings.input=defaults();settings.aspect=AspectRatio::Wide16x9;
        require(menu.restore_preferences(settings) && host.aspect==AspectRatio::Wide16x9,"Aspect not restored to host");
        PhysicalInput input;menu.sample(input,0);input.keys[18]=true;menu.sample(input,0);input={};menu.sample(input,0);
        const auto press=[&](unsigned key){menu.sample(input,key);menu.sample(input,0);};
        press(NavDown);press(NavDown);press(NavAccept);press(NavDown);press(NavDown);
        require(menu.view().rows()[2].enabled && menu.view().rows()[2].value=="16:9","Aspect row unavailable or wrong");
        press(NavAccept);require(host.aspect==AspectRatio::Wide21x9 && host.last.aspect==AspectRatio::Wide21x9,"Aspect menu did not apply/persist");
        host.aspect_failure=true;press(NavAccept);require(host.aspect==AspectRatio::Wide21x9 && menu.view().rows()[2].value=="21:9" && host.last.aspect==AspectRatio::Wide21x9,"Rejected aspect changed active preference");
    }
    for(unsigned flags=0;flags<8;++flags) {
        const bool connected=flags&1,open=flags&2,failed=flags&4;
        const auto view=console_view(connected,open,failed);
        require(view==(!connected ? ConsoleView::Disconnected : open ? ConsoleView::Menu : failed ? ConsoleView::Stopped : ConsoleView::Game),
            "console error hides recovery menu");
    }
    NativeSettings settings{defaults(),AutosaveMode::StageClear};std::string error;
    std::stringstream encoded;require(write_native_settings(encoded,"SDL2",settings),"settings encoding failed");
    const auto text=encoded.str();NativeSettings restored;
    for(auto aspect:{AspectRatio::Native,AspectRatio::Wide16x9,AspectRatio::Wide21x9}){
        auto policy=settings;policy.aspect=aspect;std::stringstream file;
        require(write_native_settings(file,"SDL2",policy) && read_native_settings(file,"SDL2",restored,error) && restored.aspect==aspect,"Aspect preference roundtrip failed");
    }
    auto invalid_aspect=settings;invalid_aspect.aspect=static_cast<AspectRatio>(3);std::stringstream invalid_aspect_file;
    require(!write_native_settings(invalid_aspect_file,"SDL2",invalid_aspect),"Invalid aspect was encoded");
    auto fill=settings;fill.screen_fill=false;std::stringstream fill_file;
    require(write_native_settings(fill_file,"SDL2",fill) && read_native_settings(fill_file,"SDL2",restored,error) &&
        !restored.screen_fill,"Fill Screen Off preference did not roundtrip");
    auto refresh=settings;refresh.framerate=FrameRate::MatchRefresh;std::stringstream refresh_file;
    require(write_native_settings(refresh_file,"SDL2",refresh) && read_native_settings(refresh_file,"SDL2",restored,error) &&
        restored.framerate==FrameRate::MatchRefresh,"Refresh preference roundtrip failed");
    for(auto mode:{DisplayMode::Windowed,DisplayMode::Borderless,DisplayMode::Fullscreen}){
        auto policy=settings;policy.window_mode=mode;std::stringstream file;
        require(write_native_settings(file,"SDL2",policy) && read_native_settings(file,"SDL2",restored,error) &&
            restored.window_mode==mode,"Window preference roundtrip failed");
    }
    for(unsigned resolution=0;resolution<4;++resolution){
        auto policy=settings;policy.maze_3d=true;policy.maze_resolution=static_cast<MazeRenderResolution>(resolution);
        std::stringstream file;require(write_native_settings(file,"SDL2",policy) && read_native_settings(file,"SDL2",restored,error) &&
            restored.maze_3d && restored.maze_resolution==policy.maze_resolution,"Maze render preference roundtrip failed");
    }
    for(auto rendering:{AudioRendering::Nes,AudioRendering::Ym2612,AudioRendering::Opl3}){
        auto policy=settings;policy.audio_rendering=rendering;std::stringstream file;
        require(write_native_settings(file,"SDL2",policy) && read_native_settings(file,"SDL2",restored,error) && restored.audio_rendering==rendering,"FM preference roundtrip failed");
    }
    {
        auto policy=settings;policy.shaders={"a.glsl","subdir/soft light.glslp","quoted\\path.glsl"};std::stringstream file;
        require(write_native_settings(file,"SDL2",policy) && read_native_settings(file,"SDL2",restored,error) && restored.shaders==policy.shaders,"Quoted shader selection roundtrip failed");
        policy.shaders=std::vector<std::string>(17,"a.glsl");std::stringstream invalid;require(!write_native_settings(invalid,"SDL2",policy),"Unbounded shader chain written");
        policy.shaders={"line\nbreak.glsl"};require(!write_native_settings(invalid,"SDL2",policy),"Control character in shader selection written");
    }
    auto v18=text;v18.replace(v18.find("SETTINGS 19"),11,"SETTINGS 18");v18.erase(v18.find("vsync 0\n"),8);
    std::stringstream old_vsync(v18);require(read_native_settings(old_vsync,"SDL2",restored,error) && !restored.vsync,"V18 default VSync migration differs");
    auto matched=v18;matched.replace(matched.find("framerate 0"),11,"framerate 1");
    std::stringstream old_matched(matched);require(read_native_settings(old_matched,"SDL2",restored,error) && restored.vsync,"V18 Match Refresh lost implicit VSync");
    auto sync=settings;sync.vsync=true;std::stringstream sync_file;
    require(write_native_settings(sync_file,"SDL2",sync) && read_native_settings(sync_file,"SDL2",restored,error) && restored.vsync,"VSync preference roundtrip failed");
    auto bad_sync=text;bad_sync.replace(bad_sync.find("vsync 0"),7,"vsync 2");std::stringstream rejected_sync(bad_sync);
    require(!read_native_settings(rejected_sync,"SDL2",restored,error) && restored.vsync,"Invalid VSync was accepted or changed loaded settings");
    auto v17=v18;v17.replace(v17.find("SETTINGS 18"),11,"SETTINGS 17");v17.erase(v17.find("shader_chain 0\n"),15);
    std::stringstream old_shaders(v17);require(read_native_settings(old_shaders,"SDL2",restored,error) && restored.shaders.empty(),"V17 shader default did not migrate");
    auto v16=v17;v16.replace(v16.find("SETTINGS 17"),11,"SETTINGS 16");v16.erase(v16.find("audio_rendering 0\n"),18);
    std::stringstream old_fm(v16);require(read_native_settings(old_fm,"SDL2",restored,error) && restored.audio_rendering==AudioRendering::Nes,"V16 audio default did not migrate");
    auto v15=v16;v15.replace(v15.find("SETTINGS 16"),11,"SETTINGS 15");v15.erase(v15.find("aspect 0\n"),9);std::stringstream old_aspect(v15);require(read_native_settings(old_aspect,"SDL2",restored,error) && restored.aspect==AspectRatio::Native,"V15 aspect default did not migrate");
    auto v14=v15;v14.replace(v14.find("SETTINGS 15"),11,"SETTINGS 14");
    v14.erase(v14.find("maze_render 0 1\n"),16);std::stringstream old_maze(v14);
    require(read_native_settings(old_maze,"SDL2",restored,error) && !restored.maze_3d && restored.maze_resolution==MazeRenderResolution::Standard480,"V14 maze default did not migrate");
    auto v13=v14;v13.replace(v13.find("SETTINGS 14"),11,"SETTINGS 13");
    v13.erase(v13.find("window_mode 0\n"),14);std::stringstream old_window(v13);
    require(read_native_settings(old_window,"SDL2",restored,error) && restored.window_mode==DisplayMode::Windowed,"V13 window default did not migrate");
    auto v12=v13;v12.replace(v12.find("SETTINGS 13"),11,"SETTINGS 12");
    v12.erase(v12.find("framerate 0\n"),12);std::stringstream old_refresh(v12);
    require(read_native_settings(old_refresh,"SDL2",restored,error) && restored.framerate==FrameRate::Default,"V12 refresh default did not migrate");
    auto v11=v12;v11.replace(v11.find("SETTINGS 12"),11,"SETTINGS 11");
    v11.erase(v11.find("screen_fill 1\n"),std::string("screen_fill 1\n").size());
    std::stringstream old_fill(v11);
    require(read_native_settings(old_fill,"SDL2",restored,error) && restored.screen_fill,"V11 Fill Screen default did not migrate");
    auto v10=v12;v10.replace(v10.find("SETTINGS 12"),11,"SETTINGS 10");
    v10.erase(v10.find("screen_fill 1\n"),std::string("screen_fill 1\n").size());
    v10.erase(v10.find("overworld_map 1\n"),16);std::stringstream legacy_world(v10);
    require(read_native_settings(legacy_world,"SDL2",restored,error) && restored.overworld_map &&
        restored.input.keys==settings.input.keys,"V10 overworld default or bindings did not migrate");
    auto world_policy=settings;world_policy.overworld_map=false;std::stringstream world_settings;
    require(write_native_settings(world_settings,"SDL2",world_policy) && read_native_settings(world_settings,"SDL2",restored,error) &&
        !restored.overworld_map,"Overworld Off preference did not roundtrip");
    for(auto mode:{MazeMapDisplay::Off,MazeMapDisplay::Overlay,MazeMapDisplay::Sidebar}) {
        auto policy=settings;policy.maze_map=mode;std::stringstream stored;
        require(write_native_settings(stored,"SDL2",policy) && read_native_settings(stored,"SDL2",restored,error) &&
            restored.maze_map==mode,"Map display preference roundtrip failed");
    }
    std::stringstream previous_map;previous_map<<"GOLGO_NATIVE_SETTINGS 9 SDL2\nautosave 0\ndecensor 0\ncheats 0 0 0\ndifficulty 1\nvibration 0\naudio_channels 0\nmaze_turn_audio 0\nhealth_bar 0\nremember_maze_walls 1\n";
    write_input_profile(previous_map,"SDL2",settings.input);
    require(read_native_settings(previous_map,"SDL2",restored,error) && restored.maze_map==MazeMapDisplay::Overlay,"V9 map default did not migrate");
    require(read_native_settings(encoded,"SDL2",restored,error) && restored.autosave==AutosaveMode::StageClear &&
        restored.input.keys==settings.input.keys,"settings roundtrip changed state");
    settings.decensor=true;std::stringstream with_content;
    require(write_native_settings(with_content,"SDL2",settings) && read_native_settings(with_content,"SDL2",restored,error) &&
        restored.decensor,"content preference roundtrip failed");
    std::stringstream previous;previous<<"GOLGO_NATIVE_SETTINGS 1 SDL2\nautosave 2\n";
    write_input_profile(previous,"SDL2",settings.input);
    require(read_native_settings(previous,"SDL2",restored,error) && !restored.decensor && restored.autosave==AutosaveMode::StageClear,
        "version-one settings not migrated");
    std::stringstream second;second<<"GOLGO_NATIVE_SETTINGS 2 SDL2\nautosave 2\ndecensor 1\n";
    write_input_profile(second,"SDL2",settings.input);
    require(read_native_settings(second,"SDL2",restored,error) && restored.decensor && restored.cheats.health==CounterCheat::Off,
        "version-two settings not migrated");
    settings.cheats={CounterCheat::Infinite,CounterCheat::NeverZero,true};std::stringstream policy;
    require(write_native_settings(policy,"SDL2",settings) && read_native_settings(policy,"SDL2",restored,error) &&
        restored.cheats.health==CounterCheat::Infinite && restored.cheats.bullets==CounterCheat::NeverZero &&
        restored.cheats.disable_passive_health_loss,"gameplay preferences roundtrip failed");
    settings.difficulty=Difficulty::Hard;std::stringstream fourth;
    require(write_native_settings(fourth,"SDL2",settings) && read_native_settings(fourth,"SDL2",restored,error) &&
        restored.difficulty==Difficulty::Hard,"difficulty preferences roundtrip failed");
    settings.vibration=true;std::stringstream fifth;
    require(write_native_settings(fifth,"SDL2",settings) && read_native_settings(fifth,"SDL2",restored,error) && restored.vibration,
        "vibration preferences roundtrip failed");
    std::stringstream fourth_legacy;fourth_legacy<<"GOLGO_NATIVE_SETTINGS 4 SDL2\nautosave 0\ndecensor 0\ncheats 0 0 0\ndifficulty 2\n";
    settings.audio_channels=AudioChannels::Surround71;std::stringstream sixth;
    settings.maze_turn_audio=true;std::stringstream seventh;
    settings.health_bar=true;std::stringstream eighth;
    settings.remember_maze_walls=false;std::stringstream ninth;
    require(write_native_settings(ninth,"SDL2",settings) && read_native_settings(ninth,"SDL2",restored,error) && !restored.remember_maze_walls,
        "wall memory preference roundtrip failed");
    std::stringstream eighth_legacy;eighth_legacy<<"GOLGO_NATIVE_SETTINGS 8 SDL2\nautosave 0\ndecensor 0\ncheats 0 0 0\ndifficulty 1\nvibration 0\naudio_channels 0\nmaze_turn_audio 0\nhealth_bar 1\n";
    write_input_profile(eighth_legacy,"SDL2",settings.input);
    require(read_native_settings(eighth_legacy,"SDL2",restored,error) && restored.remember_maze_walls && restored.health_bar,
        "version-eight wall memory default was not migrated");
    require(write_native_settings(eighth,"SDL2",settings) && read_native_settings(eighth,"SDL2",restored,error) && restored.health_bar,
        "health bar preference roundtrip failed");
    std::stringstream seventh_legacy;seventh_legacy<<"GOLGO_NATIVE_SETTINGS 7 SDL2\nautosave 0\ndecensor 0\ncheats 0 0 0\ndifficulty 1\nvibration 0\naudio_channels 0\nmaze_turn_audio 1\n";
    write_input_profile(seventh_legacy,"SDL2",settings.input);
    require(read_native_settings(seventh_legacy,"SDL2",restored,error) && !restored.health_bar && restored.maze_turn_audio,
        "version-seven preferences not migrated");
    require(write_native_settings(seventh,"SDL2",settings) && read_native_settings(seventh,"SDL2",restored,error) && restored.maze_turn_audio,
        "maze audio preference roundtrip failed");
    std::stringstream sixth_legacy;sixth_legacy<<"GOLGO_NATIVE_SETTINGS 6 SDL2\nautosave 0\ndecensor 0\ncheats 0 0 0\ndifficulty 1\nvibration 1\naudio_channels 1\n";
    write_input_profile(sixth_legacy,"SDL2",settings.input);
    require(read_native_settings(sixth_legacy,"SDL2",restored,error) && !restored.maze_turn_audio && restored.audio_channels==AudioChannels::Stereo,
        "version-six preferences not migrated");
    require(write_native_settings(sixth,"SDL2",settings) && read_native_settings(sixth,"SDL2",restored,error) &&
        restored.audio_channels==AudioChannels::Surround71,"audio channel preferences roundtrip failed");
    std::stringstream fifth_legacy;fifth_legacy<<"GOLGO_NATIVE_SETTINGS 5 SDL2\nautosave 0\ndecensor 0\ncheats 0 0 0\ndifficulty 1\nvibration 1\n";
    write_input_profile(fifth_legacy,"SDL2",settings.input);
    require(read_native_settings(fifth_legacy,"SDL2",restored,error) && restored.vibration &&
        restored.audio_channels==AudioChannels::Mono,"version-five preferences not migrated");
    write_input_profile(fourth_legacy,"SDL2",settings.input);
    require(read_native_settings(fourth_legacy,"SDL2",restored,error) && !restored.vibration && restored.difficulty==Difficulty::Hard,
        "version-four preferences not migrated");
    std::stringstream third;third<<"GOLGO_NATIVE_SETTINGS 3 SDL2\nautosave 0\ndecensor 0\ncheats 1 2 1\n";
    write_input_profile(third,"SDL2",settings.input);
    require(read_native_settings(third,"SDL2",restored,error) && restored.difficulty==Difficulty::Normal &&
        restored.cheats.bullets==CounterCheat::NeverZero,"version-three settings not migrated");
    std::stringstream legacy;write_input_profile(legacy,"SDL2",settings.input);
    require(read_native_settings(legacy,"SDL2",restored,error) && restored.autosave==AutosaveMode::Off,"legacy profile not migrated with autosave off");
    const auto reject=[&](std::string value,const std::string& platform="SDL2") {
        std::stringstream bad(value);require(!read_native_settings(bad,platform,restored,error) &&
            restored.autosave==AutosaveMode::Off && restored.input.keys==settings.input.keys,"bad settings mutated output");
    };
    reject(text,"DREAMCAST");auto bad=text;bad.replace(bad.find("autosave 2"),10,"autosave 3");reject(bad);
    bad=text;bad.replace(bad.find("screen_fill 1"),13,"screen_fill 2");reject(bad);
    bad=text;bad.replace(bad.find("framerate 0"),11,"framerate 2");reject(bad);
    bad=text;bad.replace(bad.find("window_mode 0"),13,"window_mode 3");reject(bad);
    bad=text;bad.replace(bad.find("maze_render 0 1"),15,"maze_render 2 1");reject(bad);
    bad=text;bad.replace(bad.find("maze_render 0 1"),15,"maze_render 0 4");reject(bad);
    reject(text+"TRAILING\n");reject(text.substr(0,text.size()/2));reject(std::string(8193,'x'));
    bad=text;bad.replace(bad.find("difficulty 1"),12,"difficulty 3");reject(bad);
    bad=text;bad.replace(bad.find("vibration 0"),11,"vibration 2");reject(bad);
    bad=text;bad.replace(bad.find("audio_channels 0"),16,"audio_channels 4");reject(bad);
    bad=text;bad.replace(bad.find("audio_rendering 0"),17,"audio_rendering 3");reject(bad);
    bad=text;bad.replace(bad.find("shader_chain 0"),14,"shader_chain 17");reject(bad);
    bad=text;bad.replace(bad.find("maze_turn_audio 0"),17,"maze_turn_audio 2");reject(bad);
    bad=text;bad.replace(bad.find("health_bar 0"),12,"health_bar 2");reject(bad);
    bad=text;bad.replace(bad.find("remember_maze_walls 1"),21,"remember_maze_walls 2");reject(bad);
    bad=text;bad.replace(bad.find("maze_map 1"),10,"maze_map 3");reject(bad);
    bad=text;bad.replace(bad.find("overworld_map 1"),15,"overworld_map 2");reject(bad);
    bad=text;bad.replace(bad.find("decensor 0"),10,"decensor 2");reject(bad);
    bad=text;bad.replace(bad.find("cheats 0 0 0"),12,"cheats 3 0 0");reject(bad);
    Host host;NativeInputMenu menu(host,defaults());
    require(menu.restore_preferences(settings),"stage-clear settings restore failed");
    NativeFrameResult frame;frame.status=golgo13::decomp::NativeStepStatus::Advanced;
    menu.completed_update(frame);require(host.autosaves==0,"ordinary update saved a stage");
    frame.stage_completed=true;menu.completed_update(frame);require(host.autosaves==1,"stage-clear event did not autosave");
    frame.stage_completed=false;menu.completed_update(frame);require(host.autosaves==1,"stage event repeated");
    PhysicalInput input;menu.sample(input,0);input.keys[18]=true;menu.sample(input,0);input={};menu.sample(input,0);
    require(menu.view().open(),"pause test did not open the menu");
    frame.stage_completed=true;menu.completed_update(frame);require(host.autosaves==1,"paused menu autosaved");
    menu.sample(input,NavAccept);menu.sample(input,0);require(!menu.view().open(),"resume failed");
    frame.status=golgo13::decomp::NativeStepStatus::Unsupported;menu.completed_update(frame);require(host.autosaves==1,"faulted frame autosaved");
    settings.autosave=AutosaveMode::FiveMinutes;require(menu.restore_preferences(settings),"timer settings restore failed");
    frame.status=golgo13::decomp::NativeStepStatus::Advanced;frame.stage_completed=false;host.failed=true;
    for(unsigned i=0;i<18029;++i)menu.completed_update(frame);
    require(host.autosaves==1,"rational timer fired early");menu.completed_update(frame);
    require(host.autosaves==2,"rational timer did not fire at five minutes");
    for(unsigned i=0;i<100;++i)menu.completed_update(frame);
    require(host.autosaves==2 && menu.view().message().find("CARD FULL")!=std::string::npos,"failed autosave retried every update");
    settings.autosave=AutosaveMode::Off;menu.restore_preferences(settings);
    for(unsigned i=0;i<18100;++i)menu.completed_update(frame);require(host.autosaves==2,"disabled autosave wrote data");
}
}
int main(){try{checks();fixed_maze_quality();vita_settings();std::cout<<"Native settings migration, Vita capabilities, fixed GPU quality, stage events, rational autosave timing and failure backoff passed\n";}
catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
