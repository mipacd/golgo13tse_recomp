#include "capture_fixture.hpp"
#include "checkpoint_test_formats.hpp"
#include "checkpoint_codec.hpp"
#include <fstream>
#include <iostream>
using namespace golgo13::native;
using namespace golgo13::decomp;
namespace {
void require(bool value,const char* text){if(!value)throw std::runtime_error(text);}
std::vector<std::uint8_t> bytes(const std::string& path){std::ifstream file(path,std::ios::binary);require(bool(file),"Missing projectile assets");return {std::istreambuf_iterator<char>(file),std::istreambuf_iterator<char>()};}
struct Game {
    FrameDevices display;NativeMemoryBus bus;SpriteMotionManager sprites;RoomCodeZeroActionManager actors;AudioSequenceManager audio;
    unsigned camera=0;
    Game(const std::shared_ptr<const NativeCartridgeImage>& image,unsigned scroll=0):bus(image,display),camera(scroll){
        NativeMemoryState state;state.mapper.program=6;require(bus.restore(state),"Cannot stage projectile memory");
        require(bus.configure_viewport(ViewportAspect::Wide21x9),"Cannot select projectile viewport");
        SpriteMotionState player;player.sprites[0]={100,0,0,240};player.sprites[10]={51,77,1,19};player.sprites[11]={52,78,2,20};
        player.ammo_low=20;sprites.restore(player);sprites.export_legacy_state(bus);frame(scroll);
    }
    void frame(unsigned scroll){camera=scroll;sprites.begin_projectile_frame({1,bus.actor_viewport(1,3,static_cast<std::uint16_t>(scroll))});}
    void fire(){sprites.fire_ground_projectile(bus,audio,0);}
    void enemy(unsigned x,unsigned health=2,unsigned flags=0x4d,unsigned y=103,unsigned extent=0x11){
        RoomCodeZeroActionState state;state.active_object_count=1;state.object_type_codes[0]=flags;
        state.object_byte_09[0]=x/256;state.object_byte_0a[0]=x;state.object_byte_0b[0]=y;
        state.object_x[0]=x-camera;state.object_y[0]=y;state.object_packed_extent[0]=extent;state.object_damage_bytes[0]=health;
        actors.restore(state);actors.export_legacy_state(bus);
    }
    void collide(){actors.advance_room_code_zero(bus,audio,0,&sprites);}
};
void movement(const std::shared_ptr<const NativeCartridgeImage>& image){
    Game game(image);std::array<std::uint8_t,8> actor_oam{};
    for(unsigned i=0;i<8;++i)actor_oam[i]=game.bus.read(0x260+i);
    for(unsigned i=0;i<4;++i){require(game.sprites.fire_ground_projectile(game.bus,game.audio,17)==0x58+4*i,"Owned ground allocation differs");}
    require(game.sprites.fire_ground_projectile(game.bus,game.audio,17)==0x68 && game.sprites.state().ammo_low==16 &&
        game.bus.gameplay_events().counts[0]==4,"Full projectile pool spent ammo or emitted feedback");
    game.sprites.advance_room_code_0_sprites(game.bus);
    require(game.sprites.state().projectiles.shots[0].world_x==270 && game.bus.read(0x258)==240,
        "Right-edge shot wrapped into native artwork");
    for(unsigned i=0;i<8;++i)require(game.bus.read(0x260+i)==actor_oam[i],"Virtual bullet overwrote actor OAM");
    game.frame(20);game.sprites.advance_room_code_0_sprites(game.bus);
    require(game.sprites.state().projectiles.shots[0].world_x==296,"Camera delta was lost or applied twice");
    for(unsigned i=0;i<100;++i)game.sprites.advance_room_code_0_sprites(game.bus);
    for(const auto& shot:game.sprites.state().projectiles.shots)require(!shot.active && shot.valid(),"Bullet survived beyond wide viewport");
    Game left(image,200);auto player=left.sprites.snapshot();player.scene_selector=0x10;player.sprites[0].x=0;
    left.sprites.restore(player);left.sprites.export_legacy_state(left.bus);left.fire();left.sprites.advance_room_code_0_sprites(left.bus);
    require(left.sprites.state().projectiles.shots[0].world_x==178 && left.bus.read(0x258)==240,"Left muzzle wrapped through byte X");
    left.enemy(178);left.collide();require(left.actors.state().object_damage_bytes[0]==0xf1,"Left added-area target was not hit");
    Game room_edge(image,1800);room_edge.fire();room_edge.sprites.advance_room_code_0_sprites(room_edge.bus);
    require(!room_edge.sprites.state().projectiles.shots[0].active,"Shot survived beyond room scenery end");
    for(const auto aspect:{ViewportAspect::Wide16x9,ViewportAspect::Wide21x9}){
        Game ratio(image);require(ratio.bus.configure_viewport(aspect),"Cannot select projectile ratio");ratio.frame(0);ratio.fire();
        bool beyond_native=false;
        for(unsigned tick=0;tick<100;++tick){ratio.sprites.advance_room_code_0_sprites(ratio.bus);
            const auto& shot=ratio.sprites.state().projectiles.shots[0];beyond_native|=shot.active && shot.world_x>256;
        }
        require(beyond_native && !ratio.sprites.state().projectiles.shots[0].active,"Aspect did not extend and retire the bullet");
    }
    Game transition(image);auto origin=transition.sprites.snapshot();origin.sprites[0].x=40;
    transition.sprites.restore(origin);transition.sprites.export_legacy_state(transition.bus);transition.fire();
    // Keep the extended geometry while changing identity: a narrow destination
    // would clear the context before exercising the room-change adoption guard.
    transition.sprites.begin_projectile_frame({2,transition.bus.actor_viewport(1,3,0)});
    for(const auto& shot:transition.sprites.state().projectiles.shots)require(!shot.active,"Room change adopted a previous-room shot");
    require(transition.sprites.state().projectiles.room==2,"Extended room change lost the new context");
    require(transition.bus.configure_viewport(ViewportAspect::Native),"Cannot restore native viewport");
    transition.frame(0);require(!transition.sprites.state().projectiles.active(),"Native aspect retained the wide projectile context");
    std::cout<<"Four owned slots, actor OAM exclusion, both native edges, camera motion, viewport and room limits passed\n";
}
void catalog(const NativeCartridgeImage& image){
    const auto& prg=image.program_data();
    const auto byte=[&](unsigned at)->std::optional<unsigned>{if(at<0x8000 || at>0xffff)return {};return prg[(at<0xc000 ? 6 : 7)*16384+(at&0x3fff)];};
    const auto word=[&](unsigned at)->std::optional<unsigned>{const auto lo=byte(at),hi=byte(at+1);if(!lo || !hi)return {};return *lo|(*hi<<8);};
    unsigned found=0;
    for(unsigned type=0;type<64;++type)for(unsigned variant=0;variant<32;++variant){
        const auto table=word(0xa800+type*2);const auto source=table ? word(*table+variant*2) : std::optional<unsigned>{};
        const auto extent=source ? byte(*source+1) : std::optional<unsigned>{};
        const auto actual=image.actor_hitboxes().ground(type,variant);
        require(bool(actual)==bool(extent && source && *source>=0x8000),"Actor extent availability differs from source");
        if(actual){require(actual->compatibility_address==*source && actual->packed_extent==*extent,"Actor extent provenance differs");++found;}
    }
    require(found>100,"No useful immutable actor extents");
    std::cout<<found<<" immutable actor template hitboxes match original table sources\n";
}
void collisions(const std::shared_ptr<const NativeCartridgeImage>& image){
    Game game(image);game.fire();game.sprites.advance_room_code_0_sprites(game.bus);game.enemy(270,2,0x4d,103,0);game.collide();
    require(game.actors.state().object_damage_bytes[0]==0xf1 && !game.sprites.state().projectiles.shots[0].active,
        "Off-native enemy did not take one projectile hit");
    game.fire();game.sprites.advance_room_code_0_sprites(game.bus);
    for(unsigned i=0;i<15;++i)game.collide();
    require(game.actors.state().object_damage_bytes[0]==1 && game.sprites.state().projectiles.shots[0].active,
        "Fifteen-frame immunity consumed the shot or expired early");
    game.collide();require(game.actors.state().object_damage_bytes[0]==0xf0,"Post-cooldown shot did not leave death to actor AI");
    for(const auto difficulty:{Difficulty::Easy,Difficulty::Hard}){
        Game adjusted(image);GameplayRules rules;rules.difficulty=difficulty;require(adjusted.bus.configure_gameplay_rules(rules),"Cannot set damage policy");
        adjusted.fire();adjusted.sprites.advance_room_code_0_sprites(adjusted.bus);adjusted.enemy(270);adjusted.collide();
        require(adjusted.actors.state().object_damage_bytes[0]==(difficulty==Difficulty::Easy ? 0xf0 : 0xf2),"Wide shot bypassed difficulty");
    }
    Game native_pair(image);auto player=native_pair.sprites.snapshot();player.sprites[0].x=40;native_pair.sprites.restore(player);
    native_pair.sprites.export_legacy_state(native_pair.bus);native_pair.fire();native_pair.sprites.advance_room_code_0_sprites(native_pair.bus);
    native_pair.enemy(70,3,0xcd);native_pair.collide();require(native_pair.actors.state().object_damage_bytes[0]==0xf2,"Native pair took duplicate damage");
    for(const auto health:{0u,15u}){Game immune(image);immune.fire();immune.sprites.advance_room_code_0_sprites(immune.bus);immune.enemy(270,health);immune.collide();
        require(immune.sprites.state().projectiles.shots[0].active,"Dead/invulnerable object consumed a projectile");}
    Game carry(image);auto carry_player=carry.sprites.snapshot();carry_player.sprites[0].x=227;
    carry.sprites.restore(carry_player);carry.sprites.export_legacy_state(carry.bus);
    carry.fire();carry.sprites.advance_room_code_0_sprites(carry.bus);carry.enemy(255,2,0x4d,103,0);carry.collide();
    require(carry.actors.state().object_damage_bytes[0]==0xf1,"World hitbox still rejected native X carry");
    std::cout<<"World hitboxes, native-pair single damage, cooldown, difficulty, invulnerability and X-carry checks passed\n";
}
void continuation(const std::shared_ptr<const NativeCartridgeImage>& image,const std::vector<test::CapturedScene>& captures){
    const FrameCheckpoint* fixture=nullptr;
    for(const auto& capture:captures)if(capture.checkpoint.session.scene.opening.prg_bank_shadow==0 &&
        capture.checkpoint.session.scene.phase_state.phase==GameplayPhase::RoomCode0 && capture.checkpoint.session.scene.room.active_room==1){fixture=&capture.checkpoint;break;}
    require(fixture,"Missing ground continuation fixture");
    // V9 must wrap each historical prefix without altering a single byte.
    for(unsigned prefix=6;prefix<=8;++prefix){
        auto state=*fixture;state.session.scene.room_code_zero_action.wide_spawns={};
        if(prefix==7){golgo::host::MazeSelection selection;selection.stock=0;
            require(canonical_maze_selection(selection),"Cannot canonicalize stock run");
            state.maze_run_selection=selection;state.maze_run_progress={123,true,true,false};}
        if(prefix==8)state.session.scene.room_code_zero_action.wide_spawns.room=1;
        const auto old=encode_checkpoint(state,image->identity());require(old[8]==prefix,"Wrong frozen prefix version");
        auto& ground=state.session.scene.sprites.projectiles;ground.room=1;ground.camera=0;
        ground.shots[0]={-7,100,0x40,true};
        const auto data=encode_checkpoint(state,image->identity());FrameCheckpoint decoded;std::string error;
        require(data[8]==9 && test::checkpoint_version(data,prefix)==old &&
            decode_checkpoint(data,image->identity(),decoded,error) && encode_checkpoint(decoded,image->identity())==data &&
            decoded.session.scene.sprites.projectiles.shots[0].world_x==-7,"V9 signed position/prefix roundtrip failed");
        const auto tail=data.size()-34;
        for(const auto edit:std::array<std::pair<unsigned,unsigned>,6>{{{0,5},{1,255},{7,255},{8,240},{10,2},{32,33}}}){
            auto malformed=data;malformed[tail+edit.first]=static_cast<std::uint8_t>(edit.second);
            malformed=test::checkpoint_version(malformed,9); // Repair CRC so validation reaches the field.
            require(!decode_checkpoint(malformed,image->identity(),decoded,error),"Malformed V9 field admitted");
        }
    }
    auto game=std::make_unique<FrameRuntime>(image),replay=std::make_unique<FrameRuntime>(image);
    require(game->restore(*fixture) && game->configure_actor_viewport(ViewportAspect::Wide21x9) && replay->configure_actor_viewport(ViewportAspect::Wide21x9),"Cannot stage ground continuation");
    GameplayRules rules;rules.ammunition=CounterProtection::Infinite;rules.health=CounterProtection::Infinite;
    require(game->configure_gameplay_rules(rules) && replay->configure_gameplay_rules(rules),"Cannot set continuation protections");
    bool saved=false,observed=false;unsigned replayed=0;
    std::string error;
    for(unsigned tick=0;tick<600;++tick){
        const auto input=static_cast<std::uint8_t>((tick%40==0 ? 1 : 0)|(tick<240 ? 128 : tick<480 ? 64 : 0));
        require(game->update(input).status==NativeStepStatus::Advanced,"Connected wide ground update stopped");
        for(const auto& shot:game->session().scene().sprites().state().projectiles.shots)observed|=shot.active;
        if(saved){require(replay->update(input).status==NativeStepStatus::Advanced && game->memory().cpu_ram==replay->memory().cpu_ram &&
            game->display().pixels()==replay->display().pixels() && game->display().pcm()==replay->display().pcm(),"V9 ground continuation diverged");++replayed;}
        if(!saved && observed){
            std::vector<std::uint8_t> data;
            if(!game->export_save(data,error) || data[8]!=9 || !replay->import_save(data,error))throw std::runtime_error("Live ground-shot save failed: "+error);
            std::ofstream file("wide-ground-projectiles-v9.g13s",std::ios::binary);file.write(reinterpret_cast<const char*>(data.data()),data.size());require(bool(file),"Cannot retain V9 fixture");
            const auto old=test::checkpoint_version(data,8);FrameCheckpoint decoded;
            require(decode_checkpoint(old,image->identity(),decoded,error) && !decoded.session.scene.sprites.projectiles.active(),"V8 prefix acquired owned shot state");
            auto original=*game->checkpoint();original.session.scene.sprites.projectiles={};
            require(old==encode_checkpoint(original,image->identity()),"V9 changed the frozen V8 prefix");
            auto malformed=data;malformed[malformed.size()-34]=5;malformed=test::checkpoint_version(malformed,9);
            require(!replay->import_save(malformed,error),"Malformed V9 prefix admitted");saved=true;
        }
    }
    require(saved && observed && replayed>400,"No ordinary input-driven projectile continuation was observed");
    std::vector<std::uint8_t> a,b;require(game->export_save(a,error) && replay->export_save(b,error) && a==b,"V9 final save differs");
    auto invalid=*game->checkpoint();invalid.session.scene.sprites.projectiles.shots[0].world_x=200000;
    require(!game->restore(invalid),"Invalid world projectile position admitted");
    require(game->export_save(b,error) && a==b,"Rejected projectile state changed live game");
    std::cout<<replayed<<" input-driven V9 continuation updates match RAM/pixels/PCM/final save; legacy and malformed-state checks passed\n";
}
}
int main(int argc,char** argv){try{
    require(argc==3,"Expected assets/captures");auto image=std::make_shared<const NativeCartridgeImage>(bytes(std::string(argv[1])+"/prg.bin"),bytes(std::string(argv[1])+"/chr.bin"));
    catalog(*image);movement(image);collisions(image);continuation(image,test::captured_checkpoints(argv[2],image));
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
