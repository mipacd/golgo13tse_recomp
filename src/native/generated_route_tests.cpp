#include "frame_runtime.hpp"
#include <algorithm>
#include <fstream>
#include <iostream>
#include <iterator>
#include <queue>
#include <stdexcept>
#include <vector>

using namespace golgo13::decomp;
using namespace golgo13::native;
namespace {
void require(bool value,const char* message){if(!value)throw std::runtime_error(message);}
std::vector<std::uint8_t> load(const std::string& path) {
    std::ifstream file(path,std::ios::binary);require(bool(file),"Missing route assets");
    return {std::istreambuf_iterator<char>(file),std::istreambuf_iterator<char>()};
}
struct RouteEdge {unsigned from=0,to=0,direction=0;bool exit=false;};
unsigned cell(unsigned zone,unsigned x,unsigned y,unsigned width){return zone*256+y*width+x;}
std::vector<RouteEdge> route(const golgo::host::MazeDefinition& definition) {
    constexpr int dx[]{0,1,0,-1},dy[]{-1,0,1,0};
    const auto& first=definition.floors.front();const unsigned start=cell(0,first.start_x,first.start_y,first.width);
    const auto trap=[](const auto& floor,unsigned x,unsigned y){return std::any_of(floor.portals.begin(),floor.portals.end(),[&](const auto& p){return p.kind==golgo::host::MazeConnection::Fall && p.x==x && p.y==y;});};
    std::vector<bool> seen(definition.floors.size()*256);std::vector<RouteEdge> previous(seen.size());
    std::queue<unsigned> pending;pending.push(start);seen[start]=true;
    while(!pending.empty()) {
        const auto from=pending.front();pending.pop();const auto zone=from/256;const auto& f=definition.floors[zone];
        const unsigned x=(from%256)%f.width,y=(from%256)/f.width;
        for(unsigned d=0;d<4;++d) {
            RouteEdge edge{from,0,d,false};bool portal=false;
            for(const auto& p:f.portals)if(p.kind!=golgo::host::MazeConnection::Fall && p.x==x && p.y==y && p.facing==d) {
                portal=true;
                if(p.kind==golgo::host::MazeConnection::Exit)edge.exit=true;
                else {const auto& target=definition.floors.at(p.destination);edge.to=cell(p.destination,p.target_x,p.target_y,target.width);}
                break;
            }
            if(edge.exit) {
                std::vector<RouteEdge> result{edge};auto at=from;
                while(at!=start){result.push_back(previous[at]);at=previous[at].from;}
                std::reverse(result.begin(),result.end());return result;
            }
            if(!portal) {
                const int nx=int(x)+dx[d],ny=int(y)+dy[d];
                if(f.edge(x,y,d)!=0 || nx<0 || ny<0 || nx>=int(f.width) || ny>=int(f.height) || trap(f,nx,ny))continue;
                edge.to=cell(zone,nx,ny,f.width);
            }
            if(!seen[edge.to]){seen[edge.to]=true;previous[edge.to]=edge;pending.push(edge.to);}
        }
    }
    throw std::runtime_error("No connected safe route to generated exit");
}
class Player {
public:
    FrameRuntime& game;
    unsigned updates=0,shots=0,resupplies=0,transitions=0;
    explicit Player(FrameRuntime& value):game(value){}
    const MazeRoomState& state() const{return game.session().scene().maze().state();}
    unsigned position() const {return cell(state().selector,state().grid_x,state().grid_y,state().width);}
    std::string context() const {
        const auto& s=state();return " zone="+std::to_string(s.selector)+" pose="+std::to_string(s.grid_x)+","+std::to_string(s.grid_y)+","+std::to_string(s.facing)+
            " frame="+std::to_string(s.frame_state)+" busy="+std::to_string(s.animation_busy)+" objects="+std::to_string(s.active_object_count)+
            " type="+std::to_string(s.objects[0].type)+" action="+std::to_string(s.objects[0].action_flags)+" blocks="+std::to_string(s.objects[0].movement_block_flags)+
            " grenades="+std::to_string(s.remaining_grenade_charges);
    }
    void update(std::uint8_t input=0) {
        if(++updates>100000)throw std::runtime_error("Connected run exceeded update limit"+context());
        if(game.update(input).status!=NativeStepStatus::Advanced)throw std::runtime_error("Connected run unsupported"+context());
    }
    void ready() {
        for(unsigned i=0;i<600;++i) {
            if(game.maze_run_progress().finished)return;
            if(state().frame_state==8){
                update();
                // $6F is the persistent aiming mode, not a timed animation.
                // B cancels aiming when navigation needs the normal controls.
                if(state().animation_busy)pulse(2);
                if(state().frame_state==8 && !state().animation_busy)return;
            }
            else update();
        }
        throw std::runtime_error("Cannot regain standard input"+context());
    }
    void pulse(std::uint8_t input){update(input);update();}
    void attack(){
        ready();pulse(1);
        if(state().animation_busy) {
            auto target=state().attack_setup_oam[3];
            for(unsigned i=state().active_object_count;i>0;--i)if(state().objects[i-1].action_flags&0x40){target=state().objects[i-1].x;break;}
            for(unsigned i=0;i<3 && state().attack_setup_oam[3]!=target;++i)
                pulse(target<state().attack_setup_oam[3] ? 0x40 : 0x80);
            pulse(1);
        }
        ++shots;for(unsigned i=0;i<12;++i)update();ready();
    }
    void face(unsigned direction) {
        for(unsigned attempt=0;attempt<24;++attempt) {
            ready();if(state().facing==direction)return;
            const auto before=state().facing;pulse(0x80);ready();
            if(state().facing==before)attack();
        }
        throw std::runtime_error("Cannot turn"+context());
    }
    void replenish() {
        for(unsigned direction=0;direction<4;++direction) {
            ready();if(state().remaining_grenade_charges){++resupplies;return;}
            for(unsigned shot=0;shot<24;++shot) {
                ready();if(state().remaining_grenade_charges){++resupplies;return;}
                if(!(state().objects[0].action_flags&0x40))break;
                attack();
            }
            pulse(0x80);ready();
        }
        throw std::runtime_error("No usable grenade supply"+context());
    }
    void travel(const RouteEdge& edge) {
        require(position()==edge.from,"Connected route lost its planned source");
        for(unsigned attempt=0;attempt<40;++attempt) {
            face(edge.direction);pulse(0x10);
            // Corridor doors and ladders have different waiting phases.
            for(unsigned i=0;i<600 && state().frame_state!=8 && state().frame_state!=0x10 && state().frame_state!=0x16;++i)update();
            if(state().frame_state==0x10 || state().frame_state==0x16){pulse(1);++transitions;ready();}
            else ready();
            if(edge.exit && game.maze_run_progress().finished){require(game.maze_run_progress().won,"Connected exit lost run");return;}
            if(!edge.exit && position()==edge.to)return;
            if(position()!=edge.from)throw std::runtime_error("Unexpected generated arrival"+context());
            if(!state().remaining_grenade_charges)replenish();else attack();
        }
        throw std::runtime_error("Cannot traverse planned edge"+context());
    }
};
void checks(const std::string& assets) {
    const auto image=std::make_shared<const NativeCartridgeImage>(load(assets+"/prg.bin"),load(assets+"/chr.bin"));
    for(unsigned seed:{0x12345u,1u,2u})for(unsigned difficulty=0;difficulty<3;++difficulty) {
        auto game=std::make_unique<FrameRuntime>(image);game->reset();GameplayRules rules;
        // Isolate navigation/resource correctness from survival skill. Grenades
        // remain finite and every shot/throw/replenishment uses ordinary input.
        rules.health=rules.ammunition=CounterProtection::Infinite;require(game->configure_gameplay_rules(rules),"Cannot configure route policy");
        golgo::host::MazeSelection selection;selection.seed=seed;selection.difficulty=static_cast<golgo::host::MazeDifficulty>(difficulty);
        std::string error;if(!game->start_generated_maze(selection,error))throw std::runtime_error(error);
        const auto path=route(game->generated_maze()->definition());Player player(*game);
        for(const auto& edge:path)player.travel(edge);
        require(game->maze_run_progress().won,"Connected generated route did not finish");
        std::vector<std::uint8_t> bytes;require(game->export_save(bytes,error),"Cannot save connected completed run");
        auto restored=std::make_unique<FrameRuntime>(image);require(restored->import_save(bytes,error) && restored->maze_run_progress().won,
            "Completed connected run lost result on restore");
        std::cout<<"Connected difficulty="<<difficulty<<" seed="<<selection.seed<<" edges="<<path.size()<<" updates="<<player.updates<<" attacks="<<player.shots<<
            " replenishments="<<player.resupplies<<" portal confirmations="<<player.transitions<<'\n';
    }
}
}
int main(int argc,char** argv){try{require(argc==2,"Expected assets directory");checks(argv[1]);}
catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
