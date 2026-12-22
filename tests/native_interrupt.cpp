#include "native_interrupt.hpp"
#include "native_fixed_routines.hpp"
#include "native_session.hpp"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

using namespace golgo13::decomp;
#include "native_startup_fixture.hpp"

namespace {
NativeInterruptController controller;
std::uint64_t dispatches=0,routine_calls=0,routine_transfers=0,idle_instructions=0,returns=0,rejections=0;
std::uint64_t oam_dmc_overlaps=0,controller_dma_conflicts=0;

void seed_cpu(const NativeCpuState& c) {
    auto& r=reference::cpu_core::cpu; r={};
    r.pc=c.pc; r.a=c.accumulator; r.x=c.x; r.y=c.y; r.s=c.stack_pointer;
    r.c=c.flags.carry; r.z=c.flags.zero; r.i=c.flags.interrupt_disable;
    r.d=c.flags.decimal; r.v=c.flags.overflow; r.n=c.flags.negative;
    r.do_reset=c.reset_pending; r.do_nmi=c.nmi_pending; r.do_irq=c.irq_pending;
    r.nmi_edge=native->ppu().clock().pending_nmi; r.nmi_input=native->ppu().clock().sampled_nmi;
}
void seed_machine(const NativeMachineSnapshot& s) {
    check(native->restore(s),"timed routine machine seed");
    std::copy(s.memory.cpu_ram.begin(),s.memory.cpu_ram.end(),reference::hw.ram);
    std::copy(s.memory.cartridge_ram.begin(),s.memory.cartridge_ram.end(),reference::hw_cart.wram);
    auto& m=reference::hw_cart.m;
    m.ctrl=s.memory.mapper.control; m.prg=s.memory.mapper.program;
    m.chr0=s.memory.mapper.chr_zero; m.chr1=s.memory.mapper.chr_one;
    const auto shift=s.memory.mapper.serial_shift;
    unsigned sentinel=16; m.shift_count=0;
    while((shift&(sentinel-1))!=0) { sentinel>>=1; ++m.shift_count; }
    m.shift=shift^sentinel; m.last_write_cycle=s.machine.mapper_write_cycle;
    reference::mmc1_apply(); seed_reference(native->ppu(),native->memory());
    // Generated independent mapping of every APU state field.
    const auto& apu_state=s.apu;
    { const auto& s=apu_state;
#include "machine_apu_seed.inc"
    }
    reference::hw.data_bus=s.machine.data_bus; reference::hw.internal_bus=s.machine.internal_bus;
    reference::hw.data_driven=s.machine.data_driven; reference::hw.cpu_addr=s.machine.cpu_address;
    reference::hw.cycles=s.machine.cpu_cycles; reference::apu_cycles=s.machine.apu_cycles;
    reference::hw.irq_line=s.machine.sampled_irq; reference::hw_dma_stalls=s.machine.dma_stalls;
    native->set_bus_observer(&observer);
}
void begin_trace() { observer.events.clear(); expected_events.clear(); }
void finish_reference(const NativeCpuState& c,bool full=false,unsigned limit=20000) {
    unsigned count=0;
    do { reference::cpu_core::cpu_interp_step(); check(++count<limit,"reference routine failed to return"); }
    while(reference::cpu_core::cpu.pc!=c.pc);
    reference::pending_nmi=reference::cpu_core::cpu.nmi_edge!=0;
    verify_trace(); trace_events+=observer.events.size(); ++blocks;
    compare_cpu_state(c); compare_machine(*native,full);
}
void snapshot_controller() {
    const auto saved=controller.snapshot(); resume(); native->set_bus_observer(&observer);
    NativeInterruptController restored; check(restored.restore(saved),"interrupt checkpoint rejected");
    controller=restored; compare_cpu_state(controller.state().cpu);
}

NativeInterruptStep step() {
    begin_trace(); const auto phase=controller.state().phase;
    const auto result=controller.advance(*native);
    check(result!=NativeInterruptStep::Unsupported && result!=NativeInterruptStep::NotStarted,"native interrupt step refused");
    finish_reference(controller.state().cpu,phase!=controller.state().phase);
    if(result==NativeInterruptStep::EngineEntered) ++dispatches;
    if(result==NativeInterruptStep::IdleAdvanced) ++idle_instructions;
    return result;
}

void natural_interrupts() {
    for(unsigned alignment=0;alignment<4;++alignment) {
        reset_startup(alignment); complete_boot();
        check(controller.adopt_startup(*native,startup),"timed startup/idle handoff");
        unsigned count=0;
        while(controller.state().phase==NativeInterruptPhase::Idle) {
            step(); check(++count<5000,"first real NMI did not arrive");
            if(count%23==0) snapshot_controller();
        }
        check(controller.state().phase==NativeInterruptPhase::Dispatch,"first real NMI target");
        snapshot_controller(); check(step()==NativeInterruptStep::EngineEntered,"first opening entry failed");
        check(controller.state().cpu.pc==0x8010 && controller.state().prg_shadow==5,"first engine mapping");
        const auto cycles=native->state().cpu_cycles;
        check(controller.advance(*native)==NativeInterruptStep::EngineEntered && native->state().cpu_cycles==cycles,
            "engine boundary executed an untranslated body");
    }
}

void dispatch_matrix() {
    for(unsigned alignment=0;alignment<4;++alignment)
    for(unsigned shadow=0;shadow<256;++shadow)
    for(unsigned shift=1;shift<32;++shift) {
        reset_startup(alignment);
        auto s=std::make_unique<NativeMachineSnapshot>(native->snapshot());
        s->memory.mapper.control=0x1F; s->memory.mapper.program=5; s->memory.mapper.serial_shift=shift;
        s->memory.cpu_ram[0xFB]=shadow;
        seed_machine(*s);
        NativeInterruptState state; state.phase=NativeInterruptPhase::Dispatch;
        auto& c=state.cpu; c.reset_pending=false; c.pc=0xC081;
        c.accumulator=shadow^0xA5; c.x=shift*7; c.y=shadow*3; c.stack_pointer=shadow+shift;
        c.flags.interrupt_disable=true; c.flags.carry=(shadow&1)!=0; c.flags.decimal=(shift&1)!=0;
        c.flags.negative=(shadow&2)!=0; c.flags.overflow=(shadow&4)!=0; c.flags.zero=(shadow&8)!=0;
        check(controller.restore(state),"prologue seed rejected"); seed_cpu(c);
        check(step()==NativeInterruptStep::EngineEntered,"prologue matrix did not enter engine");
        check(controller.state().cpu.pc==(shadow==0 ? 0xC0E3 : 0x8010) &&
            controller.state().prg_shadow==shadow && controller.state().cpu.accumulator==shadow,"full shadow routing");
        if(shadow%64==0 && shift==1) snapshot_controller();
    }
}

void idle_entries_and_returns() {
    constexpr std::uint16_t pcs[]={0xC078,0xC079,0xC07A,0xC07C,0xC07E};
    for(unsigned alignment=0;alignment<4;++alignment) for(auto pc:pcs) for(unsigned interrupt=0;interrupt<3;++interrupt) {
        reset_startup(alignment);
        auto s=std::make_unique<NativeMachineSnapshot>(native->snapshot());
        s->memory.mapper.program=5; s->memory.cpu_ram[0xFB]=5; seed_machine(*s);
        NativeCpuState c; c.reset_pending=interrupt==2; c.nmi_pending=interrupt==0; c.irq_pending=interrupt==1;
        c.pc=pc; c.stack_pointer=0; c.x=0x27; c.y=0xA9; c.accumulator=0x65;
        c.flags.carry=true; c.flags.negative=true; c.flags.overflow=true; c.flags.decimal=true;
        if(interrupt==0) {
            auto p=std::make_unique<NativeMachineSnapshot>(native->snapshot()); p->ppu.clock.pending_nmi=true;
            seed_machine(*p);
        }
        seed_cpu(c); check(controller.adopt_idle(*native,c),"idle register adoption");
        const auto result=step(); snapshot_controller();
        if(interrupt==2) { check(result==NativeInterruptStep::ResetEntered,"idle reset vector"); continue; }
        check(result==NativeInterruptStep::VectorEntered,"idle hardware interrupt entry");
        check(step()==NativeInterruptStep::EngineEntered,"idle interrupt dispatch");
        // Controlled RTI at the ROM's actual bank-five epilogue. This tests
        // return mechanics only; no handler body is claimed or skipped by
        // production code. A future timed engine supplies its real epilogue.
        auto returned=controller.state().cpu; returned.pc=0x804E;
        reference::cpu_core::cpu.pc=0x804E; begin_trace();
        NativeCpuCycles cpu(*native,returned); cpu.return_interrupt(); finish_reference(returned,true); ++returns;
        check(returned.pc==pc && returned.stack_pointer==0,"RTI stack wrap or return PC");
        check(controller.adopt_idle(*native,returned),"native engine return adoption");
        step(); snapshot_controller();
    }
    // An actual warm reset can continue through the existing startup manager.
    reset_startup(2); complete_boot();
    auto c=startup.state().cpu; c.reset_pending=true;
    check(controller.adopt_idle(*native,c),"warm reset idle adoption"); seed_cpu(c);
    check(step()==NativeInterruptStep::ResetEntered,"warm reset entry");
    NativeStartupState warm; warm.phase=NativeStartupPhase::PrepareHardware; warm.cpu=controller.state().cpu;
    check(startup.restore(warm),"warm reset startup adoption"); complete_boot();
}

NativeCpuState routine_context(NativeFixedRoutine routine,unsigned salt) {
    NativeCpuState c; c.reset_pending=false; c.flags.interrupt_disable=true;
    c.pc=NativeFixedBankRoutines::entry(routine); c.accumulator=salt; c.x=salt*17; c.y=salt*29;
    c.stack_pointer=static_cast<std::uint8_t>(salt); c.flags.carry=(salt&1)!=0;
    return c;
}
void prepare_return(NativeMachineSnapshot& s,const NativeCpuState& c) {
    s.memory.cpu_ram[0x100|static_cast<std::uint8_t>(c.stack_pointer+1)]=0x7D;
    s.memory.cpu_ram[0x100|static_cast<std::uint8_t>(c.stack_pointer+2)]=0xC0;
}
NativeRoutineResult run_routine(NativeFixedRoutine routine,NativeCpuState& c,bool full=false) {
    seed_cpu(c); begin_trace(); NativeCpuCycles cycles(*native,c); NativeFixedBankRoutines fixed(cycles);
    const auto result=fixed.run(routine);
    check(result==NativeRoutineResult::Complete || result==NativeRoutineResult::ControlTransfer,"timed fixed routine refused");
    finish_reference(c,full);
    if(routine!=NativeFixedRoutine::PollControllers) check(c.pc==0xC07E,"fixed routine return PC");
    if(result==NativeRoutineResult::ControlTransfer) ++routine_transfers;
    ++routine_calls; return result;
}
void routine_matrix() {
    for(unsigned alignment=0;alignment<4;++alignment) {
        for(unsigned value=0;value<256;++value) for(unsigned r=0;r<6;++r) {
            reset_startup(alignment); const auto routine=static_cast<NativeFixedRoutine>(r);
            auto c=routine_context(routine,value);
            auto s=std::make_unique<NativeMachineSnapshot>(native->snapshot());
            s->memory.mapper.program=5; s->memory.mapper.control=0x1F;
            for(unsigned i=0;i<4;++i) s->memory.cpu_ram[0xF8+i]=value;
            // All control bytes: modes 0/1 retain upper bank seven with
            // PRG six; mode 2 retains it with PRG seven. Other helpers use
            // the ordinary fixed-last mode. Preflight must derive this.
            if(r==0) s->memory.mapper.program=(value&0x0C)==8 ? 7 : 6;
            prepare_return(*s,c); seed_machine(*s); run_routine(routine,c);
        }
        for(unsigned value=0;value<256;++value) {
            reset_startup(alignment); auto c=routine_context(NativeFixedRoutine::RestoreScroll,value);
            auto s=std::make_unique<NativeMachineSnapshot>(native->snapshot());
            s->memory.cpu_ram[0xFD]=value; s->memory.cpu_ram[0xFC]=value^0xE7;
            s->memory.cpu_ram[0xFF]=(value&0x7F); prepare_return(*s,c); seed_machine(*s);
            run_routine(NativeFixedRoutine::RestoreScroll,c,true);
        }
        for(unsigned value=0;value<64;++value) {
            reset_startup(alignment); auto c=routine_context(NativeFixedRoutine::UploadPalette,value);
            auto s=std::make_unique<NativeMachineSnapshot>(native->snapshot());
            for(unsigned i=0;i<32;++i) s->memory.cpu_ram[0x140+i]=(value+i*13)&63;
            s->memory.cpu_ram[0xFF]=static_cast<std::uint8_t>(value&0x7F);
            prepare_return(*s,c); seed_machine(*s); run_routine(NativeFixedRoutine::UploadPalette,c,true);
        }
        for(unsigned value=0;value<256;++value) {
            reset_startup(alignment); auto c=routine_context(NativeFixedRoutine::PollControllers,value);
            auto s=std::make_unique<NativeMachineSnapshot>(native->snapshot());
            s->memory.cpu_ram[0x10B]=value^0x69; s->memory.cpu_ram[0x10C]=value^0xAB;
            prepare_return(*s,c); seed_machine(*s);
            const auto one=static_cast<std::uint8_t>(value),two=static_cast<std::uint8_t>(value^0x96);
            native->set_held_buttons(one,two);
            auto reverse=[](unsigned v) { unsigned r=0; for(unsigned i=0;i<8;++i) { r=(r<<1)|(v&1); v>>=1; } return r; };
            reference::apu.buttons[0]=reverse(one); reference::apu.buttons[1]=reverse(two);
            const auto result=run_routine(NativeFixedRoutine::PollControllers,c);
            if(result==NativeRoutineResult::Complete) check(native->memory().state().cpu_ram[0x10B]==one && native->memory().state().cpu_ram[0x10C]==two,
                "timed controller logical layout");
        }
        for(unsigned overlap=0;overlap<32;++overlap) {
            reset_startup(alignment); auto c=routine_context(NativeFixedRoutine::TransferSprites,overlap);
            auto s=std::make_unique<NativeMachineSnapshot>(native->snapshot());
            for(unsigned i=0;i<256;++i) s->memory.cpu_ram[0x200+i]=static_cast<std::uint8_t>(i*73+overlap);
            if(overlap&1) {
                auto& d=s->apu.dmc; d.enabled=d.playing=true;
                d.address=static_cast<std::uint16_t>(0xFFE0+overlap); d.bytes_remaining=64;
                d.rate=54; d.timer=2; d.bits=1; d.have_buffer=true; d.buffer=0x55;
                d.silent=d.output_silent=false;
            }
            prepare_return(*s,c); seed_machine(*s); run_routine(NativeFixedRoutine::TransferSprites,c,true);
            std::size_t first=observer.events.size(),last=0;
            for(std::size_t i=0;i<observer.events.size();++i) if(observer.events[i].type=='W' && observer.events[i].address==0x2004) {
                first=std::min(first,i); last=i;
            }
            bool overlap_seen=false;
            for(std::size_t i=first;i<last;++i) {
                const auto& e=observer.events[i];
                if(e.type=='R' && (e.address>=0xFFE0 || (e.address>=0x8000 && e.address<0x8040))) overlap_seen=true;
            }
            if(overlap_seen) ++oam_dmc_overlaps;
        }
        for(unsigned timer=0;timer<64;++timer) {
            reset_startup(alignment); auto c=routine_context(NativeFixedRoutine::PollControllers,0xFC);
            auto s=std::make_unique<NativeMachineSnapshot>(native->snapshot());
            auto& d=s->apu.dmc; d.enabled=d.playing=true; d.address=0xFFF0; d.bytes_remaining=16;
            d.rate=54; d.timer=2*(timer+1); d.bits=1; d.have_buffer=true; d.buffer=0x69;
            d.silent=d.output_silent=false;
            prepare_return(*s,c); seed_machine(*s);
            native->set_held_buttons(0x96,0x35); reference::apu.buttons[0]=0x69; reference::apu.buttons[1]=0xAC;
            run_routine(NativeFixedRoutine::PollControllers,c);
            const auto reads=std::count_if(observer.events.begin(),observer.events.end(),[](const Event& e) {
                return e.type=='R' && (e.address==0x4016 || e.address==0x4017);
            });
            if(reads>16) ++controller_dma_conflicts;
        }
    }
    if(oam_dmc_overlaps!=64 || controller_dma_conflicts==0)
        std::cerr<<"DMA scenario counts: OAM/DMC "<<oam_dmc_overlaps<<", controller conflicts "<<controller_dma_conflicts<<'\n';
    check(oam_dmc_overlaps==64 && controller_dma_conflicts>0,"timed DMA overlap scenarios did not occur");
}

void reject_cases() {
    reset_startup(0);
    NativeInterruptController unused; check(unused.advance(*native)==NativeInterruptStep::NotStarted,"uninitialized idle advanced");
    for(unsigned bad=0;bad<5;++bad) {
        NativeInterruptState s; s.phase=NativeInterruptPhase::Idle; s.cpu.pc=0xC07E;
        if(bad==0) s.phase=static_cast<NativeInterruptPhase>(255);
        if(bad==1) s.idle_step=static_cast<NativeIdleStep>(255);
        if(bad==2) s.entry=static_cast<NativeEngineEntry>(255);
        if(bad==3) s.cpu.pc=0x8000;
        if(bad==4) { s.phase=NativeInterruptPhase::EngineEntry; s.cpu.pc=0x8010; s.entry=NativeEngineEntry::FixedRoom; }
        check(!unused.restore(s),"malformed interrupt state admitted"); ++rejections;
    }
    auto c=routine_context(NativeFixedRoutine::MapperControl,0);
    auto s=std::make_unique<NativeMachineSnapshot>(native->snapshot());
    s->memory.cpu_ram[0xF8]=0; prepare_return(*s,c); seed_machine(*s); seed_cpu(c); begin_trace();
    NativeCpuCycles cycles(*native,c); NativeFixedBankRoutines fixed(cycles);
    check(fixed.run(NativeFixedRoutine::MapperControl)==NativeRoutineResult::Unsupported,"self-remapping helper admitted");
    check(observer.events.empty() && native->state().cpu_cycles==0 && c.pc==0xC554,"rejected helper caused bus effects"); ++rejections;
    compare_cpu_state(c); compare_machine(*native,true);
    const auto original=image;
    for(const unsigned address:{0xC081,0xC596,0xC196,0xC2D9}) {
        auto prg=reference::hw_cart.prg; prg[7*16384+(address&0x3FFF)]^=1;
        image=std::make_shared<const NativeCartridgeImage>(prg,reference::hw_cart.chr);
        reset_startup(0); begin_trace();
        if(address==0xC081 || address==0xC596) {
            NativeCpuState idle; idle.reset_pending=false; idle.pc=0xC07E;
            check(!unused.adopt_idle(*native,idle),"changed interrupt code admitted");
        } else {
            const auto routine=address==0xC196 ? NativeFixedRoutine::RestoreScroll : NativeFixedRoutine::PollControllers;
            auto context=routine_context(routine,0xFC); NativeCpuCycles bus(*native,context); NativeFixedBankRoutines helper(bus);
            check(helper.run(routine)==NativeRoutineResult::Unsupported,"changed helper code admitted");
        }
        check(observer.events.empty() && native->state().cpu_cycles==0,"rejected signature advanced hardware"); ++rejections;
        compare_machine(*native,true);
    }
    image=original;
}
}

