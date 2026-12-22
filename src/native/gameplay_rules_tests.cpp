#include "frame_runtime.hpp"
#include "maze_preview_bus.hpp"
#include "banked_preview_bus.hpp"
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
unsigned expected(unsigned mode,unsigned before,unsigned amount,unsigned original,bool challenge) {
    return challenge || !mode ? original : mode==1 ? (before ? before : 1) : before>amount ? before-amount : 1;
}
void checks() {
    auto memory=std::make_unique<Bus>();auto& bus=*memory;
    GameplayVitalsManager vitals;SpriteMotionManager sprites;AudioSequenceManager audio;OpeningEngineManager opening;
    RoomCodeZeroActionManager objects;
    std::uint64_t comparisons=0;
    for(unsigned challenge=0;challenge<2;++challenge)for(unsigned mode=0;mode<3;++mode) {
        bus.rules={static_cast<CounterProtection>(mode),static_cast<CounterProtection>(mode),false,challenge!=0};
        detail::MazePreviewBus preview(bus);detail::BankedPreviewBus nested(preview,0);
        require(nested.gameplay_rules().health==bus.rules.health && nested.gameplay_rules().challenge==bus.rules.challenge,
            "Nested preview lost immutable resource policy");
        for(unsigned hp=0;hp<256;++hp)for(unsigned damage=0;damage<256;++damage) {
            const auto low=expected(mode,hp,damage,hp>damage ? hp-damage : 0,challenge!=0);
            vitals.restore({static_cast<std::uint16_t>(0x100|hp),0,0});
            vitals.damage_pan_zoom_health(nested,static_cast<std::uint8_t>(damage));
            require(vitals.state().health==(0x100|low),"Pan/zoom damage policy or high-byte preservation incorrect");
            vitals.restore({static_cast<std::uint16_t>(hp),0,0});
            vitals.damage_maze_health(nested,static_cast<std::uint8_t>(damage));
            const auto maze=expected(mode,hp,damage,static_cast<std::uint16_t>(hp-damage),challenge!=0);
            require(vitals.state().health==maze,"Maze damage policy or original borrow incorrect");
            RoomCodeZeroActionState action;action.active_object_count=1;action.object_type_codes[0]=1;
            action.object_contact_flags[0]=0x80;action.player_health_counter=static_cast<std::uint8_t>(hp);
            objects.restore(action);bus.bytes[0xFA1E]=static_cast<std::uint8_t>(damage);
            objects.resolve_player_damage(bus,audio);
            require(objects.state().player_health_counter==low && objects.state().hit_flash_timer==16,
                "Side-scrolling protection lost damage reaction or counter");
            ++comparisons;
        }
        // Exhaust every 16-bit ammunition value, including byte boundaries,
        // with the original route-specific zero/borrow behavior when disabled.
        for(unsigned ammo=0;ammo<65536;++ammo) {
            SpriteMotionState state;state.ammo_low=ammo&255;state.ammo_high=ammo>>8;
            for(unsigned route=0;route<3;++route) {
                sprites.restore(state);
                if(route==0)sprites.spend_room_round(bus);
                else if(route==1)sprites.spend_maze_round(bus);
                else sprites.spend_pan_zoom_round(bus);
                const auto original=route==1 ? static_cast<std::uint16_t>(ammo-1) :
                    route==0 && (ammo&255)==0 && ((static_cast<std::uint8_t>((ammo>>8)-1))&128) ? 0 : ammo ? ammo-1 : 0;
                const auto value=route==2 && ammo==0 ? 0 : expected(mode,ammo,1,original,challenge!=0);
                require((unsigned(sprites.state().ammo_low)|(unsigned(sprites.state().ammo_high)<<8))==value,
                    "Ammunition debit policy differs across modes");
            }
        }
        for(unsigned hp=1;hp<=200;++hp) {
            vitals.restore({static_cast<std::uint16_t>(hp),0,0});vitals.advance(bus,9,0,0,audio,opening);
            require(vitals.state().health==expected(mode,hp,1,hp-1,challenge!=0),"Passive health policy incorrect");
            vitals.restore({static_cast<std::uint16_t>(hp),0,0});vitals.spend_low_health_for_maze_ammo(bus);
            require(vitals.state().health==expected(mode,hp,1,hp-1,challenge!=0),"Maze health/ammo trade protection incorrect");
        }
    }
    bus.rules={CounterProtection::Off,CounterProtection::Off,true,false};
    vitals.restore({100,0,0});vitals.advance(bus,9,0,0,audio,opening);
    require(vitals.state().health==100,"Passive-only setting ignored");
    vitals.damage_maze_health(bus,30);require(vitals.state().health==70,"Passive-only setting blocks real damage");
    bus.rules.challenge=true;vitals.advance(bus,9,0,0,audio,opening);
    require(vitals.state().health==69,"Challenge policy did not override passive cheat");
    bus.rules={CounterProtection::Infinite,CounterProtection::Infinite,true,false};
    for(unsigned route=0;route<7;++route)for(unsigned phase=0;phase<256;++phase) {
        bus.bytes.fill(0);bus.bytes[0xFB]=static_cast<std::uint8_t>(route);bus.bytes[0x14]=static_cast<std::uint8_t>(phase);
        SceneController scene;scene.seed_protected_resources(bus);
        const bool active=((route==0 || route==6) && phase>=3 && phase<=5) || (route==2 && phase>=16 && phase<=19) ||
            (route==4 && phase==32) || (route==5 && phase==4);
        require(bus.bytes[0x38]==(active ? 200 : 0) && bus.bytes[0x3A]==(active ? 144 : 0) &&
            bus.bytes[0x3B]==(active ? 1 : 0),"Resource seeding corrupted reused cinematic memory or missed gameplay");
    }
    std::cout<<"Player damage comparisons="<<comparisons<<"; all 65536 ammunition values on three routes, challenge override and scene guards passed\n";
}
}
int main(){try{checks();}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
