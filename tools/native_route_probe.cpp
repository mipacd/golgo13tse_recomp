// Development-only traversal probe. Uses normal menu act starts, native input
// and optional existing resource cheats. It never teleports between rooms or
// bypasses native admission. A bounded input sweep is not a game playthrough.
#include "frame_runtime.hpp"
#include "stage_select.hpp"
#include "test_route_input.hpp"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <set>
#include <tuple>
using namespace golgo13::native;
using namespace golgo13::decomp;
namespace {
std::vector<std::uint8_t> load(const std::filesystem::path& path){
    std::ifstream file(path,std::ios::binary);if(!file)throw std::runtime_error("Missing asset "+path.string());
    return {std::istreambuf_iterator<char>(file),std::istreambuf_iterator<char>()};
}
std::uint8_t input_for(const FrameRuntime& game,unsigned tick,bool idle,bool aimed,bool precise,golgo13::native::test::PanZoomAimMemory& memory){
    const auto& scene=game.session().scene();const auto bank=scene.opening().state().prg_bank_shadow;
    if(bank==5 || bank==3)return golgo13::native::test::campaign_input(scene,tick,aimed,precise,precise ? &memory : nullptr);
    if(idle)return 0;
    return golgo13::native::test::campaign_input(scene,tick,aimed,precise,precise ? &memory : nullptr);
}
}
int main(int argc,char** argv){try{
    if(argc!=6 && argc!=7)throw std::runtime_error("Expected assets/output/frames/traverse|aimed|precise|idle/protected|normal/[act 1..13]");
    const auto image=std::make_shared<const NativeCartridgeImage>(load(std::filesystem::path(argv[1])/"prg.bin"),load(std::filesystem::path(argv[1])/"chr.bin"));
    const std::filesystem::path output=argv[2];std::filesystem::create_directories(output);
    const unsigned limit=std::stoul(argv[3]);const bool idle=std::string(argv[4])=="idle",precise=std::string(argv[4])=="precise",aimed=std::string(argv[4])=="aimed" || precise,protected_run=std::string(argv[5])=="protected";
    if(!limit || (!idle && !aimed && std::string(argv[4])!="traverse") ||
        (std::string(argv[5])!="protected" && std::string(argv[5])!="normal"))throw std::runtime_error("Invalid route probe policy or frame count");
    const unsigned selected=argc==7 ? std::stoul(argv[6]) : 0;
    if(selected>golgo::host::acts.size())throw std::runtime_error("Invalid selected act");
    std::ofstream events(output/"events.tsv"),summary(output/"summary.tsv"),pan(output/"pan.tsv");
    if(!events || !summary || !pan)throw std::runtime_error("Cannot create route evidence files");
    pan<<"act\ttick\troom\tcount\tfailure\tvariant\taim_x\taim_y\tcoarse\tfine\tvertical\tslot\ttype\tx\ty\textent\thp\tstate\tinput\tshot\tgraphic\tworld_page\tworld_x\tworld_y\n";
    events<<"act\ttick\tbank\tphase\troom\tcoarse\tfine\topening_frame\tmaze_frame\thealth\tinput\n";
    summary<<"act\tupdates\tfault\trooms\tbank\tphase\troom\thealth\tstage_events\topening_frame\n";
    unsigned faults=0;
    for(unsigned act=0;act<golgo::host::acts.size();++act){
        if(selected && selected!=act+1)continue;
        auto game=std::make_unique<FrameRuntime>(image);TileFrame tiles;game->set_tile_output(&tiles,false);game->reset();
        GameplayRules rules;if(protected_run){rules.health=CounterProtection::Infinite;rules.ammunition=CounterProtection::Infinite;rules.disable_passive_health_loss=true;}
        game->configure_gameplay_rules(rules);std::string error;
        if(!game->start_act(act,error))throw std::runtime_error("Act initialization: "+error);
        std::set<std::pair<unsigned,unsigned>> rooms;std::tuple<unsigned,unsigned,unsigned,unsigned> previous{255,255,255,255};
        unsigned done=0,stages=0;bool fault=false;
        golgo13::native::test::PanZoomAimMemory aim_memory;
        for(unsigned tick=0;tick<limit;++tick){
            const auto& scene=game->session().scene();const auto& room=scene.rooms().state();
            const unsigned bank=scene.opening().state().prg_bank_shadow,phase=static_cast<unsigned>(scene.phase());
            const unsigned active_room=room.active_room;
            const auto key=std::make_tuple(bank,phase,unsigned(room.active_room),bank==5 ? unsigned(scene.opening().state().frame_index) : 0);const auto input=input_for(*game,tick,idle,aimed,precise,aim_memory);
            if(bank==2 && (selected || tick%120==0)){
                const auto& state=scene.pan_zoom().state();
                for(unsigned i=0;i<state.object_count && i<state.objects.size();++i){
                    const auto& object=state.objects[i];
                    pan<<act+1<<'\t'<<tick<<'\t'<<unsigned(state.room)<<'\t'<<unsigned(state.object_count)<<'\t'<<unsigned(state.failure_status)<<'\t'<<unsigned(state.special_variant)<<'\t'
                        <<unsigned(state.sprites[14].x)<<'\t'<<unsigned(state.sprites[14].y)<<'\t'<<unsigned(state.camera.coarse)<<'\t'<<unsigned(state.camera.fine)<<'\t'<<unsigned(state.camera.vertical)<<'\t'
                        <<i<<'\t'<<unsigned(object.type)<<'\t'<<unsigned(object.screen_x)<<'\t'<<unsigned(object.screen_y)<<'\t'<<unsigned(object.packed_extent)<<'\t'<<unsigned(object.hits_remaining)<<'\t'<<unsigned(object.action_state)<<'\t'
                        <<unsigned(input)<<'\t'<<unsigned(state.shot.state)<<'\t'<<unsigned(object.graphic_index)<<'\t'<<unsigned(object.world_x_page_flags)<<'\t'<<unsigned(object.world_x_offset)<<'\t'<<unsigned(object.world_y)<<'\n';
                }
            }
            if(key!=previous){events<<act+1<<'\t'<<tick<<'\t'<<bank<<'\t'<<phase<<'\t'<<unsigned(room.active_room)<<'\t'<<unsigned(room.coarse_scroll)<<'\t'<<unsigned(room.fine_scroll)<<'\t'
                <<unsigned(scene.opening().state().frame_index)<<'\t'<<unsigned(scene.maze().state().frame_state)<<'\t'<<scene.vitals().state().health<<'\t'<<unsigned(input)<<'\n';previous=key;}
            rooms.insert({bank,room.active_room});const auto before=game->checkpoint();
            try{const auto result=game->update(input);fault=result.status!=NativeStepStatus::Advanced;stages+=result.stage_completed;}
            catch(const std::exception& failure){fault=true;error=failure.what();}
            if(fault){
                ++faults;std::cout<<"FAULT act="<<act+1<<" tick="<<tick<<" bank="<<bank<<" phase="<<phase<<" room="<<active_room<<" input="<<unsigned(input)<<" reason="<<error<<'\n';
                if(!before || !game->restore(*before))throw std::runtime_error("Cannot retain fault entry");
                std::vector<std::uint8_t> bytes;if(!game->export_save(bytes,error))throw std::runtime_error("Cannot export fault entry: "+error);
                std::ofstream file(output/("act-"+std::to_string(act+1)+"-before-fault.g13s"),std::ios::binary);
                file.write(reinterpret_cast<const char*>(bytes.data()),bytes.size());
                if(!file)throw std::runtime_error("Cannot retain fault checkpoint");break;
            }
            ++done;
        }
        const auto& scene=game->session().scene();
        summary<<act+1<<'\t'<<done<<'\t'<<fault<<'\t'<<rooms.size()<<'\t'<<unsigned(scene.opening().state().prg_bank_shadow)<<'\t'<<unsigned(scene.phase())<<'\t'<<unsigned(scene.rooms().state().active_room)<<'\t'<<scene.vitals().state().health<<'\t'<<stages<<'\t'<<unsigned(scene.opening().state().frame_index)<<'\n';
        std::cout<<"Act "<<act+1<<": "<<done<<" updates, "<<rooms.size()<<" route/room pairs, stages="<<stages<<", fault="<<fault<<'\n';
        events.flush();summary.flush();pan.flush();
    }
    std::cout<<"Bounded traversal faults="<<faults<<"; no full-game completion claim\n";
    return faults ? 2 : 0;
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
