#include "frame_runtime.hpp"
#include "checkpoint_codec.hpp"
#include <fstream>
#include <iterator>
#include <iostream>
#include <stdexcept>
using namespace golgo13::decomp;
namespace {
void require(bool value,const char* message){if(!value)throw std::runtime_error(message);}
struct Bus final : BootBus {
    std::array<std::uint8_t,65536> bytes{};GameplayRules rules{};
    GameplayRules gameplay_rules() const noexcept override {return rules;}
    std::uint8_t read(std::uint16_t at) override {return bytes[at];}
    void write(std::uint16_t at,std::uint8_t value) override {bytes[at]=value;}
    void wait_for_vblank() override {}
    void set_interrupts_enabled(bool) override {}
    void set_stack_pointer(std::uint8_t) override {}
};
std::vector<std::uint8_t> load(const std::string& path) {
    std::ifstream file(path,std::ios::binary);require(bool(file),"Missing difficulty test assets");
    return {std::istreambuf_iterator<char>(file),std::istreambuf_iterator<char>()};
}
unsigned scaled(unsigned mode,unsigned amount){return mode==0 ? (amount+1)/2 : mode==2 ? std::min(255u,amount*2) : amount;}
void damage_checks(Bus& bus) {
    GameplayVitalsManager vitals;RoomCodeZeroActionManager action;AudioSequenceManager audio;OpeningEngineManager opening;
    for(unsigned mode=0;mode<3;++mode) {
        bus.rules={};bus.rules.difficulty=static_cast<Difficulty>(mode);
        for(unsigned hp=0;hp<256;++hp)for(unsigned amount=0;amount<256;++amount) {
            const auto loss=scaled(mode,amount);
            vitals.restore({static_cast<std::uint16_t>(hp),0,0});vitals.damage_maze_health(bus,static_cast<std::uint8_t>(amount));
            require(vitals.state().health==static_cast<std::uint16_t>(hp-loss),"Maze difficulty damage incorrect");
            vitals.restore({static_cast<std::uint16_t>(hp),0,0});vitals.damage_pan_zoom_health(bus,static_cast<std::uint8_t>(amount));
            require(vitals.state().health==(hp>loss ? hp-loss : 0),"Pan/zoom difficulty damage incorrect");
            RoomCodeZeroActionState state;state.active_object_count=1;state.object_type_codes[0]=1;
            state.object_contact_flags[0]=128;state.player_health_counter=static_cast<std::uint8_t>(hp);action.restore(state);
            bus.bytes[0xFA1E]=static_cast<std::uint8_t>(amount);action.resolve_player_damage(bus,audio);
            require(action.state().player_health_counter==(hp>loss ? hp-loss : 0) && action.state().hit_flash_timer==16,
                "Side-scrolling difficulty damage/reaction incorrect");
        }
        for(unsigned challenge=0;challenge<2;++challenge) {
            bus.rules.challenge=challenge!=0;vitals.restore({100,0,0});vitals.advance(bus,9,0,0,audio,opening);
            require(vitals.state().health==(mode==0 ? 100 : 99),"Easy passive rule or challenge interaction incorrect");
        }
    }
}
void enemy_checks(Bus& bus) {
    AudioSequenceManager audio;GameplayVitalsManager vitals;SpriteMotionManager sprites;
    for(unsigned mode=0;mode<3;++mode)for(unsigned hp=1;hp<15;++hp)for(unsigned melee=0;melee<2;++melee) {
        bus.rules={};bus.rules.difficulty=static_cast<Difficulty>(mode);
        RoomCodeZeroActionManager action;RoomCodeZeroActionState state;state.active_object_count=1;state.object_type_codes[0]=0xC1;
        state.object_damage_bytes[0]=static_cast<std::uint8_t>(hp);unsigned hits=0;
        while(state.object_damage_bytes[0]&15) {
            require(++hits<=hp*2,"Enemy never died");state.attack_cooldown=0;state.object_contact_flags[0]=0x40;
            state.object_damage_bytes[0]&=15;action.restore(state);
            if(melee)action.resolve_object_hits(bus,audio);else action.advance_object_hit_reactions(bus);
            state=action.state();
            if(mode==2 && hits==1)require(state.enemy_damage[0].half_damage==1,"First hard hit was rounded away");
        }
        require(hits==(mode==0 ? (hp+1)/2 : mode==2 ? hp*2 : hp),"Side-scrolling enemy hit count incorrect");
    }
    for(unsigned mode=0;mode<3;++mode)for(unsigned hp=1;hp<=5;++hp) {
        bus.rules={};bus.rules.difficulty=static_cast<Difficulty>(mode);
        PanZoomManager pan;PanZoomState state;state.room=0x50;state.object_count=1;state.objects[0].type=0xC1;
        state.objects[0].hits_remaining=static_cast<std::uint8_t>(hp);unsigned hits=0;
        while((state.objects[0].type&31)==1) {
            require(++hits<=hp*2,"Pan/zoom enemy never died");state.objects[0].sprite_count_flags|=128;pan.restore(state);
            require(pan.resolve_object_hits(bus,vitals,sprites,0,0).has_value(),"Pan/zoom hit unsupported");state=pan.state();
        }
        require(hits==(mode==0 ? (hp+1)/2 : mode==2 ? hp*2 : hp),"Pan/zoom enemy hit count incorrect");
    }
    for(unsigned mode=0;mode<3;++mode)for(unsigned kind:{1u,6u,10u,17u,39u,40u,3u}) {
        bus.rules={};bus.rules.difficulty=static_cast<Difficulty>(mode);MazeRoomManager maze;MazeRoomState state;
        state.active_object_count=1;state.objects[0].type=static_cast<std::uint8_t>(0xC0|kind);state.objects[0].action_flags=0x40;
        SpriteMotionState supply;supply.ammo_low=10;sprites.restore(supply);unsigned hits=0;
        bus.bytes[0x8E36+kind*2]=0x9C;bus.bytes[0x8E37+kind*2]=0x8E;
        do {
            require(++hits<=2,"Maze enemy never marked");state.animation_busy=1;maze.restore(state);
            require(maze.try_advance_input(bus,1,sprites,vitals,audio,1),"Maze attack unsupported");state=maze.state();
        }while(!(state.objects[0].action_flags&128));
        require(hits==(mode==2 && kind!=3 ? 2 : 1) && sprites.state().ammo_low==10-hits,
            "Maze half hit, shot consumption or wall exclusion incorrect");
    }
}
void lifecycle_checks(Bus& bus,const std::string& assets) {
    RoomCodeZeroActionManager action;RoomCodeZeroActionState side;side.active_object_count=2;
    side.object_type_codes[0]=side.object_type_codes[1]=0xC1;side.object_damage_bytes[0]=side.object_damage_bytes[1]=1;
    side.enemy_damage[1]={1,1,1};action.restore(side);action.export_legacy_state(bus);bus.bytes[0]=0x10;action.remove_bank_six_object(bus);
    require(action.state().enemy_damage[0].half_damage==1 && !action.state().enemy_damage[1].half_damage,"Side compaction lost/reused half hit");
    PanZoomManager pan;PanZoomState p; p.object_count=2;p.source=0x310;p.objects[0].type=p.objects[1].type=0xC1;
    p.objects[1].hits_remaining=1;p.objects[1].enemy_damage={1,1,1};pan.restore(p);pan.export_legacy_state(bus);
    require(pan.remove_selected_object(bus) && pan.state().objects[0].enemy_damage.half_damage==1 &&
        !pan.state().objects[1].enemy_damage.half_damage,"Pan compaction lost/reused half hit");
    pan.import_legacy_state(bus);require(pan.state().objects[0].enemy_damage.half_damage==1,"Pan import lost native damage state");
    MazeRoomManager maze;MazeRoomState m;m.active_object_count=2;m.object_cursor=0x310;m.objects[0].type=m.objects[1].type=0xC1;
    m.objects[1].enemy_damage={1,1,1};maze.restore(m);maze.export_legacy_state(bus);
    require(maze.compact_current_view_object(bus) && maze.state().objects[0].enemy_damage.half_damage==1 &&
        !maze.state().objects[1].enemy_damage.half_damage,"Maze compaction lost/reused half hit");
    maze.import_legacy_state(bus);require(maze.state().objects[0].enemy_damage.half_damage==1,"Maze import lost native damage state");
    maze.clear_view_objects(bus);require(!maze.state().objects[0].enemy_damage.half_damage,"Maze rebuild retained a stale half hit");
    auto image=std::make_shared<const NativeCartridgeImage>(load(assets+"/prg.bin"),load(assets+"/chr.bin"));
    auto game=std::make_unique<golgo13::native::FrameRuntime>(image);game->reset();GameplayRules hard;hard.difficulty=Difficulty::Hard;
    require(game->configure_gameplay_rules(hard),"Hard mode configuration failed");auto checkpoint=*game->checkpoint();
    checkpoint.session.scene.room_code_zero_action.enemy_damage[0]={1,1,1};
    require(game->restore(checkpoint),"Half-hit checkpoint rejected");std::string error;std::vector<std::uint8_t> bytes;
    require(game->export_save(bytes,error) && game->import_save(bytes,error),"Half-hit game save failed");
    auto restored=*game->checkpoint();auto& damage=restored.session.scene.room_code_zero_action.enemy_damage[0];
    require(damage.apply(Difficulty::Hard,1,1)==1,"Half hit was lost across a game save");
    require(game->configure_gameplay_rules({}) && game->configure_gameplay_rules(hard) &&
        !game->session().scene().room_code_zero_action().state().enemy_damage[0].half_damage,"Mode change retained stale enemy damage");
    checkpoint.session.scene.maze.objects[0].enemy_damage={2,1,1};require(!game->restore(checkpoint),"Invalid half-hit state admitted");
}
}
int main(int argc,char** argv) {
    try{require(argc==2,"Expected assets directory");auto bus=std::make_unique<Bus>();damage_checks(*bus);enemy_checks(*bus);lifecycle_checks(*bus,argv[1]);
        std::cout<<"Difficulty damage, enemy hit counts, previews, compaction/import/rebuild, saves and mode changes passed\n";}
    catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
}
