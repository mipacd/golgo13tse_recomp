// Connected original story navigation from power-on. No Stage Select, scene
// injection, CPU interpreter or direct memory edits are used by this test.
#include "frame_runtime.hpp"
#include "test_campaign_navigation.hpp"
#include "stock_maze_navigation.hpp"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>

using namespace golgo13::native;
using namespace golgo13::decomp;
namespace {
void require(bool value,const std::string& reason){if(!value)throw std::runtime_error(reason);}
std::vector<std::uint8_t> load(const std::filesystem::path& path){
    std::ifstream file(path,std::ios::binary);require(bool(file),"Missing extracted data");
    return {std::istreambuf_iterator<char>(file),{}};
}
void retain(const std::filesystem::path& path,const std::vector<std::uint8_t>& bytes){
    std::ofstream file(path,std::ios::binary);file.write(reinterpret_cast<const char*>(bytes.data()),bytes.size());
    require(bool(file),"Cannot retain story checkpoint");
}
}
int main(int argc,char** argv){try{
    const std::string mode=argc==4 ? argv[3] : "";
    require(argc==3 || (argc==4 && (mode=="--act2-return" || mode=="--act3-entry" || mode=="--first-maze" || mode=="--act4-entry" || mode=="--act5-entry")),"Invalid campaign story arguments");
    const bool act5=mode=="--act5-entry";
    const bool maze_return=mode=="--act4-entry" || act5,first_maze=mode=="--first-maze" || maze_return;
    const bool act3=mode=="--act3-entry" || first_maze;
    const bool through_assassination=argc==4;
    const std::filesystem::path assets=argv[1],output=argv[2];
    std::filesystem::create_directories(output);
    const auto image=std::make_shared<const NativeCartridgeImage>(load(assets/"prg.bin"),load(assets/"chr.bin"));
    auto game=std::make_unique<FrameRuntime>(image),replay=std::make_unique<FrameRuntime>(image);
    game->reset();GameplayRules rules;
    rules.health=rules.ammunition=CounterProtection::Infinite;rules.disable_passive_health_loss=true;
    require(game->configure_gameplay_rules(rules),"Cannot configure navigation protections");
    std::string error;std::vector<std::uint8_t> bytes;
    require(game->export_save(bytes,error) && replay->import_save(bytes,error),error);
    require(replay->configure_gameplay_rules(rules),"Cannot configure replay navigation protections");
    retain(output/"power-on.g13s",bytes);
    test::CampaignNavigation pilot(*image);
    std::vector<unsigned> scenes,streets;
    std::ofstream trace(output/"story.tsv");
    trace<<"update\tbank\tphase\troom\tvariant\tx\ty\tcoarse\tfine\tinput\topening_frame\tscope_x\tscope_y\tscene_selector\tscene_step\n";
    unsigned previous_key=~0u,updates=0;bool reached=false;
    std::array<bool,128> opening_frames{};bool assassination_handoff=false;
    bool pan_targets=false,pan_cleared=false,pan_returned=false;
    bool river_targets=false,river_cleared=false,river_returned=false,maze_completed=false;
    unsigned maze_updates=0;std::vector<unsigned> water_rooms;
    std::array<bool,128> pan_live{},pan_finished{},pan_return{};
    for(unsigned tick=0;tick<(first_maze ? 150000u : act3 ? 100000u : 60000u);){
        const auto& scene=game->session().scene();const auto& room=scene.rooms().state();
        const auto bank=scene.opening().state().prg_bank_shadow;
        if(act5 && bank==2 && scene.pan_zoom().state().phase==19){
            const auto& view=scene.pan_zoom().state();require(view.room<pan_live.size() && !view.failure_status,"Campaign encounter failed");
            pan_live[view.room]|=view.object_count!=0;
            pan_finished[view.room]|=pan_live[view.room] && !view.object_count;
        }
        if(act5 && bank==0 && scene.phase()==GameplayPhase::Setup){
            for(unsigned encounter=0x50;encounter<0x78;++encounter)if(pan_finished[encounter] && !pan_return[encounter]){
                const auto& data=image->program_data();const unsigned at=2*16384+0x1c3+3*(encounter-0x50);
                require(room.pending_room==data.at(at) && room.packed_initial_scroll==data.at(at+1) && room.spawn_coordinate==data.at(at+2),"Act 4 encounter return differs from original triplet");
                pan_return[encounter]=true;
            }
        }
        if(first_maze && bank==0 && scene.phase()==GameplayPhase::RoomCode2 && (water_rooms.empty() || water_rooms.back()!=room.active_room))water_rooms.push_back(room.active_room);
        if(first_maze && bank==2 && scene.pan_zoom().state().room==0x61 && scene.pan_zoom().state().phase==19){
            require(scene.pan_zoom().state().failure_status==0,"River encounter failed");
            river_targets|=scene.pan_zoom().state().object_count!=0;
            river_cleared|=river_targets && scene.pan_zoom().state().object_count==0;
        }
        if(first_maze && river_cleared && !river_returned && bank==0 && scene.phase()==GameplayPhase::Setup){
            const auto& data=image->program_data();const unsigned at=2*16384+0x1c3+3*(0x61-0x50);
            require(room.pending_room==data.at(at) && room.packed_initial_scroll==data.at(at+1) && room.spawn_coordinate==data.at(at+2),"River encounter return triplet differs");
            river_returned=true;
        }
        if(first_maze && bank==4 && scene.maze().state().frame_state==8){
            const auto& maze=scene.maze().state();const auto& data=image->program_data();
            require(room.active_room==0x10 && maze.selector==0 && maze.grid_x==data.at(4*16384+0x1195) &&
                maze.grid_y==data.at(4*16384+0x11a7) && maze.facing==data.at(4*16384+0x11b9),"First campaign maze entrance differs from cartridge start tables");
            if(!maze_return){reached=true;break;}
            std::ofstream maze_trace(output/"maze.tsv");
            test::stock::Player maze_pilot(*game,image,&maze_trace,{},test::stock::Goal::CampaignReturn,replay.get());
            for(unsigned edges=0;!maze_pilot.finished() && edges<1000;){
                maze_pilot.ready();if(maze_pilot.finished())break;
                const auto path=test::stock::plan(*image,maze_pilot.state());require(!path.empty(),"No first campaign maze route");
                for(const auto& edge:path){++edges;if(!maze_pilot.travel(edge) || maze_pilot.finished())break;}
            }
            require(maze_pilot.finished(),"First maze did not return to the campaign");maze_pilot.compare_save();
            maze_updates=maze_pilot.updates;updates+=maze_updates;tick+=maze_updates;
            const auto& after=game->session().scene();const auto& exit=after.rooms().state();
            require(after.opening().state().prg_bank_shadow==0 && after.phase()==GameplayPhase::Setup && exit.pending_room==data.at(4*16384+0xbe0) &&
                exit.packed_initial_scroll==data.at(4*16384+0xbe1) && exit.spawn_coordinate==data.at(4*16384+0xbe2),"First maze exit differs from cartridge triplet");
            maze_completed=true;continue;
        }
        if(act3 && bank==2 && scene.pan_zoom().state().room==0x68 && scene.pan_zoom().state().phase==19){
            require(scene.pan_zoom().state().failure_status==0,"Early campaign pan/zoom encounter failed");
            pan_targets|=scene.pan_zoom().state().object_count!=0;
            pan_cleared|=pan_targets && scene.pan_zoom().state().object_count==0;
        }
        if(act3 && pan_cleared && !pan_returned && bank==0 && scene.phase()==GameplayPhase::Setup){
            // Independently read bank-two $81C3's immutable return triplet.
            const auto& data=image->program_data();const unsigned at=2*16384+0x1c3+3*(0x68-0x50);
            require(room.pending_room==data.at(at) && room.packed_initial_scroll==data.at(at+1) &&
                room.spawn_coordinate==data.at(at+2),"Early pan/zoom return disagrees with its original triplet");
            pan_returned=true;
        }
        if(bank==5 && scene.opening().state().frame_index<opening_frames.size())opening_frames[scene.opening().state().frame_index]=true;
        if(through_assassination && !assassination_handoff && opening_frames[0x3c] && bank==0 && scene.phase()==GameplayPhase::Setup && room.pending_room==3){
            require(room.packed_initial_scroll==0x70 && room.spawn_coordinate==0xaa,"Assassination returned with a different original triplet");
            assassination_handoff=true;
        }
        if(bank==0 && ((!through_assassination && scene.phase()==GameplayPhase::RoomCode1 && room.active_room==9) ||
            (through_assassination && !act3 && assassination_handoff && scene.phase()==GameplayPhase::RoomCode0 && room.active_room==3) ||
            (act3 && !first_maze && scene.phase()==GameplayPhase::RoomCode2 && room.active_room==0x0a) ||
            // Room $12's record byte $40 selects phase-seven briefing.
            (maze_return && !act5 && maze_completed && scene.phase()==GameplayPhase::RoomCode4 && room.active_room==0x12) ||
            (act5 && maze_completed && scene.phase()==GameplayPhase::RoomCode0 && room.active_room==0x22 && room.coarse_scroll==3))){reached=true;break;}
        const auto input=pilot.input(scene,tick);
        const unsigned key=(unsigned(bank)<<24)|(unsigned(scene.phase())<<16)|(unsigned(room.active_room)<<8)|(bank==5 ? scene.opening().state().frame_index : 0);
        if(key!=previous_key || (bank==5 && tick%60==0)){
            if(bank==0 && scene.phase()==GameplayPhase::RoomCode4 && room.active_room!=0)scenes.push_back(room.active_room);
            if(bank==0 && scene.phase()==GameplayPhase::RoomCode0)streets.push_back(room.active_room);
            const auto& player=scene.sprites().state().sprites[0];
            trace<<tick<<'\t'<<unsigned(bank)<<'\t'<<unsigned(scene.phase())<<'\t'<<unsigned(room.active_room)<<'\t'<<unsigned(scene.phases().state().sound_variant)<<'\t'
                <<unsigned(player.x)<<'\t'<<unsigned(player.y)<<'\t'<<unsigned(room.coarse_scroll)<<'\t'<<unsigned(room.fine_scroll)<<'\t'<<unsigned(input)
                <<'\t'<<unsigned(scene.opening().state().frame_index)<<'\t'<<unsigned(scene.opening().state().bank_four_scene)<<'\t'<<unsigned(scene.opening().state().bank_four_stage)
                <<'\t'<<unsigned(scene.encounters().state().scene_selector)<<'\t'<<unsigned(scene.sprites().state().scene_step)<<'\n';
            previous_key=key;
        }
        require(game->update(input).status==NativeStepStatus::Advanced,"Power-on story update unsupported");
        require(replay->update(input).status==NativeStepStatus::Advanced &&
            game->memory().cpu_ram==replay->memory().cpu_ram && game->display().pixels()==replay->display().pixels() &&
            game->display().pcm()==replay->display().pcm(),"Power-on story replay diverged at update "+std::to_string(tick));
        ++updates;++tick;
    }
    std::vector<std::uint8_t> final,other;
    require(game->export_save(final,error) && replay->export_save(other,error) && final==other,"Final story saves differ");
    retain(output/(act5 ? "act5.g13s" : first_maze ? maze_return ? "act4.g13s" : "first-maze.g13s" : act3 ? "act3.g13s" : through_assassination ? "act2-return.g13s" : "act2.g13s"),final);
    std::cout<<"Story scenes:";for(auto room:scenes)std::cout<<' '<<room;
    std::cout<<"; streets:";for(auto room:streets)std::cout<<' '<<room;
    std::cout<<"; exact_updates="<<updates<<" destination="<<reached<<" assassination_handoff="<<assassination_handoff<<" maze_updates="<<maze_updates<<'\n';
    require(reached,"Power-on pilot did not reach the requested campaign destination");
    // Consecutive bank-zero portions of one scene can be separated by its
    // ordinary bank-three script. Require the story order after collapsing
    // those repeated observations, rather than treating each as a new visit.
    scenes.erase(std::unique(scenes.begin(),scenes.end()),scenes.end());
    // Variant 1's room $06 selects record 3 ($F77A + 9): flags $C0
    // advance the variant and schedule the original follow-up room $09.
    // Later variant-2/3 goals belong after this helicopter section.
    require(scenes==(act5 ? std::vector<unsigned>{5,6,4,7,8,17,16,18,24,26,42} : first_maze ? std::vector<unsigned>{5,6,4,7,8,17,16} : act3 ? std::vector<unsigned>{5,6,4,7,8,17} : std::vector<unsigned>{5,6}),"Original story scene order differs");
    streets.erase(std::unique(streets.begin(),streets.end()),streets.end());
    require(streets==(act5 ? std::vector<unsigned>{1,2,3,2,1,2,3,14,15,19,20,19,21,23,28,29} : first_maze ? std::vector<unsigned>{1,2,3,2,1,2,3,14,15} : act3 ? std::vector<unsigned>{1,2,3,2,1,2,3} : std::vector<unsigned>{1,2}),"Original street/backtracking route differs");
    require(game->session().scene().phases().state().sound_variant==(act5 ? 8 : first_maze ? 6 : act3 ? 5 : 2),"Story variant did not advance into the requested act");
    if(through_assassination){
        for(const unsigned frame:{0x2f,0x39,0x3a,0x3b,0x3c})require(opening_frames[frame],"Act 2 assassination skipped a required gate");
        require(assassination_handoff,"Act 2 assassination did not return to its original street");
    }
    if(act3)require(pan_targets && pan_cleared && pan_returned,"Power-on route did not clear and return from the original $68 encounter");
    if(first_maze)require(water_rooms==(act5 ? std::vector<unsigned>{10,11,12,30} : std::vector<unsigned>{10,11,12}) && river_targets && river_cleared && river_returned,"Original river route or encounter was skipped");
    if(act5)for(unsigned encounter:{0x5d,0x5e,0x5f,0x63})require(pan_live[encounter] && pan_finished[encounter] && pan_return[encounter],"Act 4 skipped a required encounter");
    if(maze_return)require((image->program_data().at(9+6*0x12+2)>>4)==4 && maze_completed && maze_updates!=0,"Act 4 briefing record or completed maze return differs");
    require(!game->maze_run_selection(),"Campaign changed to a standalone run");
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
