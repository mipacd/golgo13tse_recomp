#include "capture_fixture.hpp"
#include "checkpoint_codec.hpp"
#include "checkpoint_test_formats.hpp"
#include "tile_test_renderer.hpp"
#include <fstream>
#include <iostream>
using namespace golgo13::native;
using namespace golgo13::decomp;
namespace {
void require(bool value,const char* message){if(!value)throw std::runtime_error(message);}
std::vector<std::uint8_t> bytes(const std::string& path){std::ifstream file(path,std::ios::binary);require(bool(file),"Missing vehicle assets");return {std::istreambuf_iterator<char>(file),std::istreambuf_iterator<char>()};}
struct Game {
    FrameDevices display;NativeMemoryBus bus;SpriteMotionManager sprites;RoomCodeZeroActionManager actors;AudioSequenceManager audio;
    ProjectileKind kind;unsigned room,camera=0;
    Game(const std::shared_ptr<const NativeCartridgeImage>& image,ProjectileKind mode,unsigned scroll=0):bus(image,display),kind(mode),room(mode==ProjectileKind::Flying ? 9 : 10){
        NativeMemoryState memory;memory.mapper.program=6;require(bus.restore(memory),"Cannot stage vehicle bus");
        require(bus.configure_viewport(ViewportAspect::Wide21x9),"Cannot set vehicle viewport");
        SpriteMotionState player;player.sprites[0]={100,0,0,240};player.ammo_low=20;
        sprites.restore(player);sprites.export_legacy_state(bus);frame(scroll);
        require(sprites.state().projectiles.active(),"Vehicle room has no wide geometry");
    }
    void frame(unsigned scroll){camera=scroll;sprites.begin_projectile_frame({static_cast<std::uint8_t>(room),bus.actor_viewport(room,kind==ProjectileKind::Flying ? 4 : 5,scroll),kind});}
    void fire(std::uint8_t pressed=1){if(kind==ProjectileKind::Flying)sprites.advance_room_code_1_action(bus,0,pressed,0,0,audio);else sprites.fire_underwater_projectile(bus,pressed,audio);}
    void move(){if(kind==ProjectileKind::Flying)sprites.advance_room_code_1_sprites(bus);else sprites.advance_room_code_2_sprites(bus);}
    void enemy(unsigned x,unsigned health=2,unsigned y=103){
        RoomCodeZeroActionState state;state.active_object_count=1;state.object_type_codes[0]=0x4d;
        state.object_byte_09[0]=x/256;state.object_byte_0a[0]=x;state.object_byte_0b[0]=y;
        state.object_x[0]=x-camera;state.object_y[0]=y;state.object_damage_bytes[0]=health;
        actors.restore(state);actors.export_legacy_state(bus);
    }
    void collide(unsigned frame=0){if(kind==ProjectileKind::Flying)actors.advance_room_code_one(bus,audio,frame,&sprites);else actors.advance_room_code_two(bus,audio,frame,&sprites);}
};
void simulation(const std::shared_ptr<const NativeCartridgeImage>& image){
    for(const auto kind:{ProjectileKind::Flying,ProjectileKind::Underwater}){
        for(const auto aspect:{ViewportAspect::Wide16x9,ViewportAspect::Wide21x9}){
            Game ratio(image,kind);require(ratio.bus.configure_viewport(aspect),"Cannot select vehicle ratio");ratio.frame(0);ratio.fire();
            bool beyond_native=false;for(unsigned i=0;i<200;++i){ratio.move();const auto& shot=ratio.sprites.state().projectiles.shots[0];beyond_native|=shot.active && shot.world_x>=256;}
            require(beyond_native && !ratio.sprites.state().projectiles.shots[0].active,"Vehicle ratio did not extend/retire shot");
            ratio.fire();auto viewport=ratio.bus.actor_viewport(ratio.room,kind==ProjectileKind::Flying ? 4 : 5,0);
            ratio.sprites.begin_projectile_frame({static_cast<std::uint8_t>(ratio.room+1),viewport,kind});
            for(const auto& shot:ratio.sprites.state().projectiles.shots)require(!shot.active,"Vehicle room change adopted old shot");
            require(ratio.bus.configure_viewport(ViewportAspect::Native),"Cannot reset vehicle aspect");ratio.frame(0);
            require(!ratio.sprites.state().projectiles.active(),"Native aspect retained vehicle pool");
        }
        Game game(image,kind);const unsigned count=game.sprites.state().projectiles.capacity();
        for(unsigned i=0;i<count;++i)game.fire();
        game.fire();require(game.sprites.state().ammo_low==20-count && game.bus.gameplay_events().counts[0]==count,"Full vehicle pool consumed ammo or feedback");
        if(kind==ProjectileKind::Flying)require(game.sprites.state().random_index==5,"Flying full-pool attempt did not draw randomness");
        game.move();const auto& pool=game.sprites.state().projectiles;
        require(pool.shots[0].world_x==(kind==ProjectileKind::Flying ? 256 : 268),"Vehicle speed/muzzle differs");
        require(game.bus.read(0x238+4*pool.first_sprite())==240,"Off-native vehicle projectile wrapped into view");
        game.frame(20);game.move();require(pool.shots[0].world_x==(kind==ProjectileKind::Flying ? 284 : 292),"Vehicle camera delta differs");
        for(unsigned i=0;i<160;++i)game.move();for(const auto& shot:pool.shots)require(!shot.active && shot.valid(),"Vehicle shot survived viewport edge");
        Game hit(image,kind);hit.fire();hit.move();hit.enemy(270,2,kind==ProjectileKind::Flying ? 103 : 107);hit.collide();
        require(hit.actors.state().object_damage_bytes[0]==0xf1 && !hit.sprites.state().projectiles.shots[0].active,"Vehicle world hit failed with zero cached extent");
        Game idle(image,kind);idle.fire(0);require(idle.sprites.state().ammo_low==20,"Unpressed fire consumed ammo");
        Game native_pair(image,kind);auto origin=native_pair.sprites.snapshot();origin.sprites[0].x=40;
        native_pair.sprites.restore(origin);native_pair.sprites.export_legacy_state(native_pair.bus);native_pair.fire();native_pair.move();
        native_pair.enemy(kind==ProjectileKind::Flying ? 60 : 70,3,kind==ProjectileKind::Flying ? 103 : 107);native_pair.collide();
        require(native_pair.actors.state().object_damage_bytes[0]==0xf2,"Vehicle native proxy duplicated damage");
        for(const auto difficulty:{Difficulty::Easy,Difficulty::Hard}){
            Game damage(image,kind);GameplayRules rules;rules.difficulty=difficulty;require(damage.bus.configure_gameplay_rules(rules),"Cannot select vehicle difficulty");
            damage.fire();damage.move();damage.enemy(270,2,kind==ProjectileKind::Flying ? 103 : 107);damage.collide();
            require(damage.actors.state().object_damage_bytes[0]==(difficulty==Difficulty::Easy ? 0xf0 : 0xf2),"Vehicle shot bypassed difficulty");
        }
        for(const auto health:{0u,15u}){Game immune(image,kind);immune.fire();immune.move();immune.enemy(270,health,kind==ProjectileKind::Flying ? 103 : 107);immune.collide();
            require(immune.sprites.state().projectiles.shots[0].active,"Vehicle invulnerable/dead target consumed shot");}
    }
    Game left(image,ProjectileKind::Underwater,200);auto player=left.sprites.snapshot();player.sprites[0].x=0;player.scene_selector=0x10;
    left.sprites.restore(player);left.sprites.export_legacy_state(left.bus);left.fire();left.move();
    require(left.sprites.state().projectiles.shots[0].world_x==184,"Left underwater muzzle wrapped");
    left.enemy(184,2,107);left.collide();require(left.actors.state().object_damage_bytes[0]==0xf1,"Left underwater world hit failed");
    Game pose(image,ProjectileKind::Underwater);auto swimming=pose.sprites.snapshot();swimming.scene_selector=2;
    pose.sprites.restore(swimming);pose.fire();require(pose.sprites.state().ammo_low==20,"Vertical underwater pose fired");
    swimming.scene_selector=1;pose.sprites.restore(swimming);pose.fire();
    require(pose.sprites.state().projectiles.shots[0].y==116,"Swimming muzzle Y differs");
    Game lock(image,ProjectileKind::Underwater);lock.sprites.advance_room_code_2_player(lock.bus,1,128,1,0,lock.audio);
    require(lock.sprites.state().ammo_low==20 && lock.sprites.state().sprites[0].x==240,"Underwater lock did not gate player/fire");
    Game parity(image,ProjectileKind::Flying);auto slots=parity.sprites.snapshot();slots.projectiles.shots[2]={270,103,0,true};
    parity.sprites.restore(slots);parity.enemy(270);parity.collide(0);
    require(parity.actors.state().object_damage_bytes[0]==2 && parity.sprites.state().projectiles.shots[2].active,"Odd flying pair collided on even frame");
    parity.collide(1);require(parity.actors.state().object_damage_bytes[0]==0xf1,"Odd flying pair did not collide on odd frame");
    std::cout<<"Flying/underwater capacity, random draws, motion, camera, muzzle gates, both edges, immutable hits and pair cadence passed\n";
}
void continuation(const std::shared_ptr<const NativeCartridgeImage>& image,const std::vector<test::CapturedScene>& captures){
    for(const auto kind:{ProjectileKind::Flying,ProjectileKind::Underwater}){
        const FrameCheckpoint* fixture=nullptr;
        for(const auto& capture:captures)if(capture.checkpoint.session.scene.opening.prg_bank_shadow==0 &&
            static_cast<unsigned>(capture.checkpoint.session.scene.phase_state.phase)==(kind==ProjectileKind::Flying ? 4 : 5)){fixture=&capture.checkpoint;break;}
        require(fixture,"Missing vehicle capture");
        for(unsigned prefix=6;prefix<=8;++prefix){
            auto state=*fixture;state.session.scene.room_code_zero_action.wide_spawns={};
            if(prefix==7){golgo::host::MazeSelection selection;selection.stock=0;require(canonical_maze_selection(selection),"Cannot select old run prefix");
                state.maze_run_selection=selection;state.maze_run_progress={123,true,true,false};}
            if(prefix==8)state.session.scene.room_code_zero_action.wide_spawns.room=state.session.scene.room.active_room;
            const auto old=encode_checkpoint(state,image->identity());require(old[8]==prefix,"Wrong vehicle prefix");
            auto& pool=state.session.scene.sprites.projectiles;pool.room=state.session.scene.room.active_room;pool.kind=kind;
            pool.shots[0]={-7,100,0x40,true};const auto data=encode_checkpoint(state,image->identity());
            FrameCheckpoint decoded;std::string error;require(data[8]==10 && test::checkpoint_version(data,prefix)==old &&
                decode_checkpoint(data,image->identity(),decoded,error) && encode_checkpoint(decoded,image->identity())==data &&
                decoded.session.scene.sprites.projectiles.kind==kind && decoded.session.scene.sprites.projectiles.shots[0].world_x==-7,"Vehicle signed/prefix roundtrip failed");
            const auto tail=data.size()-35;
            for(const auto edit:std::array<std::pair<unsigned,unsigned>,7>{{{0,5},{1,255},{8,255},{9,240},{11,2},{33,34},{4,0}}}){
                auto bad=data;bad[tail+edit.first]=static_cast<std::uint8_t>(edit.second);bad=test::checkpoint_version(bad,10);
                require(!decode_checkpoint(bad,image->identity(),decoded,error),"Malformed vehicle record admitted");
            }
            if(kind==ProjectileKind::Underwater){pool.shots[2]={100,100,0,true};
                bool rejected=false;try{encode_checkpoint(state,image->identity());}catch(const std::exception&){rejected=true;}
                require(rejected,"Third underwater shot admitted");}
        }
        auto game=std::make_unique<FrameRuntime>(image),replay=std::make_unique<FrameRuntime>(image);
        TileFrame tiles;game->set_tile_output(&tiles);
        require(game->restore(*fixture) && game->configure_actor_viewport(ViewportAspect::Wide21x9) && replay->configure_actor_viewport(ViewportAspect::Wide21x9),"Cannot stage vehicle continuation");
        GameplayRules rules;rules.health=CounterProtection::Infinite;rules.ammunition=CounterProtection::Infinite;
        require(game->configure_gameplay_rules(rules) && replay->configure_gameplay_rules(rules),"Cannot protect vehicle test");
        bool saved=false;unsigned replayed=0,mode_updates=0;std::string error;
        for(unsigned tick=0;tick<700;++tick){
            const auto input=static_cast<std::uint8_t>((tick%32==0 ? 1 : 0)|(tick<250 ? 128 : tick<500 ? 64 : 0));
            require(game->update(input).status==NativeStepStatus::Advanced,"Vehicle update stopped");
            const auto& scene=game->session().scene();
            mode_updates+=(scene.opening().state().prg_bank_shadow==0 || scene.opening().state().prg_bank_shadow==6) &&
                static_cast<unsigned>(scene.phase())==(kind==ProjectileKind::Flying ? 4 : 5);
            if(tick==2 || tick==699)test::verify_tiles(tiles,image->character_data(),game->display().pixels());
            if(saved){require(replay->update(input).status==NativeStepStatus::Advanced && game->memory().cpu_ram==replay->memory().cpu_ram &&
                game->display().pixels()==replay->display().pixels() && game->display().pcm()==replay->display().pcm(),"Vehicle V10 replay diverged");++replayed;}
            bool live=false;for(const auto& shot:game->session().scene().sprites().state().projectiles.shots)live|=shot.active;
            if(!saved && live){std::vector<std::uint8_t> data;
                require(game->export_save(data,error) && data[8]==(kind==ProjectileKind::Flying ? 11 : 10) && replay->import_save(data,error),"Cannot save vehicle shot");
                std::ofstream file(kind==ProjectileKind::Flying ? "wide-flight-player-v11.g13s" : "wide-water-projectiles-v10.g13s",std::ios::binary);
                file.write(reinterpret_cast<const char*>(data.data()),data.size());require(bool(file),"Cannot retain V10 fixture");
                auto state=*game->checkpoint();state.session.scene.sprites.projectiles={};state.session.scene.sprites.flight={};const auto old=encode_checkpoint(state,image->identity());
                require(test::checkpoint_version(data,old[8])==old,"V10 changed frozen prefix");
                for(const auto mode:{0,3,255}){auto bad=test::checkpoint_version(data,10);bad[bad.size()-35+4]=mode;bad=test::checkpoint_version(bad,10);
                    require(!replay->import_save(bad,error),"Invalid V10 mode admitted");}
                saved=true;
            }
        }
        std::vector<std::uint8_t> a,b;require(saved && replayed>300 && mode_updates>600 && game->export_save(a,error) && replay->export_save(b,error) && a==b,"Vehicle final continuation differs or left gameplay prematurely");
        std::cout<<(kind==ProjectileKind::Flying ? "Flying" : "Underwater")<<": "<<replayed<<" input-driven V10 replay updates match RAM/pixels/PCM/final saves; "<<mode_updates<<" active-mode updates and independent tile raster passed\n";
    }
}
}
int main(int argc,char** argv){try{
    require(argc==3,"Expected assets/captures");auto image=std::make_shared<const NativeCartridgeImage>(bytes(std::string(argv[1])+"/prg.bin"),bytes(std::string(argv[1])+"/chr.bin"));
    simulation(image);continuation(image,test::captured_checkpoints(argv[2],image));
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
