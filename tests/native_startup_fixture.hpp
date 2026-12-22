#pragma once

// Original CPU/device and trace fixtures shared by timed execution tests.
namespace {
void check(bool ok,const char* label) { if(!ok) throw std::runtime_error(label); }
#include "native_machine_reference.hpp"
namespace reference::cpu_core {
static bool hw_irq_line() { return hw.irq_line!=0; }
static void cyc_trace_instruction(std::uint16_t,std::uint8_t,std::uint8_t,std::uint8_t,std::uint8_t,std::uint8_t) {}
#include "startup_cpu_reference.hpp"
}
#include "native_machine_checks.hpp"

struct Event {
    char type;
    std::uint16_t address=0;
    std::uint8_t value=0,internal=0,tick=0,kind=0;
    std::uint64_t cycle=0;
    bool done=false;
    bool operator==(const Event& other) const {
        return type==other.type && address==other.address && value==other.value && internal==other.internal &&
            tick==other.tick && kind==other.kind && cycle==other.cycle && done==other.done;
    }
};
std::vector<Event> expected_events;
struct Observer final : NativeBusObserver {
    std::vector<Event> events;
    void bus_access(std::uint16_t a,std::uint8_t v,bool w) override { events.push_back({w?'W':'R',a,v}); }
    void cycle_end(const NativeMachineState& m,std::uint8_t tick,bool done) override {
        events.push_back({'C',m.cpu_address,m.data_bus,m.internal_bus,tick,static_cast<std::uint8_t>(m.kind),m.cpu_cycles,done});
    }
} observer;
void record_access(std::uint16_t a,std::uint8_t v,bool w) { expected_events.push_back({w?'W':'R',a,v}); }
void record_cycle(bool done,std::uint8_t value) {
    const auto& h=reference::hw;
    expected_events.push_back({'C',h.cpu_addr,value,h.internal_bus,static_cast<std::uint8_t>(h.tick),
        static_cast<std::uint8_t>(reference::observed_cycle_kind),h.cycles,done});
}

NativeStartup startup;
std::uint64_t blocks=0,trace_events=0,boots=0,interrupts=0;
void compare_cpu_state(const NativeCpuState& c) {
    const auto& r=reference::cpu_core::cpu;
    auto eq=[&](auto a,auto b,const char* label) {
        if(a!=b) { std::cerr<<"CPU pc native "<<std::hex<<c.pc<<" original "<<r.pc<<std::dec
            <<" "<<label<<" "<<+a<<" vs "<<+b<<'\n';
            throw std::runtime_error(label); }
    };
#define E(a,b) eq(a,b,#a)
    E(c.pc,r.pc); E(c.accumulator,r.a); E(c.x,r.x); E(c.y,r.y); E(c.stack_pointer,r.s);
    E(c.flags.carry,r.c); E(c.flags.zero,r.z); E(c.flags.negative,r.n); E(c.flags.overflow,r.v);
    E(c.flags.interrupt_disable,r.i); E(c.flags.decimal,r.d);
    E(c.reset_pending,r.do_reset); E(c.nmi_pending,r.do_nmi); E(c.irq_pending,r.do_irq);
    E(native->ppu().clock().pending_nmi,r.nmi_edge!=0);
    E(native->ppu().clock().sampled_nmi,r.nmi_input!=0);
#undef E
}
void compare_cpu() { compare_cpu_state(startup.state().cpu); }

void reset_startup(unsigned alignment,unsigned pattern=0) {
    reset(alignment); startup={};
    reference::cpu_core::cpu_power_on();
    reference::nmi_observer=reference::cpu_core::cpu_nmi_input;
    reference::access_observer=record_access; reference::cycle_observer=record_cycle;
    reference::cyc_trace_enabled=true; expected_events.clear(); observer.events.clear();
    native->set_bus_observer(&observer);
    if(pattern) {
        auto s=std::make_unique<NativeMachineSnapshot>(native->snapshot());
        for(unsigned i=0;i<2048;++i) s->memory.cpu_ram[i]=pattern==1 ? 0 : pattern==2 ? 0xFF : static_cast<std::uint8_t>(i*73+0x31);
        check(native->restore(*s),"dirty startup RAM seed");
        std::copy(s->memory.cpu_ram.begin(),s->memory.cpu_ram.end(),reference::hw.ram);
    }
    compare_cpu(); compare_machine(*native,true);
}

void verify_trace() {
    if(observer.events!=expected_events) {
        const auto n=std::min(observer.events.size(),expected_events.size());
        std::size_t i=0; while(i<n && observer.events[i]==expected_events[i]) ++i;
        std::cerr<<"trace mismatch at event "<<i<<" sizes "<<observer.events.size()<<'/'<<expected_events.size()<<'\n';
        if(i<n) {
            const auto& a=observer.events[i]; const auto& b=expected_events[i];
            std::cerr<<a.type<<'/'<<b.type<<" addr "<<std::hex<<a.address<<'/'<<b.address<<std::dec
                <<" value "<<+a.value<<'/'<<+b.value<<" bus "<<+a.internal<<'/'<<+b.internal
                <<" tick "<<+a.tick<<'/'<<+b.tick<<" cycle "<<a.cycle<<'/'<<b.cycle
                <<" kind "<<+a.kind<<'/'<<+b.kind<<" done "<<a.done<<'/'<<b.done<<'\n';
        }
        throw std::runtime_error("ordered physical bus/cycle trace");
    }
}

NativeStartupResult advance() {
    const auto previous=startup.state().phase;
    observer.events.clear(); expected_events.clear();
    const auto result=startup.advance(*native);
    check(result!=NativeStartupResult::Unsupported,"original startup unexpectedly unsupported");
    if(previous==NativeStartupPhase::PowerOn) reference::cpu_core::cpu_power_on_sequence();
    else {
        unsigned count=0;
        do {
            reference::cpu_core::cpu_interp_step();
            check(++count<1000,"reference startup block did not reach native boundary");
        } while(reference::cpu_core::cpu.pc!=startup.state().cpu.pc);
    }
    reference::pending_nmi=reference::cpu_core::cpu.nmi_edge!=0;
    verify_trace();
    trace_events+=observer.events.size(); ++blocks;
    compare_cpu(); compare_machine(*native,previous!=startup.state().phase);
    if(previous!=startup.state().phase || blocks%503==0) {
        const auto saved=startup.snapshot(); resume(); native->set_bus_observer(&observer);
        NativeStartup restored; check(restored.restore(saved),"startup snapshot rejected");
        startup=restored; compare_cpu();
    }
    return result;
}

void run_to(NativeStartupPhase phase) {
    unsigned count=0;
    while(startup.state().phase!=phase) { advance(); check(++count<30000,"startup did not finish"); }
}
void complete_boot() {
    run_to(NativeStartupPhase::Ready); ++boots;
    const auto& c=startup.state().cpu;
    check(c.pc==0xC07E && c.x==8 && c.y==0 && c.accumulator==1 && c.stack_pointer==0xFF,"cold boot final CPU state");
    check(native->memory().state().cpu_ram[0x2F]==1 && native->memory().state().mapper.program==5,"cold boot idle/mapping state");
    const auto count=native->state().cpu_cycles;
    check(startup.advance(*native)==NativeStartupResult::Ready && native->state().cpu_cycles==count,"ready boundary advanced hardware");
    NativeSession session;
    const auto events=observer.events.size();
    check(session.adopt_startup(*native,startup),"completed timed startup was not adopted");
    check(session.execution().initialized && session.execution().cpu_x==c.x &&
        session.execution().completed_interrupts==0,"timed startup CPU context not retained");
    check(static_cast<unsigned>(session.scene().phase())==0x30 &&
        session.scene().opening().state().prg_bank_shadow==5 &&
        session.scene().sprites().state().weapon_mode==1 &&
        session.scene().sprites().state().ammo_low==0 && session.scene().sprites().state().ammo_high==0,
        "timed startup scene import");
    check(native->state().cpu_cycles==count && observer.events.size()==events,"scene import performed physical bus cycles");
    compare_machine(*native,true); compare_cpu();
}
void inject_nmi() {
    auto s=std::make_unique<NativeMachineSnapshot>(native->snapshot()); s->ppu.clock.pending_nmi=true;
    check(native->restore(*s),"pending NMI seed"); reference::pending_nmi=true; reference::cpu_core::cpu.nmi_edge=1;
}
void interrupts_and_rejections() {
    for(unsigned alignment=0;alignment<4;++alignment) {
        reset_startup(alignment); inject_nmi();
        check(advance()==NativeStartupResult::Interrupt,"NMI did not take over reset vector"); ++interrupts;
        reset_startup(alignment); run_to(NativeStartupPhase::ConfigureVideo);
        auto a=native->apu().snapshot(); a.frame.irq=true; a.frame.irq_output=true; a.frame.irq_inhibit=false;
        seed_apu(a);
        check(advance()==NativeStartupResult::Interrupt,"CLI-latency IRQ not admitted"); ++interrupts;
        check(startup.state().cpu.pc==0xC081 && startup.state().cpu.flags.interrupt_disable,"IRQ vector boundary");
        NativeSession session;
        check(!session.adopt_startup(*native,startup) && !session.execution().initialized,"interrupted startup adopted as complete");
        reset_startup(alignment); run_to(NativeStartupPhase::WaitFirstVblank); inject_nmi();
        check(advance()==NativeStartupResult::Interrupt,"pending NMI did not interrupt poll loop"); ++interrupts;
        reset_startup(alignment); run_to(NativeStartupPhase::ConfigureVideo); inject_nmi();
        auto s=startup.snapshot(); s.cpu.irq_pending=true; check(startup.restore(s),"pending IRQ seed");
        reference::cpu_core::cpu.do_irq=1;
        check(advance()==NativeStartupResult::Interrupt,"NMI did not take over IRQ vector"); ++interrupts;
    }
    for(unsigned bad=0;bad<3;++bad) {
        const auto old=startup.snapshot(); auto s=old;
        if(bad==0) s.phase=static_cast<NativeStartupPhase>(255);
        if(bad==1) s.cpu.pc=0x8000;
        if(bad==2) s.cpu.reset_pending=true;
        check(!startup.restore(s),"invalid startup state accepted"); compare_cpu();
    }
    // Changed admission bytes must reject before CPU or device work.
    const auto original=image;
    for(const unsigned address:{0xC000,0xC1FD,0xC554,0xFFFA}) {
        auto prg=reference::hw_cart.prg; prg[7*16384+(address&0x3FFF)]^=1;
        image=std::make_shared<const NativeCartridgeImage>(prg,reference::hw_cart.chr); reset_startup(0);
        check(startup.advance(*native)==NativeStartupResult::Unsupported,"modified startup program admitted");
        check(native->state().cpu_cycles==0 && observer.events.empty(),"rejected startup changed hardware");
        compare_cpu(); compare_machine(*native,true);
    }
    image=original;
}

std::vector<std::uint8_t> bytes(const char* path) {
    std::ifstream in(path,std::ios::binary); check(static_cast<bool>(in),"cannot open ROM");
    return {std::istreambuf_iterator<char>(in),std::istreambuf_iterator<char>()};
}
} // namespace

