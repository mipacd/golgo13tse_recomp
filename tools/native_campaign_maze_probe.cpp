// Development-only connected campaign navigation, with ordinary NES input.
#include "frame_runtime.hpp"
#include "test_route_input.hpp"
#include "test_campaign_navigation.hpp"
#include "stock_maze_navigation.hpp"
#include <filesystem>
#include <fstream>
#include <iostream>
using namespace golgo13::native;
using namespace golgo13::decomp;
namespace {
void require(bool good,const std::string& why){if(!good)throw std::runtime_error(why);}
std::vector<std::uint8_t> read(const std::filesystem::path& path){std::ifstream file(path,std::ios::binary);require(bool(file),"Missing asset");return {std::istreambuf_iterator<char>(file),{}};}
void save(const std::filesystem::path& path,const FrameRuntime& game){std::vector<std::uint8_t> bytes;std::string error;require(game.export_save(bytes,error),error);std::ofstream file(path,std::ios::binary);file.write(reinterpret_cast<const char*>(bytes.data()),bytes.size());require(bool(file),"Cannot retain campaign checkpoint");}
unsigned navigate(test::stock::Player& player,const NativeCartridgeImage& image){
    unsigned edges=0;
    while(!player.finished() && edges<1000){
        player.ready();if(player.finished())break;
        const auto path=test::stock::plan(image,player.state());require(!path.empty(),"No campaign maze route"+player.context());
        for(const auto& edge:path){++edges;if(!player.travel(edge) || player.finished())break;}
    }
    require(player.finished(),"Campaign maze did not hand off"+player.context());player.compare_save();return edges;
}
}
int main(int argc,char** argv){try{
    require(argc>=4 && argc<=6,"Expected assets, output, act, optional continuation budget and --verify");
    const std::filesystem::path assets=argv[1],output=argv[2];const unsigned act=std::stoul(argv[3]);require(act>=1 && act<=13,"Invalid act");
    std::filesystem::create_directories(output);
    const unsigned continuation=argc>=5 ? std::stoul(argv[4]) : 2000;require(continuation<=60000,"Continuation budget too large");
    const bool verify_water=argc==6 && std::string(argv[5])=="--verify-water";
    const bool verify_water_route=argc==6 && std::string(argv[5])=="--verify-water-route";
    const bool verify_ending=argc==6 && std::string(argv[5])=="--verify-ending";
    const bool verify=argc==6;require(!verify || std::string(argv[5])=="--verify" || verify_water || verify_water_route || verify_ending,"Unknown verification option");
    require(!(verify_water || verify_water_route || verify_ending) || act==11,"Extended continuation expectation requires Act 11");
    require(!verify || act==7 || act==11 || act==12,"No verified campaign expectation for this act");
    auto image=std::make_shared<const NativeCartridgeImage>(read(assets/"prg.bin"),read(assets/"chr.bin"));
    auto game=std::make_unique<FrameRuntime>(image);game->reset();GameplayRules rules;
    rules.health=rules.ammunition=CounterProtection::Infinite;rules.disable_passive_health_loss=true;
    require(game->configure_gameplay_rules(rules),"Cannot configure navigation protections");
    std::string error;require(game->start_act(act-1,error),error);
    test::PanZoomAimMemory aim;unsigned entered_at=0;bool entered=false;
    test::CampaignNavigation navigation(*image);
    std::ofstream entry_trace(output/"entry.tsv");
    entry_trace<<"update\tbank\tphase\troom\tx\ty\tcoarse\tfine\tinput\n";
    unsigned last_entry_key=~0u;
    const unsigned entry_limit=act==1 ? 200000 : 40000;
    for(unsigned tick=0;tick<entry_limit;++tick){
        const auto& scene=game->session().scene();
        if(scene.opening().state().prg_bank_shadow==4 && scene.maze().state().frame_state==8){entered=true;entered_at=tick;break;}
        const auto input=act==1 ? navigation.input(scene,tick) : test::campaign_input(scene,tick,true,true,&aim);
        const auto& room=scene.rooms().state();
        const unsigned key=(unsigned(scene.opening().state().prg_bank_shadow)<<16)|(unsigned(scene.phase())<<8)|room.active_room;
        if(key!=last_entry_key || tick%120==0){
            const auto& player=scene.sprites().state().sprites[0];
            entry_trace<<tick<<'\t'<<unsigned(scene.opening().state().prg_bank_shadow)<<'\t'<<unsigned(scene.phase())<<'\t'<<unsigned(room.active_room)<<'\t'<<unsigned(player.x)<<'\t'<<unsigned(player.y)<<'\t'<<unsigned(room.coarse_scroll)<<'\t'<<unsigned(room.fine_scroll)<<'\t'<<unsigned(input)<<'\n';
            last_entry_key=key;
        }
        require(game->update(input).status==NativeStepStatus::Advanced,"Campaign entry unsupported");
    }
    if(!entered)save(output/"entry-stalled.g13s",*game);
    require(entered,"Campaign pilot did not reach a maze");save(output/"entry.g13s",*game);
    const auto initial=game->session().scene().maze().state();
    require(!game->maze_run_selection(),"Campaign was converted to standalone maze mode");
    if(verify){
        const auto& scene=game->session().scene();
        require(scene.phase()==GameplayPhase::BankFourHandoff,"Campaign maze phase differs");
        const unsigned selector=act==7 ? 4 : act==11 ? 9 : 11;
        const unsigned room=act==7 ? 0x32 : act==11 ? 0x42 : 0x44;
        const std::array<std::uint8_t,3> pose=act==7 ? std::array<std::uint8_t,3>{5,7,0} : std::array<std::uint8_t,3>{7,0,2};
        require(initial.selector==selector && scene.rooms().state().active_room==room &&
            std::array<std::uint8_t,3>{initial.grid_x,initial.grid_y,initial.facing}==pose,"Campaign maze entry differs");
    }
    std::cout<<"Entered campaign maze act="<<act<<" at="<<entered_at<<" selector="<<unsigned(initial.selector)<<" pose="<<unsigned(initial.grid_x)<<','<<unsigned(initial.grid_y)<<','<<unsigned(initial.facing)<<'\n';
    std::ofstream trace(output/"maze.tsv");
    trace<<"update\tinput\tselector\tx\ty\tfacing\tbusy\taim_x\ttype\tstage\tobject_x\tgraphic\tremaining_hits\tactions\tcompletion_a\tcompletion_b\n";
    test::stock::Player player(*game,image,&trace,{},test::stock::Goal::CampaignReturn);
    const unsigned edges=navigate(player,*image);save(output/"handoff.g13s",*game);
    const auto& after=game->session().scene();
    if(verify){
        // Independent cartridge route triplet: $8BC9 copies X-2, X-1, X
        // from bank-four $8BE0 into pending room, packed scroll and spawn.
        const unsigned index=act==7 ? 0x0b : act==11 ? 0x0e : 0x11;
        const auto at=4*16384+0xbe0+index-2;const auto& data=image->program_data();
        const auto& room=after.rooms().state();
        require(after.opening().state().prg_bank_shadow==0 && after.phase()==GameplayPhase::Setup &&
            room.pending_room==data.at(at) && room.packed_initial_scroll==data.at(at+1) && room.spawn_coordinate==data.at(at+2),
            "Maze handoff disagrees with the cartridge route triplet");
        if(act==11)require(after.maze().state().view_plan==std::array<std::uint8_t,4>{11,7,0,2},"Act 11 exit lost the Act 12 resume plan");
    }
    std::cout<<"Handoff updates="<<player.updates<<" edges="<<edges<<" bank="<<unsigned(after.opening().state().prg_bank_shadow)<<" phase="<<unsigned(after.phase())<<" room="<<unsigned(after.rooms().state().active_room)<<" pending="<<unsigned(after.rooms().state().pending_room)<<'\n';
    const unsigned after_maze=player.updates;unsigned mazes=1;bool ending=false;
    unsigned water_rooms=0;
    unsigned boss_variants=0;
    std::array<bool,128> ending_frames{};
    bool water_ambush_entered=false,water_ambush_had_targets=false,water_ambush_cleared=false,water_ambush_returned=false;
    const auto verified_destination=[&]{
        const auto& scene=game->session().scene();
        if(verify_ending)return scene.opening().state().prg_bank_shadow==5 && scene.opening().state().frame_index==0x5e && mazes==2 && !game->maze_run_selection();
        return scene.opening().state().prg_bank_shadow==0 && static_cast<unsigned>(scene.phase())==(act==11 && !verify_water_route ? 5u : 3u) &&
            scene.rooms().state().active_room==(verify_water_route ? 0x49 : verify_water ? 0x47 : act==7 ? 0x37 : act==11 ? 0x46 : 0x45) &&
            mazes==(act==11 ? 2u : 1u) && !game->maze_run_selection();
    };
    player.trace=nullptr;
    std::ofstream water_trace(output/"water.tsv");
    water_trace<<"update\troom\tx\ty\tcoarse\tfine\tlock\ttransition\tinput\n";
    std::array<bool,3> dumped_water{};
    while(player.updates-after_maze<continuation){
        const auto& scene=game->session().scene();
        if(scene.opening().state().prg_bank_shadow==5 && scene.opening().state().frame_index<ending_frames.size())
            ending_frames[scene.opening().state().frame_index]=true;
        if(scene.opening().state().prg_bank_shadow==5 && scene.opening().state().frame_index==0x5e){ending=true;break;}
        if(verify && verified_destination())break;
        if(scene.opening().state().prg_bank_shadow==2 && scene.pan_zoom().state().room==0x69 && scene.pan_zoom().state().phase==19){
            require(scene.pan_zoom().state().failure_status==0,"Final encounter took its failure return");
            boss_variants|=1u<<(scene.pan_zoom().state().special_variant&7);
        }
        if(scene.opening().state().prg_bank_shadow==2 && scene.pan_zoom().state().room==0x66 && scene.pan_zoom().state().phase==19){
            water_ambush_entered=true;
            require(scene.pan_zoom().state().failure_status==0,"Water ambush took its failure return");
            water_ambush_had_targets|=scene.pan_zoom().state().object_count!=0;
            water_ambush_cleared|=water_ambush_had_targets && scene.pan_zoom().state().object_count==0;
        }
        if(scene.opening().state().prg_bank_shadow==0 && scene.rooms().state().active_room==0x47 && water_ambush_cleared)
            water_ambush_returned=true;
        if(scene.opening().state().prg_bank_shadow==4){
            const unsigned before=player.updates;
            for(unsigned wait=0;wait<900 && player.state().frame_state!=8;++wait)player.update();
            require(player.state().frame_state==8,"Additional campaign maze did not reach input");
            if(verify && act==11)require(scene.rooms().state().active_room==0x44 && player.state().selector==11 &&
                player.state().grid_x==7 && player.state().grid_y==0 && player.state().facing==2,"Story did not resume the original second maze entrance");
            save(output/("maze-"+std::to_string(++mazes)+"-entry.g13s"),*game);
            const auto count=navigate(player,*image);
            std::cout<<"Additional maze selector="<<unsigned(scene.maze().state().selector)<<" updates="<<player.updates-before<<" edges="<<count<<'\n';
        }else {
            auto input=act==1 ? navigation.input(scene,entered_at+player.updates) : test::campaign_input(scene,entered_at+player.updates,true,true,&aim);
            if(scene.opening().state().prg_bank_shadow==0 && scene.phase()==GameplayPhase::RoomCode2 && scene.rooms().state().active_room>=0x46 && scene.rooms().state().active_room<=0x48){
                // $E582's first immutable event requires world columns $45..$4B
                // and player Y $D0..$E0. Stay above the rocks until the vertical
                // passage at world X $480, then descend using one axis at a
                // time. Diagonal input into the floor masks both directions.
                const auto y=scene.sprites().state().sprites[0].y;
                const unsigned water_room=scene.rooms().state().active_room;
                water_rooms|=1u<<(water_room-0x46);
                if(!dumped_water[water_room-0x46]){dumped_water[water_room-0x46]=true;const auto& room=scene.rooms().state();const auto* def=image->rooms().room(water_room);
                    std::ofstream map(output/("water-tiles-"+std::to_string(water_room)+".txt"));
                    map<<"x="<<unsigned(scene.sprites().state().sprites[0].x)<<" y="<<unsigned(y)<<" scroll="<<unsigned(room.vertical_scroll)<<" words="<<unsigned(def->record.parameter_words)<<'\n';
                    for(unsigned row=0;row<30;++row){for(unsigned col=0;col<def->record.parameter_words*32u;++col){const auto column=image->room_tiles().column(room.parameters,def->record.parameter_words,room.palette_option_high,room.palette_option_low,col/2);
                        map<<(column && (col&1 ? column->right[row] : column->left[row])<0x60 ? '.' : '#');}map<<'\n';}}
                const auto& room=scene.rooms().state();
                const unsigned world_x=room.coarse_scroll*256u+room.fine_scroll+scene.sprites().state().sprites[0].x;
                const unsigned turn_x=water_room==0x47 ? 0x680 : water_room==0x48 ? 0x4b0 : 0x480;
                const unsigned target_y=world_x<turn_x ? (water_room==0x47 ? 112 : water_room==0x48 ? 128 : 64) : water_room==0x46 ? 212 : 8;
                // Input is polled in the shared tail for the next update. A
                // small waypoint band prevents reversal on that one-tick lag.
                input=static_cast<std::uint8_t>((input&~0xf0u) | (y+2u<target_y ? 0x20 : y>target_y+2u ? 0x10 : world_x<turn_x ? 0x80 : 0));
                if((player.updates&31)==0){const auto& room=scene.rooms().state();
                    water_trace<<player.updates<<'\t'<<unsigned(room.active_room)<<'\t'<<unsigned(scene.sprites().state().sprites[0].x)<<'\t'<<unsigned(y)<<'\t'<<unsigned(room.coarse_scroll)<<'\t'<<unsigned(room.fine_scroll)<<'\t'<<unsigned(room.palette_hold)<<'\t'<<unsigned(room.transition_active)<<'\t'<<unsigned(input)<<'\n';}
            }
            player.update(input);
        }
    }
    player.compare_save();
    save(output/"continued.g13s",*game);
    const auto& final=game->session().scene();
    std::cout<<"Continued bank="<<unsigned(final.opening().state().prg_bank_shadow)<<" phase="<<unsigned(final.phase())<<" room="<<unsigned(final.rooms().state().active_room)<<" pending="<<unsigned(final.rooms().state().pending_room)
        <<" exact_updates="<<player.updates<<" mazes="<<mazes<<" ending="<<ending
        <<" water_rooms="<<water_rooms<<" ambush="<<water_ambush_entered<<','<<water_ambush_cleared<<','<<water_ambush_returned<<" boss_variants="<<boss_variants<<'\n';
    if(verify)require(verified_destination(),"Connected post-maze campaign destination was not reached");
    if(verify_water_route || verify_ending)require(water_rooms==7 && water_ambush_entered && water_ambush_had_targets && water_ambush_cleared && water_ambush_returned,
        "Water route did not visit all three rooms and clear/return from the original ambush");
    if(verify_ending){
        require(ending && (boss_variants&0x7e)==0x7e,"Campaign ending skipped a final boss variant");
        for(const unsigned frame:{0x48,0x49,0x4a,0x52,0x54,0x5b,0x5e})
            require(ending_frames[frame],"Connected campaign ending tableau path was incomplete");
    }
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
