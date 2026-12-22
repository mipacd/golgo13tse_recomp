// KallistiOS adapter for the frame-level C++ game. No reference runtime,
// generated instruction banks, CPU interpreter, SDL or FM renderer is used.
#include <kos.h>
#include <dc/maple/controller.h>
#include <dc/maple/vmu.h>
#include <dc/maple/purupuru.h>
#include <dc/sound/stream.h>
#include "frame_runtime.hpp"
#include "maze_run_overlay.hpp"
#include "console_policy.hpp"
#include "console_model.hpp"
#ifdef GOLGO_NATIVE_DC_DIAGNOSTICS
#include "diagnostic_lcd.hpp"
#endif
#include "native_probe.hpp"
#include "maze_gpu_probe.hpp"
#include "tile_renderer.hpp"
#include "input_host.hpp"
#include "video_output.hpp"
#include "console_viewport.hpp"
#include "linear_surface.h"
#include "content_assets.hpp"
#include "pcm_queue.hpp"
#include <algorithm>
#include <array>
#include <cstdio>
#include <memory>
#include <stdexcept>
#include <vector>

KOS_INIT_FLAGS(INIT_DEFAULT);
extern "C" {volatile NativeConsoleProbe golgo_native_console_probe{};}
extern "C" {volatile NativeMazeGpuProbe golgo_native_maze_gpu_probe{};}
extern "C" {
struct NativeViewProbe {
    std::uint32_t magic=0x47565731,version=2,aspect=0,canvas_width=320;
    std::uint32_t wide_active=0,wide_frames=0,sidebar_rectangles=0;
    std::uint32_t output_mode=0,output_width=640,output_height=480,output_bands=1,output_surfaces=0;
};
volatile NativeViewProbe golgo_native_view_probe{};
#ifdef GOLGO_NATIVE_DC_DIAGNOSTICS
struct NativeSoundProbe {
    std::uint32_t magic=0x47535031,version=1,peak=0,iterations=0;
    std::uint32_t exceptions=0,exception_pc=0,fpscr=0,enabled=0;
};
volatile NativeSoundProbe golgo_native_sound_probe{};
struct NativeMazeTimingProbe {
    std::uint32_t magic=0x474d5431,version=1,mesh_us=0,artwork_us=0,submit_us=0;
    std::uint32_t geometry_builds=0,native_quads=0,native_layers=0;
};
volatile NativeMazeTimingProbe golgo_native_maze_timing_probe{};
#endif
}
namespace {
using namespace golgo13::native;
constexpr unsigned rate=44100;
#ifdef GOLGO_NATIVE_DC_DIAGNOSTICS
void record_fpu_fault(irq_t,irq_context_t* context,void*) {
    ++golgo_native_sound_probe.exceptions;
    golgo_native_sound_probe.exception_pc=context->pc;
    // Preserve the pinned SDK's default EXC_FPU behavior (irq_def_fpu).
    context->pc+=2;
}
#endif
alignas(32) std::array<std::uint16_t,256*256> texture_pixels{};

std::vector<std::uint8_t> asset(const char* path) {
    auto* file=std::fopen(path,"rb");if(!file)throw std::runtime_error(path);
    std::vector<std::uint8_t> bytes(131072);
    const bool good=std::fread(bytes.data(),1,bytes.size(),file)==bytes.size() && std::fgetc(file)==EOF;
    std::fclose(file);if(!good)throw std::runtime_error("Invalid native asset size");return bytes;
}
void text(unsigned x,unsigned y,unsigned scale,const char* value,std::uint16_t color=0xFFFF) {
    for(;*value;++value,x+=4*scale)if(const auto* glyph=console_glyph(*value))
        for(unsigned row=0;row<5;++row)for(unsigned col=0;col<3;++col)if(glyph[row]&(4>>col))
            for(unsigned dy=0;dy<scale;++dy)for(unsigned dx=0;dx<scale;++dx) {
                const auto px=x+col*scale+dx,py=y+row*scale+dy;
                if(px<256 && py<240)texture_pixels[py*256+px]=color;
            }
}
class VideoOutput {
    golgo13::dreamcast::VideoOutput scanout_;
    golgo13::dreamcast::TileRenderer tiles_;
    pvr_ptr_t texture_=nullptr;
    pvr_poly_hdr_t header_{};
    bool initialized_=false;
    bool maze_enabled_=false;
    golgo::host::MazeCameraTracker maze_camera_;
    golgo::host::MazeSceneBuilder maze_builder_;
    SideScrollFrame wide_frame_;
    MazeMapOverlay sidebar_;
    void view_policy(){
        tiles_.set_aspect(wide_frame_.aspect());tiles_.set_sidebar(nullptr);
        auto& probe=golgo_native_view_probe;probe.aspect=static_cast<unsigned>(wide_frame_.aspect());
        probe.canvas_width=probe.aspect==1 ? 427 : probe.aspect==2 ? 560 : 320;
        probe.wide_active=0;probe.sidebar_rectangles=0;
        probe.output_mode=static_cast<unsigned>(scanout_.mode());probe.output_width=scanout_.width();
        probe.output_height=scanout_.height();probe.output_bands=scanout_.bands();probe.output_surfaces=golgo_pvr_linear_surfaces();
    }
public:
    bool set_display(golgo::host::DisplayMode mode,std::string& error){return scanout_.set_mode(static_cast<golgo13::dreamcast::VideoMode>(mode),error);}
    SideScrollFrame& sidescroll_frame(){return wide_frame_;}
    bool initialize_tiles(const golgo13::decomp::NativeCartridgeImage& image) {return tiles_.initialize(image);}
    void maze_enabled(bool enabled){maze_enabled_=enabled;reset_maze();golgo_native_maze_gpu_probe.enabled=enabled;}
    void reset_maze(){maze_camera_.reset();maze_builder_.reset();}
    void present_tiles(const FrameRuntime& game,const TileFrame& frame,const MazeRunOverlay& run,golgo::host::MazeMapDisplay map_mode) {
        view_policy();
        if(tiles_.present_sidescroll(wide_frame_,game.display().health_bar())){golgo_native_view_probe.wide_active=1;++golgo_native_view_probe.wide_frames;return;}
        if(wide_frame_.aspect()!=golgo::host::AspectRatio::Native && map_mode==golgo::host::MazeMapDisplay::Sidebar && !game.gameplay_rules().challenge){
            const auto* selection=game.maze_run_selection();
            const unsigned width=wide_frame_.aspect()==golgo::host::AspectRatio::Wide16x9 ? 53 : 120;
            sidebar_.update_sidebar(game.maze_map_state(),width,selection ? golgo::host::maze_password(*selection) : std::string{});
            tiles_.set_sidebar(&sidebar_);
            golgo_native_view_probe.sidebar_rectangles=sidebar_.rectangles().size();
        }else sidebar_.clear();
        if(maze_enabled_){
            const auto input=game.maze_scene(frame);
            if(input.active){
#ifdef GOLGO_NATIVE_DC_DIAGNOSTICS
                const auto mesh_started=timer_us_gettime64();
#endif
                const auto& scene=maze_builder_.update(input,
                    maze_camera_.update(input,golgo_native_console_probe.frame_sequence/2),{3,1024});
#ifdef GOLGO_NATIVE_DC_DIAGNOSTICS
                const auto artwork_started=timer_us_gettime64();
                golgo_native_maze_timing_probe.mesh_us=artwork_started-mesh_started;
                golgo_native_maze_timing_probe.geometry_builds=maze_builder_.geometry_builds();
#endif
                const auto artwork=maze_sprite_overlay(frame,game.active_assets().character_data(),
                    maze_sprite_policy(game.session().scene().maze().state()));
#ifdef GOLGO_NATIVE_DC_DIAGNOSTICS
                const auto submit_started=timer_us_gettime64();
                golgo_native_maze_timing_probe.artwork_us=submit_started-artwork_started;
#endif
                const bool presented=tiles_.present_maze(scene,artwork,game.display().health_bar(),run.rectangles());
#ifdef GOLGO_NATIVE_DC_DIAGNOSTICS
                golgo_native_maze_timing_probe.submit_us=timer_us_gettime64()-submit_started;
                unsigned quads=0,layers=0;for(const auto& band:frame.bands()){quads+=band.quads.size();layers+=band.sprite_layers.size();}
                golgo_native_maze_timing_probe.native_quads=quads;golgo_native_maze_timing_probe.native_layers=layers;
#endif
                if(presented){
                    const auto& stats=tiles_.maze_stats();auto& probe=golgo_native_maze_gpu_probe;
                    probe.active=1;++probe.presentations;probe.triangles=stats.triangles;probe.tiles=stats.tiles;
                    probe.rectangles=stats.rectangles;probe.truncated=stats.truncated;
                    probe.floor=input.floor;probe.x=input.x;probe.y=input.y;probe.facing=input.facing;
                    probe.lasers=input.laser_count;probe.fall=input.fall.active;probe.drop_wall=static_cast<unsigned>(input.drop_wall);
                    return;
                }
                if(tiles_.maze_stats().budget_exceeded)++golgo_native_maze_gpu_probe.budget_failures;
            }else reset_maze();
        }
        tiles_.present(frame,game.display().health_bar(),run.rectangles());
    }
    void present_map(const MazeMapOverlay& overlay,const MazeRunOverlay& run) {view_policy();tiles_.present_map(overlay,run.rectangles());}
    void present_run(const MazeRunOverlay& run) {view_policy();tiles_.present_overlay(run.rectangles());}
    bool initialize() {
        // KOS selects the safe TV/VGA timing for the attached cable.
        vid_set_mode(DM_640x480,PM_RGB565);
        // Defaults enable only opaque/translucent lists. Tiles use hardware
        // alpha testing, so explicitly allocate punch-through bins as well.
        pvr_init_params_t parameters{};
        parameters.opb_sizes[PVR_LIST_OP_POLY]=PVR_BINSIZE_32;
        parameters.opb_sizes[PVR_LIST_PT_POLY]=PVR_BINSIZE_32;
        parameters.vertex_buf_size=1024*1024;parameters.opb_overflow_count=2;
        if(pvr_init(&parameters)!=0)return false;
        initialized_=true;
        tiles_.set_output(&scanout_);
        texture_=pvr_mem_malloc(texture_pixels.size()*2);if(!texture_)return false;
        pvr_poly_cxt_t context;
        pvr_poly_cxt_txr(&context,PVR_LIST_OP_POLY,PVR_TXRFMT_RGB565|PVR_TXRFMT_NONTWIDDLED,
            256,256,texture_,PVR_FILTER_NONE);
        context.gen.culling=PVR_CULLING_NONE;pvr_poly_compile(&header_,&context);
        pvr_set_bg_color(0,0,0);return true;
    }
    void present() {
        // PowerVR scales the original 2D image. This is not a software 3D
        // maze fallback. The separate geometry path handles 3D mazes.
        pvr_wait_ready();pvr_txr_load(texture_pixels.data(),texture_,texture_pixels.size()*2);
        view_policy();const auto pane=tiles_.native_pane();
        const golgo::host::ConsoleViewport viewport(static_cast<golgo::host::ConsoleDisplay>(scanout_.mode()));
        for(unsigned band=0;band<scanout_.bands();++band){
        if(!scanout_.begin_band(band))throw std::runtime_error("Native UI output rejected");
        pvr_list_begin(PVR_LIST_OP_POLY);pvr_prim(&header_,sizeof(header_));
        const auto first=viewport.point(pane[0],pane[1],band),last=viewport.point(pane[0]+pane[2],pane[1]+pane[3],band);
        pvr_vertex_t vertex{};vertex.flags=PVR_CMD_VERTEX;vertex.z=1;vertex.argb=0xFFFFFFFF;
        vertex.x=first[0];vertex.y=first[1];vertex.u=0;vertex.v=0;pvr_prim(&vertex,sizeof(vertex));
        vertex.x=last[0];vertex.u=1;pvr_prim(&vertex,sizeof(vertex));
        vertex.x=first[0];vertex.y=last[1];vertex.u=0;vertex.v=240.f/256;pvr_prim(&vertex,sizeof(vertex));
        vertex.flags=PVR_CMD_VERTEX_EOL;vertex.x=last[0];vertex.u=1;pvr_prim(&vertex,sizeof(vertex));
        pvr_list_finish();if(!scanout_.finish_band())throw std::runtime_error("Native UI output failed");
        }
        scanout_.finish_frame();
    }
    void shutdown() {
        if(!initialized_)return;
        tiles_.shutdown();
        if(texture_){pvr_wait_ready();pvr_mem_free(texture_);texture_=nullptr;}
        scanout_.shutdown();
        pvr_shutdown();initialized_=false;
    }
    ~VideoOutput() {shutdown();}
};
class AudioOutput {
    // PCM16: 8192 frames per speaker provide a 186 ms hardware ring. KOS polls
    // in half-buffer transfers. The old 4096-byte ring wrapped in 46 ms,
    // shorter than slow/catch-up frames, losing the play-position history.
    static constexpr unsigned stream_bytes=16384;
    static constexpr unsigned prefill_frames=stream_bytes/2;
    PcmFrameQueue queue_;
    golgo::host::AudioExpander expander_;
    // KOS requests the next callback before waiting for the previous DMA.
    // In mono it transfers directly from our returned pointer, so keep that
    // buffer untouched until a later fill has passed KOS's transfer mutex.
    // Alternating two aligned buffers also covers the two startup fills.
    alignas(32) std::array<std::array<std::int16_t,16384>,2> transfer_{};
    unsigned next_transfer_=0;
    snd_stream_hnd_t handle_=SND_STREAM_INVALID;
    bool started_=false;
    bool initialized_=false;
    static AudioOutput* active_;
    static void* callback(snd_stream_hnd_t,int bytes,int* received) {
        auto& self=*active_;const auto channels=self.queue_.channels();
        auto& transfer=self.transfer_[self.next_transfer_];
        self.next_transfer_^=1;
        const auto frames=std::min<unsigned>(std::max(0,bytes)/(2*channels),transfer.size()/channels);
        golgo_native_console_probe.audio_underflows+=self.queue_.read(transfer.data(),frames);
        *received=frames*channels*2;return transfer.data();
    }
public:
    unsigned queued_frames() const noexcept {return queue_.frames();}
    bool initialize() {
        active_=this;if(snd_stream_init()!=0)return false;
        initialized_=true;
        handle_=snd_stream_alloc(callback,stream_bytes);return handle_!=SND_STREAM_INVALID;
    }
    void append(const std::vector<std::int16_t>& pcm) {
        std::size_t samples=0;const auto* output=expander_.process(pcm.data(),pcm.size(),samples);
        golgo_native_console_probe.audio_overflows+=queue_.append(output,pcm.size());
        if(queue_.channels()==2)for(std::size_t i=0;i<pcm.size();++i)
            if(output[i*2]!=output[i*2+1])++golgo_native_console_probe.stereo_frames;
        golgo_native_console_probe.audio_samples+=pcm.size();
    }
    bool configure(golgo::host::AudioChannels layout,std::string& error) {
        if(static_cast<unsigned>(layout)>1){error="AICA SUPPORTS MONO / STEREO";return false;}
        const unsigned channels=golgo::host::audio_channel_count(layout);
        if(channels!=queue_.channels()) {
            poll(true);queue_.configure(channels);expander_.configure(rate,channels);
        }
        golgo_native_console_probe.audio_channels=channels;return true;
    }
    void poll(bool paused) {
        if(handle_==SND_STREAM_INVALID)return;
        if(paused) {
            if(started_){snd_stream_volume(handle_,0);snd_stream_stop(handle_);started_=false;}
            queue_.clear();expander_.reset();return;
        }
        if(!started_ && queue_.frames()>=prefill_frames){
            snd_stream_start(handle_,rate,queue_.channels()==2);
            // A paused stream was explicitly muted before stopping. Restore
            // its volume when resuming after menus, loads or device changes.
            snd_stream_volume(handle_,255);
            started_=true;
        }
        if(started_)snd_stream_poll(handle_);
    }
    void shutdown() {
        if(!initialized_)return;
        if(handle_!=SND_STREAM_INVALID){snd_stream_stop(handle_);snd_stream_destroy(handle_);handle_=SND_STREAM_INVALID;}
        snd_stream_shutdown();initialized_=false;
    }
    ~AudioOutput() {shutdown();}
};
AudioOutput* AudioOutput::active_=nullptr;
void lcd(const FrameRuntime& game,unsigned queued_audio_frames) {
    static std::array<unsigned,2> previous_life{{~0u,~0u}},previous_ammo{{~0u,~0u}};
    static std::array<bool,2> attached{};static std::uint64_t deadline=0;
    const auto now=timer_ms_gettime64();if(now<deadline)return;deadline=now+100;
    const auto life=game.session().scene().vitals().state().health;
    const auto& sprites=game.session().scene().sprites().state();
    const unsigned ammo=sprites.ammo_low+256u*sprites.ammo_high;
    auto image=golgo::dreamcast::hud_lcd(life,ammo,console_glyph);
#ifdef GOLGO_NATIVE_DC_DIAGNOSTICS
    static std::uint64_t sampled_at=0;
    static unsigned previous_updates=0,previous_underflows=0;
    static std::array<unsigned,4> values{};
    static std::array<unsigned,4> detail{};
    static std::array<unsigned,4> sound_detail{};
    static std::array<unsigned,4> maze_detail{};
    static unsigned previous_exceptions=0;
    static golgo::dreamcast::LcdImage last_image{};
    const bool sample_due=now-sampled_at>=1000;
    if(sample_due){
        const auto elapsed=now-sampled_at;
        const unsigned updates=golgo_native_console_probe.updates;
        const unsigned underflows=golgo_native_console_probe.audio_underflows;
        values[0]=updates>=previous_updates ? unsigned((updates-previous_updates)*1000ull/elapsed) : 0;
        values[1]=golgo_native_console_probe.core_us/1000;
        values[2]=golgo_native_console_probe.present_us/1000;
        values[3]=unsigned((underflows-previous_underflows)*10ull/elapsed);
        detail={golgo_native_console_probe.logic_us/1000,
            golgo_native_console_probe.display_us/1000,
            golgo_native_console_probe.audio_us/1000,queued_audio_frames};
        const auto exceptions=golgo_native_sound_probe.exceptions;
        sound_detail={golgo_native_sound_probe.peak,golgo_native_sound_probe.iterations,
            unsigned((exceptions-previous_exceptions)*1000ull/elapsed),golgo_native_sound_probe.enabled};
        previous_exceptions=exceptions;
        maze_detail={golgo_native_maze_timing_probe.mesh_us/1000,golgo_native_maze_timing_probe.artwork_us/1000,
            golgo_native_maze_timing_probe.submit_us/1000,golgo_native_maze_timing_probe.geometry_builds};
        previous_updates=updates;previous_underflows=underflows;sampled_at=now;
    }
    const bool sound_page=(now/4000)&1;
    const bool maze_page=sound_page && golgo_native_maze_gpu_probe.active;
    image=golgo::dreamcast::diagnostic_lcd(values,console_glyph,
        maze_page ? &maze_detail : sound_page ? &sound_detail : &detail,sound_page,maze_page);
    const bool changed=image!=last_image;
    last_image=image;
#endif
    golgo_native_console_probe.life=life;golgo_native_console_probe.bullets=ammo;
    golgo_native_console_probe.rumble_attached=0;
    for(unsigned unit=1;unit<=2;++unit) {
        auto* device=maple_enum_dev(0,unit);const auto index=unit-1;
        if(device && (device->info.functions&MAPLE_FUNC_PURUPURU))golgo_native_console_probe.rumble_attached=1;
        if(!device || !(device->info.functions&MAPLE_FUNC_LCD)){attached[index]=false;continue;}
#ifdef GOLGO_NATIVE_DC_DIAGNOSTICS
        if(attached[index] && !changed)continue;
#else
        if(attached[index] && previous_life[index]==life && previous_ammo[index]==ammo)continue;
#endif
        if(vmu_draw_lcd_rotated(device,image.data())==MAPLE_EOK){attached[index]=true;previous_life[index]=life;previous_ammo[index]=ammo;}
    }
}
void log_probe() {
    const auto& p=golgo_native_console_probe;
    std::printf("[native] updates=%lu core_us=%lu peak_us=%lu present_us=%lu route=%lu phase=%lu room=%lu\n",
        static_cast<unsigned long>(p.updates),static_cast<unsigned long>(p.core_us),static_cast<unsigned long>(p.core_peak_us),
        static_cast<unsigned long>(p.present_us),static_cast<unsigned long>(p.route),static_cast<unsigned long>(p.phase),static_cast<unsigned long>(p.room));
}
class FrameProfiler final : public NativeFrameObserver {
    NativeFrameWork previous_=NativeFrameWork::Complete;
    std::uint64_t started_=0;
public:
    std::array<std::uint32_t,3> microseconds{};
    void stage(NativeFrameWork work) override {
        const auto now=timer_us_gettime64();
        if(previous_!=NativeFrameWork::Complete)microseconds[static_cast<unsigned>(previous_)]=now-started_;
        previous_=work;started_=now;
    }
};
void* run(void*) {
    // KOS startup enables DN, but irq_create_context clears FPSCR when it
    // creates this worker. SH-4 can raise EXC_FPU for denormal operands; the
    // SDK's default handler skips that instruction. Audio filter tails can
    // therefore both stall and lose arithmetic in this thread. Restore the
    // startup denormal policy, preserving all other floating-point controls.
    __builtin_sh_set_fpscr(__builtin_sh_get_fpscr() | (1u<<18));
#ifdef GOLGO_NATIVE_DC_DIAGNOSTICS
    irq_set_handler(EXC_FPU,record_fpu_fault,nullptr);
#endif
    // Keep large runtime and transfer storage off the KOS default main stack.
    auto video=std::make_unique<VideoOutput>();
    if(!video->initialize()){std::printf("Native PowerVR initialization failed\n");golgo_native_console_probe.status=2;return nullptr;}
    auto audio=std::make_unique<AudioOutput>();
    try {
        const auto image=std::make_shared<const golgo13::decomp::NativeCartridgeImage>(asset("/cd/prg.bin"),asset("/cd/chr.bin"));
        if(!video->initialize_tiles(*image))throw std::runtime_error("Native tile atlas allocation failed");
        TileFrame tile_frame;
        auto game=std::make_unique<FrameRuntime>(image);game->set_tile_output(&tile_frame,false);game->reset();
        std::vector<std::uint8_t> patch;std::string content_error;
        if(read_decensor_file("/cd/decensor.ips",patch,content_error))game->prepare_decensor(patch,content_error);
        const bool sound=audio->initialize();
        if(!sound)std::printf("Native AICA initialization failed; continuing without device output\n");
        golgo13::dreamcast::InputHost input_host;
        input_host.attach_game(*game);
        input_host.aspect_service(video->sidescroll_frame());
        input_host.video_service([](void* output,golgo::host::DisplayMode mode,std::string& error){return static_cast<VideoOutput*>(output)->set_display(mode,error);},video.get());
        struct MazeService {VideoOutput* video;TileFrame* frame;} maze_service{video.get(),&tile_frame};
        input_host.maze_service([](void* context,bool enabled,std::string&){
            auto& service=*static_cast<MazeService*>(context);service.video->maze_enabled(enabled);
            service.frame->capture_sprite_layers(enabled);service.frame->begin();return true;
        },&maze_service);
        if(sound)input_host.audio_service([](void* output,golgo::host::AudioChannels channels,std::string& error){return static_cast<AudioOutput*>(output)->configure(channels,error);},audio.get());
        input_host.before_save([](void* output){static_cast<AudioOutput*>(output)->poll(true);},audio.get());
        NativeInputMenu menu(input_host,golgo13::dreamcast::default_input_profile());
        MazeRunOverlay run_overlay;
        NativeSettings saved_settings;if(input_host.load_settings(saved_settings))menu.restore_preferences(saved_settings);
        auto menu_pixels=std::make_unique<std::array<std::uint32_t,256*240>>();
        ConsoleFrameClock clock;clock.reset(timer_us_gettime64());
        bool failed=false,menu_was_open=false;unsigned previous=0;
        while(input_host.running()) {
            auto* controller=maple_enum_dev(0,0);
            auto* state=controller && (controller->info.functions&MAPLE_FUNC_CONTROLLER) ? static_cast<cont_state_t*>(maple_dev_status(controller)) : nullptr;
            const unsigned held=state ? state->buttons : 0;const unsigned pressed=held&~previous;previous=held;
            // Maple devices can finish enumeration after asset loading.
            if(input_host.load_settings(saved_settings))menu.restore_preferences(saved_settings);
            ++golgo_native_console_probe.loops;golgo_native_console_probe.buttons=held;
            if(failed && !menu.view().open() && (pressed&CONT_X)) {
                game->reset();++golgo_native_console_probe.manual_resets;failed=false;golgo_native_console_probe.status=0;menu.release_inputs();
                video->reset_maze();tile_frame.begin();
            }
            const auto physical=golgo13::dreamcast::physical_input(state);
            const auto mapped=menu.sample(physical,golgo13::dreamcast::menu_navigation(state));
            if(menu.map_open() && !golgo_native_console_probe.maze_map_open)++golgo_native_console_probe.maze_map_opens;
            golgo_native_console_probe.maze_map_open=menu.map_open();
            golgo_native_console_probe.maze_map_display=static_cast<unsigned>(menu.view().maze_map_display());
            golgo_native_console_probe.maze_map_rectangles=menu.map_overlay().rectangles().size();
            golgo_native_console_probe.overworld_map_enabled=menu.view().overworld_map_enabled();
            golgo_native_console_probe.overworld_map_open=menu.overworld_map_open();
            if(menu.overworld_map_open()) {
                const auto& map=game->overworld_map();unsigned cells=0;
                for(const auto& room:map.rooms())for(unsigned cell=0;cell<room.cells;++cell)if(room.discovered&(1u<<cell))++cells;
                golgo_native_console_probe.overworld_map_rooms=map.rooms().size();golgo_native_console_probe.overworld_map_cells=cells;
            } else if(menu.map_open()) {
                unsigned map_cells=0;
                for(const auto& floor:game->maze_map().floors())for(const auto& cell:floor.cells)map_cells+=cell.explored;
                golgo_native_console_probe.maze_map_cells=map_cells;
            }
            if(input_host.take_content_changed()) {
                if(!video->initialize_tiles(game->active_assets()))throw std::runtime_error("Native content atlas update failed");
                video->reset_maze();tile_frame.begin();
                ++golgo_native_console_probe.content_atlas_updates;
            }
            golgo_native_console_probe.decensor_available=game->decensor_available();
            golgo_native_console_probe.decensor_enabled=game->decensor_enabled();
            const auto gameplay_rules=game->gameplay_rules();
            golgo_native_console_probe.health_protection=static_cast<unsigned>(gameplay_rules.health);
            golgo_native_console_probe.ammunition_protection=static_cast<unsigned>(gameplay_rules.ammunition);
            golgo_native_console_probe.passive_health_disabled=gameplay_rules.disable_passive_health_loss;
            golgo_native_console_probe.challenge=gameplay_rules.challenge;
            golgo_native_console_probe.difficulty=static_cast<unsigned>(gameplay_rules.difficulty);
            golgo_native_console_probe.maze_turn_audio=game->maze_turn_audio();
            golgo_native_console_probe.health_bar=game->health_bar_enabled();
            golgo_native_console_probe.remember_maze_walls=game->remember_maze_walls();
            const auto& maze_progress=game->session().scene().maze().state();
            golgo_native_console_probe.destroyed_maze_walls=maze_progress.destroyed_walls.edges().size();
            golgo_native_console_probe.maze_x=maze_progress.grid_x;golgo_native_console_probe.maze_y=maze_progress.grid_y;
            golgo_native_console_probe.maze_facing=maze_progress.facing;golgo_native_console_probe.maze_frame=maze_progress.frame_state;
            const auto* generated=game->generated_maze();const auto& run_progress=game->maze_run_progress();
            golgo_native_console_probe.generated_active=generated!=nullptr;
            golgo_native_console_probe.generated_seed=generated ? generated->definition().selection.seed : 0;
            golgo_native_console_probe.generated_frames_low=generated ? static_cast<std::uint32_t>(run_progress.frames) : 0;
            golgo_native_console_probe.generated_frames_high=generated ? static_cast<std::uint32_t>(run_progress.frames>>32) : 0;
            golgo_native_console_probe.generated_entered=generated && run_progress.entered;golgo_native_console_probe.generated_finished=generated && run_progress.finished;
            golgo_native_console_probe.generated_won=generated && run_progress.won;golgo_native_console_probe.generated_selector=generated ? maze_progress.selector : 0;
            golgo_native_console_probe.generated_pending_portal=maze_progress.scenario_portal ?
                1u+(unsigned(maze_progress.scenario_portal->room)<<8)+maze_progress.scenario_portal->index : 0;
            const auto* run_selection=game->maze_run_selection();
            golgo_native_console_probe.maze_run_active=run_selection!=nullptr;
            golgo_native_console_probe.maze_run_stock=run_selection ? run_selection->stock+1 : 0;
            golgo_native_console_probe.maze_run_seed=run_selection ? run_selection->seed : 0;
            golgo_native_console_probe.maze_run_difficulty=run_selection ? static_cast<unsigned>(run_selection->difficulty) : 0;
            golgo_native_console_probe.maze_run_challenge=run_selection && run_selection->challenge;
            golgo_native_console_probe.maze_run_frames_low=static_cast<std::uint32_t>(run_progress.frames);
            golgo_native_console_probe.maze_run_frames_high=static_cast<std::uint32_t>(run_progress.frames>>32);
            golgo_native_console_probe.maze_run_finished=run_progress.finished;golgo_native_console_probe.maze_run_won=run_progress.won;
            golgo_native_console_probe.maze_wall_stage=255;
            for(unsigned i=0;i<std::min<std::size_t>(maze_progress.active_object_count,maze_progress.objects.size());++i)
                if((maze_progress.objects[i].type&0x3f)==3)golgo_native_console_probe.maze_wall_stage=maze_progress.objects[i].stage;
            golgo_native_console_probe.health_bar_rectangles=game->display().health_bar().rectangles().size();
            golgo_native_console_probe.suppressed_pulse_restarts=game->session().scene().audio().suppressed_pulse_restarts();
            if(input_host.take_game_loaded()) {
                video->reset_maze();tile_frame.begin();
                failed=false;golgo_native_console_probe.status=0;menu.release_inputs();
                clock.reset(timer_us_gettime64());if(sound)audio->poll(true);
            }
            const bool paused=menu.paused();
            if(menu.view().open() && !menu_was_open)input_host.refresh_saves();
            menu_was_open=menu.view().open();
            const auto& profile=menu.profile();
            golgo_native_console_probe.input_a_kind=static_cast<unsigned>(profile.controller[0].kind);
            golgo_native_console_probe.input_a_code=profile.controller[0].code;
            golgo_native_console_probe.autofire_kind=static_cast<unsigned>(profile.controller[9].kind);
            golgo_native_console_probe.autofire_code=profile.controller[9].code;
            golgo_native_console_probe.menu_open=menu.view().open();
            golgo_native_console_probe.autosave_mode=static_cast<unsigned>(menu.view().autosave_mode());
            golgo_native_console_probe.menu_capturing=menu.view().capturing_mapping();
            golgo_native_console_probe.menu_selected=menu.view().selected();
            const bool blocked=paused || failed || !state;golgo_native_console_probe.paused=blocked;
            const auto now=timer_us_gettime64();
            if(blocked)clock.reset(now);
            else {
                unsigned catchup=0;
                while(clock.due(now) && catchup++<2) {
                    auto input=menu.game_buttons(mapped);
#ifdef GOLGO_NATIVE_DC_DEMO
                    // Development-only automated boot/gameplay probe, never
                    // selected by the manually controlled CDI.
                    const auto tick=game->session().execution().completed_interrupts;
                    const auto& ram=game->memory().cpu_ram;
                    input=ram[0xFB]==5 ? ((tick&7)==0 ? 8 : 0) : ram[0xFB]==3 ?
                        ((tick&7)==0 ? ((ram[0x418]&15)==3 ? 2 : 1) : 0) : 0x81;
#endif
                    ++golgo_native_console_probe.frame_sequence;
                    golgo_native_console_probe.frame_input=input;
                    golgo_native_console_probe.frame_epoch=golgo_native_console_probe.game_loads+golgo_native_console_probe.act_starts+
                        golgo_native_console_probe.maze_run_starts+golgo_native_console_probe.manual_resets;
                    const auto& maze_before=game->session().scene().maze().state();
                    golgo_native_console_probe.maze_frame_before=maze_before.frame_state;
                    golgo_native_console_probe.maze_x_before=maze_before.grid_x;
                    golgo_native_console_probe.maze_y_before=maze_before.grid_y;
                    golgo_native_console_probe.maze_facing_before=maze_before.facing;
                    FrameProfiler profiler;
#ifdef GOLGO_NATIVE_DC_DIAGNOSTICS
                    const auto previous_audio_iterations=game->display().audio().state().event_iterations;
#endif
                    const auto begin=timer_us_gettime64();NativeFrameResult result;
                    try {result=game->update(input,&profiler);}
                    catch(const std::exception& error){failed=true;golgo_native_console_probe.status=3;++golgo_native_console_probe.frame_sequence;
                        std::printf("Native frame stopped: %s\n",error.what());log_probe();break;}
                    const auto elapsed=static_cast<std::uint32_t>(timer_us_gettime64()-begin);
                    golgo_native_console_probe.core_us=elapsed;
#ifdef GOLGO_NATIVE_DC_DIAGNOSTICS
                    unsigned peak=0;
                    for(const auto sample:game->display().pcm())peak=std::max(peak,unsigned(sample<0 ? -int(sample) : int(sample)));
                    const auto& sound_state=game->display().audio().state();
                    golgo_native_sound_probe.peak=peak;
                    golgo_native_sound_probe.iterations=sound_state.event_iterations>=previous_audio_iterations ?
                        sound_state.event_iterations-previous_audio_iterations : sound_state.event_iterations;
                    golgo_native_sound_probe.enabled=sound_state.enabled;
                    golgo_native_sound_probe.fpscr=__builtin_sh_get_fpscr();
#endif
                    golgo_native_console_probe.logic_us=profiler.microseconds[0];
                    golgo_native_console_probe.display_us=profiler.microseconds[1];
                    golgo_native_console_probe.audio_us=profiler.microseconds[2];
                    golgo_native_console_probe.core_peak_us=std::max(elapsed,static_cast<std::uint32_t>(golgo_native_console_probe.core_peak_us));
                    golgo_native_console_probe.updates=result.frame;golgo_native_console_probe.route=result.route;
                    golgo_native_console_probe.phase=result.phase;golgo_native_console_probe.room=result.room;
                    if(result.status!=golgo13::decomp::NativeStepStatus::Advanced){failed=true;golgo_native_console_probe.status=3;++golgo_native_console_probe.frame_sequence;log_probe();break;}
                    if(result.stage_completed)++golgo_native_console_probe.stage_events;
                    menu.completed_update(result);
                    if(sound){audio->append(game->display().pcm());audio->poll(false);}
                    clock.advance();
                    ++golgo_native_console_probe.frame_sequence;
                    if(result.frame%300==0)log_probe();
                }
                if(now>clock.deadline()+100000)clock.reset(now);
            }
            if(sound)audio->poll(blocked);
            input_host.output_feedback(blocked || failed);
            lcd(*game,sound ? audio->queued_frames() : 0);
            const auto present_start=timer_us_gettime64();
            golgo_native_maze_gpu_probe.active=0;
            const auto view=console_view(state!=nullptr,menu.view().open(),failed);
            run_overlay.update(*game,menu.map_open());
            golgo_native_console_probe.maze_run_rectangles=run_overlay.rectangles().size();
            if(state && !failed && menu.map_open())video->present_map(menu.map_overlay(),run_overlay);
            else if(view!=ConsoleView::Game) {
                std::fill(texture_pixels.begin(),texture_pixels.end(),0x0843);
                if(view==ConsoleView::Stopped){text(20,40,3,"GAME STOPPED");text(20,80,2,"X RESET");text(20,110,2,"L TRIGGER MENU");}
                else if(view==ConsoleView::Disconnected){text(16,80,2,"CONNECT CONTROLLER");text(16,110,2,"TO PORT A");}
                else {
                    draw_native_menu(*menu_pixels,menu.view(),false);
                    for(unsigned i=0;i<menu_pixels->size();++i) {
                        const auto c=(*menu_pixels)[i];
                        texture_pixels[i]=static_cast<std::uint16_t>(((c>>8)&0xF800)|((c>>5)&0x7E0)|((c>>3)&31));
                    }
                }
                video->present();
            } else if(game->maze_run_finished()) {
                video->present_run(run_overlay);
            } else if(tile_frame.ready()) {
                video->present_tiles(*game,tile_frame,run_overlay,menu.view().maze_map_display());
            }
            golgo_native_console_probe.present_us=timer_us_gettime64()-present_start;
            thd_pass();
        }
    } catch(const std::exception& error) {
        golgo_native_console_probe.status=4;std::printf("Native game error: %s\n",error.what());
        std::fill(texture_pixels.begin(),texture_pixels.end(),0x0843);text(16,80,2,"GAME DATA ERROR");
        video->present();thd_sleep(6000);
    }
    audio->shutdown();video->shutdown();return nullptr;
}
}
int main(int,char**) {
    std::printf("Native runtime=%u scene=%u device=%u\n",unsigned(sizeof(golgo13::native::FrameRuntime)),
        unsigned(sizeof(golgo13::decomp::SceneController)),unsigned(sizeof(golgo13::native::FrameDevices)));
    kthread_attr_t attributes{};attributes.stack_size=1024*1024;attributes.prio=PRIO_DEFAULT;attributes.label="Golgo native";
    auto* worker=thd_create_ex(&attributes,run,nullptr);
    if(!worker){golgo_native_console_probe.status=1;std::printf("Cannot allocate native game thread\n");return 1;}
    thd_join(worker,nullptr);return golgo_native_console_probe.status ? 1 : 0;
}
