#include "input_menu.hpp"
#include "maze_run_overlay.hpp"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>

using namespace golgo13::native;
using namespace golgo13::decomp;
namespace {
void require(bool value,const char* message){if(!value)throw std::runtime_error(message);}
std::vector<std::uint8_t> load(const std::string& path){std::ifstream file(path,std::ios::binary);require(bool(file),"Missing run assets");return {std::istreambuf_iterator<char>(file),std::istreambuf_iterator<char>()};}
void step(FrameRuntime& game){require(game.update(0).status==NativeStepStatus::Advanced,"Run stopped during native update");}
void fixture(const std::string& directory,const char* name,const FrameRuntime& game) {
    std::string error;std::vector<std::uint8_t> bytes;require(game.export_save(bytes,error),"Cannot save run fixture");
    std::ofstream file(std::filesystem::path(directory)/name,std::ios::binary);file.write(reinterpret_cast<const char*>(bytes.data()),bytes.size());require(bool(file),"Cannot write run fixture");
}
void ppm(const std::string& directory,const char* name,const MazeRunOverlay& overlay,const MapOverlay* base=nullptr) {
    std::array<std::uint32_t,256*240> pixels{};if(base)base->paint(pixels);overlay.paint(pixels);
    std::ofstream file(std::filesystem::path(directory)/name,std::ios::binary);file<<"P6\n256 240\n255\n";
    for(auto color:pixels){const char rgb[]{char(color>>16),char(color>>8),char(color)};file.write(rgb,3);}require(bool(file),"Cannot write run UI fixture");
}
struct Host final : NativeMenuHost {
    FrameRuntime& game;explicit Host(FrameRuntime& value):game(value){}
    bool keyboard_available() const override{return true;}
    std::string binding_name(InputBinding) const override{return "KEY";}
    bool save_input(const InputProfile&,std::string&) override{return true;}
    void request_quit() override{}
    bool maze_mode_available() const override{return true;}
    bool maze_run_finished() const override{return game.maze_run_finished();}
    bool can_resume_game() const override{return game.can_continue() && !game.maze_run_finished();}
    bool challenge_active() const override{return game.gameplay_rules().challenge;}
    bool start_game_maze(golgo::host::MazeSelection selection,std::string& error) override{return game.start_maze_run(selection,error);}
    void end_game_maze() override{game.reset();}
};
void checks(const std::string& assets,const std::string& output) {
    std::filesystem::create_directories(output);
    const auto image=std::make_shared<const NativeCartridgeImage>(load(assets+"/prg.bin"),load(assets+"/chr.bin"));
    auto game=std::make_unique<FrameRuntime>(image);game->reset();std::string error;
    GameplayRules policies;policies.health=policies.ammunition=CounterProtection::Infinite;
    require(game->configure_gameplay_rules(policies),"Cannot configure test policies");
    for(unsigned index=0;index<18;++index) {
        golgo::host::MazeSelection selection;selection.stock=static_cast<int>(index);selection.challenge=(index&1)!=0;
        if(!game->start_maze_run(selection,error))throw std::runtime_error(error);
        const auto* run=game->maze_run_selection();
        require(run && run->stock==int(index) && run->seed==index && run->generation==1 && !game->generated_maze() &&
            game->maze_run_progress().entered && !game->maze_run_progress().frames && game->gameplay_rules().challenge==selection.challenge,
            "Stock run did not own canonical metadata/timer/challenge");
        std::vector<std::uint8_t> bytes;require(game->export_save(bytes,error) && bytes[8]==7,"Stock run not written as V7");
        auto copy=std::make_unique<FrameRuntime>(image);copy->configure_gameplay_rules(policies);
        require(copy->import_save(bytes,error) && copy->maze_run_selection() && copy->maze_run_selection()->stock==int(index),"Stock run did not restore");
        for(unsigned tick=0;tick<16;++tick){step(*game);step(*copy);require(game->memory().cpu_ram==copy->memory().cpu_ram && game->display().pcm()==copy->display().pcm(),"Stock run continuation changed");}
        require(game->maze_run_progress().frames==16,"Stock run clock did not advance");
    }
    golgo::host::MazeSelection selection;selection.stock=0;selection.challenge=true;
    require(game->start_maze_run(selection,error),"Cannot start stock exit fixture");
    fixture(output,"stock-active.g13s",*game);
    MazeRunOverlay overlay;overlay.update(*game);
    require(!overlay.rectangles().empty() && overlay.rectangles().size()<512,"Timer overlay missing or excessive");
    for(const auto& r:overlay.rectangles())require(r.y>=232 && r.y+r.height<=240,"Timer overlapped compass");
    ppm(output,"timer.ppm",overlay);
    // Controlled stock exit boundary: execute the original interaction-3
    // campaign handoff instead of fabricating a finished run flag.
    auto exit=*game->checkpoint();exit.session.scene.maze.frame_state=0x1a;exit.session.scene.maze.interaction_index=3;
    exit.memory.cpu_ram[0x500]=0x1a;exit.memory.cpu_ram[0x82]=3;exit.maze_exploration.reset();
    require(game->restore(exit),"Cannot adopt stock exit boundary");step(*game);
    require(game->maze_run_finished() && game->maze_run_progress().won && game->session().scene().opening().state().prg_bank_shadow!=4,"Stock campaign exit did not finish run");
    fixture(output,"stock-won.g13s",*game);overlay.update(*game);ppm(output,"result.ppm",overlay);
    require(overlay.rectangles().size()<MapOverlay::maximum_stock_rectangles,"Result exceeds GPU UI budget");
    Host host(*game);InputProfile bindings;bindings.keys[8]={BindingKind::Key,18};bindings.keys[0]={BindingKind::Key,1};
    NativeInputMenu menu(host,bindings);PhysicalInput physical;physical.connected=true;
    menu.sample(physical,0);physical.keys[1]=true;const auto mapped=menu.sample(physical,0);
    require(menu.paused() && !menu.view().open() && menu.game_buttons(mapped)==0,"Completed run did not freeze ordinary input");
    physical.keys[1]=false;physical.keys[18]=true;menu.sample(physical,0);physical.keys[18]=false;menu.sample(physical,0);
    require(menu.view().open() && !menu.view().rows().front().enabled,"Finished run exposed Resume");
    const auto nav=[&](unsigned key){menu.sample(physical,key);menu.sample(physical,0);};
    for(unsigned i=0;i<8;++i)nav(NavDown);nav(NavAccept);
    require(menu.view().title()=="GAMEPLAY","Cannot reach gameplay settings from results");
    for(unsigned i=0;i<6;++i)nav(NavDown);nav(NavAccept);
    require(menu.view().title()=="MAZE MODE / NEW RUN","Native maze menu unavailable");
    nav(NavDown);nav(NavDown);nav(NavAccept); // Generated easy.
    require(menu.view().title()=="START MAZE / REPLACE CURRENT GAME?","Maze selection skipped confirmation");
    nav(NavDown);nav(NavAccept);
    require(!menu.view().open() && game->generated_maze() && !game->maze_run_finished(),"Menu did not start generated gameplay");
    overlay.update(*game,true);MapOverlay map;map.update(game->maze_map_state());ppm(output,"map-password.ppm",overlay,&map);
    for(const auto& r:overlay.rectangles()) {
        if(r.color==0xffffde79)require(r.y>=230,"Password overlaps close hint");
        if(r.color==0xff88e6dd)require(r.y>=220 && r.y+r.height<=227,"Close hint overlaps password");
    }
    auto bad=*game->checkpoint();bad.maze_run_selection->seed^=1;
    require(!game->restore(bad),"Run metadata mismatch accepted");
    require(game->start_maze_room(0,error) && !game->maze_run_selection() && !game->gameplay_rules().challenge,"Stock primitive retained run/challenge");
    std::vector<std::uint8_t> ordinary;require(game->export_save(ordinary,error) && ordinary[8]==6,"Ordinary game no longer writes V6");
    std::cout<<"18 stock run entries, V7 continuation, native exit/result, clock, challenge, result pause and menu-generated start passed\n";
}
}
int main(int argc,char** argv){try{require(argc==3,"Expected assets and output");checks(argv[1],argv[2]);}
catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
