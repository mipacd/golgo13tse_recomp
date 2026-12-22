#include "frame_runtime.hpp"
#include <fstream>
#include <iostream>
#include <stdexcept>

using namespace golgo13::decomp;
using namespace golgo13::native;
namespace {
void require(bool value,const char* message){if(!value)throw std::runtime_error(message);}
std::vector<std::uint8_t> load(const std::string& path){std::ifstream file(path,std::ios::binary);require(bool(file),"Missing context assets");return {std::istreambuf_iterator<char>(file),std::istreambuf_iterator<char>()};}
struct Devices final : NativeBusDevices {
    FrameDevices display;NativeSession* owner=nullptr;
    bool watch=false,observed=false,fail=false;std::uint8_t expected=0;
    unsigned writes=0;
    std::uint8_t read_io(NativeMemoryBus& bus,std::uint16_t at,std::uint8_t open) override{return display.read_io(bus,at,open);}
    void write_io(NativeMemoryBus& bus,NativeIoWrite write) override {
        ++writes;
        if(watch && !observed) {
            observed=true;
            require(bus.cpu_x()==expected && bus.interrupt_context() && bus.interrupt_context()->cpu_x==expected &&
                bus.execution_contract()==ExecutionContract::ExclusiveUpdate,"Incoming context/ownership was not bound directly");
            NativeMemoryBus copy(bus);
            require(!copy.cpu_x() && !copy.interrupt_context() && copy.execution_contract()==ExecutionContract::AtomicAdmission && copy.state().cpu_ram==bus.state().cpu_ram &&
                copy.state().open_bus==bus.state().open_bus,"Data copy inherited lease or changed memory");
            const auto rules=bus.gameplay_rules(),copied_rules=copy.gameplay_rules();
            require(rules.health==copied_rules.health && rules.ammunition==copied_rules.ammunition &&
                rules.disable_passive_health_loss==copied_rules.disable_passive_health_loss && rules.challenge==copied_rules.challenge &&
                rules.difficulty==copied_rules.difficulty && copy.gameplay_events()==bus.gameplay_events(),"Data copy lost rules/events");
            auto state=owner->snapshot();state.execution.faulted=false;
            state.execution.cpu_x=static_cast<std::uint8_t>(expected+1);
            NativeSession other;other.restore(state);
            require(other.advance_owned_interrupt(bus).status==NativeStepStatus::Unsupported && other.execution().faulted &&
                bus.cpu_x()==expected,"Another session replaced the active context");
            require(owner->advance_owned_interrupt(bus).status==NativeStepStatus::Unsupported && bus.cpu_x()==expected,
                "Reentry cleared the outer context");
            if(fail)throw std::runtime_error("Injected context device failure");
        }
        display.write_io(bus,write);
    }
    std::optional<std::uint8_t> peek_ppu_memory(const NativeMemoryBus& bus,std::uint16_t at) const override{return display.peek_ppu_memory(bus,at);}
    void wait_for_vblank(NativeMemoryBus& bus) override{display.wait_for_vblank(bus);}
    void wait_for_sprite_zero_hit(NativeMemoryBus& bus) override{display.wait_for_sprite_zero_hit(bus);}
    void elapse_cpu_cycles(NativeMemoryBus& bus,std::uint16_t value) override{display.elapse_cpu_cycles(bus,value);}
    void present_background_band(NativeMemoryBus& bus,BackgroundBand value) override{display.present_background_band(bus,value);}
};
struct DynamicBus final : BootBus {
    NativeMemoryBus& bus;mutable unsigned queries=0;
    explicit DynamicBus(NativeMemoryBus& value):bus(value){}
    std::uint8_t read(std::uint16_t at) override{return bus.read(at);}
    void write(std::uint16_t at,std::uint8_t value) override{bus.write(at,value);}
    void wait_for_vblank() override{bus.wait_for_vblank();}
    void wait_for_sprite_zero_hit() override{bus.wait_for_sprite_zero_hit();}
    void elapse_cpu_cycles(std::uint16_t value) override{bus.elapse_cpu_cycles(value);}
    void present_background_band(BackgroundBand value) override{bus.present_background_band(value);}
    void set_interrupts_enabled(bool value) override{bus.set_interrupts_enabled(value);}
    void set_stack_pointer(std::uint8_t value) override{bus.set_stack_pointer(value);}
    std::optional<std::uint8_t> cpu_x() const override{return static_cast<std::uint8_t>(++queries);}
    std::optional<std::uint8_t> peek_ppu_memory(std::uint16_t at) const override{return bus.peek_ppu_memory(at);}
    std::optional<std::uint8_t> read_prg_bank(std::uint8_t bank,std::uint16_t at) const override{return bus.read_prg_bank(bank,at);}
};
void checks(const std::string& assets) {
    auto image=std::make_shared<const NativeCartridgeImage>(load(assets+"/prg.bin"),load(assets+"/chr.bin"));
    for(unsigned x=0;x<256;++x) {
        Devices devices;NativeMemoryBus bus(image,devices);NativeSession session;devices.owner=&session;
        require(session.advance_owned_interrupt(bus).status==NativeStepStatus::NotStarted && !bus.interrupt_context(),"Unstarted session bound context");
        session.power_on(bus);auto state=session.snapshot();state.execution.cpu_x=x;session.restore(state);
        require(bus.configure_gameplay_rules({CounterProtection::NeverZero,CounterProtection::Infinite,true,false,Difficulty::Hard}),"Invalid test rules");
        bus.gameplay_event(GameplayEvent::Damage);
        devices.expected=x;devices.watch=true;devices.fail=true;
        bool threw=false;
        try {session.advance_owned_interrupt(bus);}catch(const std::runtime_error& error){
            require(std::string(error.what())=="Injected context device failure",error.what());threw=true;
        }
        require(threw && devices.observed && session.execution().faulted && !bus.cpu_x() && !bus.interrupt_context() &&
            bus.execution_contract()==ExecutionContract::AtomicAdmission,"Exception leaked context/ownership or left session playable");
        const auto writes=devices.writes;
        require(session.advance_owned_interrupt(bus).status==NativeStepStatus::Unsupported && devices.writes==writes && !bus.interrupt_context(),"Faulted retry bound context or performed I/O");
    }
    Devices devices;NativeMemoryBus bus(image,devices);NativeSession session;devices.owner=&session;session.power_on(bus);
    devices.watch=true;devices.expected=session.execution().cpu_x;
    FrameInputSource input(bus,0);
    require(session.advance_owned_interrupt(bus,&input).status==NativeStepStatus::Advanced && devices.observed &&
        !session.execution().faulted && !bus.cpu_x() && !bus.interrupt_context() &&
        bus.execution_contract()==ExecutionContract::AtomicAdmission,"Successful interrupt leaked context/ownership");
    auto memory=bus.snapshot();memory.cpu_ram[0xFB]=7;require(bus.restore(memory),"Invalid test memory");
    require(session.advance_owned_interrupt(bus).status==NativeStepStatus::Unsupported && !bus.interrupt_context(),"Rejected entry leaked context");
    devices.watch=false;session.power_on(bus);DynamicBus dynamic(bus);FrameInputSource generic_input(bus,0);
    require(!dynamic.interrupt_context() && session.advance_owned_interrupt(dynamic,&generic_input).status==NativeStepStatus::Advanced &&
        dynamic.queries==0 && !bus.interrupt_context(),"Generic path trusted a dynamic register instead of caller context");
}
}
int main(int argc,char** argv){try{require(argc==2,"Expected assets");checks(argv[1]);std::cout<<"Native immutable contexts: all X values, copies, overlap, reentry and cleanup passed\n";}
catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
