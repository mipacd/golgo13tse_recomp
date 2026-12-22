// KallistiOS host for the same NESRecomp cycle program used on desktop.
// All Dreamcast APIs stay here; the game models remain standard C++17.
#include <kos.h>
#include <dc/maple/controller.h>
#include <dc/maple/vmu.h>
#include <dc/maple/purupuru.h>
#include <dc/sound/stream.h>
#include <dc/sq.h>
extern "C" {
#include "video_module.h"
#include "cyc_core.h"
#include "cyc_run.h"
#include "cyc_recomp.h"
#include "cyc_hooks.h"
#include "cyc_render.h"
#include "cyc_overlay.h"
#include "cyc_state.h"
#include "cyc_ring.h"
}
#include "console_model.hpp"
#include "remaster_menu.hpp"
#include "edge_fill.hpp"
#include "cyc_maze_mode.hpp"
#include "cyc_maze_map.hpp"
#include "cyc_overworld_map.hpp"
#include "cyc_maze_walls.hpp"
#include "cyc_maze_audio.hpp"
#include <array>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <vector>

KOS_INIT_FLAGS(INIT_DEFAULT);
namespace golgo::dreamcast {
using namespace host;
namespace {
constexpr std::uint32_t left_trigger=1u<<16,right_trigger=1u<<17;
constexpr unsigned rate=44100;
alignas(32) std::array<std::uint32_t,640*480> canvas;
alignas(32) std::array<std::uint32_t,465*720> high_scanout;
VideoMode video=VideoMode::Standard480,previous_video=video;
int scan_width=640,scan_height=480;
std::uint64_t video_deadline=0,rumble_deadline=0;
bool running=true,map_open=false,health_bar=false,overworld_enabled=true;
MazeMapDisplay map_display=MazeMapDisplay::Overlay;
std::uint32_t last_buttons=0;
unsigned game_frames=0;
// Small read-only diagnostic record for emulator RAM captures. It separates
// peripheral delivery problems from simulation or presentation performance.
struct ConsoleProbe {
    std::uint32_t loops=0,buttons=0,left=0,right=0,seen_buttons=0,max_left=0,max_right=0,mode=0;
} console_probe;
struct ConsolePerformance {
    std::uint32_t core_us=0,paint_us=0,present_us=0,frames=0;
    std::uint32_t core_peak_us=0;
} console_performance;

// Only accessories on player one's controller receive feedback/HUD data.
maple_device_t* accessory(unsigned unit,unsigned function) {
    auto* dev=maple_enum_dev(0,unit);
    return dev && (dev->info.functions&function) ? dev : nullptr;
}
maple_device_t* rumble_pack() {
    for(unsigned unit=1;unit<=2;++unit)if(auto* dev=accessory(unit,MAPLE_FUNC_PURUPURU))return dev;
    return nullptr;
}
void stop_rumble() {
    if(auto* dev=rumble_pack())purupuru_rumble_raw(dev,0x10);
    rumble_deadline=0;clear_feedback();
}
void output_feedback(bool paused) {
    const auto pulse=take_feedback();auto* dev=rumble_pack();
    if(!dev){rumble_deadline=0;return;}
    const auto now=timer_ms_gettime64();
    if(paused || !vibration_enabled()) {if(rumble_deadline)stop_rumble();return;}
    if(pulse.milliseconds){
        if(purupuru_rumble_raw(dev,rumble_command(pulse))==MAPLE_EOK)rumble_deadline=now+pulse.milliseconds;
    } else if(rumble_deadline && now>=rumble_deadline)stop_rumble();
}
void update_lcd() {
    static std::array<unsigned,2> last_life{~0u,~0u},last_ammo{~0u,~0u};
    static std::array<bool,2> attached{};
    static std::uint64_t next=0;
    const auto now=timer_ms_gettime64();if(now<next)return;next=now+100;
    const auto* ram=cyc_cpu_ram();const unsigned life=ram[0x38]+256u*ram[0x39],ammo=ram[0x3a]+256u*ram[0x3b];
    alignas(4) const auto image=hud_lcd(life,ammo,cyc_overlay_glyph);
    for(unsigned unit=1;unit<=2;++unit){
        auto* dev=accessory(unit,MAPLE_FUNC_LCD);const auto i=unit-1;
        if(!dev){attached[i]=false;continue;}
        if(attached[i] && last_life[i]==life && last_ammo[i]==ammo)continue;
        if(vmu_draw_lcd_rotated(dev,image.data())==MAPLE_EOK){attached[i]=true;last_life[i]=life;last_ammo[i]=ammo;}
    }
}
void set_video(VideoMode mode) {
    vid_set_mode(DM_640x480,PM_RGB0888);
    scan_width=640;scan_height=480;
    if(mode==VideoMode::DreamHal720) {
        STARTUP_720p_VGA(FB_RGB0888);
        scan_width=STARTUP_video_params.fb_width;scan_height=STARTUP_video_params.fb_height;
        vid_mode->width=scan_width;vid_mode->height=scan_height;vid_mode->pm=PM_RGB0888;
    }
    video=mode;
    set_aspect_ratio(mode==VideoMode::Standard480 ? AspectRatio::Native : AspectRatio::Wide16x9);
}
bool restart(char*,std::size_t) {
    cyc_power_on(0);cyc_run_power_on();initialize_edge_capture();
    observe_overworld_frame(true);game_frames=0;stop_rumble();return true;
}

class ConsoleServices final : public MenuServices {
public:
    RemasterMenu* menu=nullptr;
    std::array<std::uint32_t,11> bindings{};
    int capture=-1;bool capture_armed=false;
    ConsoleServices(){reset_mappings();}
    unsigned aspect_ratio_count() const override{return 2;}
    bool supports(MenuFeature feature) const override {
        // AICA exposes stereo, not a discrete 5.1/7.1 output. These unported
        // desktop surfaces are explicitly disabled, never silently accepted.
        return feature!=MenuFeature::SaveStates && feature!=MenuFeature::Shaders &&
          feature!=MenuFeature::Maze3D && feature!=MenuFeature::AudioChannels &&
          feature!=MenuFeature::AudioRendering && feature!=MenuFeature::Keyboard &&
          feature!=MenuFeature::InputSource && feature!=MenuFeature::FrameRate;
    }
    std::string display_setting_name() const override{return "VIDEO OUTPUT";}
    std::string display_label(DisplayMode mode) const override{
        if(vid_check_cable()!=CT_VGA)return "480I / TV CABLE (480P REQUIRES VGA)";
        return mode==DisplayMode::Windowed ? "480P / 4:3" : mode==DisplayMode::Borderless ? "480P / 16:9 ANAMORPHIC" : "720P / DREAMHAL / VGA";
    }
    bool display(DisplayMode mode,std::string& error) override {
        if(vid_check_cable()!=CT_VGA){error="PROGRESSIVE MODES REQUIRE A VGA CABLE";return false;}
        previous_video=video;set_video(static_cast<VideoMode>(mode));video_deadline=timer_ms_gettime64()+10000;
        if(menu)menu->restore_aspect(aspect_ratio());
        return true;
    }
    std::string slot_description(unsigned) const override{return "UNAVAILABLE ON THIS BUILD";}
    bool slot_exists(unsigned) const override{return false;}
    bool save(unsigned,std::string& error) override{error="VMU SAVE STATES NOT PORTED";return false;}
    bool load(unsigned,std::string& error) override{error="VMU SAVE STATES NOT PORTED";return false;}
    void persist(DisplayMode,AutosaveMode) override{}
    void input_source(InputMode) override{}
    void cheats_changed(const CheatSettings& settings) override{set_runtime_cheats(settings);}
    void screen_fill_changed(bool enabled) override{set_screen_fill(enabled);}
    void aspect_changed(AspectRatio value) override{set_aspect_ratio(value);}
    void framerate_changed(FrameRate) override{}
    void audio_channels_changed(AudioChannels) override{}
    std::string audio_status() const override{return " / AICA MONO";}
    void maze_turn_audio_changed(bool value) override{set_maze_audio_correction(value);}
    void vibration_changed(bool enabled) override{set_vibration(enabled);if(!enabled)stop_rumble();}
    bool vibration_available() const override{return rumble_pack()!=nullptr;}
    bool decensor_available() const override{return false;}
    bool decensor_changed(bool,std::string& error) override{error="OPTIONAL IPS LOADING NOT PORTED";return false;}
    std::vector<std::string> shader_files() const override{return {};}
    std::vector<std::string> shader_chain() const override{return {};}
    bool shader_add(const std::string&,std::string& error) override{error="GLSL IS NOT AVAILABLE ON POWERVR";return false;}
    bool shader_edit(unsigned,int,std::string&) override{return false;}
    void shaders_clear() override{}
    void difficulty_changed(Difficulty value) override{set_difficulty(value);}
    void health_bar_changed(bool value) override{health_bar=value;}
    void remember_maze_walls_changed(bool value) override{set_remember_maze_walls(value);}
    void maze_map_changed(MazeMapDisplay value) override{map_display=value;map_open=false;}
    void overworld_map_changed(bool value) override{overworld_enabled=value;map_open=false;}
    bool start_act(unsigned index,std::string& error) override{leave_maze_mode();return host::start_act(index,restart,error);}
    bool start_maze(MazeSelection selection,std::string& error) override{
        const auto saved=runtime_cheats();
        if(selection.challenge){set_runtime_cheats({});set_remember_maze_walls(true);map_open=false;}
        if(!start_maze_mode(selection,restart,error)){set_runtime_cheats(saved);return false;}
        return true;
    }
    bool maze_challenge_active() const override{return maze_challenge();}
    void end_maze() override{leave_maze_mode();restart(nullptr,0);}
    void quit() override{running=false;}
    std::string mapping_label(unsigned action,bool) const override{
        if(action>=bindings.size() || !bindings[action])return "UNBOUND";
        const std::pair<std::uint32_t,const char*> names[]={{CONT_A,"A"},{CONT_B,"B"},{CONT_X,"X"},{CONT_Y,"Y"},{CONT_START,"START"},{CONT_DPAD_UP,"UP"},{CONT_DPAD_DOWN,"DOWN"},{CONT_DPAD_LEFT,"LEFT"},{CONT_DPAD_RIGHT,"RIGHT"},{left_trigger,"LEFT TRIGGER"},{right_trigger,"RIGHT TRIGGER"}};
        for(const auto& name:names)if(name.first==bindings[action])return name.second;
        return "BUTTON";
    }
    void begin_mapping(unsigned action,bool controller) override{if(controller){capture=static_cast<int>(action);capture_armed=false;}}
    void cancel_mapping() override{capture=-1;capture_armed=false;}
    void reset_mappings() override{bindings={CONT_A,CONT_X,CONT_Y,CONT_START,CONT_DPAD_UP,CONT_DPAD_DOWN,CONT_DPAD_LEFT,CONT_DPAD_RIGHT,left_trigger,right_trigger,CONT_B};}
    void capture_input(std::uint32_t buttons){
        if(capture<0)return;
        if(!buttons){capture_armed=true;return;}
        if(!capture_armed)return;
        const auto button=buttons&(~buttons+1u);
        for(auto& binding:bindings)if(binding==button)binding=0;
        bindings[static_cast<unsigned>(capture)]=button;capture=-1;
        menu->mapping_finished("CONTROLLER BUTTON MAPPED");
    }
} services;

// Audio callbacks run synchronously in snd_stream_poll on this host thread.
// KOS calls its callback parameters "samples", but snd_stream.c passes BYTES.
class AudioStream {
    std::array<std::int16_t,16384> queue{};
    alignas(32) std::array<std::int16_t,8192> transfer{};
    std::size_t head=0,count=0;
    snd_stream_hnd_t handle=SND_STREAM_INVALID;
    static AudioStream* instance;
    static void* callback(snd_stream_hnd_t,int bytes,int* received){
        auto& self=*instance;const auto n=std::min<std::size_t>(std::max(0,bytes)/2,self.transfer.size());
        for(std::size_t i=0;i<n;++i){self.transfer[i]=self.count ? self.queue[self.head] : 0;if(self.count){self.head=(self.head+1)%self.queue.size();--self.count;}}
        *received=static_cast<int>(n*2);return self.transfer.data();
    }
public:
    bool initialize(){instance=this;if(snd_stream_init()!=0)return false;handle=snd_stream_alloc(callback,4096);return handle!=SND_STREAM_INVALID;}
    void start(){if(handle!=SND_STREAM_INVALID)snd_stream_start(handle,rate,0);}
    void collect(){std::int16_t samples[1024];std::size_t n;while((n=cyc_audio_read(samples,1024)))for(std::size_t i=0;i<n;++i){if(count==queue.size()){head=(head+1)%queue.size();--count;}queue[(head+count++)%queue.size()]=samples[i];}}
    void poll(bool paused){if(handle!=SND_STREAM_INVALID){snd_stream_volume(handle,paused ? 0 : 255);if(paused){count=0;head=0;}snd_stream_poll(handle);}}
    void shutdown(){if(handle!=SND_STREAM_INVALID){snd_stream_stop(handle);snd_stream_destroy(handle);}snd_stream_shutdown();}
} audio;
AudioStream* AudioStream::instance=nullptr;

void text(int x,int y,int scale,unsigned color,const std::string& value){cyc_overlay_text(canvas.data(),640,480,x,y,scale,color,value.c_str());}
void paint_menu(const RemasterMenu& menu) {
    std::fill(canvas.begin(),canvas.end(),0xff101923u);
    text(20,20,3,0x6ce4c9,menu.title());
    const auto rows=menu.rows();const unsigned first=menu.selected()<10 ? 0 : menu.selected()-9;
    for(unsigned i=first;i<rows.size() && i<first+10;++i){
        const int y=55+int(i-first)*34;const auto& row=rows[i];
        text(20,y,3,i==menu.selected() ? 0xffd463 : row.enabled ? 0xffffff : 0x6c737b,(i==menu.selected() ? "> " : "  ")+row.label);
        text(44,y+18,2,row.enabled ? 0x9fb9c9 : 0x6c737b,row.value);
    }
    text(20,405,2,0xffd463,menu.message().substr(0,74));
    text(20,439,2,0xffffff,"A: SELECT  B: BACK  LEFT TRIGGER: MENU");
    text(20,459,2,0x9fb9c9,"START + BOTH TRIGGERS: RECOVER MENU");
}
void paint_game() {
    int width=0,height=0;const auto* original=cyc_render_present(&width,&height);
    const auto* picture=present_screen(original,width,height);
    const bool extended=current_screen_layout().extended;
    const auto rect=picture_rect(video,extended);
    std::fill(canvas.begin(),canvas.end(),0xff000000u);
    std::array<unsigned,640> source_x{};
    for(int x=0;x<rect.width;++x)source_x[x]=x*width/rect.width;
    int previous_y=-1;
    for(int y=0;y<rect.height;++y){
        const int source_y=y*height/rect.height;
        auto* dst=canvas.data()+(y+rect.y)*640+rect.x;
        if(source_y==previous_y)std::copy_n(dst-640,rect.width,dst);
        else {const auto* row=picture+source_y*width;for(int x=0;x<rect.width;++x)dst[x]=row[source_x[x]];}
        previous_y=source_y;
    }
    if(health_bar){const auto* r=cyc_cpu_ram();const unsigned hp=r[0x38]+256u*r[0x39];const int length=health_bar_width(hp)*rect.width/width;for(int y=48;y<56;++y)for(int x=0;x<length && rect.x+35+x<640;++x)canvas[y*640+rect.x+35+x]=0xff000000u|health_bar_color(hp);}
    if(maze_run().active){text(240,450,3,0xffffff,maze_time(maze_run().frames));}
    const bool show_maze=maze_map().available() && !maze_challenge() && map_display!=MazeMapDisplay::Off && (map_open || (map_display==MazeMapDisplay::Sidebar && video!=VideoMode::Standard480));
    if(show_maze){
        if(map_open){std::fill(canvas.begin(),canvas.end(),0xff101923u);text(20,12,3,0x6ce4c9,"MAZE MAP  "+maze_zone_label());paint_maze_map(maze_map(),canvas.data(),640,480,35,55,570,355);}
        else paint_maze_map(maze_map(),canvas.data(),640,480,565,100,74,260);
        if(maze_run().active)text(map_open ? 200 : 558,map_open ? 441 : 390,map_open ? 3 : 1,0xffffff,maze_password(maze_run().selection));
    } else if(map_open && overworld_map().available()){
        std::fill(canvas.begin(),canvas.end(),0xff101923u);text(20,12,3,0x6ce4c9,"OVERWORLD MAP");
        const auto& map=overworld_map();int minx=0,miny=0,maxx=1,maxy=1;
        for(const auto& room:map.rooms()){minx=std::min(minx,room.x);miny=std::min(miny,room.y);maxx=std::max(maxx,room.x+int(room.cells));maxy=std::max(maxy,room.y+1);}
        const int cell=std::max(2,std::min({28,560/(maxx-minx),340/(maxy-miny)}));
        for(const auto& room:map.rooms())for(unsigned c=0;c<room.cells;++c)if(room.discovered&(1u<<c)){
            const int x=35+(room.x-minx+int(c))*cell,y=65+(room.y-miny)*cell;
            for(int dy=1;dy<cell-1;++dy)for(int dx=1;dx<cell-1;++dx)if(x+dx<640 && y+dy<480)canvas[(y+dy)*640+x+dx]=0xff426778;
            if(room.area==map.current_area() && c==map.current_cell())for(int dy=-2;dy<=2;++dy)for(int dx=-2;dx<=2;++dx){const int px=x+cell/2+dx,py=y+cell/2+dy;if(px>=0 && px<640 && py>=0 && py<480)canvas[py*640+px]=0xffff4545;}
        }
    }
    if(maze_run().finished){std::fill(canvas.begin(),canvas.end(),0xff101923u);text(160,125,4,0x6ce4c9,maze_run().won ? "MAZE COMPLETE" : "RUN ENDED");text(160,190,3,0xffffff,maze_time(maze_run().frames));text(160,230,3,0xffffff,maze_challenge() ? "CHALLENGE ON" : "CHALLENGE OFF");text(160,270,3,0xffd463,maze_password(maze_run().selection));text(100,370,2,0xffffff,"LEFT TRIGGER: MENU / CHOOSE ANOTHER MAZE");}
}
void present() {
    // Render into RAM first; copy to the hidden framebuffer, then flip only
    // at vertical blank. Two buffers fit comfortably in 8 MiB of VRAM.
    static unsigned back=1;const auto bytes=unsigned(scan_width*scan_height*4);const auto stride=(bytes+31u)&~31u;
    const auto* source=canvas.data();
    if(scan_width!=640 || scan_height!=480){
        std::array<unsigned,465> source_x{};
        for(int x=0;x<scan_width;++x)source_x[x]=x*640/scan_width;
        int previous_y=-1;
        for(int y=0;y<scan_height;++y){
            const int source_y=y*480/scan_height;auto* row_out=high_scanout.data()+y*scan_width;
            if(source_y==previous_y)std::copy_n(row_out-scan_width,scan_width,row_out);
            else {const auto* row=canvas.data()+source_y*640;for(int x=0;x<scan_width;++x)row_out[x]=row[source_x[x]];}
            previous_y=source_y;
        }
        source=high_scanout.data();
    }
    // SH-4 has no integer divide instruction. Scaling uses lookup indices
    // above, and store queues move a complete aligned frame to VRAM.
    sq_cpy(reinterpret_cast<void*>(0xa5000000u+back*stride),source,bytes);
    vid_waitvbl();vid_set_start(back*stride);back^=1;
}
void game_frame(std::uint8_t buttons) {
    const auto started=timer_us_gettime64();
    begin_screen_frame();seed_empty_cheat_counters();cyc_set_controller(0,buttons);cyc_set_controller(1,0);
    cyc_run_frame();cyc_render_frame_done();observe_difficulty();observe_maze_mode();observe_destroyed_maze_walls();observe_maze_frame();observe_overworld_frame(false);audio.collect();++game_frames;
    console_performance.core_us=static_cast<std::uint32_t>(timer_us_gettime64()-started);
    console_performance.core_peak_us=std::max(console_performance.core_peak_us,console_performance.core_us);
    console_performance.frames=game_frames;
    if(game_frames%300==0)std::printf("[performance] frame=%u core_us=%u peak_us=%u paint_us=%u present_us=%u\n",
        game_frames,console_performance.core_us,console_performance.core_peak_us,
        console_performance.paint_us,console_performance.present_us);
}
}
int run() {
    cyc_ring_muted=1; // Developer history is not needed in the console build.
    STARTUP_Adopt_KOS_Video(vid_check_cable(),0);
    set_video(VideoMode::Standard480);
    auto* file=std::fopen("/cd/golgo13tse.nes","rb");
    if(!file){text(20,80,3,0xff8080,"MISSING /CD/GOLGO13TSE.NES");present();thd_sleep(6000);return 1;}
    std::fseek(file,0,SEEK_END);const auto size=std::ftell(file);std::rewind(file);
    std::vector<std::uint8_t> rom(size>0 && size<=1024*1024 ? size : 0);
    const bool read=!rom.empty() && std::fread(rom.data(),1,rom.size(),file)==rom.size();std::fclose(file);
    if(!read || !cyc_load_ines(rom.data(),rom.size()) || cyc_prg_hash()!=cyc_native_prg_hash || !cyc_hooks_validate()){
        text(20,80,3,0xff8080,"ROM IDENTITY / HOOK VALIDATION FAILED");present();thd_sleep(6000);return 2;
    }
    rom.clear();rom.shrink_to_fit();
    initialize_maze_mode();initialize_maze_audio_trace();
    set_maze_audio_correction(true);set_vibration(false);restart(nullptr,0);cyc_audio_enable(rate);
    RemasterMenu menu(services);services.menu=&menu;menu.restore_maze_turn_audio(true);menu.restore_input(InputMode::Controller);
    const bool sound=audio.initialize();for(int i=0;i<4;++i)game_frame(0);if(sound)audio.start();
    AutofireButton autofire;bool release=false;auto deadline=timer_us_gettime64();
    while(running){
        auto* controller=maple_enum_dev(0,0);auto* state=controller && (controller->info.functions&MAPLE_FUNC_CONTROLLER) ? static_cast<cont_state_t*>(maple_dev_status(controller)) : nullptr;
        std::uint32_t buttons=state ? state->buttons : 0;
        if(state){if(state->ltrig>64)buttons|=left_trigger;if(state->rtrig>64)buttons|=right_trigger;}
        ++console_probe.loops;console_probe.buttons=buttons;
        console_probe.left=state ? state->ltrig : 0;console_probe.right=state ? state->rtrig : 0;
        console_probe.seen_buttons|=buttons;console_probe.max_left=std::max(console_probe.max_left,console_probe.left);
        console_probe.max_right=std::max(console_probe.max_right,console_probe.right);console_probe.mode=static_cast<unsigned>(video);
        const auto pressed=buttons&~last_buttons;last_buttons=buttons;
        const bool recovery=(buttons&(CONT_START|left_trigger|right_trigger))==(CONT_START|left_trigger|right_trigger);
        if(video_deadline){
            if((pressed&CONT_B) || timer_ms_gettime64()>=video_deadline){set_video(previous_video);video_deadline=0;menu.sync_display(static_cast<DisplayMode>(video));menu.restore_aspect(aspect_ratio());}
            else if(pressed&CONT_A)video_deadline=0;
        } else if(services.capture>=0){services.capture_input(buttons);release=true;}
        else if((pressed&services.bindings[8]) || (recovery && !menu.open())){if(map_open)map_open=false;else menu.input(MenuInput::Toggle);release=true;stop_rumble();}
        else if(menu.open()){
            const std::pair<std::uint32_t,MenuInput> keys[]={{CONT_DPAD_UP,MenuInput::Up},{CONT_DPAD_DOWN,MenuInput::Down},{CONT_DPAD_LEFT,MenuInput::Left},{CONT_DPAD_RIGHT,MenuInput::Right},{CONT_A,MenuInput::Accept},{CONT_B,MenuInput::Back}};
            for(const auto& key:keys)if(pressed&key.first)menu.input(key.second);
            release=true;
        } else if(pressed&services.bindings[10]){
            const bool maze=maze_map().available() && !maze_challenge() && map_display!=MazeMapDisplay::Off;
            if(maze || (overworld_enabled && overworld_map().available()))map_open=!map_open;
            release=true;stop_rumble();
        }
        const bool paused=menu.open() || map_open || maze_run().finished || video_deadline || !state;
        if(!buttons)release=false;
        const auto now=timer_us_gettime64();
        if(paused)deadline=now;
        else {
            std::uint8_t nes=0;for(unsigned i=0;i<8;++i)if(buttons&services.bindings[i])nes|=std::uint8_t(0x80u>>i);
            nes=autofire.apply(nes,(buttons&services.bindings[9])!=0,release);
            unsigned catchup=0;
            while(now>=deadline && catchup++<2){game_frame(release ? 0 : nes);deadline+=static_cast<std::uint64_t>(cyc_frame_seconds()*1000000.0);menu.tick(16);}
            if(now>deadline+100000)deadline=now; // Avoid an unbounded spiral on slow hardware.
        }
        audio.poll(paused);output_feedback(paused);update_lcd();
        const auto paint_started=timer_us_gettime64();
        if(menu.open())paint_menu(menu);else paint_game();
        if(video_deadline){text(30,410,3,0xffd463,"A: KEEP VIDEO / B: REVERT");text(30,440,2,0xffffff,"AUTO REVERT AFTER 10 SECONDS");}
        if(!state)text(60,220,3,0xffd463,"CONNECT CONTROLLER TO PORT A");
        console_performance.paint_us=static_cast<std::uint32_t>(timer_us_gettime64()-paint_started);
        const auto present_started=timer_us_gettime64();
        present();
        console_performance.present_us=static_cast<std::uint32_t>(timer_us_gettime64()-present_started);
        // Raw framebuffer scanout does not wait on the PVR worker. Yield
        // explicitly so Maple's status worker can publish fresh input.
        thd_pass();
    }
    stop_rumble();audio.shutdown();shutdown_maze_audio_trace();vid_set_mode(DM_640x480,PM_RGB565);return 0;
}
}
int main(int,char**){return golgo::dreamcast::run();}
