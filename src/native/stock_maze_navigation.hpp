#pragma once
// Test/development input driver only. Plans from immutable stock maze data;
// all movement, fighting and handoffs still run through ordinary NES input.
#include "frame_runtime.hpp"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <functional>
#include <queue>
#include <stdexcept>
#include <utility>
namespace golgo13::native::test::stock {
using namespace golgo13::decomp;
inline void require(bool value,const std::string& message){if(!value)throw std::runtime_error(message);}
inline unsigned cell(unsigned zone,unsigned x,unsigned y){return zone*256+y*16+x;}
struct Edge{unsigned from=0,to=0,direction=0;bool exit=false,pickup=false,resupply=false,turn_exit=false;};
// Independent test decoder of the stock sorted spawn lists. It is deliberately
// outside the shipping runtime and never changes the immutable game assets.
inline std::optional<unsigned> object_at(const NativeCartridgeImage& assets,unsigned zone,unsigned x,unsigned y,unsigned direction){
    const auto& bytes=assets.program_data();
    const auto byte=[&](unsigned at){return bytes.at(65536+at-32768);};
    const auto word=[&](unsigned at){return unsigned(byte(at))|unsigned(byte(at+1))<<8;};
    const auto cells=word(0x86df+zone*2),facings=word(0x8703+zone*2),types=word(0x8727+zone*2);
    for(unsigned i=0;i<256;++i){
        const auto at=byte(cells+i);if(at>x*16+y)break;
        const auto facing=byte(facings+i);
        if(at==x*16+y && ((facing&128) || facing==direction))return byte(types+i)&63;
    }
    return std::nullopt;
}
inline std::vector<Edge> plan(const NativeCartridgeImage& assets,const MazeRoomState& state){
    const auto start=cell(state.selector,state.grid_x,state.grid_y);
    constexpr int dx[]{0,1,0,-1},dy[]{-1,0,1,0};
    std::vector<unsigned> distance(18*256,~0u);std::vector<Edge> previous(distance.size());
    using Entry=std::pair<unsigned,unsigned>;
    std::priority_queue<Entry,std::vector<Entry>,std::greater<Entry>> pending;pending.push({0,start});distance.at(start)=0;
    while(!pending.empty()){
        const auto cost=pending.top().first,from=pending.top().second;pending.pop();if(cost!=distance[from])continue;
        const unsigned zone=from/256,x=from%16,y=(from%256)/16;
        for(unsigned d=0;d<4;++d){
            const MazePose pose{std::uint8_t(x),std::uint8_t(y),static_cast<MazeFacing>(d)};
            const auto view=assets.maze_world().sample(zone,pose);if(!view)continue;
            const auto field=view->view.near_fields[0];
            Edge edge{from,0,d,false};int nx=int(x)+dx[d],ny=int(y)+dy[d];unsigned target=zone;
            // Stock descriptor 12 leaves through the marker-turn handler,
            // not the room-event list or a door. Turning east on row two
            // invokes its ordinary campaign handoff (bank four $81CC).
            edge.turn_exit=zone==12 && y==2 && d==1;
            if(edge.turn_exit){edge.to=from;edge.exit=true;}
            const auto object=object_at(assets,zone,x,y,d);
            const auto* source_layout=assets.maze_world().layout(zone);
            const bool wall=object && *object==3 && !state.destroyed_walls.contains({source_layout->identity,std::uint8_t(x),std::uint8_t(y),std::uint8_t(d)});
            edge.resupply=object && !state.remaining_grenade_charges && (*object==1 || *object==6 || *object==0x11);
            if(object && (((*object==0x1b || *object==0x0a) && !state.route_gate_a) ||
                (*object==0x26 && !state.route_gate_b) || (*object==0x10 && !state.route_gate_a && !state.route_gate_c) ||
                (*object==0x0f && !state.route_gate_a && !state.view_overlay_gate_0a))){
                edge.to=from;edge.pickup=true;
            }
            if(edge.resupply){edge.to=from;edge.pickup=true;}
            if(wall && !state.remaining_grenade_charges && !edge.pickup)continue;
            if(field==1 && !edge.pickup && !edge.turn_exit)continue;
            if(field>=2 && !edge.pickup && !edge.turn_exit){
                const auto event=assets.maze_events().lookup(zone,x,y,std::uint8_t(d));if(!event)continue;
                if(event->interaction()){
                    const auto* decision=assets.maze_transitions().interaction(event->interaction_index());
                    if(!decision || event->interaction_index()==0)continue;
                    edge.exit=decision->transition.campaign_room.has_value();
                    const auto arrival=decision->transition.arrive(std::uint8_t(zone),pose);
                    target=arrival.selector;nx=arrival.pose.x;ny=arrival.pose.y;
                }else if(event->action){
                    switch(*event->action){
                    case MazeRoomEventHandler::Stop:continue;
                    case MazeRoomEventHandler::North:case MazeRoomEventHandler::East:
                    case MazeRoomEventHandler::South:case MazeRoomEventHandler::West:break;
                    case MazeRoomEventHandler::ExitOrSpawnGateA:
                        if(!(state.route_gate_a|state.route_gate_b))continue;
                        edge.exit=true;break;
                    case MazeRoomEventHandler::ExitOrSpawnGateB:
                        if(!state.route_gate_a)continue;
                        edge.exit=true;break;
                    case MazeRoomEventHandler::WestOrSpawnGateA:case MazeRoomEventHandler::WestOrSpawnGateB:
                        if(!(state.route_gate_a|state.route_gate_c))continue;
                        break;
                    case MazeRoomEventHandler::FirstViewPlanOrSpawn:
                        if(!(state.route_gate_a|state.route_gate_c))continue;
                        target=6;nx=1;ny=7;break;
                    case MazeRoomEventHandler::SecondViewPlanOrSpawn:
                        if(!(state.route_gate_a|state.route_gate_c))continue;
                        target=4;nx=int(x)+3;ny=0;break;
                    default:edge.exit=true;break;
                    }
                }else continue;
            }
            if(edge.exit || edge.pickup){
                std::vector<Edge> result{edge};auto at=from;
                while(at!=start){result.push_back(previous[at]);at=previous[at].from;}
                std::reverse(result.begin(),result.end());return result;
            }
            const auto* layout=assets.maze_world().layout(target);
            if(!layout || nx<0 || ny<0 || nx>=layout->width || ny>=layout->height)continue;
            const auto destination_object=object_at(assets,target,unsigned(nx),unsigned(ny),d);
            if(target==zone && destination_object && (*destination_object==5 || *destination_object==0x1a)){
                const auto* fall=assets.maze_transitions().fall(std::uint8_t(target));
                if(fall && fall->transition.reload_descriptor){
                    const auto arrival=fall->transition.arrive(std::uint8_t(target),{std::uint8_t(nx),std::uint8_t(ny),static_cast<MazeFacing>(d)});
                    target=arrival.selector;nx=arrival.pose.x;ny=arrival.pose.y;
                    layout=assets.maze_world().layout(target);
                    if(!layout || nx>=layout->width || ny>=layout->height)continue;
                }
            }
            edge.to=cell(target,unsigned(nx),unsigned(ny));
            const unsigned next=cost+1+(wall ? 100 : 0);
            if(next<distance[edge.to]){distance[edge.to]=next;previous[edge.to]=edge;pending.push({next,edge.to});}
        }
    }
    throw std::runtime_error("No planned stock maze exit from cell "+std::to_string(start));
}
enum class Goal { StockRun, CampaignReturn };
class Player{
    Goal goal=Goal::StockRun;
public:
    FrameRuntime& game;unsigned updates=0,shots=0,confirmations=0;std::ostream* trace=nullptr;
    std::unique_ptr<FrameRuntime> owned_replay;
    FrameRuntime* replay=nullptr;
    std::filesystem::path artifacts;bool retained_rear=false;
    // An existing continuation peer is borrowed without importing over it;
    // callers can preserve their comparison boundary from power-on.
    Player(FrameRuntime& value,const std::shared_ptr<const NativeCartridgeImage>& assets,std::ostream* log=nullptr,std::filesystem::path output={},Goal purpose=Goal::StockRun,FrameRuntime* continuation=nullptr):goal(purpose),game(value),trace(log),owned_replay(continuation ? nullptr : std::make_unique<FrameRuntime>(assets)),replay(continuation ? continuation : owned_replay.get()),artifacts(std::move(output)){
        require(replay!=&game,"Maze replay must be an independent runtime");
        require(replay->configure_gameplay_rules(game.gameplay_rules()),"Cannot configure stock replay policy");
        require(replay->configure_remember_maze_walls(game.remember_maze_walls()),"Cannot configure stock replay wall history");
        std::string error;std::vector<std::uint8_t> bytes;
        require(game.export_save(bytes,error),"Stock entry save rejected: "+error);
        if(continuation){std::vector<std::uint8_t> peer;require(replay->export_save(peer,error) && peer==bytes,"Existing maze continuation differs at entry");}
        else require(replay->import_save(bytes,error),"Stock entry save rejected: "+error);
    }
    const MazeRoomState& state() const{return game.session().scene().maze().state();}
    unsigned position() const{return cell(state().selector,state().grid_x,state().grid_y);}
    bool finished() const{return goal==Goal::CampaignReturn ? game.session().scene().opening().state().prg_bank_shadow!=4 : game.maze_run_progress().finished;}
    std::string context() const{
        const auto& s=state();return " selector="+std::to_string(s.selector)+" pose="+std::to_string(s.grid_x)+","+std::to_string(s.grid_y)+","+std::to_string(s.facing)+
            " frame="+std::to_string(s.frame_state)+" busy="+std::to_string(s.animation_busy)+" path="+std::to_string(s.forward_path_selector)+
            " object="+std::to_string(s.objects[0].type)+" actions="+std::to_string(s.objects[0].action_flags)+" blockers="+std::to_string(s.object_block_flags)+
            " objectstage="+std::to_string(s.objects[0].stage)+" gates="+std::to_string(s.route_gate_a)+","+std::to_string(s.route_gate_b)+","+std::to_string(s.route_gate_c)+" grenades="+std::to_string(s.remaining_grenade_charges);
    }
    void update(std::uint8_t input=0){
        require(++updates<=100000,"Stock run exceeded limit"+context());
        if(trace){const auto& s=state();const auto& o=s.objects[0];*trace<<updates<<'\t'<<unsigned(input)<<'\t'<<unsigned(s.selector)<<'\t'<<unsigned(s.grid_x)<<'\t'<<unsigned(s.grid_y)<<'\t'<<unsigned(s.facing)<<'\t'<<unsigned(s.animation_busy)<<'\t'<<unsigned(s.attack_setup_oam[3])<<'\t'<<unsigned(o.type)<<'\t'<<unsigned(o.stage)<<'\t'<<unsigned(o.x)<<'\t'<<unsigned(o.graphic_index)<<'\t'<<unsigned(o.work_0e)<<'\t'<<unsigned(o.action_flags)<<'\t'<<unsigned(s.opponent_completion_a)<<'\t'<<unsigned(s.opponent_completion_b)<<'\n';}
        require(game.update(input).status==NativeStepStatus::Advanced,"Stock run unsupported"+context());
        require(replay->update(input).status==NativeStepStatus::Advanced && game.memory().cpu_ram==replay->memory().cpu_ram &&
            game.display().pixels()==replay->display().pixels() && game.display().pcm()==replay->display().pcm(),
            "Stock save replay changed RAM, pixels or PCM"+context());
        if(!artifacts.empty() && !retained_rear && state().selector==11 && state().active_object_count &&
            (state().objects[0].type&63)==11 && state().objects[0].work_0e){
            std::vector<std::uint8_t> bytes;std::string error;
            require(game.export_save(bytes,error),"Cannot retain rear-opponent checkpoint: "+error);
            std::ofstream file(artifacts/"rear-opponent.g13s",std::ios::binary);
            file.write(reinterpret_cast<const char*>(bytes.data()),bytes.size());require(bool(file),"Cannot write rear-opponent checkpoint");
            retained_rear=true;
        }
    }
    void compare_save() const{
        std::string error;std::vector<std::uint8_t> a,b;
        require(game.export_save(a,error) && replay->export_save(b,error) && a==b,"Stock final save continuation differs: "+error);
    }
    void pulse(std::uint8_t input){update(input);if(!finished())update();}
    void ready(){
        for(unsigned i=0;i<900;++i){
            if(finished())return;
            if(state().frame_state==8){
                const auto type=state().active_object_count ? state().objects[0].type&63 : 0;
                if(type==0x27 || type==0x28 || type==0x0a)fight_boss();
                update();if(state().animation_busy)pulse(2);
                if(finished() || (state().frame_state==8 && !state().animation_busy))return;
            }else update();
        }
        throw std::runtime_error("Stock input did not recover"+context());
    }
    void fight_boss(){
        unsigned held=0;
        for(unsigned tick=0;tick<8000;++tick){
            const auto& s=state();const auto& o=s.objects[0];const auto type=o.type&63;
            if(finished() || !s.active_object_count)return;
            if(s.frame_state!=8){held=0;update();continue;}
            unsigned input=0;
            if(type>=0x0b && type<=0x0d){
                // The departed opponent remains in the room, represented by
                // a directional hazard variant. The original $8B69 table
                // maps B->A on reverse, C->A on right, D->A on left. Turning
                // toward it preserves its remaining HP; re-entering the room
                // instead respawns the encounter and loses that progress.
                input=s.animation_busy ? 2 : type==0x0b ? 0x20 : type==0x0c ? 0x80 : 0x40;
            }else if(type!=0x27 && type!=0x28 && type!=0x0a)return;
            else if(o.action_flags&0x40){
                if(!s.animation_busy)input=1;
                else if(o.graphic_index==0 && o.x==s.attack_setup_oam[3])input=1;
                else if(int(o.x)-s.attack_setup_oam[3]>28)input=0x80;
                else if(int(o.x)-s.attack_setup_oam[3]< -28)input=0x40;
            }
            if(input==held)input=0;held=input;update(std::uint8_t(input));
        }
        throw std::runtime_error("Stock opponent not defeated"+context());
    }
    void attack(){
        ready();if(finished())return;pulse(1);
        if(state().animation_busy){
            for(unsigned i=0;i<400 && state().animation_busy;++i){
                const MazeObjectRecord* target=nullptr;
                for(unsigned j=state().active_object_count;j>0;--j)if(state().objects[j-1].action_flags&0x40){target=&state().objects[j-1];break;}
                if(!target){pulse(2);break;}
                const auto aim=state().attack_setup_oam[3];
                if(target->x==aim && ((target->type&63)!=10 || target->graphic_index==0)){pulse(1);break;}
                const int delta=int(target->x)-aim;
                update(i%2==0 && delta>28 ? 0x80 : i%2==0 && delta< -28 ? 0x40 : 0);
            }
        }
        ++shots;for(unsigned i=0;i<12 && !finished();++i)update();ready();
    }
    void face(unsigned direction){
        for(unsigned attempt=0;attempt<32;++attempt){
            ready();if(finished() || state().facing==direction)return;
            const auto before=state().facing;pulse(0x80);ready();
            if(state().facing==before)attack();
        }
        throw std::runtime_error("Stock turn blocked"+context());
    }
    // Return false when a trap changes the planned arrival, so the route is
    // recalculated from the actual live position instead of teleporting back.
    bool travel(const Edge& edge){
        require(position()==edge.from,"Stock route lost source");
        for(unsigned attempt=0;attempt<40;++attempt){
            if(edge.turn_exit && state().facing==edge.direction)face((edge.direction+1)&3);
            face(edge.direction);if(finished())return true;
            if(position()!=edge.from)return false;
            require(!edge.turn_exit,"Stock turn exit did not hand off"+context());
            if(edge.pickup){
                if(edge.resupply){
                    for(unsigned shot=0;shot<40 && !state().remaining_grenade_charges;++shot)attack();
                    require(state().remaining_grenade_charges!=0,"Stock grenade reward not obtained"+context());return false;
                }
                const auto before=std::array<std::uint8_t,4>{state().route_gate_a,state().route_gate_b,state().route_gate_c,state().view_overlay_gate_0a};
                for(unsigned i=0;i<600;++i){
                    update(i%8==0 ? 1 : i%8==4 ? 2 : 0);
                    if(finished() || before!=std::array<std::uint8_t,4>{state().route_gate_a,state().route_gate_b,state().route_gate_c,state().view_overlay_gate_0a}){ready();return false;}
                }
                throw std::runtime_error("Stock pickup not collected"+context());
            }
            pulse(0x10);
            for(unsigned i=0;i<900 && !finished() && state().frame_state!=8 && state().frame_state!=0x10 && state().frame_state!=0x16;++i)update();
            if(!finished() && (state().frame_state==0x10 || state().frame_state==0x16)){pulse(1);++confirmations;}
            ready();if(finished())return true;
            if(!edge.exit && position()==edge.to)return true;
            if(position()!=edge.from)return false;
            if((state().objects[0].type&63)==3 && !state().remaining_grenade_charges)return false;
            if((state().objects[0].type&63)==11 && (state().object_block_flags&0x80)){
                pulse(0x80);ready();pulse(0x40);ready();
            }
            attack();
        }
        throw std::runtime_error("Stock planned edge blocked"+context());
    }
};

} // namespace golgo13::native::test::stock
