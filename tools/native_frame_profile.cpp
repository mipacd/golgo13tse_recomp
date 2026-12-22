// Developer-only repeated completed-frame work; no GPU or device audio output.
#include "frame_runtime.hpp"
#include "sidescroll_capture_fixture.hpp"
#include "sidescroll_frame.hpp"
#include <algorithm>
#include <fstream>
#include <iostream>
#include <stdexcept>
#ifdef GOLGO_FRAME_PROFILE_DC
#include <kos.h>
KOS_INIT_FLAGS(INIT_DEFAULT);
#else
#include <chrono>
#endif
extern "C" {
struct FrameProfileRow {
    std::uint32_t capture=0,aspect=0,fill=0,width=0,samples=0;
    std::uint32_t logic_us=0,display_us=0,audio_us=0;
    std::uint32_t commands_low=0,commands_high=0,save_low=0,save_high=0;
};
struct FrameProfile {
    std::uint32_t magic=0x47465031,version=1,completed=0,status=0;
    FrameProfileRow rows[24]{};
};
volatile FrameProfile golgo_native_frame_profile{};
}
namespace {
using namespace golgo13::native;
std::uint64_t now(){
#ifdef GOLGO_FRAME_PROFILE_DC
    return timer_us_gettime64();
#else
    return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
#endif
}
struct Profiler final : NativeFrameObserver {
    unsigned previous=3;std::uint64_t started=0;std::array<std::uint32_t,3> elapsed{};
    void stage(NativeFrameWork work) override {
        const auto time=now();if(previous<3)elapsed[previous]=time-started;
        previous=static_cast<unsigned>(work);started=time;
    }
};
void require(bool good,const char* why){if(!good)throw std::runtime_error(why);}
std::vector<std::uint8_t> load(const std::string& path){std::ifstream file(path,std::ios::binary);require(bool(file),"Missing profile data");return {std::istreambuf_iterator<char>(file),{}};}
struct Hash {
    std::uint64_t value=14695981039346656037ull;
    void byte(unsigned x){value^=x&255;value*=1099511628211ull;}
    void word(unsigned x){for(unsigned i=0;i<4;++i)byte(x>>(8*i));}
    void quad(const TileQuad& q){word(q.tile);word(q.x);word(q.y);word(q.source_x);word(q.source_y);word(q.width);word(q.height);word(q.palette);word(q.flip_x);}
};
std::uint64_t commands(const TileFrame& native,const SideScrollFrame& wide){
    Hash h;h.word(native.bands().size());
    for(const auto& b:native.bands()){
        h.word(b.first_row);h.word(b.end_row);h.word(b.mask);for(auto c:b.colors)h.word(c);
        h.word(b.quads.size());for(const auto& q:b.quads)h.quad(q);
        h.word(b.sprite_layers.size());for(const auto& q:b.sprite_layers){h.quad(q.quad);h.word(q.slot);h.word(q.occluded);}
    }
    h.word(wide.bands().size());for(const auto& b:wide.bands()){
        h.word(b.first_row);h.word(b.end_row);h.word(b.background_valid);
        h.word(b.view.layout.width);h.word(b.view.layout.native_x);h.word(b.view.world_left);
        for(auto c:b.colors)h.word(c);for(auto c:b.live_colors)h.word(c);
        for(const auto* list:{&b.background,&b.overlay_background,&b.sprites,&b.overlay_sprites,&b.hud}){
            h.word(list->size());for(const auto& q:*list)h.quad(q);
        }
    }return h.value;
}
int run(const std::string& assets,const std::string& fixture,const std::string& dialogue){
    try {
        auto image=std::make_shared<const golgo13::decomp::NativeCartridgeImage>(load(assets+"/prg.bin"),load(assets+"/chr.bin"));
        const auto captures=test::sidescroll_checkpoints(fixture,dialogue,image);
        auto game=std::make_unique<FrameRuntime>(image);auto wide=std::make_unique<SideScrollFrame>();TileFrame native;
        native.capture_sprite_layers(true);game->set_tile_output(&native,false);game->set_sidescroll_output(wide.get());game->configure_health_bar(true);
        unsigned completed=0,capture_index=0;
        for(const auto& capture:captures){++capture_index;
            for(auto aspect:{golgo::host::AspectRatio::Wide16x9,golgo::host::AspectRatio::Wide21x9})for(bool fill:{false,true}){
                require(wide->set_aspect(aspect) && game->restore(capture.checkpoint),"Profile restore failed");game->configure_screen_fill(fill);
                require(game->update(0).status==golgo13::decomp::NativeStepStatus::Advanced,"Profile update failed");
                if(wide->bands().empty() || !std::all_of(wide->bands().begin(),wide->bands().end(),[](const auto& b){return b.background_valid && b.view.layout.extended;}))continue;
                require(completed<24,"Too many profile cases");auto& row=golgo_native_frame_profile.rows[completed];
                row.capture=capture_index;row.aspect=static_cast<unsigned>(aspect);row.fill=fill;row.width=wide->bands().front().view.layout.width;
                const auto expected=commands(native,*wide);row.commands_low=expected;row.commands_high=expected>>32;
                std::vector<std::uint8_t> save,next;std::string error;require(game->export_save(save,error),"Profile save failed");
                Hash sh;for(auto b:save)sh.byte(b);row.save_low=sh.value;row.save_high=sh.value>>32;
                for(unsigned sample=0;sample<16;++sample){
                    require(game->restore(capture.checkpoint),"Repeated profile restore failed");game->configure_screen_fill(fill);
                    Profiler profile;require(game->update(0,&profile).status==golgo13::decomp::NativeStepStatus::Advanced,"Repeated profile update failed");
                    row.logic_us+=profile.elapsed[0];row.display_us+=profile.elapsed[1];row.audio_us+=profile.elapsed[2];++row.samples;
                    require(commands(native,*wide)==expected,"Repeated frame commands changed");
                    require(game->export_save(next,error) && next==save,"Repeated canonical frame changed");
                }
                golgo_native_frame_profile.completed=++completed;
                std::cout<<"profile "<<completed<<' '<<row.capture<<' '<<row.aspect<<' '<<row.fill<<' '<<row.width<<' '<<row.samples<<' '<<row.logic_us<<' '<<row.display_us<<' '<<row.audio_us<<' '<<row.commands_low<<' '<<row.commands_high<<' '<<row.save_low<<' '<<row.save_high<<'\n';
            }
        }
        require(completed==24,"Missing frame profile cases");return 0;
    }catch(const std::exception& e){golgo_native_frame_profile.status=1;std::cerr<<e.what()<<'\n';return 1;}
}
}
#ifdef GOLGO_FRAME_PROFILE_DC
void* worker(void*){run("/cd","/cd/native-captures.bin","/cd");for(;;)thd_sleep(1000);return nullptr;}
int main(){kthread_attr_t attr{};attr.stack_size=1024*1024;attr.prio=PRIO_DEFAULT;attr.label="Native frame profile";auto* thread=thd_create_ex(&attr,worker,nullptr);if(!thread)return 1;thd_join(thread,nullptr);return 0;}
#else
int main(int argc,char** argv){if(argc!=4)return 2;return run(argv[1],argv[2],argv[3]);}
#endif
