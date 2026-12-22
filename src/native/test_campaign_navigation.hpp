#pragma once

// Development navigation only. Immutable story/door records select waypoints;
// ordinary input still performs every move, encounter and scene transition.
#include "native_memory_bus.hpp"
#include "test_route_input.hpp"
#include "test_water_navigation.hpp"
#include <algorithm>
#include <array>
#include <cstdlib>
#include <optional>
#include <queue>
#include <vector>

namespace golgo13::native::test {
class CampaignNavigation {
    struct Door {
        std::uint8_t column,y,extent,destination;
        bool requires_up() const noexcept {return (y&0x80)!=0;}
        int world_x() const noexcept {return 16*column+8;}
    };
public:
    explicit CampaignNavigation(const decomp::NativeCartridgeImage& image):image_(image),water_(image) {
        const auto& data=image.program_data();
        const auto byte=[&](unsigned address){return data.at(7*16384+address-0xc000);};
        const auto word=[&](unsigned address){return byte(address)|(unsigned(byte(address+1))<<8);};
        for(unsigned room=0;room<doors_.size();++room){
            const unsigned list=word(0xe192+2*room);
            if(list<0xc000 || list>0xff00 || byte(list)>42)continue;
            for(unsigned i=0;i<byte(list);++i){
                const unsigned at=list+1+6*i;
                doors_[room].push_back({byte(at),byte(at+1),byte(at+2),byte(at+3)});
            }
        }
        // $F6EC selects phase-seven scenes by sound/story variant. A flags
        // byte with $80 advances that variant; $40 schedules a follow-up.
        // Keep table order, including later advancing scenes. A $40 follow-up
        // can move to a disconnected room group without changing the variant.
        for(unsigned variant=0;variant<story_goals_.size();++variant){
            const unsigned list=word(0xf6ec+2*variant);
            if(list<0xc000 || list>0xff00)continue;
            for(unsigned at=list;at<list+256 && byte(at)!=0xff;at+=2){
                if(byte(0xf77a+3*byte(at+1))&0xc0)story_goals_[variant].push_back(byte(at));
            }
        }
    }

