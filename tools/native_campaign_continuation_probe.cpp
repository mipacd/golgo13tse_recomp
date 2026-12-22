// Development-only connected navigation. This never selects an act or edits RAM.
#include "frame_runtime.hpp"
#include "test_campaign_navigation.hpp"
#include "stock_maze_navigation.hpp"
#include "stage_select.hpp"
#include <filesystem>
#include <fstream>
#include <iostream>
using namespace golgo13::native;
using namespace golgo13::decomp;
namespace {
void require(bool ok,const std::string& message){if(!ok)throw std::runtime_error(message);}
std::vector<std::uint8_t> load(const std::filesystem::path& path){
    std::ifstream file(path,std::ios::binary);require(bool(file),"Missing input: "+path.string());
    return {std::istreambuf_iterator<char>(file),{}};
}
}
int main(int argc,char** argv){try{
    require(argc==6,"Expected assets, checkpoint, output, update limit, destination act");
    const std::filesystem::path assets=argv[1],output=argv[3];
    const unsigned limit=std::stoul(argv[4]),destination=std::stoul(argv[5]);
    require(limit && limit<=300000 && destination && destination<=golgo::host::acts.size(),"Invalid continuation bounds");
    std::filesystem::create_directories(output);
    const auto image=std::make_shared<const NativeCartridgeImage>(load(assets/"prg.bin"),load(assets/"chr.bin"));
    auto game=std::make_unique<FrameRuntime>(image),replay=std::make_unique<FrameRuntime>(image);
    std::string error;const auto entry=load(argv[2]);
    require(game->import_save(entry,error) && replay->import_save(entry,error),error);
    GameplayRules rules;rules.health=rules.ammunition=CounterProtection::Infinite;rules.disable_passive_health_loss=true;
    require(game->configure_gameplay_rules(rules) && replay->configure_gameplay_rules(rules),"Cannot configure navigation protections");
    test::CampaignNavigation pilot(*image);
    const auto& target=golgo::host::acts[destination-1];
    const auto* target_room=image->rooms().room(target.opening_room);
    require(target_room!=nullptr,"Unknown destination room");
    const unsigned target_phase=3+unsigned(target_room->record.dispatch_code);
    unsigned updates=0,maze_updates=0,mazes=0,previous=~0u;bool reached=false;
    std::ofstream trace(output/"route.tsv"),maze_trace(output/"maze.tsv");
    trace<<"update\tbank\tphase\troom\tvariant\tx\ty\tcoarse\tfine\tinput\tpan_room\tpan_objects\tpan_failure\n";
    try{while(updates<limit){
        const auto& scene=game->session().scene();const auto& room=scene.rooms().state();
        const auto bank=scene.opening().state().prg_bank_shadow;
        if(bank==0 && unsigned(scene.phase())==target_phase && room.active_room==target.opening_room &&
           scene.phases().state().sound_variant==target.sound_variant && room.coarse_scroll==(target.packed_scroll>>4)){
            reached=true;break;
        }
        if(bank==4 && scene.maze().state().frame_state==8){
            test::stock::Player maze(*game,image,&maze_trace,{},test::stock::Goal::CampaignReturn,replay.get());
            for(unsigned edges=0;!maze.finished() && edges<1000;){
                maze.ready();if(maze.finished())break;
                const auto path=test::stock::plan(*image,maze.state());require(!path.empty(),"No stock campaign maze route");
                for(const auto& edge:path){++edges;if(!maze.travel(edge) || maze.finished())break;}
            }
            require(maze.finished(),"Maze did not return to campaign");maze.compare_save();
            updates+=maze.updates;maze_updates+=maze.updates;++mazes;continue;
        }
        const auto input=pilot.input(scene,updates);const auto& player=scene.sprites().state().sprites[0];
        const unsigned key=(unsigned(bank)<<24)|(unsigned(scene.phase())<<16)|(unsigned(room.active_room)<<8)|scene.phases().state().sound_variant;
        if(key!=previous || updates%64==0){const auto& view=scene.pan_zoom().state();
            trace<<updates<<'\t'<<unsigned(bank)<<'\t'<<unsigned(scene.phase())<<'\t'<<unsigned(room.active_room)<<'\t'<<unsigned(scene.phases().state().sound_variant)<<'\t'<<unsigned(player.x)<<'\t'<<unsigned(player.y)<<'\t'<<unsigned(room.coarse_scroll)<<'\t'<<unsigned(room.fine_scroll)<<'\t'<<unsigned(input)<<'\t'<<unsigned(view.room)<<'\t'<<unsigned(view.object_count)<<'\t'<<unsigned(view.failure_status)<<'\n';previous=key;
        }
        require(game->update(input).status==NativeStepStatus::Advanced,"Unsupported native campaign frame");
        require(replay->update(input).status==NativeStepStatus::Advanced && game->memory().cpu_ram==replay->memory().cpu_ram &&
            game->display().pixels()==replay->display().pixels() && game->display().pcm()==replay->display().pcm(),"Campaign continuation replay differs");++updates;
    }}catch(const std::exception& failure){error=failure.what();}
    std::vector<std::uint8_t> a,b;std::string save_error;
    require(game->export_save(a,save_error) && replay->export_save(b,save_error) && a==b,"Final save mismatch: "+save_error);
    std::ofstream save(output/"continued.g13s",std::ios::binary);save.write(reinterpret_cast<const char*>(a.data()),a.size());require(bool(save),"Cannot retain continuation");
    const auto& scene=game->session().scene();
    std::cout<<"Continuation updates="<<updates<<" maze_updates="<<maze_updates<<" mazes="<<mazes<<" bank="<<unsigned(scene.opening().state().prg_bank_shadow)<<" phase="<<unsigned(scene.phase())<<" room="<<unsigned(scene.rooms().state().active_room)<<" destination_act="<<destination<<" reached="<<reached<<'\n';
    require(error.empty(),error);require(reached,"Bounded pilot did not reach destination act");
}catch(const std::exception& failure){std::cerr<<failure.what()<<'\n';return 1;}}
