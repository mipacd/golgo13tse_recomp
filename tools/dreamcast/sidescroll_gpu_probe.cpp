// Optional developer-only PowerVR composition probe. No CPU color rasterizer
// is compiled here; the annotated storage fixture is absent from game discs.
#include <kos.h>
#include "frame_runtime.hpp"
#include "sidescroll_capture_fixture.hpp"
#include "sidescroll_frame.hpp"
#include "tile_renderer.hpp"
#include "native_probe.hpp"
#include <algorithm>
#include <fstream>
#include <memory>
#include <stdexcept>
KOS_INIT_FLAGS(INIT_DEFAULT);
extern "C" {
volatile NativeConsoleProbe golgo_native_console_probe{};
struct SideScrollGpuProbe {std::uint32_t magic=0x47534331,version=3,contexts=0,presentations=0,width=0,quads=0,sprites=0,hud=0,cpu_color_disabled=1;};
volatile SideScrollGpuProbe golgo_native_sidescroll_gpu_probe{};
struct SideScrollTiming {
    std::uint32_t elapsed_us=0,presentations=0,width=0,quads=0;
    std::uint64_t submission_ns=0,render_ns=0;
    std::uint32_t vertex_bytes=0,measurements=0;
};
struct SideScrollTimingProbe {
    std::uint32_t magic=0x47535431,version=3,completed=0;
    SideScrollTiming scenes[24]{};
};
static_assert(sizeof(SideScrollTiming)==40 && offsetof(SideScrollTimingProbe,scenes)==12,"Unexpected SH-4 timing ABI");
volatile SideScrollTimingProbe golgo_native_sidescroll_timing_probe{};
}
namespace {
void require(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}
std::vector<std::uint8_t> load(const char* path){std::ifstream file(path,std::ios::binary);require(bool(file),"Missing composition probe data");return {std::istreambuf_iterator<char>(file),std::istreambuf_iterator<char>()};}
void* run(void*){using namespace golgo13::native;using namespace golgo13::dreamcast;using golgo::host::AspectRatio;
    try{
        vid_set_mode(DM_640x480,PM_RGB565);pvr_init_params_t parameters{};parameters.opb_sizes[PVR_LIST_OP_POLY]=PVR_BINSIZE_32;parameters.opb_sizes[PVR_LIST_PT_POLY]=PVR_BINSIZE_32;
        parameters.vertex_buf_size=1024*1024;parameters.opb_overflow_count=2;require(pvr_init(&parameters)==0,"Composition PVR init failed");pvr_set_bg_color(0,0,0);
        auto image=std::make_shared<const golgo13::decomp::NativeCartridgeImage>(load("/cd/prg.bin"),load("/cd/chr.bin"));TileRenderer renderer;require(renderer.initialize(*image),"Composition atlas init failed");
        const auto captures=test::sidescroll_checkpoints("/cd/native-captures.bin","/cd",image);
        auto game=std::make_unique<FrameRuntime>(image);auto wide=std::make_unique<SideScrollFrame>();TileFrame native;
        game->set_sidescroll_output(wide.get());game->set_tile_output(&native,false);game->configure_health_bar(true);
        unsigned completed=0;
        for(const auto& capture:captures)for(const auto aspect:{AspectRatio::Wide16x9,AspectRatio::Wide21x9})for(bool fill:{false,true}){
            require(wide->set_aspect(aspect) && game->restore(capture.checkpoint),"Composition restore failed");
            game->configure_screen_fill(fill);
            const auto result=game->update(0);require(result.status==golgo13::decomp::NativeStepStatus::Advanced,"Composition update failed");
            if(wide->bands().empty() || !std::all_of(wide->bands().begin(),wide->bands().end(),[](const auto& band){return band.background_valid && band.view.layout.extended;}))continue;
            require(std::all_of(game->display().pixels().begin(),game->display().pixels().end(),[](auto pixel){return pixel==0;}),"Composition CPU color output enabled");
            auto& probe=golgo_native_sidescroll_gpu_probe;probe.contexts=++completed;probe.width=wide->bands().front().view.layout.width;probe.quads=probe.sprites=probe.hud=0;
            for(const auto& band:wide->bands()){probe.sprites+=band.sprites.size()+band.overlay_sprites.size();probe.hud+=band.hud.size();probe.quads+=band.background.size()+band.overlay_background.size()+band.sprites.size()+band.overlay_sprites.size()+band.hud.size();}
            golgo_native_console_probe.updates=completed;golgo_native_console_probe.route=result.route;golgo_native_console_probe.phase=result.phase;golgo_native_console_probe.room=result.room;
            std::vector<std::uint8_t> before,after;std::string error;require(game->export_save(before,error),"Composition checkpoint failed");
            const auto started=timer_us_gettime64();
            auto& timing=golgo_native_sidescroll_timing_probe.scenes[completed-1];
            for(unsigned hold=0;hold<600;++hold){
                require(renderer.present_sidescroll(*wide,game->display().health_bar()),"Composition PVR submission rejected");
                const auto& stats=renderer.submission_stats();
                require(stats.submission_ns && stats.vertex_bytes,"Missing GPU submission metrics");
                require(!hold || timing.vertex_bytes==stats.vertex_bytes,"GPU command bytes changed within a scene");
                timing.submission_ns+=stats.submission_ns;timing.render_ns+=stats.render_ns;
                timing.vertex_bytes=stats.vertex_bytes;++timing.measurements;
                ++probe.presentations;++golgo_native_console_probe.loops;thd_pass();
            }
            timing.elapsed_us=static_cast<std::uint32_t>(timer_us_gettime64()-started);
            timing.presentations=600;timing.width=probe.width;timing.quads=probe.quads;
            golgo_native_console_probe.present_us=timing.elapsed_us/600;
            golgo_native_sidescroll_timing_probe.completed=completed;
            require(game->export_save(after,error) && before==after,"Composition PVR mutated game state");
        }
        require(completed==24,"Composition fixture count differs");while(true)thd_sleep(1000);
    }catch(const std::exception& error){golgo_native_console_probe.status=4;std::printf("Composition PVR probe failed: %s\n",error.what());while(true)thd_sleep(1000);}
    return nullptr;
}
}
int main(int,char**){kthread_attr_t attributes{};attributes.stack_size=1024*1024;attributes.prio=PRIO_DEFAULT;attributes.label="Native composition probe";
    auto* thread=thd_create_ex(&attributes,run,nullptr);if(!thread)return 1;thd_join(thread,nullptr);return 0;}
