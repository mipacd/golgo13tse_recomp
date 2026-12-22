#include "../src/host/remaster_menu.hpp"
#include "../src/host/stage_progress.hpp"
#include "../src/host/input_feedback.hpp"
#include <array>
#include <cstdlib>
#include <iostream>

using namespace golgo::host;
namespace {
void require(bool condition, const char* why) {
    if (!condition) { std::cerr << why << '\n'; std::exit(1); }
}
struct Services : MenuServices {
    std::array<bool,51> occupied{};
    unsigned saves = 0, loads = 0, saved_slot = 99;
    bool fail_save = false, fail_display = false;
    DisplayMode mode = DisplayMode::Windowed;
    std::string slot_description(unsigned slot) const override { return occupied[slot] ? "SAVED" : "EMPTY"; }
    bool slot_exists(unsigned slot) const override { return occupied.at(slot); }
    bool save(unsigned slot, std::string& error) override {
        ++saves; saved_slot = slot;
        if (fail_save) { error = "DISK FULL"; return false; }
        occupied.at(slot) = true; return true;
    }
    bool load(unsigned slot, std::string& error) override {
        if (!occupied.at(slot)) { error = "EMPTY"; return false; }
        ++loads; return true;
    }
    bool display(DisplayMode next, std::string& error) override {
        if (fail_display) { error = "REJECTED"; return false; }
        mode = next; return true;
    }
    void persist(DisplayMode, AutosaveMode) override {}
    void quit() override {}
    void input_source(InputMode) override {}
    void cheats_changed(const CheatSettings&) override {}
    bool edge_fill = true;
    void screen_fill_changed(bool enabled) override { edge_fill = enabled; }
    AspectRatio aspect = AspectRatio::Native;
    void aspect_changed(AspectRatio value) override { aspect = value; }
    FrameRate framerate=FrameRate::Default;
    void framerate_changed(FrameRate value) override { framerate=value; }
    AudioChannels audio_channels=AudioChannels::Mono;
    void audio_channels_changed(AudioChannels value) override { audio_channels=value; }
    AudioRendering renderer=AudioRendering::Nes;
    void audio_rendering_changed(AudioRendering value) override {renderer=value;}
    std::string mapping_label(unsigned,bool) const override { return "TEST"; }
    void begin_mapping(unsigned,bool) override {}
    void cancel_mapping() override {}
    void reset_mappings() override {}
    MazeMapDisplay maze_map_mode=MazeMapDisplay::Overlay;
    void maze_map_changed(MazeMapDisplay mode) override {maze_map_mode=mode;}
    bool remember_walls=true;
    void remember_maze_walls_changed(bool value) override {remember_walls=value;}
    bool vibration=false,rumble_present=true;
    void vibration_changed(bool enabled) override { vibration=enabled; }
    bool vibration_available() const override {return rumble_present;}
    bool decensor=false,fail_decensor=false,patch_present=true;
    bool decensor_available() const override {return patch_present;}
    std::vector<std::string> shader_paths;
    std::vector<std::string> shader_files() const override { return {"scanlines.glslp"}; }
    std::vector<std::string> shader_chain() const override { return shader_paths; }
    bool shader_add(const std::string& path,std::string&) override { shader_paths.push_back(path); return true; }
    bool shader_edit(unsigned index,int action,std::string&) override {
        if (action==0) std::swap(shader_paths[index],shader_paths[index-1]);
        if (action==1) std::swap(shader_paths[index],shader_paths[index+1]);
        if (action==2) shader_paths.erase(shader_paths.begin()+index);
        return true;
    }
    void shaders_clear() override { shader_paths.clear(); }
    bool decensor_changed(bool enabled,std::string& error) override {
        if (fail_decensor) { error="WRONG BASE ROM"; return false; }
        decensor=enabled; return true;
    }
    unsigned starts = 0, started_act = 99;
    bool fail_start = false;
    bool start_act(unsigned index, std::string& error) override {
        if (fail_start) { error = "RESTART REJECTED"; return false; }
        ++starts; started_act = index; return true;
    }
};
}
int main() {
    {
        Services services;RemasterMenu menu(services);menu.input(MenuInput::Toggle);
        for(unsigned i=0;i<8;++i)menu.input(MenuInput::Down);
        menu.input(MenuInput::Accept);
        for(unsigned i=0;i<6;++i)menu.input(MenuInput::Down);
        menu.input(MenuInput::Accept);menu.input(MenuInput::Back);
        require(menu.selected()==6 && menu.selected()<menu.rows().size(),"maze mode back selected a nonexistent gameplay row");
    }
    {
        Services services;RemasterMenu menu(services);menu.input(MenuInput::Toggle);
        for (unsigned i=0;i<8;++i) menu.input(MenuInput::Down);
        menu.input(MenuInput::Accept);menu.input(MenuInput::Down);
        require(menu.rows()[1].enabled,"maze map is active");
        menu.input(MenuInput::Right);require(services.maze_map_mode==MazeMapDisplay::Sidebar,"maze map sidebar selectable");
        menu.input(MenuInput::Right);require(services.maze_map_mode==MazeMapDisplay::Off,"maze map can be disabled");
        menu.input(MenuInput::Left);require(services.maze_map_mode==MazeMapDisplay::Sidebar,"maze map reverse cycling");
        menu.input(MenuInput::Down);menu.input(MenuInput::Down);
        require(menu.rows()[3].enabled && menu.rows()[3].label=="REMEMBER DESTROYED MAZE WALLS","wall memory replaces planned softlock setting");
        menu.input(MenuInput::Right);require(!services.remember_walls,"wall memory Off");
        menu.input(MenuInput::Left);require(services.remember_walls,"wall memory On");
    }
    {
        Services shaders; RemasterMenu menu(shaders); menu.input(MenuInput::Toggle);
        for (unsigned i=0;i<3;++i) menu.input(MenuInput::Down);
        menu.input(MenuInput::Accept);
        require(menu.rows().size()==4 && menu.rows()[1].label=="SHADERS","three filter options merge into shader chain");
        menu.input(MenuInput::Down); menu.input(MenuInput::Accept); menu.input(MenuInput::Accept); menu.input(MenuInput::Accept);
        require(shaders.shader_paths.size()==1,"shader browser appends a preset");
        menu.input(MenuInput::Accept); menu.input(MenuInput::Accept); require(shaders.shader_paths.size()==2,"multiple shaders supported");
        menu.input(MenuInput::Down); menu.input(MenuInput::Down); menu.input(MenuInput::Accept);
        menu.input(MenuInput::Down); menu.input(MenuInput::Down); menu.input(MenuInput::Accept);
        require(shaders.shader_paths.size()==1,"shader entry removes selected item");
        menu.input(MenuInput::Down); menu.input(MenuInput::Accept); require(shaders.shader_paths.empty(),"clear turns shaders off");
    }
    {
        Services content; RemasterMenu menu(content); menu.input(MenuInput::Toggle);
        for (unsigned i=0;i<8;++i) menu.input(MenuInput::Down);
        menu.input(MenuInput::Accept);
        for (unsigned i=0;i<4;++i) menu.input(MenuInput::Down);
        require(menu.rows()[4].enabled && menu.rows()[4].value=="OFF","decensor defaults off and is active");
        menu.input(MenuInput::Accept); require(content.decensor && menu.rows()[4].value=="ON","decensor applies on accept");
        menu.input(MenuInput::Left); require(!content.decensor,"decensor reversible");
        content.fail_decensor=true; menu.input(MenuInput::Right);
        require(!content.decensor && menu.rows()[4].value=="OFF" && menu.message().find("WRONG BASE ROM")!=std::string::npos,"failed content change retains setting");
        content.patch_present=false;require(!menu.rows()[4].enabled,"missing decensor.ips must disable setting");
    }
    {
        AutofireButton fire;
        for (unsigned i=0;i<18;++i) require(fire.apply(1,true,false)==(1 | (i%6<3 ? 0x80 : 0)),"autofire pulses A on game ticks");
        require(fire.apply(0,false,false)==0 && fire.apply(0,true,false)==0x80,"autofire resets on release");
        require(fire.apply(0,true,true)==0 && fire.apply(0,true,false)==0x80,"blocked input resets autofire");
        require(fire.apply(0x80,true,false)==0x80,"ordinary A remains held independently");
        const auto shot=feedback_pulse(FeedbackEvent::Projectile),damage=feedback_pulse(FeedbackEvent::Damage),fall=feedback_pulse(FeedbackEvent::TrapFall);
        require(shot.low<damage.low && damage.low<fall.low,"feedback intensities are ordered");
        Services input; RemasterMenu menu(input);
        menu.input(MenuInput::Toggle);
        for (unsigned i=0;i<4;++i) menu.input(MenuInput::Down);
        menu.input(MenuInput::Accept);
        require(menu.rows().size()==3 && menu.rows()[1].enabled && menu.rows()[2].enabled,"mapping and vibration replace separate autofire row");
        menu.input(MenuInput::Down); menu.input(MenuInput::Accept); menu.input(MenuInput::Accept);
        require(menu.rows().size()==11,"eight NES actions plus menu, optional autofire and overworld map");
        menu.input(MenuInput::Accept); require(menu.capturing_mapping(),"mapping capture begins");
        menu.input(MenuInput::Down); require(menu.selected()==0,"capture consumes navigation");
        menu.input(MenuInput::Back); require(!menu.capturing_mapping(),"capture can cancel");
        menu.input(MenuInput::Accept); menu.mapping_finished("SAVED"); require(!menu.capturing_mapping(),"capture completion");
        menu.input(MenuInput::Back); menu.input(MenuInput::Back); menu.input(MenuInput::Down); menu.input(MenuInput::Accept);
        require(input.vibration,"vibration toggles through service");
        input.rumble_present=false;
        require(!menu.rows()[2].enabled,"unplugging a rumble pack disables vibration live");
        menu.input(MenuInput::Right);
        require(input.vibration,"an unavailable pack must not change the stored vibration preference");
        input.rumble_present=true;
        require(menu.rows()[2].enabled,"connecting a rumble pack enables vibration without restarting");
    }
    {
        Services graphics; RemasterMenu menu(graphics);
        menu.input(MenuInput::Toggle);
        for (unsigned i=0;i<3;++i) menu.input(MenuInput::Down);
        menu.input(MenuInput::Accept);
        require(menu.rows()[0].enabled && menu.rows()[0].value == "ON", "edge fill defaults on");
        menu.input(MenuInput::Left); require(!graphics.edge_fill, "original edge selectable");
        menu.input(MenuInput::Right); require(graphics.edge_fill, "edge fill restorable");
        menu.input(MenuInput::Accept); require(!graphics.edge_fill, "accept toggles edge fill");
        require(menu.rows()[0].label == "FILL SCREEN", "both edges share one setting");
        menu.input(MenuInput::Back);
        for (unsigned i=0;i<2;++i) menu.input(MenuInput::Down);
        menu.input(MenuInput::Accept);
        menu.input(MenuInput::Down); menu.input(MenuInput::Down);
        require(menu.rows()[2].enabled, "aspect ratio is implemented");
        menu.input(MenuInput::Right); require(graphics.aspect == AspectRatio::Wide16x9, "16:9 selectable");
        menu.input(MenuInput::Accept); require(graphics.aspect == AspectRatio::Wide21x9, "21:9 selectable");
        menu.input(MenuInput::Left); require(graphics.aspect == AspectRatio::Wide16x9, "aspect cycles backward");
        require(screen_layout(AspectRatio::Wide21x9,true,0).native_x == 0, "left start anchors native viewport left");
        require(screen_layout(AspectRatio::Wide21x9,true,200).native_x == 152, "scrolling viewport eventually centered");
        require(screen_layout(AspectRatio::Wide16x9,false,0).native_x == 85, "native modes centered");
    }
    Services s; RemasterMenu m(s);
    auto nav = [&](MenuInput i, unsigned count = 1) { while (count--) m.input(i); };
    nav(MenuInput::Toggle); nav(MenuInput::Down); nav(MenuInput::Accept);
    nav(MenuInput::Accept);
    require(m.rows().size() == 50, "manual save slots must be exactly 50");
    nav(MenuInput::Down,49); nav(MenuInput::Accept);
    require(s.occupied[50] && m.manual_slot() == 50, "slot 50 must be writable");
    nav(MenuInput::Accept);
    require(m.title() == "OVERWRITE SAVE?" && s.saves == 1, "overwrite requires confirmation");
    nav(MenuInput::Accept);
    require(s.saves == 1, "cancel is the safe default");
    nav(MenuInput::Back); nav(MenuInput::Down); nav(MenuInput::Accept);
    require(m.rows().size() == 51 && !m.rows()[0].enabled, "empty autosave cannot load");
    nav(MenuInput::Accept); require(s.loads == 0, "empty loads must not call backend");
    nav(MenuInput::Down,50); nav(MenuInput::Accept); nav(MenuInput::Down); nav(MenuInput::Accept);
    require(s.loads == 1, "occupied slot 50 should load after confirmation");
    nav(MenuInput::Back); nav(MenuInput::Back); nav(MenuInput::Down,2); nav(MenuInput::Accept);
    nav(MenuInput::Right); require(s.mode == DisplayMode::Borderless, "display forward");
    nav(MenuInput::Left); require(s.mode == DisplayMode::Windowed, "display backward");
    s.fail_display = true; nav(MenuInput::Left); s.fail_display = false;
    require(s.mode == DisplayMode::Windowed, "failed display changes must not change selected mode");
    nav(MenuInput::Right); require(s.mode == DisplayMode::Borderless, "failure must not shift next display mode");
    nav(MenuInput::Down); require(m.rows()[1].enabled,"framerate option must be implemented");
    nav(MenuInput::Right); require(s.framerate==FrameRate::MatchRefresh,"match refresh toggle");
    nav(MenuInput::Left); require(s.framerate==FrameRate::Default,"default framerate toggle");
    nav(MenuInput::Toggle);
    m.restore_settings(DisplayMode::Borderless, AutosaveMode::FiveMinutes);
    m.tick(299999); require(!s.occupied[0], "autosave must wait five active minutes");
    m.tick(1); require(s.occupied[0] && s.saved_slot == 0, "autosave uses reserved slot");
    const auto saves = s.saves;
    nav(MenuInput::Toggle); m.tick(300000); require(s.saves == saves, "menu pauses autosave clock");
    nav(MenuInput::Toggle); s.fail_save = true; m.tick(300000); m.tick(1);
    require(s.saves == saves + 1 && m.message().find("DISK FULL") != std::string::npos,
            "failed autosave reports error without retrying each frame");
    s.fail_save = false;
    m.restore_settings(DisplayMode::Borderless, AutosaveMode::StageClear);
    const auto stage_saves = s.saves;
    m.tick(300000); require(s.saves == stage_saves, "stage autosave is not time based");
    m.stage_cleared(); require(s.saves == stage_saves + 1 && s.saved_slot == 0, "stage completion uses reserved slot");
    m.restore_settings(DisplayMode::Borderless, AutosaveMode::Off);
    m.stage_cleared(); require(s.saves == stage_saves + 1, "off disables stage autosave");
    StageProgress before, after;
    before.phase = 7; before.scene_step = 8; before.scene_flags = 0x80;
    after.phase = 7; after.scene_step = 8;
    after.variant = 1; after.player_tile = 0xA1; after.player_x = 0x10;
    require(completed_stage(before, after), "flagged scene completion");
    for (unsigned variant = 0; variant < 256; ++variant) {
        before.variant = static_cast<std::uint8_t>(variant);
        after.variant = static_cast<std::uint8_t>(variant + 1);
        require(completed_stage(before, after), "variant byte must retain wrapping semantics");
    }
    before.phase = 0; require(!completed_stage(before, after), "setup is not stage clear");
    before.phase = 7; before.scene_flags = 0;
    require(!completed_stage(before, after), "unflagged scene is not stage clear");
    before.scene_flags = 0x80; before.program_bank = 3;
    require(!completed_stage(before, after), "banked encounter is not fixed scene completion");
    before.program_bank = 0; after.phase = 0;
    require(!completed_stage(before, after), "retry/setup redirection is not stage completion");
    for (unsigned act = 0; act < acts.size(); ++act) {
        ActLaunchRequest request, restored;
        require(!request.pending(), "launch defaults to idle");
        require(request.request(act) && request.pending() == act, "typed launch request");
        require(restored.restore(request.serialized()) && restored.pending() == act, "launch serialization round trip");
        require(!restored.request(13) && restored.pending() == act, "invalid act leaves request unchanged");
        request.prepare_scene();
        require(restored.restore(request.serialized()) && restored.pending() == act && restored.preparing_scene(),
                "scene preparation request round trip");
        for (unsigned invalid = 27; invalid < 256; ++invalid)
            require(!restored.restore(static_cast<std::uint8_t>(invalid)) && restored.pending() == act,
                    "invalid serialized requests leave state unchanged");
        require(restored.restore(0) && !restored.pending(), "empty record clears launch request");
        Services target; RemasterMenu select(target);
        select.input(MenuInput::Toggle);
        for (unsigned n = 0; n < 6; ++n) select.input(MenuInput::Down);
        select.input(MenuInput::Accept);
        require(select.rows().size() == 13, "all thirteen acts must be present");
        for (unsigned n = 0; n < act; ++n) select.input(MenuInput::Down);
        require(select.rows()[act].enabled && select.rows()[act].value == acts[act].title, "act title and availability");
        select.input(MenuInput::Accept);
        require(target.starts == 0 && select.selected() == 0, "stage selection needs safe confirmation");
        select.input(MenuInput::Accept);
        require(target.starts == 0 && select.selected() == act, "cancel preserves current game and selection");
        select.input(MenuInput::Accept); select.input(MenuInput::Down);
        target.fail_start = true; select.input(MenuInput::Accept);
        require(select.open() && target.starts == 0 && select.message().find("RESTART REJECTED") != std::string::npos,
                "failed start retains menu and reports failure");
        target.fail_start = false; select.input(MenuInput::Accept);
        require(!select.open() && target.starts == 1 && target.started_act == act, "confirmed act resumes new run");
    }
    Services audio_target; RemasterMenu audio_menu(audio_target); audio_menu.input(MenuInput::Toggle);
    for (int i=0;i<5;++i) audio_menu.input(MenuInput::Down);
    audio_menu.input(MenuInput::Accept);
    require(audio_menu.rows().size()==3 && audio_menu.rows()[2].label=="FIX MAZE TURN AUDIO","removed remixed music setting");
    require(audio_menu.rows()[0].enabled && audio_menu.rows()[0].value=="MONO","audio channels must be available with the original default");
    audio_menu.input(MenuInput::Right); require(audio_target.audio_channels==AudioChannels::Stereo,"Right selects stereo");
    audio_menu.input(MenuInput::Accept); require(audio_target.audio_channels==AudioChannels::Surround51,"Accept selects 5.1");
    audio_menu.input(MenuInput::Right); require(audio_target.audio_channels==AudioChannels::Surround71,"Right selects 7.1");
    audio_menu.input(MenuInput::Right); require(audio_target.audio_channels==AudioChannels::Mono,"audio selection wraps to mono");
    audio_menu.input(MenuInput::Left); require(audio_target.audio_channels==AudioChannels::Surround71,"Left cycles audio backwards");
    audio_menu.input(MenuInput::Down);require(audio_menu.rows()[1].enabled,"audio renderer unavailable");
    audio_menu.input(MenuInput::Right);require(audio_target.renderer==AudioRendering::Ym2612,"YM2612 selection");
    audio_menu.input(MenuInput::Right);require(audio_target.renderer==AudioRendering::Opl3,"OPL3 selection");
    audio_menu.input(MenuInput::Right);require(audio_target.renderer==AudioRendering::Nes,"NES renderer wrap");
    audio_menu.input(MenuInput::Left);require(audio_target.renderer==AudioRendering::Opl3,"reverse renderer selection");
    std::cout << "Remaster menu: slots, confirmations, errors, display rollback, autosaves, acts, channels and FM renderers passed\n";
}