    std::uint8_t input(const decomp::SceneController& scene,unsigned tick) {
        const auto& opening=scene.opening().state();
        if(opening.prg_bank_shadow!=0 || scene.phase()!=decomp::GameplayPhase::RoomCode2)water_.suspend();
        // Follow a returning actor through its invulnerable approach instead
        // of panning past before its original hit box becomes active.
        if(opening.prg_bank_shadow==2 && scene.pan_zoom().state().room>=0x60 && scene.pan_zoom().state().room<=0x63)
            return water_pan_input(scene.pan_zoom().state(),tick);
        if(opening.prg_bank_shadow==5 && opening.frame_index==0x39){
            // $9438 scrolls the scope artwork against random drift. Left/Up
            // increase its X/Y origins; Right/Down decrease them. NES B locks
            // the target only inside X $70..$77 and Y $6C..$73.
            const unsigned x=opening.bank_four_scene,y=opening.bank_four_stage;
            unsigned buttons=x<0x74 ? 0x40 : x>0x74 ? 0x80 : 0;
            buttons|=y<0x70 ? 0x10 : y>0x70 ? 0x20 : 0;
            if(x>=0x71 && x<=0x76 && y>=0x6d && y<=0x72 && tick%4==0)buttons|=2;
            return static_cast<std::uint8_t>(buttons);
        }
        // After B locks the scope, $84CA waits for a fresh NES A press.
        if(opening.prg_bank_shadow==5 && opening.frame_index==0x3a)return tick%8==0 ? 1 : 0;
        const auto buttons=campaign_input(scene,tick,true,true,&aim_);
        const auto& room=scene.rooms().state();
        const unsigned variant=scene.phases().state().sound_variant;
        if(scene.opening().state().prg_bank_shadow!=0 ||
           (scene.phase()!=decomp::GameplayPhase::RoomCode0 && scene.phase()!=decomp::GameplayPhase::RoomCode2) ||
           variant>=story_goals_.size() || story_goals_[variant].empty() || room.active_room>=doors_.size())return buttons;

        // Search the original room graph. This changes intended direction,
        // never the game's room, position, flags or collision.
        std::array<int,79> first_edge;first_edge.fill(-1);
        std::queue<unsigned> pending;pending.push(room.active_room);
        first_edge[room.active_room]=-2;
        const unsigned first_goal=story_goals_[variant].front();
        while(!pending.empty()){
            const unsigned current=pending.front();pending.pop();
            for(unsigned i=0;i<doors_[current].size();++i){
                const auto destination=doors_[current][i].destination;
                // The lower dock from $0D reaches $0F at spawn $A7 below
                // its high walkway. For the $10 story door use $0E's original
                // upper entrance (spawn $3A), not that lower return dock.
                if(first_goal==0x10 && current==0x0d && destination==0x0f)continue;
                if(destination>=first_edge.size() || first_edge[destination]!=-1)continue;
                first_edge[destination]=current==room.active_room ? int(i) : first_edge[current];
                pending.push(destination);
            }
        }
        const auto reachable=std::find_if(story_goals_[variant].begin(),story_goals_[variant].end(),
            [&](unsigned candidate){return candidate<first_edge.size() && first_edge[candidate]!=-1;});
        if(reachable==story_goals_[variant].end() || first_edge[*reachable]<0)return buttons;
        const unsigned goal=*reachable;
        const auto& door=doors_[room.active_room][first_edge[goal]];
        if(scene.phase()==decomp::GameplayPhase::RoomCode2)
            return water_.input(scene,{door.column,door.y,door.extent},tick);
        const auto& player=scene.sprites().state().sprites[0];
        const int world=room.coarse_scroll*256+room.fine_scroll+player.x;
        const unsigned door_top=static_cast<std::uint8_t>(door.y<<4);
        // A lower boundary is entered by walking off its ledge. Continue
        // through the horizontal rectangle while falling into its Y range.
        const int target_x=door.world_x()+(!door.requires_up() && player.y<door_top ? 16*(door.extent&15) : 0);
        const int distance=target_x-world;
        unsigned direction=distance>3 ? 0x80 : distance< -3 ? 0x40 : 0;
        if(door.requires_up() && std::abs(distance)<20)direction|=0x10;
        const auto& motion=scene.sprites().state();
        bool jump=motion.scene_step!=0 && motion.work_31<ground_jump_hold_;
        // Some boundary exits are above the floor (for example $1D -> $1C).
        // Walking against the room edge cannot enter their original Y range.
        const unsigned door_bottom=static_cast<std::uint8_t>(door_top+(door.extent&0xf0));
        if(!motion.scene_step && !motion.scene_end_work_33 && std::abs(distance)<=32 && player.y>door_bottom){
            ground_jump_hold_=maximum_jump_hold(player.y);ground_jump_pending_=2;jump=true;
        }
        if(!motion.scene_step && !motion.scene_end_work_33 && std::abs(distance)>32){
            const auto* definition=image_.rooms().room(room.active_room);
            const auto tile=[&](int x)->std::optional<std::uint8_t>{
                if(!definition || x<0)return std::nullopt;
                const auto column=image_.room_tiles().column(room.parameters,definition->record.parameter_words,
                    room.palette_option_high,room.palette_option_low,unsigned(x)/16);
                const unsigned y=static_cast<std::uint8_t>(player.y+47+room.vertical_scroll);
                if(!column || y>=240)return std::nullopt;
                return (x&8) ? column->right[y/8] : column->left[y/8];
            };
            const auto now=tile(world+7),ahead=tile(world+7+(distance>0 ? 1 : -1));
            const unsigned threshold=image_.program_data().at(7*16384+0x2961+room.chr_bank_one);
            jump=now && ahead && *now>=threshold && *ahead<threshold;
            if(jump){
                ground_jump_hold_=maximum_jump_hold(player.y);
                ground_jump_pending_=2;
            }
        }
        // Keep the new B press asserted until the polled input has actually
        // reached the player update. Releasing during that one-frame pipeline
        // immediately truncates the jump at $E971.
        if(ground_jump_pending_){jump=true;--ground_jump_pending_;}
        // Anticipate a gap and hold the original B jump through its rising
        // phase. Firing during that jump would consume its travelling frames.
        if(jump)direction|=2;
        // Continuous firing locks the walking pose for most frames. Retain
        // a normal shot pulse while travelling rather than firing every six.
        return static_cast<std::uint8_t>(direction | (room.active_room!=0x0f && !jump && !motion.scene_step && tick%48<3 ? 1 : 0));
    }
private:
    unsigned maximum_jump_hold(unsigned y) const{
        // $E9D2's signed trajectory plus the one-update input pipeline gives
        // the longest jump that does not wrap Y above the room. A fixed short
        // hop cannot span the walkway's wider gaps.
        const auto delta=[&](unsigned i){const unsigned value=image_.program_data().at(7*16384+0x29d2+i);return value<128 ? int(value) : int(value)-256;};
        unsigned best=0;
        for(unsigned held=0;held<=24;++held){
            int rise=0;
            if(held>=22){for(unsigned i=0;i<=28;++i)rise-=delta(i);}
            else{for(unsigned i=0;i<=held+1;++i)rise-=delta(i);for(unsigned i=24;i<=28;++i)rise-=delta(i);}
            if(rise<=int(y))best=held;
        }
        return best;
    }
    static std::uint8_t water_pan_input(const decomp::PanZoomState& view,unsigned tick){
        for(unsigned i=0;i<view.object_count && i<view.objects.size();++i){
            const auto& object=view.objects[i];
            const unsigned type=object.type&31;
            if((type!=6 && type!=13) || !object.hits_remaining)continue;
            int dx=0,dy=0;
            if(type==6 && (object.action_state&31)==16){
                // $9824 requires the camera in the actor's packed home
                // window before it can return. Prepare the upper crosshair
                // position during its ordinary eighty-update delay.
                const unsigned home=object.work_0c_0d[0];
                const int goal=(home&15)*256+std::max(0,int(home&0xf0)-16);
                dx=(goal-int(view.camera.coarse)*256-view.camera.fine+1536)%1024-512;
                dy=view.sprites[14].y>28 ? -16 : 0;
            }else if(type==13 && object.action_state==0){
                // $95F4 admits the dormant actor in the camera-relative
                // [$30,$C0) window, then restores Y to vertical scroll+$14.
                const int goal=(int(object.world_x_page_flags&3)*256+object.world_x_offset-0x80+1024)%1024;
                dx=(goal-int(view.camera.coarse)*256-view.camera.fine+1536)%1024-512;
                dy=view.sprites[14].y>28 ? -16 : 0;
            }else{
                // Graphic frames 4..11/16..19 use the original $42 bounds;
                // the approach frames have zero extent and cannot be hit.
                const unsigned extent=object.packed_extent ? object.packed_extent : type==6 ? 0x42 : 0x44;
                dx=(int(object.world_x_page_flags&3)*256+object.world_x_offset+2*int(extent&15)-
                    int(view.camera.coarse)*256-view.camera.fine-view.sprites[14].x-6+1536)%1024-512;
                dy=int(object.world_y)+2*int(extent>>4)-view.camera.vertical-view.sprites[14].y-6;
            }
            unsigned buttons=dx>3 ? 0x80 : dx< -3 ? 0x40 : 0;
            buttons|=dy>3 ? 0x20 : dy< -3 ? 0x10 : 0;
            if((object.type&0x80) && object.packed_extent && std::abs(dx)<=6 && std::abs(dy)<=8 && tick%6<3)buttons|=1;
            return static_cast<std::uint8_t>(buttons);
        }
        return aim_pan_zoom(view,tick,true,false);
    }
    std::array<std::vector<Door>,79> doors_{};
    std::array<std::vector<unsigned>,16> story_goals_{};
    PanZoomAimMemory aim_;
    const decomp::NativeCartridgeImage& image_;
    WaterNavigation water_;
    unsigned ground_jump_hold_=0;
    unsigned ground_jump_pending_=0;
};
}
