#include "test_observed_game.hpp"
#include "capture_fixture.hpp"
#include "checkpoint_test_formats.hpp"
#include "test_route_input.hpp"
#include <iostream>
using namespace golgo13::native;
using namespace golgo13::decomp;
namespace {
void require(bool value,const std::string& message){if(!value)throw std::runtime_error(message);}
std::vector<std::uint8_t> load(const std::string& path){std::ifstream file(path,std::ios::binary);require(bool(file),"Missing spawn assets");return {std::istreambuf_iterator<char>(file),std::istreambuf_iterator<char>()};}
struct SpawnBus final : BootBus {
    test::ObservedBus observed;
    SpawnBus(NativeMemoryBus& memory,const NativeCartridgeImage& image):observed(memory,image,ExecutionContract::ExclusiveUpdate){}
    ExecutionContract execution_contract() const noexcept override{return ExecutionContract::ExclusiveUpdate;}
    const ActorSpawnAssets* actor_spawn_assets() const noexcept override{return &observed.image.actor_spawns();}
    GameplayRules gameplay_rules() const noexcept override{return observed.gameplay_rules();}
    std::uint8_t read(std::uint16_t at) override{return observed.read(at);}
    void write(std::uint16_t at,std::uint8_t value) override{observed.write(at,value);}
    void wait_for_vblank() override{}void set_stack_pointer(std::uint8_t) override{}void set_interrupts_enabled(bool) override{}
    std::optional<std::uint8_t> read_prg_bank(std::uint8_t bank,std::uint16_t at) const override{return observed.read_prg_bank(bank,at);}
};
struct Game {
    FrameDevices display;NativeMemoryBus memory;SpawnBus bus;
    RoomCodeZeroActionManager actors;SpriteMotionManager sprites;AudioSequenceManager audio;BankSixFrameContext frame;
    Game(std::shared_ptr<const NativeCartridgeImage> image,unsigned room=1,unsigned phase=3,unsigned camera=0):memory(image,display),bus(memory,*image){
        NativeMemoryState seed;seed.mapper.program=6;require(memory.restore(seed),"Cannot seed spawn test");
        require(memory.configure_viewport(ViewportAspect::Wide21x9),"Cannot configure spawn viewport");
        frame.active_room=room;frame.gameplay_phase=phase;frame.player_x=120;position(camera);
        RoomCodeZeroActionState state;state.spawn_left_cursor=0x12;state.spawn_right_cursor=0x34;actors.restore(state);actors.export_legacy_state(bus);
    }
    void position(unsigned camera){frame.coarse_scroll=camera/256;frame.fine_scroll=camera;frame.viewport=memory.actor_viewport(frame.active_room,frame.gameplay_phase,camera);bus.write(0x18,frame.coarse_scroll);bus.write(0x19,frame.fine_scroll);}
    void clear(){auto progress=actors.state().wide_spawns;RoomCodeZeroActionState state;state.wide_spawns=progress;state.spawn_left_cursor=0x12;state.spawn_right_cursor=0x34;actors.restore(state);actors.export_legacy_state(bus);}
    void extra(){require(actors.advance_wide_spawns(bus,sprites,audio,frame),"Wide spawn pass rejected");}
};
void catalog(const NativeCartridgeImage& image){
    const auto& program=image.program_data();const auto byte=[&](unsigned at){return program[(at<0xc000 ? 6 : 7)*16384+(at&0x3fff)];};
    unsigned lists=0,entries=0;
    for(unsigned room=0;room<79;++room)if(const auto* list=image.actor_spawns().room(room)){
        ++lists;for(const auto& entry:list->entries){
            const auto at=list->compatibility_address+entry.offset;
            require(entry.selector==byte(at) && entry.coordinate==byte(at+1) && entry.auxiliary==byte(at+2) && entry.marker==byte(at+3),"Owned spawn entry differs from cartridge");
            const unsigned table=0x8158+std::uint8_t(entry.selector<<1);
            require(entry.handler==(byte(table)|(byte(table+1)<<8)),"Spawn target provenance differs");++entries;
        }
    }
    require(lists && entries && image.actor_spawns().room(1) && image.actor_spawns().room(9) && image.actor_spawns().room(10),"Required spawn lists missing");
    std::cout<<lists<<" owned lists / "<<entries<<" entries match immutable cartridge sources\n";
}
void admission(const std::shared_ptr<const NativeCartridgeImage>& image){
    Game game(image);game.extra();
    NativeMemoryBus copy(game.memory);require(copy.viewport_aspect()==ViewportAspect::Wide21x9,"Private bus copy lost viewport policy");
    require(game.actors.state().active_object_count==1 && game.actors.state().wide_spawns.contains(2),"City added-area entry did not spawn");
    const auto& state=game.actors.state();
    require((state.object_byte_09[0]&15)*256+state.object_byte_0a[0]==383 && !(state.object_type_codes[0]&0x80),"Wide entry used a wrapped native position/visibility");
    require(game.memory.state().cpu_ram[0x18]==0 && game.memory.state().cpu_ram[0x19]==0 && state.spawn_left_cursor==0x12 && state.spawn_right_cursor==0x34,"Wide spawn changed real camera or native cursors");
    game.clear();game.extra();require(!game.actors.state().active_object_count,"Killed added-area enemy respawned in place");
    game.position(128);auto seeded=game.actors.state();seeded.spawn_right_cursor=image->actor_spawns().room(1)->entries[2].offset;
    game.actors.restore(seeded);game.actors.export_legacy_state(game.bus);game.frame.held_buttons=0x80;
    require(game.actors.try_advance_bank_six_body(game.bus,game.sprites,game.audio,game.frame),"Native-edge handoff rejected");
    for(unsigned slot=0;slot<game.actors.state().active_object_count;++slot)
        require((game.actors.state().object_byte_09[slot]&15)*256+game.actors.state().object_byte_0a[slot]!=383,
            "Already admitted wide entry spawned again at native edge");
    game.position(1000);game.frame.held_buttons=0;game.clear();game.extra();
    require(!game.actors.state().wide_spawns.contains(2),"Departed entry remained latched");
    game.position(0);game.clear();game.extra();require(game.actors.state().active_object_count==1,"Reentered viewport failed to rearm entry");
    Game air(image,9,4);air.frame.frame_counter=1;air.extra();
    require(air.actors.state().active_object_count==2 && !air.actors.state().wide_spawns.contains(2),"Even-only aerial wave reserved a stale object on odd frame");
    air.clear();air.frame.frame_counter=2;air.extra();
    require(air.actors.state().active_object_count && air.actors.state().wide_spawns.contains(2),"Deferred aerial wave was lost");
    Game group(image,9,4,832);group.frame.frame_counter=0;group.extra();
    require(!group.actors.state().wide_spawns.contains(4),"Odd-only group was admitted on even frame");
    group.clear();group.frame.frame_counter=1;group.extra();
    require(group.actors.state().wide_spawns.contains(4) && group.actors.state().active_object_count==5,"Deferred aerial group did not create its five records");
    Game capacity(image,9,4,832);auto full=capacity.actors.state();full.active_object_count=8;capacity.actors.restore(full);capacity.actors.export_legacy_state(capacity.bus);
    capacity.frame.frame_counter=1;capacity.extra();
    require(!capacity.actors.state().wide_spawns.contains(4),"Cancelled full-list group was marked complete");
    capacity.clear();capacity.extra();require(capacity.actors.state().wide_spawns.contains(4),"Capacity retry lost its group");
    std::cout<<"World entry/retirement, unchanged camera/cursors, killed-entry suppression, native-edge handoff, rearming, parity and group-capacity retry passed\n";
}
void continuation(const std::shared_ptr<const NativeCartridgeImage>& image,const std::vector<test::CapturedScene>& captures){
    const FrameCheckpoint* fixture=nullptr;
    for(const auto& capture:captures)if(capture.checkpoint.session.scene.opening.prg_bank_shadow==0 &&
        static_cast<unsigned>(capture.checkpoint.session.scene.phase_state.phase)==3 && capture.checkpoint.session.scene.room.active_room==1){fixture=&capture.checkpoint;break;}
    require(fixture,"Missing connected wide spawn fixture");
    auto game=std::make_unique<FrameRuntime>(image),replay=std::make_unique<FrameRuntime>(image);
    require(game->restore(*fixture) && game->configure_actor_viewport(ViewportAspect::Wide21x9) && replay->configure_actor_viewport(ViewportAspect::Wide21x9),"Cannot start wide continuation");
    std::string error;bool saved=false;unsigned updates=0;
    for(unsigned tick=0;tick<256;++tick){
        const auto input=std::uint8_t(tick<128 ? 0x80 : 0x40);
        require(game->update(input).status==NativeStepStatus::Advanced,"Connected wide actor pass stopped");
        if(saved){require(replay->update(input).status==NativeStepStatus::Advanced && game->memory().cpu_ram==replay->memory().cpu_ram &&
            game->display().pixels()==replay->display().pixels() && game->display().pcm()==replay->display().pcm(),"Wide spawn continuation diverged");++updates;}
        if(tick==32){
            std::vector<std::uint8_t> bytes;
            if(!game->export_save(bytes,error) || bytes[8]!=9 || !replay->import_save(bytes,error))throw std::runtime_error("Owned wide progress save did not restore: "+error);
            const auto old=test::checkpoint_version(bytes,6);FrameCheckpoint restored;
            require(decode_checkpoint(old,image->identity(),restored,error) && !restored.session.scene.room_code_zero_action.wide_spawns.active(),"V6 prefix migration acquired spawn progress");
            saved=true;
        }
    }
    std::vector<std::uint8_t> a,b;require(saved && updates && game->export_save(a,error) && replay->export_save(b,error) && a==b,"Wide final save differs");
    auto invalid=*game->checkpoint();invalid.session.scene.room_code_zero_action.wide_spawns.entered|=std::uint64_t{1}<<62;
    require(!game->restore(invalid) && !game->import_save(encode_checkpoint(invalid,image->identity()),error),"Nonexistent spawn entry admitted");
    require(game->export_save(b,error) && a==b,"Rejected history changed the live game");
    const auto wide_only=test::checkpoint_version(a,8);
    auto malformed=wide_only;malformed[malformed.size()-11]=79;malformed=test::checkpoint_version(malformed,8);
    require(!game->import_save(malformed,error),"Invalid V8 room admitted");
    auto maze=std::make_unique<FrameRuntime>(image);maze->reset();golgo::host::MazeSelection selection;selection.stock=0;
    require(maze->start_maze_run(selection,error),"Cannot stage V8/V7 combined continuation");
    auto combined=*maze->checkpoint();combined.session.scene.room_code_zero_action.wide_spawns={1,4};
    const auto v8=encode_checkpoint(combined,image->identity());FrameCheckpoint decoded;
    require(v8[8]==8 && decode_checkpoint(v8,image->identity(),decoded,error) && decoded.maze_run_selection &&
        decoded.session.scene.room_code_zero_action.wide_spawns.entered==4,"V8 maze-run flag lost its V7 prefix");
    const auto v7=test::checkpoint_version(v8,7);combined.session.scene.room_code_zero_action.wide_spawns={};
    require(v7==encode_checkpoint(combined,image->identity()) && decode_checkpoint(v7,image->identity(),decoded,error),"V8 did not preserve its exact V7 prefix");
    std::ofstream file("wide-spawn-v8.g13s",std::ios::binary);file.write(reinterpret_cast<const char*>(wide_only.data()),wide_only.size());require(bool(file),"Cannot retain V8 inspection fixture");
    std::cout<<updates<<" connected V9 replay updates match RAM/pixels/PCM/final save; V8/V6 prefix and invalid history checks passed\n";
}
void native_start_continuation(const std::shared_ptr<const NativeCartridgeImage>& image){
    auto game=std::make_unique<FrameRuntime>(image),replay=std::make_unique<FrameRuntime>(image);
    game->reset();std::string error;
    require(game->configure_actor_viewport(ViewportAspect::Wide21x9) && game->start_act(0,error),"Cannot initialize native V8 fixture");
    bool reached=false;unsigned entry_tick=0;
    for(unsigned tick=0;tick<4096;++tick){
        require(game->update(test::campaign_input(game->session().scene(),tick)).status==NativeStepStatus::Advanced,"Native V8 entry stopped");
        const auto& scene=game->session().scene();
        if(scene.opening().state().prg_bank_shadow==0 && scene.phase()==GameplayPhase::RoomCode0 &&
            scene.rooms().state().active_room==1 && scene.room_code_zero_action().state().wide_spawns.active()){
            reached=true;entry_tick=tick;break;
        }
    }
    require(reached,"Native V8 fixture never reached ground gameplay");
    // This fixture is initialized by native act entry, rather than adopting
    // an external capture. Console load tests can use its complete video state.
    for(unsigned tick=0;tick<32;++tick)require(game->update(0).status==NativeStepStatus::Advanced,"Native V8 settling stopped");
    std::vector<std::uint8_t> current;require(game->export_save(current,error) && current[8]==9,"Native fixture lacks owned wide history");
    for(const auto& shot:game->session().scene().sprites().state().projectiles.shots)
        require(!shot.active,"Cannot omit a live ground shot from the V8-only fixture");
    const auto bytes=test::checkpoint_version(current,8);
    std::ofstream file("wide-spawn-native-v8.g13s",std::ios::binary);
    file.write(reinterpret_cast<const char*>(bytes.data()),bytes.size());require(bool(file),"Cannot write native V8 fixture");
    require(game->configure_actor_viewport(ViewportAspect::Native) && replay->import_save(bytes,error),"Cannot resume V8 with native host policy");
    for(unsigned tick=0;tick<1024;++tick){
        require(game->update(0).status==NativeStepStatus::Advanced && replay->update(0).status==NativeStepStatus::Advanced &&
            game->memory().cpu_ram==replay->memory().cpu_ram && game->display().pixels()==replay->display().pixels() &&
            game->display().pcm()==replay->display().pcm(),"Native-policy V8 continuation diverged");
    }
    std::vector<std::uint8_t> a,b;require(game->export_save(a,error) && replay->export_save(b,error) && a==b && a[8]==6,
        "Native viewport failed to discard wide history canonically");
    std::cout<<"Native Act 1 entry after "<<entry_tick<<" updates: 1024 native-policy V8 replay updates match RAM/pixels/PCM/final V6 save\n";
}
}
int main(int argc,char** argv){try{
    require(argc==3,"Expected assets/capture fixture");auto image=std::make_shared<const NativeCartridgeImage>(load(std::string(argv[1])+"/prg.bin"),load(std::string(argv[1])+"/chr.bin"));
    catalog(*image);admission(image);continuation(image,test::captured_checkpoints(argv[2],image));native_start_continuation(image);
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
