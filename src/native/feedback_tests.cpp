#include "frame_runtime.hpp"
#include "feedback_output.hpp"
#include "maze_preview_bus.hpp"
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
using namespace golgo13::decomp;
using namespace golgo13::native;
namespace {
void require(bool value,const char* message){if(!value)throw std::runtime_error(message);}
struct Bus final : BootBus {
    std::array<std::uint8_t,65536> bytes{};std::vector<std::uint8_t> program;GameplayEvents events;GameplayRules rules;
    std::uint8_t read(std::uint16_t at) override {return bytes[at];}
    void write(std::uint16_t at,std::uint8_t value) override {if(at<0x8000)bytes[at]=value;}
    void wait_for_vblank() override {}
    void set_interrupts_enabled(bool) override {}
    void set_stack_pointer(std::uint8_t) override {}
    GameplayRules gameplay_rules() const noexcept override {return rules;}
    void gameplay_event(GameplayEvent event) noexcept override {events.add(event);}
    std::optional<std::uint8_t> read_prg_bank(std::uint8_t bank,std::uint16_t address) const override {
        if(bank>=8 || address<0x8000 || address>=0xC000)return {};return program[bank*16384+address-0x8000];
    }
    void map(unsigned bank){std::copy_n(program.begin()+bank*16384,16384,bytes.begin()+0x8000);std::copy_n(program.begin()+7*16384,16384,bytes.begin()+0xC000);events={};}
};
std::vector<std::uint8_t> load(const std::string& path){std::ifstream file(path,std::ios::binary);require(bool(file),"Missing feedback assets");return {std::istreambuf_iterator<char>(file),std::istreambuf_iterator<char>()};}
void envelope() {
    FeedbackOutput output;GameplayEvents events;events.add(GameplayEvent::Projectile);output.submit(events);
    require(!output.poll(0,true,false),"Disabled feedback reached a device");output.enabled(true);
    for(unsigned i=0;i<4;++i) {
        output.cancel();events={};events.add(static_cast<GameplayEvent>(i));output.submit(events);
        const auto command=output.poll(100,true,false);const auto expected=golgo::host::feedback_pulse(static_cast<golgo::host::FeedbackEvent>(i));
        require(command && command->low==expected.low && command->high==expected.high && command->milliseconds==expected.milliseconds,
            "Feedback intensity/duration mismatch");
        require(!output.poll(100+expected.milliseconds-1,true,false),"Feedback stopped early");
        const auto stop=output.poll(100+expected.milliseconds,true,false);require(stop && !stop->milliseconds,"Feedback did not stop");
    }
    events={};events.add(GameplayEvent::TrapFall);output.submit(events);output.poll(1000,true,false);
    events={};events.add(GameplayEvent::Projectile);output.submit(events);require(!output.poll(1010,true,false),"Weak shot interrupted a strong fall");
    const auto stop=output.poll(1450,true,false);require(stop && !stop->low,"Strong feedback missed deadline");
    output.submit(events);const auto minor=output.poll(1500,true,false);require(minor && minor->low==8192,"Expired fall contaminated a new shot");
    require(output.poll(1501,true,true).has_value() && !output.poll(1600,true,false),"Pause replayed feedback");
    output.submit(events);output.poll(2000,true,false);output.enabled(false);
    require(output.poll(2001,true,false).has_value() && !output.poll(2100,true,false),"Off did not stop/clear feedback");
    output.enabled(true);output.submit(events);output.poll(2200,true,false);output.poll(2201,false,false);
    require(!output.poll(2202,true,false),"Accessory reattachment replayed feedback");
}
void gameplay(Bus& bus) {
    AudioSequenceManager audio;SpriteMotionManager sprites;GameplayVitalsManager vitals;
    bus.rules.health=CounterProtection::Infinite;bus.rules.ammunition=CounterProtection::Infinite;
    vitals.restore({100,0,0});vitals.damage_maze_health(bus,30);
    require(vitals.state().health==100 && bus.events.counts[1]==1,"Protected maze damage did not emit feedback");
    bus.events={};vitals.damage_pan_zoom_health(bus,30);require(bus.events.counts[1]==1,"Pan damage missing");
    bus.events={};detail::MazePreviewBus preview(bus);auto speculative=vitals;speculative.damage_maze_health(preview,30);
    require(bus.events.empty(),"Speculative damage escaped preview");
    RoomCodeZeroActionManager action;RoomCodeZeroActionState actor;actor.active_object_count=1;actor.object_type_codes[0]=1;
    actor.object_contact_flags[0]=128;actor.player_health_counter=100;action.restore(actor);bus.bytes[0xFA1E]=30;
    action.resolve_player_damage(bus,audio);require(bus.events.counts[1]==1 && action.state().player_health_counter==100,"Protected side damage missing");
    SpriteMotionState player;player.ammo_low=1;player.sprites[0].y=100;for(auto& sprite:player.sprites)sprite.y=0xF0;
    for(unsigned mode=0;mode<3;++mode) {
        bus.events={};sprites.restore(player);
        if(mode==0)sprites.fire_ground_projectile(bus,audio,0);
        else if(mode==1)sprites.fire_underwater_projectile(bus,1,audio);
        else sprites.advance_room_code_1_action(bus,0,1,0,0,audio);
        require(bus.events.counts[0]==1 && sprites.state().ammo_low==1,"Accepted protected projectile missing");
        auto full=player;for(auto& sprite:full.sprites)sprite.y=100;sprites.restore(full);bus.events={};
        if(mode==0)sprites.fire_ground_projectile(bus,audio,0);
        else if(mode==1)sprites.fire_underwater_projectile(bus,1,audio);
        else sprites.advance_room_code_1_action(bus,0,1,0,0,audio);
        require(bus.events.empty(),"Full projectile slots emitted feedback");
    }
    bus.map(1);PanZoomManager pan;PanZoomState target;target.room=0x50;pan.restore(target);sprites.restore(player);
    require(pan.advance_shot_frame(bus,vitals,sprites,audio,1,0,0).has_value() && bus.events.counts[0]==1,
        "Pan/zoom shot missing or duplicated by a preview");
    bus.map(4);MazeRoomManager maze;MazeRoomState state;state.animation_busy=1;state.active_object_count=0;maze.restore(state);
    sprites.restore(player);require(maze.try_advance_input(bus,1,sprites,vitals,audio,1) && bus.events.counts[0]==1,"Maze shot missing or preview duplicated it");
    state={};state.active_object_count=1;state.objects[0].action_flags=0x20;state.remaining_grenade_charges=1;maze.restore(state);bus.events={};
    require(maze.try_advance_grenade_input(bus,1) && bus.events.counts[2]==1,"Grenade missing");
    bus.events={};require(maze.try_advance_grenade_input(bus,1) && bus.events.empty(),"Empty grenade inventory vibrated");
    // A visual event with the real dispatcher and an explicit first fall step.
    state={};state.active_object_count=1;state.objects[0].type=0xC5;maze.restore(state);
    bus.bytes[0xB4DC+5*2]=0x26;bus.bytes[0xB4DD+5*2]=0xA5;
    bus.bytes[0xA539]=0x51;bus.bytes[0xA53A]=0xA5;bus.events={};
    require(maze.advance_objects(bus,audio,sprites,vitals,0,0) && bus.events.counts[3]==1,"Fall event missing or preview duplicated it");
    bus.map(5);OpeningEngineManager opening;OpeningState scene;scene.frame_index=0x3A;opening.restore(scene);bus.bytes[0x10D]=1;
    require(opening.advance_state(bus,audio)==OpeningFrameResult::Complete && bus.events.counts[0]==1,"Assassination shot missing");
}
void lifecycle(const std::string& assets) {
    const auto image=std::make_shared<const NativeCartridgeImage>(load(assets+"/prg.bin"),load(assets+"/chr.bin"));
    auto game=std::make_unique<FrameRuntime>(image);game->reset();std::string error;require(game->start_act(0,error),"Feedback act setup failed");
    for(unsigned i=0;i<6000;++i) {
        const auto& ram=game->memory().cpu_ram;
        const auto input=ram[0xFB]==5 ? ((i&7)==0 ? 8 : 0) : ram[0xFB]==3 ?
            ((i&7)==0 ? ((ram[0x418]&15)==3 ? 2 : 1) : 0) : ((i&7)==0 ? 0x81 : 0x80);
        const auto frame=game->update(input);require(frame.status==NativeStepStatus::Advanced,"Feedback runtime stopped");
        if(!frame.events.counts[0])continue;
        const auto saved=game->checkpoint();require(bool(saved),"Feedback frame not saveable");
        require(game->restore(*saved),"Feedback checkpoint restore failed");
        const auto next=game->update(0);require(next.events.empty(),"Load replayed old feedback");
        auto invalid=*game->checkpoint();invalid.memory.cpu_ram[0xFB]=7;require(game->restore(invalid),"Invalid route fixture restore failed");
        const auto failed=game->update(0);require(failed.status==NativeStepStatus::Unsupported && failed.events.empty(),"Rejected update leaked feedback");
        game->reset();require(game->update(0).events.empty(),"Reset replayed old feedback");return;
    }
    throw std::runtime_error("Runtime never produced an accepted shot");
}
}
int main(int argc,char** argv){try{require(argc==2,"Expected assets");envelope();auto bus=std::make_unique<Bus>();bus->program=load(std::string(argv[1])+"/prg.bin");bus->map(0);gameplay(*bus);lifecycle(argv[1]);
    std::cout<<"Feedback accepted actions, cheat independence, previews, intensity, priority, deadlines and lifecycle passed\n";}
    catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
