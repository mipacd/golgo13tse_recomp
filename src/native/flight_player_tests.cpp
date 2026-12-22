#include "frame_runtime.hpp"
#include "checkpoint_codec.hpp"
#include "checkpoint_test_formats.hpp"
#include "test_route_input.hpp"
#include "room_palette.hpp"
#include <fstream>
#include <iostream>
using namespace golgo13::native;
using namespace golgo13::decomp;
namespace {
void require(bool value,const std::string& message){if(!value)throw std::runtime_error(message);}
std::vector<std::uint8_t> bytes(const std::string& path){std::ifstream file(path,std::ios::binary);require(bool(file),"Missing flight assets");return {std::istreambuf_iterator<char>(file),std::istreambuf_iterator<char>()};}
struct Game {
    FrameDevices display;NativeMemoryBus bus;SpriteMotionManager sprites;AudioSequenceManager audio;RoomManager rooms;RoomPaletteManager palette;
    unsigned room=9,camera=0;
    Game(const std::shared_ptr<const NativeCartridgeImage>& image,ViewportAspect aspect):bus(image,display){
        require(bus.configure_viewport(aspect),"Cannot select flight ratio");
        SpriteMotionState state;for(auto& sprite:state.sprites)sprite.y=240;state.sprites[0]={100,0,0,24};state.ammo_low=20;state.room_code=1;state.horizontal_side=1;
        sprites.restore(state);sprites.export_legacy_state(bus);position(0);
    }
    void position(unsigned scroll){camera=scroll;sprites.begin_flight_frame({static_cast<std::uint8_t>(room),bus.actor_viewport(room,4,scroll)});
        sprites.begin_projectile_frame({static_cast<std::uint8_t>(room),bus.actor_viewport(room,4,scroll),ProjectileKind::Flying});}
    void move(unsigned buttons,unsigned frame,unsigned pressed=0){sprites.advance_room_code_1_action(bus,buttons,pressed,camera/256,frame,audio);}
};
void controls(const std::shared_ptr<const NativeCartridgeImage>& image){
    for(const auto aspect:{ViewportAspect::Wide16x9,ViewportAspect::Wide21x9}){
        Game game(image,aspect);const auto view=game.bus.actor_viewport(9,4,0);
        require(game.sprites.state().flight.viewport_x==24,"Flight did not start at left edge");
        RoomState room;room.active_room=9;room.record_address=0x600;game.rooms.restore(room);game.bus.write(0x602,15);
        game.rooms.advance_directional_scroll(game.bus,game.palette,game.sprites,128);
        require(game.rooms.state().fine_scroll==0,"Native center gate test was ineffective");
        game.rooms.advance_directional_scroll(game.bus,game.palette,game.sprites,128,true);
        require(game.rooms.state().fine_scroll==1,"Owned auto-scroll waited for the player to move");
        for(unsigned i=0;i<800;++i)game.move(128,i);
        require(game.sprites.state().flight.viewport_x==view.view.width-32 && game.sprites.state().sprites[0].x==224,"Flight did not reach wide right edge safely: width="+std::to_string(view.view.width)+" scenery="+std::to_string(view.scenery_width)+" x="+std::to_string(game.sprites.state().flight.viewport_x)+" proxy="+std::to_string(game.sprites.state().sprites[0].x));
        game.move(0,0,1);require(game.sprites.state().projectiles.shots[0].world_x==view.view.width-24,"Flight shot used clamped native muzzle");
        for(unsigned i=0;i<800;++i)game.move(64,i);
        require(game.sprites.state().flight.viewport_x==24,"Flight did not return to wide left edge");
        game.move(16,0);require(game.sprites.state().sprites[0].y==99,"Wide up control differs");
        game.move(32,0);require(game.sprites.state().sprites[0].y==101,"Wide down control differs");
        const unsigned boundary=view.scenery_width-view.view.width;game.position(boundary);
        game.move(128,0);require(game.sprites.state().flight.scripted && game.sprites.state().flight.viewport_x==24,"Fly-past used held Right on even frame");
        game.move(64,1);require(game.sprites.state().flight.viewport_x==25,"Fly-past required forward input or accepted backward input");
        game.move(16,2);require(game.sprites.state().flight.viewport_x==25 && game.sprites.state().sprites[0].y==100,"Fly-past did not preserve vertical control");
        require(game.bus.configure_viewport(ViewportAspect::Native),"Cannot reset flight aspect");game.position(boundary);
        require(!game.sprites.state().flight.active(),"Native aspect retained owned flight");
    }
    std::cout<<"Both flight ratios: left entry, immediate camera advance, full bounds, muzzle, scripted cadence and vertical control passed\n";
}
void contact(const std::shared_ptr<const NativeCartridgeImage>& image){
    Game game(image,ViewportAspect::Wide21x9);auto player=game.sprites.snapshot();player.flight.viewport_x=40;game.sprites.restore(player);game.position(3700);game.move(0,0);
    const auto world=game.sprites.state().flight.world_x;const auto proxy=3700+game.sprites.state().sprites[0].x;
    require(proxy-world>100,"Contact test did not separate real and projected helicopter");
    unsigned type=1;
    for(;type<64;++type){const auto extent=image->actor_hitboxes().ground(type,0);if(game.bus.read(0xfa1d+type) && extent && extent->packed_extent)break;}
    require(type<64,"No damaging actor template for flight contact test");
    const auto hit=[&](int x,bool protected_health){RoomCodeZeroActionManager actors;RoomCodeZeroActionState state;
        state.player_health_counter=200;state.active_object_count=1;state.object_type_codes[0]=static_cast<std::uint8_t>(0x40|type);
        state.object_byte_09[0]=x/256;state.object_byte_0a[0]=x;state.object_byte_0b[0]=100;
        state.object_x[0]=game.sprites.state().sprites[0].x;state.object_y[0]=100;state.object_packed_extent[0]=0;
        actors.restore(state);actors.export_legacy_state(game.bus);
        GameplayRules rules;if(protected_health)rules.health=CounterProtection::Infinite;require(game.bus.configure_gameplay_rules(rules),"Cannot set flight contact policy");
        actors.advance_room_code_one(game.bus,game.audio,0,&game.sprites);return actors.state();};
    const auto ghost=hit(proxy,false);require(!(ghost.object_contact_flags[0]&128) && ghost.player_health_counter==200,"Clamped proxy caused ghost damage");
    // The original reaction tail consumes contact flags after damage.
    const auto real=hit(world,false);require(real.hit_flash_timer==16 && real.player_health_counter<200,"Off-native helicopter did not take world contact damage");
    const auto protected_hit=hit(world,true);require(protected_hit.player_health_counter==200 && game.bus.gameplay_events().counts[1]>=2,"Health protection suppressed contact feedback");
    std::cout<<"Owned world contact, ghost-proxy exclusion and protected damage feedback passed\n";
}
void format(const NativeCartridgeImage& image){
    for(unsigned version=6;version<=10;++version){FrameCheckpoint state;state.session.execution.initialized=true;
        if(version==7){golgo::host::MazeSelection selection;selection.stock=0;require(canonical_maze_selection(selection),"Cannot prepare V7 prefix");state.maze_run_selection=selection;state.maze_run_progress={3,true,true,false};}
        if(version==8)state.session.scene.room_code_zero_action.wide_spawns.room=9;
        if(version>=9){state.session.scene.sprites.projectiles.room=9;state.session.scene.sprites.projectiles.kind=version==9 ? ProjectileKind::Ground : ProjectileKind::Flying;}
        const auto old=encode_checkpoint(state,image.identity());require(old[8]==version,"Wrong flight prefix version");
        state.session.scene.sprites.flight={9,400,3900,true};const auto data=encode_checkpoint(state,image.identity());FrameCheckpoint decoded;std::string error;
        require(data[8]==11 && test::checkpoint_version(data,version)==old && decode_checkpoint(data,image.identity(),decoded,error) && encode_checkpoint(decoded,image.identity())==data,"Flight prefix/roundtrip differs");
        for(const auto edit:std::array<std::pair<unsigned,unsigned>,6>{{{0,11},{1,255},{3,3},{7,255},{8,2},{9,10}}}){
            auto bad=data;bad[bad.size()-11+edit.first]=edit.second;bad=test::checkpoint_version(bad,11);
            require(!decode_checkpoint(bad,image.identity(),decoded,error),"Malformed flight extension admitted");}
    }
    std::cout<<"V11 roundtrips every frozen V6-V10 prefix and rejects malformed flight fields\n";
}
void route(const std::shared_ptr<const NativeCartridgeImage>& image,ViewportAspect aspect){
    auto game=std::make_unique<FrameRuntime>(image),replay=std::make_unique<FrameRuntime>(image);
    GameplayRules rules;rules.health=CounterProtection::Infinite;rules.ammunition=CounterProtection::Infinite;rules.disable_passive_health_loss=true;
    require(game->configure_gameplay_rules(rules) && replay->configure_gameplay_rules(rules),"Cannot protect flight route");
    require(game->configure_actor_viewport(aspect) && replay->configure_actor_viewport(aspect),"Cannot set flight route ratio");
    game->reset();std::string error;require(game->start_act(1,error),"Cannot start Act 2");
    bool entered=false,saved=false,reached=false;unsigned active=0,replayed=0;int old_camera=-1;bool scrolled=false;
    for(unsigned tick=0;tick<15000;++tick){
        const auto& before=game->session().scene();const auto& flight=before.sprites().state().flight;
        if(flight.active() && !entered){entered=true;require(flight.viewport_x==24,"Native Act 2 did not start left");}
        const auto input=entered ? 0 : test::campaign_input(before,tick,true);
        require(game->update(input).status==NativeStepStatus::Advanced,"Act 2 route stopped");
        if(saved){require(replay->update(input).status==NativeStepStatus::Advanced && game->memory().cpu_ram==replay->memory().cpu_ram && game->display().pixels()==replay->display().pixels() && game->display().pcm()==replay->display().pcm(),"Flight route replay differs");++replayed;}
        const auto& scene=game->session().scene();
        if(scene.sprites().state().flight.active() && scene.phase()==GameplayPhase::RoomCode1 && (game->memory().cpu_ram[0xfb]==0 || game->memory().cpu_ram[0xfb]==6)){
            ++active;const int camera=scene.rooms().state().coarse_scroll*256+scene.rooms().state().fine_scroll;
            if(old_camera>=0)scrolled|=camera>old_camera;old_camera=camera;
            if(!saved && active==32){std::vector<std::uint8_t> data;require(game->export_save(data,error) && data[8]==11 && replay->import_save(data,error),"Cannot save native Act 2 flight");
                std::ofstream file(aspect==ViewportAspect::Wide21x9 ? "native-flight-v11.g13s" : "native-flight-16-v11.g13s",std::ios::binary);file.write(reinterpret_cast<const char*>(data.data()),data.size());require(bool(file),"Cannot retain native flight fixture");saved=true;}
        }
        if(entered && game->memory().cpu_ram[0xfb]==2 && scene.pan_zoom().state().room==0x51){reached=true;break;}
    }
    require(reached && saved && scrolled && active>1000 && replayed>1000,"Hands-off native flight failed to reach assassination");
    std::vector<std::uint8_t> a,b;require(game->export_save(a,error) && replay->export_save(b,error) && a==b,"Flight route final save differs");
    std::cout<<(aspect==ViewportAspect::Wide21x9 ? "21:9" : "16:9")<<": "<<active<<" hands-off flight updates; assassination reached; "<<replayed<<" exact replay updates\n";
}
}
int main(int argc,char** argv){try{require(argc==2,"Expected assets");auto image=std::make_shared<const NativeCartridgeImage>(bytes(std::string(argv[1])+"/prg.bin"),bytes(std::string(argv[1])+"/chr.bin"));
    controls(image);contact(image);format(*image);route(image,ViewportAspect::Wide16x9);route(image,ViewportAspect::Wide21x9);
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
