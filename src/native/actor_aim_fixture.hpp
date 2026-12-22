#pragma once
// Shared desktop/SH-4 regression suite. Never linked into the playable game.
#include "frame_runtime.hpp"
#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <stdexcept>
namespace golgo13::native::test::actor_aim {
using namespace golgo13::decomp;
inline void require(bool value,const char* why){if(!value)throw std::runtime_error(why);}
inline std::vector<std::uint8_t> load(const std::string& path){std::ifstream file(path,std::ios::binary);require(bool(file),"Missing aim assets");return {std::istreambuf_iterator<char>(file),std::istreambuf_iterator<char>()};}
inline void dispatch(const std::shared_ptr<const NativeCartridgeImage>& image,ViewportAspect aspect,unsigned phase,unsigned camera,unsigned y,bool near_right,int source_offset,unsigned type){
    FrameDevices display;NativeMemoryBus bus(image,display);NativeMemoryState memory;memory.mapper.program=6;
    require(bus.restore(memory) && bus.configure_viewport(aspect),"Cannot seed aim test");
    BankSixFrameContext frame;frame.active_room=phase==4 ? 9 : 1;frame.gameplay_phase=phase;
    frame.coarse_scroll=camera/256;frame.fine_scroll=camera;
    frame.viewport=bus.actor_viewport(frame.active_room,phase,camera);
    SpriteMotionManager sprites;SpriteMotionState player;for(auto& sprite:player.sprites)sprite.y=240;
    const int player_x=phase==4 ? (near_right ? frame.viewport.view.width-60 : 40) : (near_right ? 224 : 24);
    const int proxy_x=phase==4 ? std::clamp(player_x-frame.viewport.view.native_x,24,224) : player_x;
    frame.player_x=proxy_x;player.sprites[0]={100,0,0,static_cast<std::uint8_t>(proxy_x)};
    const int player_world=phase==4 ? frame.viewport.view.world_left(camera)+player_x : int(camera)+player_x;
    if(phase==4)player.flight={9,static_cast<std::uint16_t>(player_x),player_world,false};
    else player.flight={9,40,9999,false}; // A previous room's helicopter must not become the ground target.
    unsigned random=0;
    for(;random<32;++random)if(!(bus.read(0xc2b9+(random+1)%32)&1) && !(bus.read(0xc2b9+(random+2)%32)&7))break;
    require(random<32,"No zero-jitter random pair");player.random_index=random;sprites.restore(player);sprites.export_legacy_state(bus);
    const int enemy_world=player_world+source_offset;
    RoomCodeZeroActionManager actors;RoomCodeZeroActionState state;state.active_object_count=1;
    state.object_type_codes[0]=0xc0|type;state.object_y[0]=y;state.object_x[0]=static_cast<std::uint8_t>(enemy_world-camera);
    state.object_byte_09[0]=enemy_world/256;state.object_byte_0a[0]=enemy_world;
    state.object_byte_0b[0]=y;state.object_byte_08[0]=type==14 ? 5 : type==12 ? 0x18 : 0;state.object_damage_bytes[0]=1;
    if(type==6)state.object_byte_0e[0]=254;
    actors.restore(state);actors.export_legacy_state(bus);
    AudioSequenceManager audio;
    require(actors.advance_bank_six_body(bus,sprites,audio,frame)==BankSixBodyResult::Complete,"Aim dispatch rejected");
    const auto& result=actors.state();
    if(type==12){
        const bool burst=result.active_object_count>=4 && (result.object_type_codes[1]&0x7f)==0x4d;
        if(burst!=(source_offset>0))throw std::runtime_error("Projectile distance gate used wrapped screen distance: phase="+std::to_string(phase)+" offset="+std::to_string(source_offset)+" count="+std::to_string(result.active_object_count)+" timer="+std::to_string(result.object_byte_08[0])+" source="+std::to_string((result.object_byte_09[0]&15)*256+result.object_byte_0a[0])+" player="+std::to_string(player_world));return;
    }
    if(type==6){
        require(bool(result.object_byte_09[0]&128)==(enemy_world>=player_world),"Enemy facing used projected X");return;
    }
    if(result.active_object_count<2 || (result.object_type_codes[1]&0x7f)!=0x4f)throw std::runtime_error("Aim dispatch did not create projectile: count="+std::to_string(result.active_object_count)+" type="+std::to_string(result.object_type_codes[1])+" timer="+std::to_string(result.object_byte_08[0])+" random="+std::to_string(sprites.state().random_index));
    require(sprites.state().random_index==(random+2)%32,"World aim changed projectile random draw schedule");
    const int source=(result.object_byte_09[0]&15)*256+result.object_byte_0a[0];
    const int dy=(100-int(result.object_y[0])-(random==31 ? 1 : 0));
    const bool below=dy>=0;const int dx=player_world-source-(below ? 0 : 1);
    require(std::abs(dx)>std::abs(dy),"Aim fixture did not isolate horizontal sector");
    // ROM script sectors for shallow right/down, left/down, right/up and
    // left/up, respectively. All fixtures stay away from the diagonal ties.
    const unsigned expected=below ? (dx>=0 ? 0xc0 : 0x80) : (dx>=0 ? 0 : 0x60);
    if((result.object_byte_09[1]&0xf0)!=expected)throw std::runtime_error("Projectile aimed at wrapped/clamped screen anchor: phase="+std::to_string(phase)+" expected="+std::to_string(expected)+" actual="+std::to_string(result.object_byte_09[1]&0xf0));
    const bool native_left=result.object_x[0]>=sprites.state().sprites[0].x;
    bus.write(0,0x10);bus.write(1,3);actors.choose_bank_six_type_six_direction(bus,sprites);
    require(bool(actors.state().object_byte_09[0]&128)==native_left,"Frame targeting context escaped into a direct legacy call");
}
inline unsigned run(const std::string& assets){auto image=std::make_shared<const NativeCartridgeImage>(load(assets+"/prg.bin"),load(assets+"/chr.bin"));
    unsigned cases=0;
    for(auto aspect:{ViewportAspect::Wide16x9,ViewportAspect::Wide21x9})for(unsigned phase:{3u,4u})for(unsigned camera:{1024u,3840u}){
        if(phase==3 && camera!=1024)continue;
        for(bool near_right:{false,true})for(int offset:{-300,-127,-25,25,300}){
            if(near_right ? offset>25 || offset==-25 : offset!=-25 && offset!=300)continue;
            for(unsigned y:{90u,110u,220u}){
                if(y==220 && std::abs(offset)<127)continue;
                dispatch(image,aspect,phase,camera,y,near_right,offset,14);++cases;
                dispatch(image,aspect,phase,camera,y,near_right,offset,6);++cases;
            }
        }
        dispatch(image,aspect,phase,camera,90,false,64,12);++cases;
        dispatch(image,aspect,phase,camera,90,true,-192,12);++cases;
    }
    std::cout<<cases<<" full-dispatch aim cases, including >255-pixel separation and scoped legacy restoration\n";
    std::cout<<"Both ratios: off-native ground/flight actors aim toward owned player world position in full dispatch\n";
    return cases;
}
}
