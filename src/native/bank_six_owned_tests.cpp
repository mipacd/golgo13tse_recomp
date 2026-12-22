#include "test_observed_game.hpp"
#include "capture_fixture.hpp"
#include <iostream>
using namespace golgo13::native;
using namespace golgo13::decomp;
namespace {
void require(bool value,const char* message){if(!value)throw std::runtime_error(message);}
std::vector<std::uint8_t> read(const std::string& path){
    std::ifstream file(path,std::ios::binary);require(bool(file),"Missing actor execution assets");
    return {std::istreambuf_iterator<char>(file),std::istreambuf_iterator<char>()};
}
bool scrolling(const FrameCheckpoint& state){
    const auto phase=static_cast<unsigned>(state.session.scene.phase_state.phase);
    return state.session.scene.opening.prg_bank_shadow==0 && phase>=3 && phase<=5;
}
void compare(const std::shared_ptr<const NativeCartridgeImage>& image,const std::vector<test::CapturedScene>& captures){
    std::uint64_t before=0,after=0;unsigned contexts=0,updates=0;
    std::array<unsigned,3> modes{};
    for(const auto& capture:captures)if(scrolling(capture.checkpoint)){
        auto checked=std::make_unique<test::ObservedGame>(image,capture.checkpoint,ExecutionContract::AtomicAdmission);
        auto owned=std::make_unique<test::ObservedGame>(image,capture.checkpoint,ExecutionContract::ExclusiveUpdate);
        for(unsigned tick=0;tick<512;++tick){
            const auto buttons=static_cast<std::uint8_t>(tick<128 ? 0 : tick<256 ? 0x81 : tick<384 ? 0x41 : 0x11);
            const auto a=checked->step(buttons),b=owned->step(buttons);
            require(a.status==NativeStepStatus::Advanced && b.status==a.status,"Paired actor update stopped");
            require(checked->save(*image)==owned->save(*image) && checked->display.pixels()==owned->display.pixels() &&
                checked->display.pcm()==owned->display.pcm() && checked->bus.writes==owned->bus.writes,
                "Single-pass actors changed saves/pixels/PCM/ordered production writes");
            ++updates;
        }
        before+=checked->bus.reads;after+=owned->bus.reads;
        ++modes[static_cast<unsigned>(capture.checkpoint.session.scene.phase_state.phase)-3];++contexts;
    }
    require(contexts && modes[0] && modes[1] && modes[2] && after<before,"Actor ownership coverage or work reduction missing");
    std::cout<<contexts<<" ground/flight/water contexts / "<<updates<<" updates: exact saves/pixels/PCM/ordered writes; reads "<<before<<" -> "<<after<<'\n';
}
void failure(const std::shared_ptr<const NativeCartridgeImage>& image,const std::vector<test::CapturedScene>& captures){
    const FrameCheckpoint* fixture=nullptr;
    for(const auto& capture:captures)if(scrolling(capture.checkpoint) &&
        capture.checkpoint.session.scene.room_code_zero_action.active_object_count){fixture=&capture.checkpoint;break;}
    require(fixture,"Missing actor rejection fixture");
    auto program=image->program_data();program[6*16384+0x10]=0xea;
    auto broken=std::make_shared<const NativeCartridgeImage>(program,image->character_data());
    auto runtime=std::make_unique<FrameRuntime>(broken);TileFrame tiles;runtime->set_tile_output(&tiles,false);
    require(runtime->restore(*fixture),"Cannot restore actor failure fixture");
    bool rejected=false;std::uint64_t samples=0;
    for(unsigned tick=0;tick<64;++tick){
        samples=runtime->display().audio().state().samples;
        if(runtime->update(0x81).status==NativeStepStatus::Unsupported){rejected=true;break;}
    }
    std::vector<std::uint8_t> bytes;std::string error;
    require(rejected && !runtime->can_continue() && !runtime->checkpoint() && !runtime->export_save(bytes,error) &&
        !tiles.ready() && runtime->display().audio().state().samples==samples,"Rejected actor update published output/save");
    const auto ram=runtime->memory().cpu_ram;
    require(runtime->update(0).status==NativeStepStatus::Unsupported && ram==runtime->memory().cpu_ram,"Faulted actor update retried");
    runtime->reset();require(runtime->update(0).status==NativeStepStatus::Advanced,"Actor fault did not recover after reset");
    std::cout<<"Actor entry admission, sticky failure/no frame/audio/save/retry and reset recovery passed\n";
    program=image->program_data();
    for(unsigned type=0;type<64;++type){program[6*16384+0x2800+2*type]=0;program[6*16384+0x2801+2*type]=0x20;}
    broken=std::make_shared<const NativeCartridgeImage>(program,image->character_data());
    for(const auto contract:{ExecutionContract::AtomicAdmission,ExecutionContract::ExclusiveUpdate}){
        FrameDevices display;NativeMemoryBus memory(broken,display);auto seed=fixture->memory;seed.mapper.program=6;
        require(memory.restore(seed),"Cannot stage malformed actor graphics");
        test::ObservedBus bus(memory,*broken,contract);RoomCodeZeroActionManager actor;
        SpriteMotionManager sprites;AudioSequenceManager audio;
        actor.import_legacy_state(bus);sprites.import_legacy_state(bus);audio.import_legacy_state(bus);
        const auto before=memory.state().cpu_ram;bus.writes.clear();
        BankSixFrameContext frame;const auto& room=fixture->session.scene.room;
        frame.active_room=room.active_room;frame.coarse_scroll=room.coarse_scroll;frame.fine_scroll=room.fine_scroll;
        frame.gameplay_phase=static_cast<std::uint8_t>(fixture->session.scene.phase_state.phase);
        frame.player_x=sprites.state().sprites[0].x;
        require(!actor.try_advance_bank_six_body(bus,sprites,audio,frame),"Unsafe actor metadata was admitted");
        if(contract==ExecutionContract::AtomicAdmission)
            require(bus.writes.empty() && memory.state().cpu_ram==before,"Checked actor rejection committed writes");
        else require(!bus.writes.empty(),"Exclusive actor path still rehearsed the whole rejected body");
    }
    auto late=std::make_unique<FrameRuntime>(broken);TileFrame late_tiles;late->set_tile_output(&late_tiles,false);
    require(late->restore(*fixture),"Cannot restore late actor failure fixture");
    rejected=false;samples=late->display().audio().state().samples;
    for(unsigned tick=0;tick<64;++tick){samples=late->display().audio().state().samples;
        if(late->update(0x81).status==NativeStepStatus::Unsupported){rejected=true;break;}}
    require(rejected && !late->can_continue() && !late->checkpoint() && !late->export_save(bytes,error) &&
        !late_tiles.ready() && late->display().audio().state().samples==samples,"Partial actor failure published output/save");
    std::cout<<"Unsafe actor metadata: checked rejection is atomic, exclusive rejection is partial and faults without frame/audio/save\n";
}
void retention(const std::shared_ptr<const NativeCartridgeImage>& image){
    // Use a stationary one-stage script to isolate viewport boundaries from
    // AI movement. Real unmodified scripts are covered by the paired runs.
    auto program=image->program_data();program[6*16384+0x1839]=0;program[6*16384+0x183a]=7;
    auto stationary=std::make_shared<const NativeCartridgeImage>(program,image->character_data());
    unsigned cases=0;
    for(const auto aspect:{ViewportAspect::Native,ViewportAspect::Wide16x9,ViewportAspect::Wide21x9})
        for(unsigned camera:{0,200,1800})for(unsigned x:{98,100,300,400,426,442,443,559,575,576,1900})for(unsigned y:{100,232}){
            FrameDevices display;NativeMemoryBus memory(stationary,display);NativeMemoryState seed;seed.mapper.program=6;
            seed.cpu_ram[0x700]=1;seed.cpu_ram[0x701]=1;
            require(memory.restore(seed) && memory.configure_viewport(aspect),"Cannot stage actor retention context");
            test::ObservedBus bus(memory,*stationary,ExecutionContract::ExclusiveUpdate);
            RoomCodeZeroActionState state;state.active_object_count=1;state.object_type_codes[0]=0x4d;
            state.object_damage_bytes[0]=0x1f;state.object_byte_08[0]=1;state.object_byte_09[0]=x/256;
            state.object_byte_0a[0]=x;state.object_byte_0b[0]=y;
            RoomCodeZeroActionManager actor;actor.restore(state);actor.export_legacy_state(bus);
            SpriteMotionManager sprites;AudioSequenceManager audio;
            BankSixFrameContext frame;frame.active_room=1;frame.coarse_scroll=camera/256;frame.fine_scroll=camera;
            frame.player_x=80;frame.viewport=memory.actor_viewport(1,3,camera);
            require(actor.try_advance_bank_six_body(bus,sprites,audio,frame),"Typed viewport actor pass rejected");
            const auto& result=actor.state();
            const bool originally_visible=x>=camera && x<camera+256 && y<232;
            const bool retained=originally_visible || frame.viewport.retains(x,y);
            if(result.active_object_count!=unsigned(retained))
                throw std::runtime_error("Actor lifetime differs at aspect="+std::to_string(unsigned(aspect))+" camera="+std::to_string(camera)+" x="+std::to_string(x)+" y="+std::to_string(y));
            if(retained && !originally_visible)require(!(result.object_type_codes[0]&0x80),"Extended actor forged native visibility");
            // The frame scope must not leak into an isolated original helper.
            actor.restore(state);actor.export_legacy_state(bus);bus.write(0,0x10);
            actor.finish_bank_six_object_update(bus);
            require(actor.state().active_object_count==0,"Viewport leaked past its owned actor update");
            ++cases;
        }
    std::cout<<cases<<" native/16:9/21:9 actor lifetime cases: world bounds, vertical retirement, native visibility and scope isolation passed\n";
    auto game=std::make_unique<FrameRuntime>(image);game->reset();
    require(game->configure_actor_viewport(ViewportAspect::Wide21x9),"Cannot configure actor viewport");
    std::string error;require(game->start_act(0,error) && game->actor_viewport_aspect()==ViewportAspect::Wide21x9,"Act start lost viewport preference");
    std::vector<std::uint8_t> bytes;require(game->export_save(bytes,error),"Cannot export viewport lifecycle save");
    game->reset();require(game->actor_viewport_aspect()==ViewportAspect::Wide21x9,"Reset lost viewport preference");
    require(game->import_save(bytes,error) && game->actor_viewport_aspect()==ViewportAspect::Wide21x9,"Restore lost viewport preference");
    require(!game->configure_actor_viewport(static_cast<ViewportAspect>(3)) && game->actor_viewport_aspect()==ViewportAspect::Wide21x9,"Invalid aspect changed policy");
}
}
int main(int argc,char** argv){try{
    require(argc==3,"Expected assets and capture fixture");
    auto image=std::make_shared<const NativeCartridgeImage>(read(std::string(argv[1])+"/prg.bin"),read(std::string(argv[1])+"/chr.bin"));
    const auto captures=test::captured_checkpoints(argv[2],image);compare(image,captures);failure(image,captures);retention(image);
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
