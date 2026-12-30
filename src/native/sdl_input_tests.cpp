#define SDL_MAIN_HANDLED
#include "sdl_presenter.hpp"
#include "settings_profile.hpp"
#include "input_profile.hpp"
#include "sdl_input_defaults.hpp"
#include "capture_fixture.hpp"
#include <SDL.h>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <SDL_syswm.h>
#endif
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>

using namespace golgo13::native;
namespace {
void require(bool b,const char* why){if(!b)throw std::runtime_error(std::string(why)+": "+SDL_GetError());}
void vita_defaults(){
    const auto defaults=sdl_input_defaults(true);
    require(defaults.controller[0]==InputBinding{BindingKind::Button,SDL_CONTROLLER_BUTTON_A} &&
        defaults.controller[1]==InputBinding{BindingKind::Button,SDL_CONTROLLER_BUTTON_B},"Vita NES defaults are not Cross/Circle");
    auto old=sdl_input_defaults(false);migrate_vita_input(old);
    require(old.devices==InputDevices::Controller && old.controller[1]==defaults.controller[1] && old.controller[8]==defaults.controller[8],"Vita legacy Square/Guide defaults did not migrate");
    old.controller[1]={BindingKind::Button,SDL_CONTROLLER_BUTTON_RIGHTSHOULDER};migrate_vita_input(old);
    require(old.controller[1].code==SDL_CONTROLLER_BUTTON_RIGHTSHOULDER,"Vita migration replaced a custom B binding");
    require(sdl_input_defaults(false).controller[1].code==SDL_CONTROLLER_BUTTON_X,"Vita defaults changed desktop controls");
}
std::vector<std::uint8_t> load(const std::string& name) {
    std::ifstream s(name,std::ios::binary);require(bool(s),"Missing test assets");
    return {std::istreambuf_iterator<char>(s),std::istreambuf_iterator<char>()};
}
#if SDL_VERSION_ATLEAST(2,24,0)
struct Pad {
    int index=-1;SDL_Joystick* joystick=nullptr;
    std::vector<std::array<Uint16,2>> rumble;
    static int on_rumble(void* context,Uint16 low,Uint16 high) {
        static_cast<Pad*>(context)->rumble.push_back({low,high});return 0;
    }
    explicit Pad(bool supports_rumble=true) {
        SDL_VirtualJoystickDesc description{};description.version=SDL_VIRTUAL_JOYSTICK_DESC_VERSION;
        description.type=SDL_JOYSTICK_TYPE_GAMECONTROLLER;
        description.naxes=SDL_CONTROLLER_AXIS_MAX;description.nbuttons=SDL_CONTROLLER_BUTTON_MAX;
        description.vendor_id=0x13;description.product_id=0x13;description.name="Golgo native test controller";
        description.button_mask=(1u<<SDL_CONTROLLER_BUTTON_MAX)-1;description.axis_mask=(1u<<SDL_CONTROLLER_AXIS_MAX)-1;
        description.userdata=this;description.Rumble=supports_rumble ? on_rumble : nullptr;
        index=SDL_JoystickAttachVirtualEx(&description);require(index>=0,"Cannot attach virtual controller");
        joystick=SDL_JoystickOpen(index);require(joystick && SDL_IsGameController(index),"Virtual pad is not a game controller");
        SDL_JoystickSetVirtualAxis(joystick,SDL_CONTROLLER_AXIS_TRIGGERLEFT,-32768);
        SDL_JoystickSetVirtualAxis(joystick,SDL_CONTROLLER_AXIS_TRIGGERRIGHT,-32768);
    }
    void button(SDL_GameControllerButton button,bool held) {require(SDL_JoystickSetVirtualButton(joystick,button,held)==0,"Virtual button failed");SDL_JoystickUpdate();}
    void detach(){if(joystick){SDL_JoystickClose(joystick);joystick=nullptr;}if(index>=0){SDL_JoystickDetachVirtual(index);index=-1;}}
    ~Pad(){detach();}
};
void hints() {
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS,"1");
    // Limit this process to its virtual device without touching real devices.
    SDL_SetHint(SDL_HINT_GAMECONTROLLER_IGNORE_DEVICES_EXCEPT,"0x0013/0x0013");
}
#ifdef _WIN32
void escape_checks(const std::filesystem::path& output,const std::string& assets) {
    std::filesystem::create_directories(output);
    const auto config=output/"windows-escape.cfg";std::filesystem::remove(config);
    hints();SdlPresenter presenter(true,false,config.string());Pad pad;
    auto image=std::make_shared<const golgo13::decomp::NativeCartridgeImage>(load(assets+"/prg.bin"),load(assets+"/chr.bin"));
    FrameRuntime game(image);game.reset();presenter.attach_game(game);presenter.input();
    SDL_Window* window=nullptr;for(unsigned id=1;id<4096 && !window;++id)window=SDL_GetWindowFromID(id);
    require(window,"Escape test has no SDL window");
    require(std::string(SDL_GetWindowTitle(window))=="Golgo 13: Top Secret Episode","Incorrect game window title");
    SDL_SysWMinfo native{};SDL_VERSION(&native.version);
    require(SDL_GetWindowWMInfo(window,&native),"Escape test has no native window");
    SDL_Event focus{};focus.type=SDL_WINDOWEVENT;focus.window.windowID=SDL_GetWindowID(window);
    focus.window.event=SDL_WINDOWEVENT_FOCUS_GAINED;require(SDL_PushEvent(&focus)==1,"Focus event rejected");presenter.input();
    const auto key=[&](bool held,bool repeat=false){
        const auto scan=MapVirtualKeyW(VK_ESCAPE,MAPVK_VK_TO_VSC);
        const LPARAM flags=1|(LPARAM(scan)<<16)|(held ? (repeat ? LPARAM(1)<<30 : 0) : (LPARAM(3)<<30));
        require(PostMessageW(native.info.win.window,held ? WM_KEYDOWN : WM_KEYUP,VK_ESCAPE,flags),"Escape message rejected");
        const auto input=presenter.input();
        require(bool(SDL_GetKeyboardState(nullptr)[SDL_SCANCODE_ESCAPE])==held,"Windows Escape did not reach SDL keyboard state");
        return input;
    };
    require(key(true).paused,"Escape did not open remaster menu while focused");
    for(unsigned i=0;i<12;++i){
        require(key(true,true).paused,"Held/repeated Escape closed remaster menu");
        presenter.present(game.display(),true);
    }
    require(key(false).paused,"Releasing Escape closed remaster menu");
    require(!key(true).paused,"Fresh Escape did not close remaster menu");
    for(unsigned i=0;i<8;++i)require(!key(true,true).paused,"Held Escape reopened remaster menu");
    require(!key(false).paused,"Escape release reopened remaster menu");
    std::cout<<"Windows message-to-SDL Escape hold, repeat and release checks passed\n";
}
#endif
void checks(const std::filesystem::path& output,const std::string& assets) {
    std::filesystem::create_directories(output);const auto config=output/"virtual-controller.cfg";
    std::filesystem::remove(config);
    auto image=std::make_shared<const golgo13::decomp::NativeCartridgeImage>(load(assets+"/prg.bin"),load(assets+"/chr.bin"));
    {
        hints();SdlPresenter presenter(true,true,config.string());Pad pad;FrameRuntime game(image);game.reset();
        presenter.attach_game(game);
        auto step=[&]() {
            auto input=presenter.input();require(!input.quit,"Unexpected quit");
            input.buttons=presenter.buttons_for_update();
            if(!input.paused){const auto result=game.update(input.buttons);
                require(result.status==golgo13::decomp::NativeStepStatus::Advanced,"Native test game stopped");presenter.completed_update(result);}
            presenter.present(game.display(),input.paused);return input;
        };
        const auto press=[&](SDL_GameControllerButton button){pad.button(button,true);const auto input=step();pad.button(button,false);step();return input;};
        step();const auto before=game.session().execution().completed_interrupts;
        pad.button(SDL_CONTROLLER_BUTTON_GUIDE,true);require(step().paused,"Guide did not open remaster menu");pad.button(SDL_CONTROLLER_BUTTON_GUIDE,false);
        const auto audio=presenter.audio_frames_submitted();
        for(unsigned i=0;i<10;++i)require(step().paused,"Menu did not remain paused");
        require(game.session().execution().completed_interrupts==before && presenter.audio_frames_submitted()==audio,
            "Menu advanced game or resubmitted audio");
        for(unsigned i=0;i<4;++i)press(SDL_CONTROLLER_BUTTON_DPAD_DOWN);press(SDL_CONTROLLER_BUTTON_A);
        press(SDL_CONTROLLER_BUTTON_DPAD_DOWN);press(SDL_CONTROLLER_BUTTON_A);
        press(SDL_CONTROLLER_BUTTON_DPAD_DOWN);press(SDL_CONTROLLER_BUTTON_A);
        press(SDL_CONTROLLER_BUTTON_A); // Capture NES A; release step arms capture.
        press(SDL_CONTROLLER_BUTTON_Y);
        for(unsigned i=0;i<9;++i)press(SDL_CONTROLLER_BUTTON_DPAD_DOWN);
        press(SDL_CONTROLLER_BUTTON_A);press(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER);
        SDL_Window* window=nullptr;for(unsigned id=1;id<128 && !window;++id)window=SDL_GetWindowFromID(id);
        require(window,"Missing hidden SDL window");SDL_SetWindowSize(window,640,480);step();
        presenter.save_frame((output/"mapping-480p.bmp").string());
        for(unsigned i=0;i<4;++i)press(SDL_CONTROLLER_BUTTON_GUIDE);
        require(!step().paused,"Menu did not resume");
        require((press(SDL_CONTROLLER_BUTTON_Y).buttons&1)!=0,"Remapped Y did not produce NES A");
        require((press(SDL_CONTROLLER_BUTTON_A).buttons&1)==0,"Old controller binding still active");
        pad.button(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER,true);
        for(unsigned i=0;i<12;++i)require(step().buttons==(i%6<3 ? 1 : 0),"Optional autofire binding cadence incorrect");
        pad.button(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER,false);step();
        // Open the actual shared Save/Load UI and save the first manual slot.
        press(SDL_CONTROLLER_BUTTON_GUIDE);press(SDL_CONTROLLER_BUTTON_DPAD_DOWN);press(SDL_CONTROLLER_BUTTON_A);
        press(SDL_CONTROLLER_BUTTON_A); // Save slots.
        const auto save_path=output/"native-saves/native-slot-01.g13s";
        std::filesystem::remove(save_path);auto old_backup=save_path;old_backup+=".bak";std::filesystem::remove(old_backup);
        press(SDL_CONTROLLER_BUTTON_A);
        require(std::filesystem::is_regular_file(save_path),"Menu did not write native game save");
        const auto saved_frame=game.session().execution().completed_interrupts;
        press(SDL_CONTROLLER_BUTTON_GUIDE);press(SDL_CONTROLLER_BUTTON_GUIDE);press(SDL_CONTROLLER_BUTTON_GUIDE);
        for(unsigned i=0;i<12;++i)step();
        require(game.session().execution().completed_interrupts>saved_frame,"Game did not resume after save");
        press(SDL_CONTROLLER_BUTTON_GUIDE);press(SDL_CONTROLLER_BUTTON_DPAD_DOWN);press(SDL_CONTROLLER_BUTTON_A);
        press(SDL_CONTROLLER_BUTTON_DPAD_DOWN);press(SDL_CONTROLLER_BUTTON_A); // Load slots (autosave first).
        press(SDL_CONTROLLER_BUTTON_DPAD_DOWN);press(SDL_CONTROLLER_BUTTON_A); // Slot 1 confirmation.
        press(SDL_CONTROLLER_BUTTON_DPAD_DOWN);press(SDL_CONTROLLER_BUTTON_A); // Confirm load.
        require(game.session().execution().completed_interrupts==saved_frame && game.display().pcm().empty(),
            "Menu did not restore native game or clear prior PCM");
        presenter.save_frame((output/"save-load-480p.bmp").string());
        auto invalid=*game.checkpoint();invalid.memory.cpu_ram[0xFB]=7;
        require(game.restore(invalid) && game.update(0).status==golgo13::decomp::NativeStepStatus::Unsupported &&
            !game.can_continue(),"unsupported native route did not stop");
        presenter.game_stopped("UNSUPPORTED TEST ROUTE / LOAD A SAVE");step();
        press(SDL_CONTROLLER_BUTTON_GUIDE);press(SDL_CONTROLLER_BUTTON_GUIDE); // Home; resume is unavailable.
        presenter.save_frame((output/"stopped-480p.bmp").string());
        press(SDL_CONTROLLER_BUTTON_A);require(step().paused,"stopped game could resume without restore");
        press(SDL_CONTROLLER_BUTTON_DPAD_DOWN);press(SDL_CONTROLLER_BUTTON_A); // Save/load.
        press(SDL_CONTROLLER_BUTTON_DPAD_DOWN);press(SDL_CONTROLLER_BUTTON_A); // Load slots.
        press(SDL_CONTROLLER_BUTTON_DPAD_DOWN);press(SDL_CONTROLLER_BUTTON_A); // Slot 1 confirmation.
        press(SDL_CONTROLLER_BUTTON_DPAD_DOWN);press(SDL_CONTROLLER_BUTTON_A);
        require(game.can_continue() && game.session().execution().completed_interrupts==saved_frame,
            "menu load did not recover stopped native game");
        // The real host services write autosave only after five simulated
        // minutes. Advancing unpaced game updates avoids a wall-clock sleep.
        press(SDL_CONTROLLER_BUTTON_GUIDE);press(SDL_CONTROLLER_BUTTON_DPAD_DOWN);press(SDL_CONTROLLER_BUTTON_DPAD_DOWN);
        press(SDL_CONTROLLER_BUTTON_A); // OFF -> EVERY 5 MINUTES.
        const auto autosave=output/"native-saves/native-slot-00.g13s";
        std::filesystem::remove(autosave);auto autosave_backup=autosave;autosave_backup+=".bak";std::filesystem::remove(autosave_backup);
        press(SDL_CONTROLLER_BUTTON_GUIDE);press(SDL_CONTROLLER_BUTTON_GUIDE);
        // Closing the menu advances a small, known number of updates through
        // step(). Count those too rather than rounding the game frequency.
        const auto timing_start=game.session().execution().completed_interrupts;
        for(unsigned tick=0;tick<18026;++tick){const auto result=game.update(0);require(result.status==golgo13::decomp::NativeStepStatus::Advanced,"Autosave source stopped");presenter.completed_update(result);}
        require(!std::filesystem::exists(autosave),"Five-minute autosave fired early");
        for(unsigned tick=0;tick<4;++tick){const auto result=game.update(0);presenter.completed_update(result);}
        require(std::filesystem::is_regular_file(autosave) && game.session().execution().completed_interrupts==timing_start+18030,
            "Five-minute autosave did not write slot zero");
        for(unsigned act:{3u,5u}) {
            press(SDL_CONTROLLER_BUTTON_GUIDE);
            for(unsigned i=0;i<6;++i)press(SDL_CONTROLLER_BUTTON_DPAD_DOWN);
            press(SDL_CONTROLLER_BUTTON_A);
            for(unsigned i=0;i<act;++i)press(SDL_CONTROLLER_BUTTON_DPAD_DOWN);
            press(SDL_CONTROLLER_BUTTON_A);press(SDL_CONTROLLER_BUTTON_DPAD_DOWN);press(SDL_CONTROLLER_BUTTON_A);
            require(game.session().scene().rooms().state().active_room==(act==3 ? 0x12 : 0x1F) && game.can_continue(),
                "native menu selected the wrong act");
            unsigned title_updates=0;
            for(unsigned i=0;i<600;++i) {
                const auto result=game.update(0);require(result.status==golgo13::decomp::NativeStepStatus::Advanced,"selected act stopped");
                presenter.completed_update(result);
                const auto& effect=game.session().scene().effects().state();
                if(effect.effect_id==act+1 && (effect.stage&0x80))++title_updates;
                if(title_updates==60){presenter.present(game.display());presenter.save_frame((output/("act-"+std::to_string(act+1)+"-480p.bmp")).string());}
            }
            require(title_updates!=0,"selected act title did not appear");
        }
        press(SDL_CONTROLLER_BUTTON_GUIDE); // Disconnect remains paused.
        pad.detach();require(step().paused,"Controller disconnect did not pause");
    }
    NativeSettings saved;std::string error;std::ifstream file(config);
    require(read_native_settings(file,"SDL2",saved,error),"Saved native settings failed to parse");
    require(saved.input.controller[0]==InputBinding{BindingKind::Button,SDL_CONTROLLER_BUTTON_Y} &&
        saved.input.controller[9]==InputBinding{BindingKind::Button,SDL_CONTROLLER_BUTTON_RIGHTSHOULDER} &&
        saved.autosave==golgo::host::AutosaveMode::FiveMinutes,"Bindings/autosave not persisted");
    file.close();
    {
        hints();SdlPresenter presenter(true,false,config.string());Pad pad;presenter.input();
        pad.button(SDL_CONTROLLER_BUTTON_Y,true);
        require((presenter.input().buttons&1)!=0,"Native bindings were not restored in a fresh host");
    }
    auto backup=config;backup+=".bak";std::filesystem::rename(config,backup);
    {
        hints();SdlPresenter presenter(true,false,config.string());Pad pad;presenter.input();
        pad.button(SDL_CONTROLLER_BUTTON_Y,true);
        require((presenter.input().buttons&1)!=0,"Interrupted settings replacement did not recover its backup");
    }
    std::filesystem::rename(backup,config);
}
void cheat_checks(const std::filesystem::path& output,const std::string& assets) {
    const auto config=output/"cheat-settings.cfg";std::filesystem::remove(config);
    auto image=std::make_shared<const golgo13::decomp::NativeCartridgeImage>(load(assets+"/prg.bin"),load(assets+"/chr.bin"));
    {
        hints();SdlPresenter presenter(true,false,config.string());Pad pad;FrameRuntime game(image);game.reset();presenter.attach_game(game);presenter.input();
        const auto press=[&](SDL_GameControllerButton button){pad.button(button,true);presenter.input();pad.button(button,false);presenter.input();};
        const auto frame=game.session().execution().completed_interrupts;
        press(SDL_CONTROLLER_BUTTON_GUIDE);
        for(unsigned i=0;i<7;++i)press(SDL_CONTROLLER_BUTTON_DPAD_DOWN);
        press(SDL_CONTROLLER_BUTTON_A);press(SDL_CONTROLLER_BUTTON_A); // Infinite health.
        press(SDL_CONTROLLER_BUTTON_DPAD_DOWN);press(SDL_CONTROLLER_BUTTON_A);press(SDL_CONTROLLER_BUTTON_A); // Ammo never zero.
        press(SDL_CONTROLLER_BUTTON_DPAD_DOWN);press(SDL_CONTROLLER_BUTTON_A); // No passive loss.
        const auto rules=game.gameplay_rules();
        require(rules.health==golgo13::decomp::CounterProtection::Infinite && rules.ammunition==golgo13::decomp::CounterProtection::NeverZero &&
            rules.disable_passive_health_loss && game.session().execution().completed_interrupts==frame,"native cheat menu did not configure paused game");
        SDL_Window* window=nullptr;for(unsigned id=1;id<128 && !window;++id)window=SDL_GetWindowFromID(id);
        require(window,"missing native cheat window");SDL_SetWindowSize(window,640,480);
        presenter.present(game.display(),true);presenter.save_frame((output/"cheats-480p.bmp").string());
        std::ifstream file(config);NativeSettings settings;std::string error;
        require(read_native_settings(file,"SDL2",settings,error) && settings.cheats.health==golgo::host::CounterCheat::Infinite &&
            settings.cheats.bullets==golgo::host::CounterCheat::NeverZero && settings.cheats.disable_passive_health_loss,"cheat choices not persisted");
        game.reset();require(game.start_act(0,error) && game.gameplay_rules().health==rules.health,"act/reset lost gameplay preferences");
        std::vector<std::uint8_t> bytes;require(game.export_save(bytes,error),"cannot save protected native game");
        require(game.configure_gameplay_rules({}) && game.import_save(bytes,error) && game.gameplay_rules().health==golgo13::decomp::CounterProtection::Off,
            "loading a game overwrote current host cheat preferences");
    }
    {
        hints();SdlPresenter presenter(true,false,config.string());FrameRuntime game(image);game.reset();presenter.attach_game(game);
        require(game.gameplay_rules().health==golgo13::decomp::CounterProtection::Infinite &&
            game.gameplay_rules().ammunition==golgo13::decomp::CounterProtection::NeverZero && game.gameplay_rules().disable_passive_health_loss,
            "fresh host did not restore gameplay preferences");
    }
}
void difficulty_checks(const std::filesystem::path& output,const std::string& assets) {
    const auto config=output/"difficulty-settings.cfg";std::filesystem::remove(config);
    auto image=std::make_shared<const golgo13::decomp::NativeCartridgeImage>(load(assets+"/prg.bin"),load(assets+"/chr.bin"));
    {
        hints();SdlPresenter presenter(true,false,config.string());Pad pad;FrameRuntime game(image);game.reset();presenter.attach_game(game);presenter.input();
        const auto press=[&](SDL_GameControllerButton button){pad.button(button,true);presenter.input();pad.button(button,false);presenter.input();};
        const auto enter=[&](unsigned row){for(unsigned i=0;i<row;++i)press(SDL_CONTROLLER_BUTTON_DPAD_DOWN);press(SDL_CONTROLLER_BUTTON_A);};
        press(SDL_CONTROLLER_BUTTON_GUIDE);enter(8);press(SDL_CONTROLLER_BUTTON_A);
        require(game.gameplay_rules().difficulty==golgo13::decomp::Difficulty::Hard,"Difficulty menu did not select Hard");
        press(SDL_CONTROLLER_BUTTON_A);require(game.gameplay_rules().difficulty==golgo13::decomp::Difficulty::Easy,"Difficulty menu did not select Easy");
        press(SDL_CONTROLLER_BUTTON_A);require(game.gameplay_rules().difficulty==golgo13::decomp::Difficulty::Normal,"Difficulty menu did not select Normal");
        press(SDL_CONTROLLER_BUTTON_A);press(SDL_CONTROLLER_BUTTON_B);enter(7);press(SDL_CONTROLLER_BUTTON_A);
        require(game.gameplay_rules().difficulty==golgo13::decomp::Difficulty::Hard && game.gameplay_rules().protects_health(),
            "Changing cheats reset difficulty");
        press(SDL_CONTROLLER_BUTTON_B);enter(8);
        SDL_Window* window=nullptr;for(unsigned id=1;id<128 && !window;++id)window=SDL_GetWindowFromID(id);
        require(window,"Missing difficulty test window");SDL_SetWindowSize(window,640,480);
        presenter.present(game.display(),true);presenter.save_frame((output/"difficulty-480p.bmp").string());
        require(game.session().execution().completed_interrupts==0,"Difficulty menu advanced gameplay");
        std::string error;game.reset();require(game.start_act(0,error) && game.gameplay_rules().difficulty==golgo13::decomp::Difficulty::Hard,
            "Reset/act selection lost difficulty");
        std::ifstream file(config);NativeSettings settings;
        require(read_native_settings(file,"SDL2",settings,error) && settings.difficulty==golgo::host::Difficulty::Hard &&
            settings.cheats.health==golgo::host::CounterCheat::Infinite,"Difficulty/cheat combination did not persist");
    }
    {
        hints();SdlPresenter presenter(true,false,config.string());FrameRuntime game(image);game.reset();presenter.attach_game(game);
        require(game.gameplay_rules().difficulty==golgo13::decomp::Difficulty::Hard && game.gameplay_rules().protects_health(),
            "Fresh host did not restore difficulty independently of cheats");
    }
}
void feedback_checks(const std::filesystem::path& output,const std::string& assets) {
    const auto config=output/"vibration-settings.cfg";std::filesystem::remove(config);
    auto image=std::make_shared<const golgo13::decomp::NativeCartridgeImage>(load(assets+"/prg.bin"),load(assets+"/chr.bin"));
    const auto navigate=[&](SdlPresenter& presenter,Pad& pad) {
        const auto press=[&](SDL_GameControllerButton button){pad.button(button,true);presenter.input();pad.button(button,false);presenter.input();};
        press(SDL_CONTROLLER_BUTTON_GUIDE);for(unsigned i=0;i<4;++i)press(SDL_CONTROLLER_BUTTON_DPAD_DOWN);
        press(SDL_CONTROLLER_BUTTON_A);press(SDL_CONTROLLER_BUTTON_DPAD_DOWN);press(SDL_CONTROLLER_BUTTON_DPAD_DOWN);press(SDL_CONTROLLER_BUTTON_A);
    };
    {
        hints();SdlPresenter presenter(true,false,config.string());Pad pad;FrameRuntime game(image);game.reset();presenter.attach_game(game);presenter.input();
        navigate(presenter,pad);std::ifstream file(config);NativeSettings settings;std::string error;
        require(read_native_settings(file,"SDL2",settings,error) && settings.vibration,"Vibration menu not persisted");
        presenter.present(game.display(),true);presenter.save_frame((output/"vibration-on.bmp").string());
        const auto press=[&](SDL_GameControllerButton button){pad.button(button,true);presenter.input();pad.button(button,false);presenter.input();};
        press(SDL_CONTROLLER_BUTTON_B);press(SDL_CONTROLLER_BUTTON_B);require(!presenter.input().paused,"Feedback test could not resume");
        const auto pulse=[&](golgo13::decomp::GameplayEvent event) {
            NativeFrameResult frame;frame.status=golgo13::decomp::NativeStepStatus::Advanced;frame.events.add(event);
            presenter.completed_update(frame);presenter.present(game.display());
        };
        pad.rumble.clear();pulse(golgo13::decomp::GameplayEvent::Projectile);
        require(!pad.rumble.empty() && pad.rumble.back()==std::array<Uint16,2>{8192,12288},"Minor shot output incorrect");
        pulse(golgo13::decomp::GameplayEvent::Damage);require(pad.rumble.back()==std::array<Uint16,2>{32768,32768},"Moderate damage output incorrect");
        pulse(golgo13::decomp::GameplayEvent::TrapFall);require(pad.rumble.back()==std::array<Uint16,2>{57344,49152},"High fall output incorrect");
        press(SDL_CONTROLLER_BUTTON_GUIDE);require(pad.rumble.back()==std::array<Uint16,2>{0,0},"Pause did not stop vibration");
        const auto count=pad.rumble.size();pulse(golgo13::decomp::GameplayEvent::TrapFall);
        require(pad.rumble.size()==count,"Paused update vibrated");
        press(SDL_CONTROLLER_BUTTON_GUIDE);pulse(golgo13::decomp::GameplayEvent::Damage);
        presenter.game_stopped("TEST STOP");require(pad.rumble.back()==std::array<Uint16,2>{0,0},"Stopped game left motor running");
        pad.detach();presenter.input();
    }
    {
        hints();SdlPresenter presenter(true,false,config.string());Pad pad;FrameRuntime game(image);game.reset();presenter.attach_game(game);presenter.input();
        NativeFrameResult frame;frame.status=golgo13::decomp::NativeStepStatus::Advanced;frame.events.add(golgo13::decomp::GameplayEvent::Grenade);
        presenter.completed_update(frame);presenter.present(game.display());
        require(!pad.rumble.empty() && pad.rumble.back()==std::array<Uint16,2>{32768,32768},"Fresh host did not restore vibration preference");
    }
    {
        hints();SdlPresenter presenter(true,false,config.string());Pad pad(false);FrameRuntime game(image);game.reset();presenter.attach_game(game);presenter.input();
        navigate(presenter,pad);presenter.present(game.display(),true);presenter.save_frame((output/"vibration-unavailable.bmp").string());
        require(pad.rumble.empty(),"Non-rumble device received vibration");
    }
}
void channel_checks(const std::filesystem::path& output,const std::string& assets) {
    const auto config=output/"audio-channels.cfg";std::filesystem::remove(config);
    auto image=std::make_shared<const golgo13::decomp::NativeCartridgeImage>(load(assets+"/prg.bin"),load(assets+"/chr.bin"));
    {
        hints();SdlPresenter presenter(true,true,config.string());Pad pad;FrameRuntime game(image);game.reset();presenter.attach_game(game);presenter.input();
        require(presenter.audio_channel_count()==1,"Native device not initially mono");
        const auto press=[&](SDL_GameControllerButton button){pad.button(button,true);presenter.input();pad.button(button,false);presenter.input();};
        press(SDL_CONTROLLER_BUTTON_GUIDE);for(unsigned i=0;i<5;++i)press(SDL_CONTROLLER_BUTTON_DPAD_DOWN);press(SDL_CONTROLLER_BUTTON_A);
        const auto before=game.session().execution().completed_interrupts;
        for(unsigned count:{2,6,8}) {
            press(SDL_CONTROLLER_BUTTON_DPAD_RIGHT);require(presenter.audio_channel_count()==count,"SDL device not reopened with requested channel layout");
            presenter.present(game.display(),true);require(presenter.audio_frames_submitted()==0,"Paused layout change submitted stale audio");
        }
        require(game.session().execution().completed_interrupts==before,"Output selection advanced game clock");
        std::ifstream file(config);NativeSettings settings;std::string error;
        require(read_native_settings(file,"SDL2",settings,error) && settings.audio_channels==golgo::host::AudioChannels::Surround71,"7.1 choice not persisted");
        presenter.save_frame((output/"audio-channels-71.bmp").string());
        press(SDL_CONTROLLER_BUTTON_B);press(SDL_CONTROLLER_BUTTON_B);require(!presenter.input().paused,"Audio menu did not resume");
        const auto result=game.update(0);presenter.completed_update(result);presenter.present(game.display());
        require(presenter.audio_frames_submitted()==game.display().pcm().size(),"Surround changed PCM/game duration");
    }
    {
        hints();SdlPresenter presenter(true,true,config.string());Pad pad;FrameRuntime game(image);game.reset();presenter.attach_game(game);presenter.input();
        require(presenter.audio_channel_count()==8,"Fresh host failed to restore 7.1 output");
        const auto press=[&](SDL_GameControllerButton button){pad.button(button,true);presenter.input();pad.button(button,false);presenter.input();};
        press(SDL_CONTROLLER_BUTTON_GUIDE);for(unsigned i=0;i<5;++i)press(SDL_CONTROLLER_BUTTON_DPAD_DOWN);press(SDL_CONTROLLER_BUTTON_A);
        for(unsigned count:{6,2,1}){press(SDL_CONTROLLER_BUTTON_DPAD_LEFT);require(presenter.audio_channel_count()==count,"Reverse channel selection failed");}
    }
}
void maze_audio_checks(const std::filesystem::path& output,const std::string& assets) {
    const auto config=output/"maze-audio.cfg";std::filesystem::remove(config);
    auto image=std::make_shared<const golgo13::decomp::NativeCartridgeImage>(load(assets+"/prg.bin"),load(assets+"/chr.bin"));
    const auto select=[&](SdlPresenter& presenter,Pad& pad) {
        const auto press=[&](SDL_GameControllerButton button){pad.button(button,true);presenter.input();pad.button(button,false);presenter.input();};
        press(SDL_CONTROLLER_BUTTON_GUIDE);for(unsigned i=0;i<5;++i)press(SDL_CONTROLLER_BUTTON_DPAD_DOWN);press(SDL_CONTROLLER_BUTTON_A);
        press(SDL_CONTROLLER_BUTTON_DPAD_DOWN);press(SDL_CONTROLLER_BUTTON_DPAD_DOWN);press(SDL_CONTROLLER_BUTTON_A);
    };
    {
        hints();SdlPresenter presenter(true,false,config.string());Pad pad;FrameRuntime game(image);game.reset();presenter.attach_game(game);presenter.input();
        const auto frame=game.session().execution().completed_interrupts;
        select(presenter,pad);require(game.maze_turn_audio() && game.session().execution().completed_interrupts==frame,"Maze audio setting did not apply without advancing game");
        std::ifstream file(config);NativeSettings settings;std::string error;
        require(read_native_settings(file,"SDL2",settings,error) && settings.maze_turn_audio,"Maze audio setting was not persisted");
        presenter.present(game.display(),true);presenter.save_frame((output/"maze-audio-on.bmp").string());
        game.reset();require(game.maze_turn_audio(),"Reset discarded sound policy");
        require(game.start_act(0,error) && game.maze_turn_audio(),"Act selection discarded sound policy");
    }
    {
        hints();SdlPresenter presenter(true,false,config.string());Pad pad;FrameRuntime game(image);game.reset();presenter.attach_game(game);presenter.input();
        require(game.maze_turn_audio(),"Fresh host did not apply saved maze audio setting");
        select(presenter,pad);require(!game.maze_turn_audio(),"Maze audio setting did not turn Off");
    }
}
void refresh_checks(const std::filesystem::path& output,const std::string& assets) {
    const auto config=output/"refresh.cfg";std::filesystem::remove(config);
    auto image=std::make_shared<const golgo13::decomp::NativeCartridgeImage>(load(assets+"/prg.bin"),load(assets+"/chr.bin"));
    const auto resize=[](){
        SDL_Window* window=nullptr;for(unsigned id=1;id<4096 && !window;++id)window=SDL_GetWindowFromID(id);
        require(window,"Missing refresh window");SDL_SetWindowSize(window,640,480);
    };
    const auto toggle=[](SdlPresenter& presenter,Pad& pad){
        const auto press=[&](SDL_GameControllerButton button){pad.button(button,true);presenter.input();pad.button(button,false);presenter.input();};
        press(SDL_CONTROLLER_BUTTON_GUIDE);press(SDL_CONTROLLER_BUTTON_DPAD_DOWN);press(SDL_CONTROLLER_BUTTON_DPAD_DOWN);
        press(SDL_CONTROLLER_BUTTON_A);press(SDL_CONTROLLER_BUTTON_DPAD_DOWN);press(SDL_CONTROLLER_BUTTON_A);
    };
    {
        hints();SdlPresenter presenter(true,true,config.string());Pad pad;FrameRuntime game(image);game.reset();presenter.attach_game(game);presenter.input();
        resize();toggle(presenter,pad);require(presenter.match_refresh(),"Match Refresh/VSync setting unavailable");
        std::ifstream file(config);NativeSettings settings;std::string error;
        require(read_native_settings(file,"SDL2",settings,error) && settings.framerate==golgo::host::FrameRate::MatchRefresh,"Refresh mode not saved");
        file.close(); // Windows must release the reader before atomic preference replacement.
        presenter.present(game.display(),true);presenter.save_frame((output/"refresh-menu-480p.bmp").string());
        const auto press=[&](SDL_GameControllerButton button){pad.button(button,true);presenter.input();pad.button(button,false);presenter.input();};
        press(SDL_CONTROLLER_BUTTON_DPAD_DOWN);press(SDL_CONTROLLER_BUTTON_DPAD_DOWN); // Display -> VSync.
        press(SDL_CONTROLLER_BUTTON_A);
        presenter.present(game.display(),true);presenter.save_frame((output/"vsync-menu-480p.bmp").string());
        {std::ifstream stored(config);NativeSettings value;
            require(read_native_settings(stored,"SDL2",value,error) && value.vsync &&
                value.framerate==golgo::host::FrameRate::MatchRefresh,"Actual VSync menu did not persist independently");}
        press(SDL_CONTROLLER_BUTTON_A);
        {std::ifstream stored(config);NativeSettings value;
            require(read_native_settings(stored,"SDL2",value,error) && !value.vsync &&
                presenter.match_refresh(),"VSync Off changed Match Refresh or did not persist");}
        press(SDL_CONTROLLER_BUTTON_GUIDE);press(SDL_CONTROLLER_BUTTON_GUIDE);presenter.input();
        require(!presenter.game_paused(),"Refresh menu did not resume");
        pad.button(SDL_CONTROLLER_BUTTON_A,true);presenter.input();pad.button(SDL_CONTROLLER_BUTTON_A,false);presenter.input();
        require(presenter.buttons_for_update()==1 && presenter.buttons_for_update()==0,"Press between refreshes was lost or repeated");
        SDL_JoystickSetVirtualAxis(pad.joystick,SDL_CONTROLLER_AXIS_TRIGGERRIGHT,32767);SDL_JoystickUpdate();
        std::uint64_t expected_audio=0;
        for(unsigned tick=0;tick<12;++tick){
            for(unsigned refresh=0;refresh<4;++refresh)presenter.input();
            const auto buttons=presenter.buttons_for_update();require(buttons==(tick%6<3 ? 1 : 0),"Refresh rate changed autofire cadence");
            const auto result=game.update(buttons);require(result.status==golgo13::decomp::NativeStepStatus::Advanced,"Refresh source stopped");
            expected_audio+=game.display().pcm().size();presenter.completed_update(result);
        }
        require(presenter.audio_frames_submitted()==expected_audio,"Multiple updates without presentation lost audio");
        const auto before=game.session().execution().completed_interrupts,display=presenter.display_frames();
        for(unsigned refresh=0;refresh<8;++refresh)presenter.present(game.display());
        require(presenter.display_frames()==display+8 && game.session().execution().completed_interrupts==before &&
            presenter.audio_frames_submitted()==expected_audio,"Extra display frames advanced game/audio");
        require(presenter.updates_due(false)==0 && presenter.updates_due(true)==1 && game.session().execution().completed_interrupts==before,
            "Pause/resume scheduling advanced game implicitly");
    }
    {
        hints();SdlPresenter presenter(true,false,config.string());Pad pad;FrameRuntime game(image);game.reset();presenter.attach_game(game);presenter.input();
        resize();require(presenter.match_refresh(),"Fresh host lost Match Refresh");toggle(presenter,pad);
        presenter.present(game.display(),true);presenter.save_frame((output/"refresh-restored-480p.bmp").string());
        require(!presenter.match_refresh(),"Default refresh mode did not restore");
    }
    std::cout<<"Hidden SDL refresh menu/persistence, latched taps, game-clock autofire, extra presents and per-update audio passed\n";
}
void screen_fill_checks(const std::filesystem::path& output,const std::string& assets) {
    const auto config=output/"screen-fill.cfg";std::filesystem::remove(config);
    auto image=std::make_shared<const golgo13::decomp::NativeCartridgeImage>(load(assets+"/prg.bin"),load(assets+"/chr.bin"));
    const auto toggle=[&](SdlPresenter& presenter,Pad& pad){
        const auto press=[&](SDL_GameControllerButton button){pad.button(button,true);presenter.input();pad.button(button,false);presenter.input();};
        press(SDL_CONTROLLER_BUTTON_GUIDE);for(unsigned i=0;i<3;++i)press(SDL_CONTROLLER_BUTTON_DPAD_DOWN);
        press(SDL_CONTROLLER_BUTTON_A);press(SDL_CONTROLLER_BUTTON_A);
    };
    {
        hints();SdlPresenter presenter(true,false,config.string());Pad pad;FrameRuntime game(image);game.reset();presenter.attach_game(game);presenter.input();
        require(game.screen_fill_enabled(),"Fresh SDL host did not default to Fill Screen On");
        toggle(presenter,pad);require(!game.screen_fill_enabled() && game.session().execution().completed_interrupts==0,"Fill Screen toggle changed game state");
        std::ifstream file(config);NativeSettings settings;std::string error;
        require(read_native_settings(file,"SDL2",settings,error) && !settings.screen_fill,"Fill Screen Off was not persisted");
        presenter.present(game.display(),true);presenter.save_frame((output/"screen-fill-off-menu.bmp").string());
        game.reset();require(!game.screen_fill_enabled() && game.start_act(0,error) && !game.screen_fill_enabled(),"Act/reset discarded screen policy");
    }
    {
        hints();SdlPresenter presenter(true,false,config.string());Pad pad;FrameRuntime game(image);game.reset();presenter.attach_game(game);presenter.input();
        require(!game.screen_fill_enabled(),"Fresh SDL host lost saved Fill Screen Off");
        toggle(presenter,pad);require(game.screen_fill_enabled(),"Fill Screen did not return On");
    }
}
void health_bar_checks(const std::filesystem::path& output,const std::string& assets) {
    const auto config=output/"health-bar.cfg";std::filesystem::remove(config);
    auto image=std::make_shared<const golgo13::decomp::NativeCartridgeImage>(load(assets+"/prg.bin"),load(assets+"/chr.bin"));
    const auto select=[&](SdlPresenter& presenter,Pad& pad) {
        const auto press=[&](SDL_GameControllerButton button){pad.button(button,true);presenter.input();pad.button(button,false);presenter.input();};
        press(SDL_CONTROLLER_BUTTON_GUIDE);for(unsigned i=0;i<8;++i)press(SDL_CONTROLLER_BUTTON_DPAD_DOWN);press(SDL_CONTROLLER_BUTTON_A);
        for(unsigned i=0;i<5;++i)press(SDL_CONTROLLER_BUTTON_DPAD_DOWN);press(SDL_CONTROLLER_BUTTON_A);
    };
    {
        hints();SdlPresenter presenter(true,false,config.string());Pad pad;FrameRuntime game(image);game.reset();presenter.attach_game(game);presenter.input();
        select(presenter,pad);require(game.health_bar_enabled() && game.session().execution().completed_interrupts==0,"HUD toggle advanced the game or did not apply");
        std::ifstream file(config);NativeSettings settings;std::string error;
        require(read_native_settings(file,"SDL2",settings,error) && settings.health_bar,"HUD preference was not persisted");
        presenter.present(game.display(),true);presenter.save_frame((output/"health-bar-on-menu.bmp").string());
        game.reset();require(game.health_bar_enabled(),"Reset discarded HUD preference");
        require(game.start_act(0,error) && game.health_bar_enabled(),"Act selection discarded HUD preference");
    }
    {
        hints();SdlPresenter presenter(true,false,config.string());Pad pad;FrameRuntime game(image);game.reset();presenter.attach_game(game);presenter.input();
        require(game.health_bar_enabled(),"Fresh SDL host did not restore HUD preference");
        select(presenter,pad);require(!game.health_bar_enabled(),"HUD did not turn Off");
    }
}
void wall_memory_checks(const std::filesystem::path& output,const std::string& assets) {
    const auto config=output/"wall-memory.cfg";std::filesystem::remove(config);
    auto image=std::make_shared<const golgo13::decomp::NativeCartridgeImage>(load(assets+"/prg.bin"),load(assets+"/chr.bin"));
    const auto select=[&](SdlPresenter& presenter,Pad& pad) {
        const auto press=[&](SDL_GameControllerButton button){pad.button(button,true);presenter.input();pad.button(button,false);presenter.input();};
        press(SDL_CONTROLLER_BUTTON_GUIDE);for(unsigned i=0;i<8;++i)press(SDL_CONTROLLER_BUTTON_DPAD_DOWN);press(SDL_CONTROLLER_BUTTON_A);
        for(unsigned i=0;i<3;++i)press(SDL_CONTROLLER_BUTTON_DPAD_DOWN);press(SDL_CONTROLLER_BUTTON_A);
    };
    {
        hints();SdlPresenter presenter(true,false,config.string());Pad pad;FrameRuntime game(image);game.reset();presenter.attach_game(game);presenter.input();
        require(game.remember_maze_walls(),"Wall memory did not default On");
        select(presenter,pad);require(!game.remember_maze_walls() && game.session().execution().completed_interrupts==0,"Wall preference toggle did not apply while paused");
        std::ifstream file(config);NativeSettings settings;std::string error;
        require(read_native_settings(file,"SDL2",settings,error) && !settings.remember_maze_walls,"Wall preference not persisted");
        presenter.present(game.display(),true);presenter.save_frame((output/"wall-memory-off.bmp").string());
        game.reset();require(!game.remember_maze_walls(),"Reset lost Off preference");
        require(game.start_act(0,error) && !game.remember_maze_walls(),"Act selection lost Off preference");
    }
    {
        hints();SdlPresenter presenter(true,false,config.string());Pad pad;FrameRuntime game(image);game.reset();presenter.attach_game(game);presenter.input();
        require(!game.remember_maze_walls(),"Fresh SDL host did not restore Off preference");
        select(presenter,pad);require(game.remember_maze_walls(),"Wall memory did not turn On");
    }
}
void content_checks(const std::filesystem::path& output,const std::string& assets,const std::string& fixture) {
    const auto config=output/"content-settings.cfg",patch=output/"content-decensor.ips";
    std::filesystem::remove(config);std::filesystem::remove(patch);
    auto image=std::make_shared<const golgo13::decomp::NativeCartridgeImage>(load(assets+"/prg.bin"),load(assets+"/chr.bin"));
    const auto navigate=[&](SdlPresenter& presenter,Pad& pad) {
        const auto press=[&](SDL_GameControllerButton button){pad.button(button,true);presenter.input();pad.button(button,false);presenter.input();};
        press(SDL_CONTROLLER_BUTTON_GUIDE);
        for(unsigned i=0;i<8;++i)press(SDL_CONTROLLER_BUTTON_DPAD_DOWN);
        press(SDL_CONTROLLER_BUTTON_A);
        for(unsigned i=0;i<4;++i)press(SDL_CONTROLLER_BUTTON_DPAD_DOWN);
    };
    {
        hints();SdlPresenter presenter(true,false,config.string(),patch.string());Pad pad;
        FrameRuntime game(image);game.reset();presenter.attach_game(game);presenter.input();
        navigate(presenter,pad);pad.button(SDL_CONTROLLER_BUTTON_A,true);const auto input=presenter.input();
        require(input.paused && !game.decensor_available() && !game.decensor_enabled(),"missing optional content became enabled");
        presenter.present(game.display(),true);presenter.save_frame((output/"decensor-missing.bmp").string());
    }
    if(fixture.empty())return;
    std::filesystem::copy_file(fixture,patch,std::filesystem::copy_options::overwrite_existing);
    {
        hints();SdlPresenter presenter(true,false,config.string(),patch.string());Pad pad;
        FrameRuntime game(image);game.reset();presenter.attach_game(game);presenter.input();
        require(game.decensor_available() && !game.decensor_enabled(),"external content not available at attach");
        const auto frame=game.session().execution().completed_interrupts;
        navigate(presenter,pad);pad.button(SDL_CONTROLLER_BUTTON_A,true);presenter.input();pad.button(SDL_CONTROLLER_BUTTON_A,false);presenter.input();
        require(game.decensor_enabled() && game.session().execution().completed_interrupts==frame,"menu content toggle failed or advanced game");
        presenter.present(game.display(),true);presenter.save_frame((output/"decensor-on.bmp").string());
        std::ifstream saved(config);NativeSettings settings;std::string error;
        require(read_native_settings(saved,"SDL2",settings,error) && settings.decensor,"menu did not persist content choice");
    }
    {
        hints();SdlPresenter presenter(true,false,config.string(),patch.string());FrameRuntime game(image);game.reset();presenter.attach_game(game);
        require(game.decensor_enabled(),"fresh host did not restore selected content");
    }
    std::filesystem::remove(patch);
    {
        hints();SdlPresenter presenter(true,false,config.string(),patch.string());FrameRuntime game(image);game.reset();presenter.attach_game(game);
        require(!game.decensor_enabled() && !presenter.input().paused,"missing saved optional content caused popup or stayed enabled");
    }
}
#endif
}
// Exercise the real host pause/display/preferences boundary on annotated maze
// storage. No emulator runs in this SDL test process.
#if SDL_VERSION_ATLEAST(2,24,0) && defined(GOLGO_NATIVE_CAPTURE_FIXTURE_PATH)
void overworld_checks(const std::filesystem::path& output,const std::string& assets) {
    const auto config=output/"overworld-settings.cfg";std::filesystem::remove(config);
    auto image=std::make_shared<const golgo13::decomp::NativeCartridgeImage>(load(assets+"/prg.bin"),load(assets+"/chr.bin"));
    const auto captures=golgo13::native::test::captured_checkpoints(GOLGO_NATIVE_CAPTURE_FIXTURE_PATH,image);
    const FrameCheckpoint* ground=nullptr;
    for(const auto& capture:captures)if(capture.checkpoint.session.scene.phase_state.phase==golgo13::decomp::GameplayPhase::RoomCode0 &&
        capture.checkpoint.session.scene.opening.prg_bank_shadow==0)ground=&capture.checkpoint;
    require(ground,"Missing SDL ground annotation");
    for(unsigned boot=0;boot<2;++boot) {
        hints();SdlPresenter presenter(true,false,config.string());Pad pad;FrameRuntime game(image);
        require(game.restore(*ground),"Cannot restore SDL overworld");presenter.attach_game(game);
        require(game.update(0).status==golgo13::decomp::NativeStepStatus::Advanced && game.overworld_map().available(),"SDL ground map not observed");
        presenter.input();presenter.present(game.display());
        const auto press=[&](SDL_GameControllerButton b){pad.button(b,true);const auto input=presenter.input();pad.button(b,false);presenter.input();return input;};
        const auto setting=[&] {
            press(SDL_CONTROLLER_BUTTON_GUIDE);for(unsigned i=0;i<8;++i)press(SDL_CONTROLLER_BUTTON_DPAD_DOWN);
            press(SDL_CONTROLLER_BUTTON_A);press(SDL_CONTROLLER_BUTTON_DPAD_DOWN);press(SDL_CONTROLLER_BUTTON_DPAD_DOWN);
            press(SDL_CONTROLLER_BUTTON_A);
        };
        if(boot) {
            require(!press(SDL_CONTROLLER_BUTTON_LEFTSTICK).paused,"Fresh SDL host lost overworld Off preference");
            setting();press(SDL_CONTROLLER_BUTTON_GUIDE);press(SDL_CONTROLLER_BUTTON_GUIDE);
        }
        const auto frame=game.session().execution().completed_interrupts,audio=presenter.audio_frames_submitted();
        std::vector<std::uint8_t> before,after;std::string error;require(game.export_save(before,error),"Cannot record overworld state");
        require(press(SDL_CONTROLLER_BUTTON_LEFTSTICK).paused,"Map did not pause SDL ground game");
        press(SDL_CONTROLLER_BUTTON_DPAD_RIGHT);press(SDL_CONTROLLER_BUTTON_A); // Pan, then recenter.
        pad.button(SDL_CONTROLLER_BUTTON_A,true);
        for(unsigned i=0;i<120;++i) {
            const auto input=presenter.input();require(input.paused && !input.buttons,"World map leaked held input");
            presenter.present(game.display(),true);
        }
        require(game.session().execution().completed_interrupts==frame && presenter.audio_frames_submitted()==audio &&
            game.export_save(after,error) && before==after,"World map changed native continuation or submitted PCM");
        SDL_Window* window=nullptr;for(unsigned i=1;i<4096 && !window;++i)window=SDL_GetWindowFromID(i);
        require(window,"Missing world map SDL window");SDL_SetWindowSize(window,640,480);
        presenter.present(game.display(),true);presenter.save_frame((output/(boot ? "overworld-restored-480p.bmp" : "overworld-480p.bmp")).string());
        require(!press(SDL_CONTROLLER_BUTTON_LEFTSTICK).paused && !presenter.input().buttons,"World map close leaked held fire");
        pad.button(SDL_CONTROLLER_BUTTON_A,false);presenter.input();require(press(SDL_CONTROLLER_BUTTON_A).buttons==1,"World map release gate did not rearm");
        if(!boot) {
            setting();std::ifstream file(config);NativeSettings saved;
            require(read_native_settings(file,"SDL2",saved,error) && !saved.overworld_map,"World map menu did not persist Off");
        }
    }
    std::cout<<"Hidden SDL overworld: paused continuation/PCM, pan/recenter, held input, 480p and V11 fresh-host preference passed\n";
}
void map_checks(const std::filesystem::path& output,const std::string& assets) {
    const auto config=output/"map-settings.cfg";std::filesystem::remove(config);
    auto image=std::make_shared<const golgo13::decomp::NativeCartridgeImage>(load(assets+"/prg.bin"),load(assets+"/chr.bin"));
    const auto captures=golgo13::native::test::captured_checkpoints(GOLGO_NATIVE_CAPTURE_FIXTURE_PATH,image);
    const golgo13::native::FrameCheckpoint* maze=nullptr;
    for(const auto& capture:captures)if(capture.name.find("falling trap wall")!=std::string::npos &&
        capture.name.find("Facing West")!=std::string::npos)maze=&capture.checkpoint;
    require(maze,"Missing SDL maze annotation");
    {
        hints();SdlPresenter presenter(true,false,config.string());Pad pad;FrameRuntime game(image);
        require(game.restore(*maze),"Cannot restore SDL maze");presenter.attach_game(game);
        require(game.update(0).status==golgo13::decomp::NativeStepStatus::Advanced,"SDL maze startup stopped");
        presenter.input();presenter.present(game.display());
        const auto frame=game.session().execution().completed_interrupts;
        const auto audio=presenter.audio_frames_submitted();std::vector<std::uint8_t> before,after;std::string error;
        require(game.export_save(before,error),"Cannot record paused maze state");
        pad.button(SDL_CONTROLLER_BUTTON_LEFTSTICK,true);
        require(presenter.input().paused,"Default map controller binding did not pause maze");
        presenter.present(game.display(),true);pad.button(SDL_CONTROLLER_BUTTON_LEFTSTICK,false);presenter.input();
        pad.button(SDL_CONTROLLER_BUTTON_A,true);
        for(unsigned i=0;i<120;++i) {
            const auto input=presenter.input();require(input.paused && !input.buttons,"Map leaked held game input");
            presenter.present(game.display(),input.paused);
        }
        require(game.session().execution().completed_interrupts==frame && presenter.audio_frames_submitted()==audio &&
            game.export_save(after,error) && after==before,"Map changed native continuation or submitted game PCM");
        SDL_Window* window=nullptr;for(unsigned i=1;i<4096 && !window;++i)window=SDL_GetWindowFromID(i);
        require(window,"Missing map SDL window");SDL_SetWindowSize(window,640,480);
        presenter.present(game.display(),true);presenter.save_frame((output/"maze-map-480p.bmp").string());
        pad.button(SDL_CONTROLLER_BUTTON_LEFTSTICK,true);
        auto input=presenter.input();require(!input.paused && !input.buttons,"Map close leaked held fire");
        pad.button(SDL_CONTROLLER_BUTTON_LEFTSTICK,false);
        require(!presenter.input().buttons,"Held fire escaped map-close release gate");
        pad.button(SDL_CONTROLLER_BUTTON_A,false);presenter.input();pad.button(SDL_CONTROLLER_BUTTON_A,true);
        require(presenter.input().buttons==1,"Fresh input did not resume after map");pad.button(SDL_CONTROLLER_BUTTON_A,false);presenter.input();
        const auto press=[&](SDL_GameControllerButton b){pad.button(b,true);presenter.input();pad.button(b,false);presenter.input();};
        press(SDL_CONTROLLER_BUTTON_GUIDE);for(unsigned i=0;i<8;++i)press(SDL_CONTROLLER_BUTTON_DPAD_DOWN);
        press(SDL_CONTROLLER_BUTTON_A);press(SDL_CONTROLLER_BUTTON_DPAD_DOWN);
        press(SDL_CONTROLLER_BUTTON_DPAD_RIGHT);press(SDL_CONTROLLER_BUTTON_DPAD_RIGHT); // Overlay -> Sidebar -> Off.
        std::ifstream file(config);NativeSettings saved;
        require(read_native_settings(file,"SDL2",saved,error) && saved.maze_map==golgo::host::MazeMapDisplay::Off,
            "Actual map menu did not persist Off");
        require(game.session().execution().completed_interrupts==frame,"Map settings advanced the game");
    }
    {
        hints();SdlPresenter presenter(true,false,config.string());Pad pad;FrameRuntime game(image);
        require(game.restore(*maze),"Cannot restore fresh SDL maze");presenter.attach_game(game);
        game.update(0);presenter.input();pad.button(SDL_CONTROLLER_BUTTON_LEFTSTICK,true);
        require(!presenter.input().paused,"Fresh SDL host lost map Off preference");
        pad.button(SDL_CONTROLLER_BUTTON_LEFTSTICK,false);presenter.input();
        const auto press=[&](SDL_GameControllerButton b){pad.button(b,true);presenter.input();pad.button(b,false);presenter.input();};
        press(SDL_CONTROLLER_BUTTON_GUIDE);for(unsigned i=0;i<8;++i)press(SDL_CONTROLLER_BUTTON_DPAD_DOWN);
        press(SDL_CONTROLLER_BUTTON_A);press(SDL_CONTROLLER_BUTTON_DPAD_DOWN);press(SDL_CONTROLLER_BUTTON_DPAD_RIGHT);
        press(SDL_CONTROLLER_BUTTON_GUIDE);press(SDL_CONTROLLER_BUTTON_GUIDE);
        pad.button(SDL_CONTROLLER_BUTTON_LEFTSTICK,true);require(presenter.input().paused,"Map did not re-enable in fresh SDL host");
        presenter.present(game.display(),true);
    }
    std::cout<<"Hidden SDL native maze overlay: exact paused state/PCM, held input, 480p display and fresh-host preference passed\n";
}
#endif
// These host checks use cartridge assets but no captured save-state fixture.
#if SDL_VERSION_ATLEAST(2,24,0)
void fm_checks(const std::filesystem::path& output,const std::string& assets) {
    if(!FrameRuntime::fm_audio_available())return;
    using golgo::host::AudioRendering;
    const auto config=output/"fm.cfg";std::filesystem::remove(config);std::filesystem::remove(config.string()+".bak");
    auto image=std::make_shared<const golgo13::decomp::NativeCartridgeImage>(load(assets+"/prg.bin"),load(assets+"/chr.bin"));
    {
        hints();SdlPresenter presenter(true,true,config.string());Pad pad;FrameRuntime game(image);game.reset();presenter.attach_game(game);
        const auto press=[&](SDL_GameControllerButton button){pad.button(button,true);presenter.input();pad.button(button,false);presenter.input();};
        presenter.input();press(SDL_CONTROLLER_BUTTON_GUIDE);
        for(unsigned i=0;i<5;++i)press(SDL_CONTROLLER_BUTTON_DPAD_DOWN);
        press(SDL_CONTROLLER_BUTTON_A);press(SDL_CONTROLLER_BUTTON_DPAD_DOWN);press(SDL_CONTROLLER_BUTTON_A);
        require(game.audio_rendering()==AudioRendering::Ym2612,"Actual SDL menu did not select YM2612");
        const auto paused=game.session().execution().completed_interrupts;
        press(SDL_CONTROLLER_BUTTON_A);require(game.audio_rendering()==AudioRendering::Opl3 &&
            game.session().execution().completed_interrupts==paused,"SDL FM change advanced the paused game or did not select OPL3");
        std::ifstream file(config);NativeSettings saved;std::string error;
        require(read_native_settings(file,"SDL2",saved,error) && saved.audio_rendering==AudioRendering::Opl3,"SDL FM choice did not persist");
        // Resume and submit the selected renderer through the real SDL queue.
        press(SDL_CONTROLLER_BUTTON_GUIDE);press(SDL_CONTROLLER_BUTTON_GUIDE);
        for(unsigned i=0;i<12;++i){const auto result=game.update(0);presenter.completed_update(result);presenter.present(game.display());}
        require(presenter.audio_frames_submitted()>0,"SDL FM output never reached audio device queue");
    }
    {
        hints();SdlPresenter presenter(true,true,config.string());FrameRuntime game(image);game.reset();presenter.attach_game(game);
        require(game.audio_rendering()==AudioRendering::Opl3,"Fresh SDL host lost FM startup preference");
    }
    std::cout<<"Actual SDL FM menu, pause, persistence, device submission and fresh-host restore passed\n";
}
#ifdef GOLGO_NATIVE_SHADERS
void shader_checks(const std::filesystem::path& output,const std::string& assets){
    const auto root=output/"shader-menu-fixture",config=output/"shaders.cfg";
    std::filesystem::create_directories(root/"common");std::filesystem::remove(config);std::filesystem::remove(config.string()+".bak");
    const std::string vertex="varying vec2 uv;\n#ifdef VERTEX\nattribute vec2 VertexCoord;attribute vec2 TexCoord;uniform mat4 MVPMatrix;void main(){gl_Position=MVPMatrix*vec4(VertexCoord,0.,1.);uv=TexCoord;}\n#else\nuniform sampler2D Texture;void main(){gl_FragColor=vec4(1.-texture2D(Texture,uv).rgb,1.);}\n#endif\n";
    {std::ofstream file(root/"a.glsl");file<<vertex;}
    {std::ofstream file(root/"common/invert.inc");file<<vertex;}
    {std::ofstream file(root/"b.glslp");file<<"shaders=2\nshader0=common/invert.inc\nshader1=common/invert.inc\nscale_type0=source\nscale0=1\nscale_type1=source\nscale1=1\n";}
    {std::ofstream file(root/"c.glsl");file<<"invalid shader text\n";}
    const auto stored=[&](){std::ifstream file(config);NativeSettings settings;std::string error;require(read_native_settings(file,"SDL2",settings,error),error.c_str());return settings.shaders;};
    auto image=std::make_shared<const golgo13::decomp::NativeCartridgeImage>(load(assets+"/prg.bin"),load(assets+"/chr.bin"));
    {
        hints();SdlPresenter presenter(true,false,config.string(),{},root.string());Pad pad;FrameRuntime game(image);game.reset();presenter.attach_game(game);
        const auto result=game.update(0);presenter.completed_update(result);std::vector<std::uint8_t> before,after;std::string error;
        require(game.export_save(before,error),"Cannot save shader menu fixture");
        const auto press=[&](SDL_GameControllerButton b){pad.button(b,true);presenter.input();pad.button(b,false);presenter.input();};
        presenter.input();press(SDL_CONTROLLER_BUTTON_GUIDE);for(unsigned i=0;i<3;++i)press(SDL_CONTROLLER_BUTTON_DPAD_DOWN);
        press(SDL_CONTROLLER_BUTTON_A);press(SDL_CONTROLLER_BUTTON_DPAD_DOWN);press(SDL_CONTROLLER_BUTTON_A);
        press(SDL_CONTROLLER_BUTTON_A);press(SDL_CONTROLLER_BUTTON_A);
        require(presenter.shaders_supported() && presenter.shader_passes()==1 && stored()==std::vector<std::string>{"a.glsl"},"Actual shader menu failed to append GLSL");
        press(SDL_CONTROLLER_BUTTON_A);press(SDL_CONTROLLER_BUTTON_DPAD_DOWN);press(SDL_CONTROLLER_BUTTON_A);
        require(presenter.shader_passes()==3 && stored()==std::vector<std::string>{"a.glsl","b.glslp"},"Actual shader menu failed to append multipass preset");
        presenter.present(game.display(),true);const auto menu_image=output/"unfiltered-shader-menu.bmp";presenter.save_frame(menu_image.string());
        auto* bitmap=SDL_LoadBMP(menu_image.string().c_str());require(bitmap,"Cannot read shader menu image");
        auto* rgb=SDL_ConvertSurfaceFormat(bitmap,SDL_PIXELFORMAT_ARGB8888,0);SDL_FreeSurface(bitmap);require(rgb,"Cannot convert shader menu image");
        const auto color=*static_cast<const std::uint32_t*>(rgb->pixels)&0xFFFFFF;SDL_FreeSurface(rgb);
        require(color==0x101A27,"GLSL filter changed menu background/readability");
        press(SDL_CONTROLLER_BUTTON_A);press(SDL_CONTROLLER_BUTTON_DPAD_DOWN);press(SDL_CONTROLLER_BUTTON_DPAD_DOWN);press(SDL_CONTROLLER_BUTTON_A);
        require(presenter.shader_passes()==3 && stored()==std::vector<std::string>{"a.glsl","b.glslp"},"Actual failed shader replaced persisted chain");
        press(SDL_CONTROLLER_BUTTON_B);press(SDL_CONTROLLER_BUTTON_DPAD_DOWN);press(SDL_CONTROLLER_BUTTON_DPAD_DOWN);press(SDL_CONTROLLER_BUTTON_A);
        press(SDL_CONTROLLER_BUTTON_DPAD_DOWN);press(SDL_CONTROLLER_BUTTON_A);
        require(stored()==std::vector<std::string>{"b.glslp","a.glsl"},"Actual shader reorder failed");
        press(SDL_CONTROLLER_BUTTON_DPAD_DOWN);press(SDL_CONTROLLER_BUTTON_DPAD_DOWN);press(SDL_CONTROLLER_BUTTON_A);
        press(SDL_CONTROLLER_BUTTON_DPAD_DOWN);press(SDL_CONTROLLER_BUTTON_DPAD_DOWN);press(SDL_CONTROLLER_BUTTON_A);
        require(presenter.shader_passes()==1 && stored()==std::vector<std::string>{"a.glsl"},"Actual shader removal failed");
        press(SDL_CONTROLLER_BUTTON_DPAD_DOWN);press(SDL_CONTROLLER_BUTTON_A);require(presenter.shader_passes()==0 && stored().empty(),"Actual shader clear failed");
        press(SDL_CONTROLLER_BUTTON_DPAD_UP);press(SDL_CONTROLLER_BUTTON_A);press(SDL_CONTROLLER_BUTTON_DPAD_DOWN);press(SDL_CONTROLLER_BUTTON_A);
        require(presenter.shader_passes()==2 && stored()==std::vector<std::string>{"b.glslp"},"Actual shader preset selection did not persist");
        require(game.export_save(after,error) && before==after,"Shader menu advanced game/audio state");
    }
    {hints();SdlPresenter presenter(true,false,config.string(),{},root.string());require(presenter.shader_passes()==2,"Fresh host did not restore shader chain");}
    std::cout<<"Actual SDL GLSL/preset menu, reorder/remove/clear, compile rollback, unfiltered menu, exact paused state and fresh-host persistence passed\n";
}
#endif
#endif
int main(int argc,char** argv) {
#if SDL_VERSION_ATLEAST(2,24,0)
    try {vita_defaults();require(argc==3 || argc==4,"Expected output, assets and optional external IPS fixture");
        if(argc==4 && std::string(argv[3])=="--refresh-only"){
            std::filesystem::create_directories(argv[1]);refresh_checks(argv[1],argv[2]);return 0;
        }
        checks(argv[1],argv[2]);
#ifdef _WIN32
        escape_checks(argv[1],argv[2]);
#endif
        content_checks(argv[1],argv[2],argc==4 ? argv[3] : "");
        cheat_checks(argv[1],argv[2]);
        difficulty_checks(argv[1],argv[2]);
        feedback_checks(argv[1],argv[2]);
        channel_checks(argv[1],argv[2]);
        fm_checks(argv[1],argv[2]);
#ifdef GOLGO_NATIVE_SHADERS
        shader_checks(argv[1],argv[2]);
#endif
        maze_audio_checks(argv[1],argv[2]);
        health_bar_checks(argv[1],argv[2]);
        screen_fill_checks(argv[1],argv[2]);
        refresh_checks(argv[1],argv[2]);
        wall_memory_checks(argv[1],argv[2]);
#ifdef GOLGO_NATIVE_CAPTURE_FIXTURE_PATH
        map_checks(argv[1],argv[2]);
        overworld_checks(argv[1],argv[2]);
#endif
        std::cout<<"Hidden native SDL mapping, pause/audio, autofire, disconnect and persistence checks passed\n";}
    catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
#else
    std::cout<<"Virtual controller verification requires SDL 2.24 or newer\n";return 77;
#endif
}
