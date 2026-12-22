#include "frame_runtime.hpp"
#include "maze_event_catalog.hpp"
#ifdef GOLGO_NATIVE_CAPTURE_FIXTURE_PATH
#include "capture_fixture.hpp"
#endif
#include <fstream>
#include <iostream>
#include <stdexcept>

using namespace golgo13::decomp;
using namespace golgo13::native;
namespace {
void require(bool value,const char* message) {if(!value)throw std::runtime_error(message);}
std::vector<std::uint8_t> read(const std::string& path) {
    std::ifstream input(path,std::ios::binary);require(bool(input),"Missing maze catalog asset");
    return {std::istreambuf_iterator<char>(input),std::istreambuf_iterator<char>()};
}
unsigned byte(const std::vector<std::uint8_t>& program,unsigned at) {
    require(at>=0x8000 && at<0xc000,"Original event fixture left bank four");return program.at(4*16384+at-0x8000);
}
unsigned word(const std::vector<std::uint8_t>& program,unsigned at) {return byte(program,at)|byte(program,at+1)<<8;}
std::optional<MazeEventCatalog::Decision> original(const std::vector<std::uint8_t>& program,unsigned selector,unsigned x,unsigned y,unsigned facing) {
    const auto cells=word(program,0x976e + 2*selector),facings=word(program,0x9792+2*selector),payload=word(program,0x97b6+2*selector);
    for(unsigned i=0;i<256;++i) {
        const auto cell=byte(program,cells+i);unsigned selected=0;
        if(cell>x*16+y)selected=(facing+1)&255;
        else if(cell==x*16+y && byte(program,facings+i)==facing)selected=byte(program,payload+i);
        else continue;
        if(selected&128)return MazeEventCatalog::Decision{static_cast<std::uint8_t>(selected),std::nullopt,0};
        const auto address=word(program,0x85b7+2*selected);const auto action=classify_maze_room_event(address);
        if(!action)return std::nullopt;
        return MazeEventCatalog::Decision{static_cast<std::uint8_t>(selected),action,static_cast<std::uint16_t>(address)};
    }
    return std::nullopt;
}
void inventory(const std::vector<std::uint8_t>& program) {
    MazeEventCatalog catalog(program);unsigned poses=0,triggers=0,interactions=0;
    for(unsigned selector=0;selector<18;++selector) {
        const auto* room=catalog.room(selector);require(room,"Stock maze event catalog rejected a room");triggers+=room->triggers.size();
        for(unsigned x=0;x<room->width;++x)for(unsigned y=0;y<room->height;++y)for(unsigned facing=0;facing<256;++facing) {
            const auto a=catalog.lookup(selector,x,y,static_cast<std::uint8_t>(facing)),b=original(program,selector,x,y,facing);
            require(bool(a)==bool(b),"Typed event lookup changed support");
            if(a) {
                require(a->selection==b->selection && a->action==b->action && a->compatibility_handler==b->compatibility_handler,"Typed event lookup changed action");
                interactions+=a->interaction();
            }
            ++poses;
        }
        require(!catalog.lookup(selector,room->width,0,0) && !catalog.lookup(selector,0,room->height,0),"Out-of-layout event query admitted");
    }
    require(!catalog.room(18) && !catalog.lookup(255,0,0,0),"Invalid event selector admitted");
    std::cout<<"Typed maze events: 18 rooms, "<<triggers<<" triggers, "<<poses<<" pose/facing decisions ("<<interactions<<" interactions) match original tables\n";
}
// The forwarding view can deliberately omit the semantic catalog. It exercises
// the retained table reader against exactly the same state and immutable assets.
struct EventBus final : BootBus {
    NativeMemoryBus& source;const MazeEventCatalog* catalog;unsigned program_reads=0;
    EventBus(NativeMemoryBus& bus,const MazeEventCatalog* data):source(bus),catalog(data){}
    const MazeEventCatalog* maze_event_catalog() const noexcept override {return catalog;}
    std::uint8_t read(std::uint16_t at) override {program_reads+=at>=0x8000;return source.read(at);}
    void write(std::uint16_t at,std::uint8_t value) override {source.write(at,value);}
    void wait_for_vblank() override {source.wait_for_vblank();}
    void set_interrupts_enabled(bool value) override {source.set_interrupts_enabled(value);}
    void set_stack_pointer(std::uint8_t value) override {source.set_stack_pointer(value);}
};
void effects(const std::shared_ptr<const NativeCartridgeImage>& image) {
    MazeEventCatalog catalog(image->program_data());FrameDevices a_device,b_device;NativeMemoryBus a(image,a_device),b(image,b_device);
    NativeMemoryState initial;initial.mapper.control=0x1f;initial.mapper.program=4;
    require(a.restore(initial) && b.restore(initial) && !a.maze_event_catalog(),"Catalog escaped exclusive update ownership");
    EventBus typed(a,&image->maze_events()),legacy(b,nullptr);unsigned cases=0,interactions=0;
    for(unsigned selector=0;selector<18;++selector) {
        const auto* room=catalog.room(selector);require(room,"Missing effect-test layout");
        for(unsigned x=0;x<room->width;++x)for(unsigned y=0;y<room->height;++y)for(unsigned facing=0;facing<4;++facing)for(unsigned gates=0;gates<8;++gates) {
            require(a.restore(initial) && b.restore(initial),"Cannot reset effect boundary");
            MazeRoomState state;state.selector=static_cast<std::uint8_t>(selector);state.grid_x=static_cast<std::uint8_t>(x);
            state.grid_y=static_cast<std::uint8_t>(y);state.facing=static_cast<std::uint8_t>(facing);state.width=room->width;state.height=room->height;
            state.route_gate_a=gates&1;state.route_gate_b=(gates>>1)&1;state.route_gate_c=(gates>>2)&1;
            MazeRoomManager native,reference;native.restore(state);reference.restore(state);native.export_legacy_state(typed);reference.export_legacy_state(legacy);
            const auto n=native.try_advance_room_event(typed,0x40),r=reference.try_advance_room_event(legacy,0x40);
            require(n==r && a.state().cpu_ram==b.state().cpu_ram && a.state().cartridge_ram==b.state().cartridge_ram &&
                a.state().open_bus==b.state().open_bus,"Typed room event changed side effects or outgoing X");
            const auto decision=catalog.lookup(selector,x,y,static_cast<std::uint8_t>(facing));interactions+=decision && decision->interaction();++cases;
        }
    }
    require(cases && typed.program_reads<legacy.program_reads,"Typed events did not remove original table traffic");
    std::cout<<"Maze action effects: "<<cases<<" grid/facing/gate cases ("<<interactions<<" interactions), identical RAM/latch/X; PRG reads "
        <<legacy.program_reads<<" -> "<<typed.program_reads<<'\n';
    NativeMemoryBus copy(a);require(!copy.maze_event_catalog(),"Memory copy inherited an event lease");
    auto zero=std::make_shared<const NativeCartridgeImage>(std::vector<std::uint8_t>(131072),std::vector<std::uint8_t>(131072));
    a.replace_assets(zero);require(!a.maze_event_catalog() && !zero->maze_events().room(0) && image->maze_events().room(0),"Asset replacement retained stale events");
    require(a.restore(NativeMemoryState{}) && !a.maze_event_catalog(),"Non-maze bank exposed wrong event data");
}
void malformed(std::vector<std::uint8_t> program) {
    const auto put=[&](unsigned at,unsigned value){program.at(4*16384+at-0x8000)=static_cast<std::uint8_t>(value);};
    auto bad=program;MazeEventCatalog empty({});require(!empty.room(0),"Truncated assets admitted");
    put(0x976e,0);put(0x976f,0x40);MazeEventCatalog ram(program);require(!ram.room(0),"Runtime-RAM event list admitted as immutable data");program=bad;
    put(0x976e,0xff);put(0x976f,0xbf);put(0xbfff,0);MazeEventCatalog past_bank(program);require(!past_bank.room(0),"Bank-crossing list admitted");program=bad;
    const auto cells=word(program,0x976e);put(cells,0x20);put(cells+1,0x10);MazeEventCatalog unsorted(program);require(!unsorted.room(0),"Unsorted event list admitted");
    program=bad;
    // Slot numbers remain data: a known action can occupy a different slot.
    put(0x85b7+28,0xd3);put(0x85b8+28,0x85);MazeEventCatalog reassigned(program);
    const auto action=reassigned.lookup(0,0,0,13);
    require(action && action->selection==14 && action->action==MazeRoomEventHandler::Stop && action->compatibility_handler==0x85d3,
        "Decoder confused action slots with semantic action identity");
    put(0x85b7+28,0);put(0x85b8+28,0x20);MazeEventCatalog unknown(program);
    require(!unknown.lookup(0,0,0,13),"Unknown event target admitted");
    require(unknown.lookup(0,0,0,0).has_value(),"Unknown unrelated target invalidated an ordinary direction");
    std::cout<<"Maze decoder bounds, malformed lists, immutable sharing and asset replacement passed\n";
}
#ifdef GOLGO_NATIVE_CAPTURE_FIXTURE_PATH
struct LeaseDevices final : NativeBusDevices {
    FrameDevices display;const MazeEventCatalog* expected=nullptr;unsigned observations=0;bool fail=false;
    std::uint8_t read_io(NativeMemoryBus& bus,std::uint16_t at,std::uint8_t open) override {return display.read_io(bus,at,open);}
    void write_io(NativeMemoryBus& bus,NativeIoWrite write) override {
        if(const auto* catalog=bus.maze_event_catalog()) {
            require(catalog==expected && bus.interrupt_context(),"Native maze borrowed the wrong catalog");++observations;
            require(bus.maze_world() && bus.maze_transitions(),"Native maze did not bind geometry/transitions");
            NativeMemoryBus copy(bus);require(!copy.maze_event_catalog() && !copy.maze_world() && !copy.maze_transitions(),"Copied memory inherited maze data lease");
            if(fail)throw std::runtime_error("Injected maze catalog exception");
        }
        display.write_io(bus,write);
    }
    std::optional<std::uint8_t> peek_ppu_memory(const NativeMemoryBus& bus,std::uint16_t at) const override {return display.peek_ppu_memory(bus,at);}
    void wait_for_vblank(NativeMemoryBus& bus) override {display.wait_for_vblank(bus);}
    void wait_for_sprite_zero_hit(NativeMemoryBus& bus) override {display.wait_for_sprite_zero_hit(bus);}
    void elapse_cpu_cycles(NativeMemoryBus& bus,std::uint16_t amount) override {display.elapse_cpu_cycles(bus,amount);}
    void present_background_band(NativeMemoryBus& bus,BackgroundBand band) override {display.present_background_band(bus,band);}
};
void lease(const std::shared_ptr<const NativeCartridgeImage>& image) {
    const auto captures=test::captured_checkpoints(GOLGO_NATIVE_CAPTURE_FIXTURE_PATH,image);const FrameCheckpoint* maze=nullptr;
    for(const auto& capture:captures)if(capture.checkpoint.session.scene.opening.prg_bank_shadow==4)maze=&capture.checkpoint;
    require(maze,"Missing maze lease fixture");auto devices=std::make_unique<LeaseDevices>();devices->expected=&image->maze_events();
    NativeMemoryBus bus(image,*devices);NativeSession session;require(bus.restore(maze->memory) && devices->display.restore(maze->devices),"Cannot adopt maze lease fixture");
    session.restore(maze->session);require(!bus.maze_event_catalog(),"Maze catalog exposed outside update");FrameInputSource input(bus,0);
    require(session.advance_interrupt(bus,&input).status==NativeStepStatus::Advanced && !devices->observations,"Checked path lost its live-source semantics");
    require(session.advance_owned_interrupt(bus,&input).status==NativeStepStatus::Advanced && devices->observations && !bus.maze_event_catalog(),"Owned update did not bind/release maze catalog");
    devices->fail=true;bool threw=false;
    try {session.advance_owned_interrupt(bus,&input);}catch(const std::runtime_error& error){threw=std::string(error.what())=="Injected maze catalog exception";}
    require(threw && session.execution().faulted && !bus.maze_event_catalog() && !bus.maze_transitions(),"Exception leaked catalog lease or left session playable");
    const auto before=devices->observations;require(session.advance_owned_interrupt(bus,&input).status==NativeStepStatus::Unsupported &&
        devices->observations==before && !bus.maze_event_catalog(),"Faulted maze retried with a catalog lease");
    std::cout<<"Catalog lease: checked/live boundary, native ownership, copy isolation, successful release and exception/fault cleanup passed\n";
}
#endif
}
int main(int argc,char** argv) {try {
    require(argc==2,"Expected assets directory");const std::string assets=argv[1];
    auto image=std::make_shared<const NativeCartridgeImage>(read(assets+"/prg.bin"),read(assets+"/chr.bin"));
    inventory(image->program_data());effects(image);malformed(image->program_data());
#ifdef GOLGO_NATIVE_CAPTURE_FIXTURE_PATH
    lease(image);
#endif
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
