// Development navigation only: immutable layout/event data plans the route;
// every movement, fight, grenade, ladder and exit uses ordinary NES input.
#include "frame_runtime.hpp"
#include "stock_maze_navigation.hpp"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <queue>
#include <stdexcept>

using namespace golgo13::native;
using namespace golgo13::decomp;
namespace {
void require(bool value,const std::string& message){if(!value)throw std::runtime_error(message);}
std::vector<std::uint8_t> read(const std::filesystem::path& path){
    std::ifstream file(path,std::ios::binary);require(bool(file),"Missing assets");
    return {std::istreambuf_iterator<char>(file),std::istreambuf_iterator<char>()};
}
using golgo13::native::test::stock::Player;
using golgo13::native::test::stock::plan;
void replay_recorded(const std::shared_ptr<const NativeCartridgeImage>& assets,const std::filesystem::path& fixture){
    std::ifstream input(fixture);std::string magic;unsigned version=0,count=0;
    require(bool(input>>magic>>version>>count) && magic=="GOLGO_STOCK_INPUT" && version==1 && count==18,"Recorded stock inputs must cover all eighteen entrances");
    std::array<bool,18> seen{};unsigned total=0;
    for(unsigned entry=0;entry<count;++entry){
        unsigned selector=0,frames=0,runs=0;
        require(bool(input>>selector>>frames>>runs) && selector<18 && !seen[selector] && frames>0 && frames<=100000 && runs>0 && runs<=frames,"Invalid stock input fixture entry");seen[selector]=true;
        auto game=std::make_unique<FrameRuntime>(assets);game->reset();GameplayRules rules;
        rules.health=rules.ammunition=CounterProtection::Infinite;rules.disable_passive_health_loss=true;
        require(game->configure_gameplay_rules(rules),"Cannot configure recorded route protections");
        std::string error;golgo::host::MazeSelection selection;selection.stock=int(selector);
        require(game->start_maze_run(selection,error),"Cannot start recorded stock route: "+error);Player player(*game,assets);
        for(unsigned run=0;run<runs;++run){
            unsigned duration=0,buttons=0;
            require(bool(input>>duration>>buttons) && duration>0 && duration<=frames-player.updates && buttons<256,"Invalid stock input run");
            for(unsigned tick=0;tick<duration;++tick){
                require(!player.finished(),"Recorded stock route finished before its final input");player.update(std::uint8_t(buttons));
            }
        }
        require(player.updates==frames && game->maze_run_progress().finished && game->maze_run_progress().won,"Recorded stock route did not reach its winning exit");
        if(selector==11)require(player.state().opponent_completion_a!=0,"Recorded stock opponent was not defeated");
        if(selector==12)require(player.state().opponent_completion_b!=0 && player.state().grid_y==2 && player.state().facing==1 &&
            game->session().scene().rooms().state().pending_room==0x2d,"Recorded stock arena did not take its original turn exit");
        player.compare_save();total+=frames;
        std::cout<<"Recorded stock selector="<<selector<<" cleared; "<<frames<<" exact RAM/pixel/PCM replay updates and final save\n";
    }
    input>>std::ws;require(input.eof(),"Trailing stock input fixture data");
    for(const auto visited:seen)require(visited,"Recorded stock inputs omitted an entrance");
    std::cout<<count<<" recorded stock maze routes, "<<total<<" exact continuation updates; all original entrances cleared\n";
}
}
int main(int argc,char** argv){try{
    require(argc==3 || argc==4 || (argc==5 && std::string(argv[3])=="--replay"),"Expected assets, output directory, optional selector or --replay INPUTS");
    const std::filesystem::path assets=argv[1],output=argv[2];std::filesystem::create_directories(output);
    const auto image=std::make_shared<const NativeCartridgeImage>(read(assets/"prg.bin"),read(assets/"chr.bin"));
    if(argc==5){replay_recorded(image,argv[4]);return 0;}
    const unsigned first=argc==4 ? unsigned(std::stoul(argv[3])) : 0,last=argc==4 ? first+1 : 18;
    require(first<18,"Invalid stock selector");
    std::ofstream summary(output/"summary.tsv");require(bool(summary),"Cannot write stock route summary");
    summary<<"selector\tcleared\tedges\tupdates\tattacks\tconfirmations\treplans\tfinal_selector\tx\ty\tgrenades\n";
    unsigned failures=0;
    for(unsigned selector=first;selector<last;++selector){
        auto game=std::make_unique<FrameRuntime>(image);game->reset();GameplayRules rules;
        rules.health=rules.ammunition=CounterProtection::Infinite;rules.disable_passive_health_loss=true;
        require(game->configure_gameplay_rules(rules),"Cannot configure navigation protections");
        golgo::host::MazeSelection selection;selection.stock=int(selector);std::string error;
        require(game->start_maze_run(selection,error),"Cannot start stock maze: "+error);
        std::ofstream trace(output/("stock-"+std::to_string(selector)+"-input.tsv"));
        trace<<"update\tinput\tselector\tx\ty\tfacing\taiming\taim_x\ttype\tstage\tobject_x\tgraphic\thits\tactions\topponent_a\topponent_b\n";
        Player player(*game,image,&trace,output);unsigned edges=0,replans=0;bool cleared=false;
        try{
            while(!player.finished()){
                require(++replans<=64,"Too many stock route replans");
                const auto path=plan(*image,player.state());
                for(const auto& edge:path){
                    ++edges;if(!player.travel(edge) || player.finished())break;
                }
            }
            require(game->maze_run_progress().won,"Stock run lost");
            player.compare_save();cleared=true;
            std::cout<<"PASS selector="<<selector<<" edges="<<edges<<" updates="<<player.updates<<" attacks="<<player.shots<<" confirmations="<<player.confirmations<<'\n';
        }catch(const std::exception& failure){
            ++failures;std::cerr<<"FAIL selector="<<selector<<' '<<failure.what()<<'\n';
            std::vector<std::uint8_t> save;require(game->export_save(save,error),"Cannot retain stock failure: "+error);
            std::ofstream file(output/("stock-"+std::to_string(selector)+".g13s"),std::ios::binary);
            file.write(reinterpret_cast<const char*>(save.data()),save.size());
            require(bool(file),"Cannot write stock failure checkpoint");
        }
        const auto& final=player.state();
        summary<<selector<<'\t'<<cleared<<'\t'<<edges<<'\t'<<player.updates<<'\t'<<player.shots<<'\t'<<player.confirmations<<'\t'<<replans<<'\t'<<unsigned(final.selector)<<'\t'<<unsigned(final.grid_x)<<'\t'<<unsigned(final.grid_y)<<'\t'<<unsigned(final.remaining_grenade_charges)<<'\n';
        require(bool(summary) && bool(trace),"Cannot write stock route evidence");
    }
    std::cout<<"Stock entries="<<last-first<<" cleared="<<last-first-failures<<" unresolved="<<failures<<"; all completed updates retain exact imported RAM/pixel/PCM continuation\n";
    return failures ? 2 : 0;
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