int main(int argc,char** argv) {
    try {
        check(argc==2,"expected ROM path"); const auto rom=bytes(argv[1]);
        check(rom.size()==262160 && rom[4]==8 && rom[5]==16 && !(rom[6]&4),"unexpected ROM");
        reference::hw_cart.prg.assign(rom.begin()+16,rom.begin()+16+131072);
        reference::hw_cart.chr.assign(rom.begin()+16+131072,rom.end());
        image=std::make_shared<const NativeCartridgeImage>(reference::hw_cart.prg,reference::hw_cart.chr);
        natural_interrupts(); dispatch_matrix(); idle_entries_and_returns(); routine_matrix(); reject_cases();
        std::cout<<dispatches<<" timed engine entries; "<<idle_instructions<<" idle instructions; "<<returns
            <<" controlled RTIs; "<<routine_calls<<" timed fixed routines ("<<routine_transfers<<" dynamic return boundaries); "<<trace_events<<" ordered bus events; "
            <<snapshots<<" paired snapshots; "<<rejections<<" rejections; "<<boots<<" cold/warm startup boundaries; "
            <<oam_dmc_overlaps<<" concurrent OAM/DMC cases; "<<controller_dma_conflicts<<" controller DMA conflict cases\n";
    } catch(const std::exception& e) { std::cerr<<e.what()<<'\n'; return 1; }
}
