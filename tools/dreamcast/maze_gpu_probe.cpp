// Development-only native/PowerVR image probe. The optional annotated fixture
// is not required by the game build or either shipping development CDI.
#include <kos.h>
#include "frame_runtime.hpp"
#include "capture_fixture.hpp"
#include "tile_renderer.hpp"
#include "native_probe.hpp"
#include "maze_gpu_probe.hpp"
#include <algorithm>
#include <cstdio>
#include <fstream>
#include <memory>
#include <stdexcept>
KOS_INIT_FLAGS(INIT_DEFAULT);
extern "C" {
volatile NativeConsoleProbe golgo_native_console_probe{};
volatile NativeMazeGpuProbe golgo_native_maze_gpu_probe{};
}
namespace {
void require(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}
std::vector<std::uint8_t> load(const char* path){
    std::ifstream file(path,std::ios::binary);require(bool(file),"Missing diagnostic assets");
    return {std::istreambuf_iterator<char>(file),std::istreambuf_iterator<char>()};
}
void* run(void*){
    using namespace golgo13::native;using namespace golgo13::dreamcast;using namespace golgo::host;
    try{
        vid_set_mode(DM_640x480,PM_RGB565);pvr_init_params_t parameters{};
        parameters.opb_sizes[PVR_LIST_OP_POLY]=PVR_BINSIZE_32;parameters.opb_sizes[PVR_LIST_PT_POLY]=PVR_BINSIZE_32;
        parameters.vertex_buf_size=1024*1024;parameters.opb_overflow_count=2;
        require(pvr_init(&parameters)==0,"PowerVR init failed");pvr_set_bg_color(0,0,0);
        auto image=std::make_shared<const golgo13::decomp::NativeCartridgeImage>(load("/cd/prg.bin"),load("/cd/chr.bin"));
        TileRenderer renderer;require(renderer.initialize(*image),"PowerVR atlas failed");
        MazeSceneBuilder builder;
        const auto captures=test::captured_checkpoints("/cd/native-captures.bin",image);
        auto game=std::make_unique<FrameRuntime>(image);TileFrame frame;frame.capture_sprite_layers(true);game->set_tile_output(&frame,false);
        unsigned completed=0;
        for(const auto& capture:captures){
            if(capture.checkpoint.session.scene.opening.prg_bank_shadow!=4)continue;
            require(game->restore(capture.checkpoint),"Fixture restore failed");
            const auto result=game->update(0);require(result.status==golgo13::decomp::NativeStepStatus::Advanced,"Fixture update failed");
            require(std::all_of(game->display().pixels().begin(),game->display().pixels().end(),[](auto pixel){return pixel==0;}),"CPU framebuffer composition was enabled");
            const auto input=game->maze_scene(frame);require(input.active,"Fixture has no maze scene");
            const auto& mesh=builder.update(input,maze_camera_at(input),{3,1024});
            const auto builds=builder.geometry_builds();
            const auto artwork=maze_sprite_overlay(frame,image->character_data(),maze_sprite_policy(game->session().scene().maze().state()));
            std::vector<std::uint8_t> before,after;std::string error;require(game->export_save(before,error),"Diagnostic checkpoint failed");
            auto& gpu=golgo_native_maze_gpu_probe;gpu.enabled=1;gpu.floor=input.floor;gpu.x=input.x;gpu.y=input.y;gpu.facing=input.facing;
            gpu.lasers=input.laser_count;gpu.fall=input.fall.active;gpu.drop_wall=static_cast<unsigned>(input.drop_wall);
            golgo_native_console_probe.updates=++completed;golgo_native_console_probe.route=result.route;
            golgo_native_console_probe.phase=result.phase;golgo_native_console_probe.room=result.room;
            for(unsigned hold=0;hold<600;++hold){
                const auto& cached=builder.update(input,maze_camera_at(input),{3,1024});
                require(builder.geometry_builds()==builds,"Unchanged maze rebuilt architecture");
                require(renderer.present_maze(cached,artwork,game->display().health_bar()),"PowerVR scene rejected");
                const auto& stats=renderer.maze_stats();gpu.active=1;++gpu.presentations;
                gpu.triangles=stats.triangles;gpu.tiles=stats.tiles;gpu.rectangles=stats.rectangles;gpu.truncated=stats.truncated;
                ++golgo_native_console_probe.loops;thd_pass();
            }
            require(game->export_save(after,error) && before==after,"GPU presentation changed the game");
            std::printf("Native maze GPU fixture=%u triangles=%u tiles=%u truncated=%u\n",completed,
                static_cast<unsigned>(gpu.triangles),static_cast<unsigned>(gpu.tiles),static_cast<unsigned>(gpu.truncated));
        }
        require(completed==7,"Maze fixture count differs");
        // Keep the final GPU image displayed and the seven successful update
        // count stable while the external diagnostic captures RAM/screenshots.
        while(true)thd_sleep(1000);
    }catch(const std::exception& error){golgo_native_console_probe.status=4;std::printf("Native GPU probe error: %s\n",error.what());while(true)thd_sleep(1000);}
    return nullptr;
}
}
int main(int,char**){kthread_attr_t attributes{};attributes.stack_size=1024*1024;attributes.prio=PRIO_DEFAULT;attributes.label="Native GPU probe";
    auto* worker=thd_create_ex(&attributes,run,nullptr);if(!worker)return 1;thd_join(worker,nullptr);return 0;}
