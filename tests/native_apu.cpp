#include "native_apu.hpp"
#include "native_apu_clock.hpp"
#include "native_memory_bus.hpp"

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
namespace {
void check(bool ok,const char* label) { if(!ok) throw std::runtime_error(label); }
struct Event {
    char kind; std::uint16_t address; std::uint8_t value;
    bool operator==(const Event& x) const { return kind==x.kind && address==x.address && value==x.value; }
};
namespace reference {
struct { bool on=true; float pulse_mix[31]{},tnd_mix[203]{}; } audio;
struct { bool cpu_reading=true; std::uint16_t cpu_addr=0; std::uint8_t internal_bus=0,irq_line=0; unsigned tick=0,align=0; std::uint64_t cycles=0; } hw;
struct { bool active=false; } hw_extra_timing;
struct { bool watch_cpu=false,clock_late=false; } hw_cart;
unsigned dot=0,line=0;
bool cartridge_irq=false,cyc_trace_enabled=false;
std::vector<Event> bus_log,clock_log;
std::array<std::uint8_t,65536> memory{};
std::array<std::uint8_t,256> oam{};
std::uint8_t oam_address=0;
void apu_cycle(); void apu_sample_irq(); std::uint8_t apu_read_status(); std::uint8_t apu_read_controller(int);
static bool hw_pal() { return false; }
static bool hw_cart_irq() { return cartridge_irq; }
static void cyc_trace_dma(bool) {}
static void hw_cart_cpu_clock() {}
static void hw_cart_cpu_clock_late() {}
static void sample_nmi() {}
static void ppu_dot() { if(++dot>340) { dot=0; if(++line>261) line=0; } }
static void ppu_half_dot() {}
static void record_irq_sample() { clock_log.push_back({'I',static_cast<std::uint16_t>(line*341+dot),0}); }
static void clock_cpu_devices() { clock_log.push_back({'C',static_cast<std::uint16_t>(line*341+dot),0}); apu_cycle(); ++hw.cycles; }
static std::uint8_t hw_bus_read(std::uint16_t address) {
    std::uint8_t value;
    if(address==0x4015) value=apu_read_status();
    else if(address==0x4016 || address==0x4017) value=static_cast<std::uint8_t>((hw.internal_bus&0xE0)|apu_read_controller(address&1));
    else value=memory[address];
    hw.internal_bus=value; bus_log.push_back({'R',address,value}); return value;
}
static void hw_bus_write(std::uint16_t address,std::uint8_t value) {
    check(address==0x2004,"unexpected reference DMA write"); oam[oam_address++]=value;
    hw.internal_bus=value; bus_log.push_back({'W',address,value});
}
#include "apu_reference.hpp"
} // namespace reference

struct DmaBus final : NativeDmaBus {
    NativeApu& apu;
    std::array<std::uint8_t,65536> memory{};
    std::array<std::uint8_t,256> oam{};
    std::uint8_t internal_bus=0,oam_address=0;
    std::uint16_t pending=0;
    std::vector<Event> log;
    explicit DmaBus(NativeApu& a):apu(a) {}
    std::uint8_t repeat_cpu_read() override { return read_memory(pending); }
    std::uint8_t read_memory(std::uint16_t address) override {
        std::uint8_t value;
        if(address==0x4015) value=apu.read_status(internal_bus);
        else if(address==0x4016 || address==0x4017) value=static_cast<std::uint8_t>((internal_bus&0xE0)|apu.read_controller_bit(address&1));
        else value=memory[address];
        internal_bus=value; log.push_back({'R',address,value}); return value;
    }
    void write_oam(std::uint8_t value) override {
        oam[oam_address++]=value; internal_bus=value; log.push_back({'W',0x2004,value});
    }
};

std::uint64_t comparisons=0,cycles=0,writes=0,transfers=0,snapshots=0,shared_ticks=0;
void compare(const NativeApu& apu) {
    const auto& s=apu.state();
#include "apu_reference_checks.inc"
    std::uint8_t expected[5]; reference::apu_channel_levels(expected);
    const auto actual=apu.channel_levels();
    check(std::equal(actual.begin(),actual.end(),expected),"channel output levels");
    check(apu.dac_level()==reference::dac_level(),"raw nonlinear DAC mix");
    check(apu.irq_asserted()==((reference::apu.frame_irq_out|reference::apu.dmc_irq)!=0),"APU IRQ output"); ++comparisons;
}
void seed(const NativeApu& apu) {
    const auto& s=apu.state();
#include "apu_reference_seed.inc"
}
void write(NativeApu& apu,NativeApuRegister reg,std::uint8_t value) {
    reference::apu_write(static_cast<std::uint16_t>(reg),value); apu.write_register(reg,value); compare(apu); ++writes;
}
void cycle(NativeApu& apu,DmaBus* bus=nullptr,bool reading=true) {
    reference::apu_cycle(); apu.clock_cpu_cycle(); compare(apu); ++cycles;
    reference::hw.cpu_reading=reading;
    check(apu.dma_wants_cycle(reading)==reference::dma_wants_cycle(),"DMA read-cycle admission");
    if(bus && apu.dma_wants_cycle(reading)) {
        reference::hw.cpu_addr=bus->pending; reference::hw.internal_bus=bus->internal_bus;
        reference::dma_cycle(); apu.dma_cycle(*bus);
        check(bus->log==reference::bus_log && bus->oam==reference::oam && bus->internal_bus==reference::hw.internal_bus,"DMA bus operations");
        compare(apu); ++transfers;
    }
    reference::dma_end_of_cycle(); apu.dma_end_of_cycle(); compare(apu);
    reference::apu_sample_irq(); const auto irq=apu.sample_irq(reference::cartridge_irq);
    check(irq==(reference::hw.irq_line!=0),"sampled IRQ"); compare(apu);
}

void reset(NativeApu& apu) {
    apu.power_on(); reference::apu_power_on(); reference::hw={}; reference::cartridge_irq=false;
    reference::bus_log.clear(); reference::clock_log.clear(); reference::oam.fill(0); reference::oam_address=0;
    compare(apu);
}

void sweeps(NativeApu& apu,const std::vector<std::uint8_t>& rom) {
    reset(apu);
    for(unsigned reg=0x4000;reg<=0x4017;++reg)
    for(unsigned value=0;value<256;++value)
    for(unsigned put=0;put<2;++put) {
        apu.power_on(); auto s=apu.snapshot(); s.frame.put_phase=put!=0;
        s.frame.counter=(value&1)!=0 ? 29826 : 37279; s.frame.irq=(value&2)!=0;
        s.dmc.timer=(value&4)!=0 ? 2 : 10; s.dmc.bits=1; s.dmc.level=value&127;
        for(unsigned i=0;i<4;++i) { s.lengths[i].count=value; s.lengths[i].enabled=true; s.lengths[i].halt=(value&8)!=0; }
        check(apu.restore(s),"register seed"); seed(apu);
        write(apu,static_cast<NativeApuRegister>(reg),static_cast<std::uint8_t>(value));
        for(unsigned i=0;i<16;++i) cycle(apu);
        if((value&31)==0) {
            NativeApu restored; check(restored.restore(apu.snapshot()),"APU snapshot rejected"); apu=restored; ++snapshots;
            cycle(apu);
        }
    }
    // Timed controllers: every logical button byte, both APU phases,
    // delayed reads and consecutive-read postponement.
    for(unsigned buttons=0;buttons<256;++buttons)
    for(unsigned put=0;put<2;++put) {
        reset(apu); auto s=apu.snapshot(); s.frame.put_phase=put!=0; check(apu.restore(s),"pad phase"); seed(apu);
        apu.set_held_buttons(buttons,buttons^0xA5);
        auto reverse=[](unsigned b) { unsigned out=0; for(unsigned i=0;i<8;++i) out|=((b>>i)&1)<<(7-i); return out; };
        reference::apu.buttons[0]=reverse(buttons); reference::apu.buttons[1]=reverse(buttons^0xA5);
        write(apu,NativeApuRegister::ControllerStrobe,1); for(unsigned i=0;i<4;++i) cycle(apu);
        write(apu,NativeApuRegister::ControllerStrobe,0);
        for(unsigned i=0;i<12;++i) for(unsigned port=0;port<2;++port) {
            const auto expected=reference::apu_read_controller(port); check(apu.read_controller_bit(port)==expected,"controller serial bit"); compare(apu);
            if((i&1)!=0) { check(apu.read_controller_bit(port)==reference::apu_read_controller(port),"consecutive controller read"); compare(apu); }
            cycle(apu); cycle(apu);
        }
    }
    // Complete OAM transfers, then simultaneous OAM/DMC arbitration and
    // halted-read side effects through controller/status addresses.
    for(unsigned page=0;page<256;++page)
    for(unsigned put=0;put<2;++put) {
        reset(apu); auto s=apu.snapshot(); s.frame.put_phase=put!=0; check(apu.restore(s),"DMA phase"); seed(apu);
        auto bus=std::make_unique<DmaBus>(apu);
        for(unsigned i=0;i<65536;++i) bus->memory[i]=static_cast<std::uint8_t>(i*37+(i>>8));
        for(unsigned i=0x8000;i<65536;++i)
            bus->memory[i]=rom[16+(i<0xC000 ? 0 : 7*16384)+(i&0x3FFF)];
        reference::memory=bus->memory;
        bus->pending=page%3==0 ? 0x4016 : page%3==1 ? 0x4015 : 0xC07E;
        write(apu,NativeApuRegister::OamDma,page);
        for(unsigned i=0;i<900 && apu.state().oam_dma.pending;++i) {
            if(i==4 && (page&1)!=0) {
                write(apu,NativeApuRegister::DmcControl,0x8F); write(apu,NativeApuRegister::DmcLength,0);
                write(apu,NativeApuRegister::Status,0x10);
            }
            cycle(apu,bus.get(),i%7!=0);
        }
        check(!apu.state().oam_dma.pending,"OAM DMA failed to finish");
    }
    // Multi-frame tone/frame/DMC evolution, including enable/abort/IRQ
    // edges and continued DMA service. No filters or resampling are run.
    reset(apu); auto bus=std::make_unique<DmaBus>(apu);
    for(unsigned i=0;i<65536;++i) bus->memory[i]=static_cast<std::uint8_t>(i*73+(i>>5)); reference::memory=bus->memory;
    bus->pending=0x4016;
    for(unsigned i=0;i<180000;++i) {
        if(i%97==0) write(apu,static_cast<NativeApuRegister>(0x4000+(i/97)%24),static_cast<std::uint8_t>(i*17));
        if(i%101==0) { reference::hw.internal_bus=static_cast<std::uint8_t>(i); check(apu.read_status(i)==reference::apu_read_status(),"status read"); compare(apu); }
        reference::cartridge_irq=(i%113)==0;
        cycle(apu,bus.get(),(i&7)!=0);
    }
    auto before=apu.snapshot();
    for(unsigned bad=0;bad<8;++bad) {
        auto s=before;
        if(bad==0) s.tones.pulses[0].step=8;
        if(bad==1) s.tones.pulses[1].envelope.decay=16;
        if(bad==2) s.dmc.bits=0;
        if(bad==3) s.dmc.level=128;
        if(bad==4) s.controllers.shift_delay[1]=3;
        if(bad==5) s.dmc.address=0x7FFF;
        if(bad==6) s.tones.noise_lfsr=0x8000;
        if(bad==7) s.dmc.rate=55;
        check(!apu.restore(s),"invalid APU snapshot accepted"); compare(apu);
    }
}

struct Devices final : NativeBusDevices {
    NativePpu& ppu; NativeApu& apu; NativeIoWrite last{};
    Devices(NativePpu& p,NativeApu& a):ppu(p),apu(a) {}
    std::uint8_t read_io(NativeMemoryBus& bus,std::uint16_t address,std::uint8_t open) override {
        if(const auto reg=NativePpuRegisters::decode(address)) return ppu.read_register(bus,*reg);
        if(address==0x4015) return apu.read_status(open);
        if(address==0x4016 || address==0x4017) return static_cast<std::uint8_t>((open&0xE0)|apu.read_controller_bit(address&1));
        return open;
    }
    void write_io(NativeMemoryBus& bus,NativeIoWrite write) override {
        last=write;
        if(const auto reg=NativePpuRegisters::decode(write.address)) ppu.write_register(bus,*reg,write.value,write.previous_cpu_data);
        else apu.write_register(static_cast<NativeApuRegister>(write.address),write.value);
    }
    std::optional<std::uint8_t> peek_ppu_memory(const NativeMemoryBus& bus,std::uint16_t a) const override { return ppu.memory().read(bus,a); }
    void wait_for_vblank(NativeMemoryBus&) override { throw std::runtime_error("not a complete native host"); }
    void wait_for_sprite_zero_hit(NativeMemoryBus&) override { throw std::runtime_error("not a complete native host"); }
    void elapse_cpu_cycles(NativeMemoryBus& bus,std::uint16_t n) override { ppu.run_master_ticks(bus,n*12u); }
};
struct ClockServices final : NativeCpuClockServices {
    NativeApuClock apu; NativePpu& ppu; std::vector<Event> events;
    ClockServices(NativeApu& a,NativePpu& p):apu(a),ppu(p) {}
    void sample_irq() override { events.push_back({'I',static_cast<std::uint16_t>(ppu.clock().scanline*341+ppu.clock().dot),0}); apu.sample_irq(); }
    void clock_cpu_devices() override { events.push_back({'C',static_cast<std::uint16_t>(ppu.clock().scanline*341+ppu.clock().dot),0}); apu.clock_cpu_devices(); }
};

void shared_clock(const std::shared_ptr<const NativeCartridgeImage>& image,NativeApu& apu) {
    for(unsigned align=0;align<4;++align) {
        reset(apu); auto ppu=std::make_unique<NativePpu>(align); Devices devices(*ppu,apu); NativeMemoryBus bus(image,devices);
        write(apu,NativeApuRegister::Status,0x0F); write(apu,NativeApuRegister::PulseOneControl,0x9F);
        write(apu,NativeApuRegister::PulseOneTimerLow,0xF5); write(apu,NativeApuRegister::PulseOneLength,0x50);
        write(apu,NativeApuRegister::NoiseControl,0x3F); write(apu,NativeApuRegister::NoisePeriod,8);
        write(apu,NativeApuRegister::NoiseLength,0x20);
        auto active=apu.snapshot(); active.frame.counter=29826; check(apu.restore(active),"shared IRQ boundary"); seed(apu);
        ClockServices services(apu,*ppu); ppu->set_cpu_clock_services(&services);
        reference::hw.align=align; reference::hw.tick=0; reference::hw.cycles=0; reference::dot=reference::line=0;
        auto advance=[&](unsigned count) {
            while(count--) {
                reference::run_tick(reference::hw.tick++); if(reference::hw.tick==12) reference::hw.tick=0;
                ppu->run_master_ticks(bus,1); compare(apu);
                check(services.events==reference::clock_log && services.apu.state().sampled_irq==(reference::hw.irq_line!=0) &&
                    services.apu.state().cpu_cycles==reference::hw.cycles,"shared CPU/PPU event ordering"); ++shared_ticks;
            }
        };
        for(unsigned i=0;i<512;++i) {
            advance((13-ppu->clock().cpu_tick)%12);
            const auto reg=i%3==0 ? NativePpuRegister::Data : i%3==1 ? NativePpuRegister::Control : NativePpuRegister::Status;
            // Handler consumes 7, 2 or 0 ticks. Advance the independent APU
            // by the original source tick ordering through that same window.
            const unsigned count=reg==NativePpuRegister::Data ? 7 : reg==NativePpuRegister::Control ? 2 : 0;
            for(unsigned k=0;k<count;++k) { reference::run_tick(reference::hw.tick++); if(reference::hw.tick==12) reference::hw.tick=0; }
            auto machine=bus.snapshot(); machine.open_bus=static_cast<std::uint8_t>(i*73); check(bus.restore(machine),"old-bus seed");
            const auto address=static_cast<std::uint16_t>(0x2000+static_cast<unsigned>(reg));
            bus.write(address,static_cast<std::uint8_t>(i));
            check(devices.last.previous_cpu_data==static_cast<std::uint8_t>(i*73) && bus.state().open_bus==static_cast<std::uint8_t>(i),"typed previous CPU bus byte");
            compare(apu);
            check(services.events==reference::clock_log && services.apu.state().cpu_cycles==reference::hw.cycles,"handler-internal shared clocks");
            if(i%31==0) {
                auto saved=std::make_unique<NativePpuSnapshot>(ppu->snapshot()); auto a=apu.snapshot(); auto clk=services.apu.snapshot();
                check(ppu->restore(*saved) && apu.restore(a),"shared device snapshots"); services.apu.restore(clk); ++snapshots;
            }
        }
        advance(1024);
    }
}

std::vector<std::uint8_t> bytes(const char* path) { std::ifstream in(path,std::ios::binary); check(static_cast<bool>(in),"cannot open input"); return {std::istreambuf_iterator<char>(in),std::istreambuf_iterator<char>()}; }
void captures(NativeApu& apu,const std::vector<std::uint8_t>& rom,const char* path) {
    const auto input=bytes(path); std::size_t at=0;
    auto byte=[&]() { check(at<input.size(),"truncated APU fixture"); return input[at++]; };
    auto little=[&](unsigned n) { unsigned v=0; for(unsigned i=0;i<n;++i) v|=static_cast<unsigned>(byte())<<(8*i); return v; };
    for(const char c:std::string("G13APU1\0",8)) check(byte()==static_cast<std::uint8_t>(c),"APU fixture header");
    const auto count=little(4); check(count>0,"empty APU contexts");
    for(unsigned index=0;index<count;++index) {
        const auto length=little(2); for(unsigned i=0;i<length;++i) byte();
        const auto enabled=byte(); std::array<std::uint8_t,16> registers{}; for(auto& r:registers) r=byte();
        for(unsigned put=0;put<2;++put) {
            reset(apu); auto state=apu.snapshot(); state.frame.put_phase=put!=0; check(apu.restore(state),"captured APU phase"); seed(apu);
            write(apu,NativeApuRegister::Status,enabled);
            for(unsigned reg=0;reg<16;++reg) write(apu,static_cast<NativeApuRegister>(0x4000+reg),registers[reg]);
            auto bus=std::make_unique<DmaBus>(apu); bus->pending=0x4016;
            for(unsigned i=0;i<65536;++i) bus->memory[i]=static_cast<std::uint8_t>(i*37+(i>>8));
            for(unsigned i=0x8000;i<65536;++i) bus->memory[i]=rom[16+(i<0xC000 ? 0 : 7*16384)+(i&0x3FFF)];
            reference::memory=bus->memory;
            for(unsigned i=0;i<40000;++i) {
                if(i%887==0) write(apu,NativeApuRegister::FrameCounter,static_cast<std::uint8_t>(i));
                if(i%997==0) { reference::hw.internal_bus=static_cast<std::uint8_t>(i); check(apu.read_status(i)==reference::apu_read_status(),"captured APU status"); compare(apu); }
                if(i==1024) { write(apu,NativeApuRegister::OamDma,index); write(apu,NativeApuRegister::DmcControl,0x8F); write(apu,NativeApuRegister::DmcLength,0); write(apu,NativeApuRegister::Status,enabled|0x10); }
                cycle(apu,bus.get(),(i&7)!=0);
                if(i%4096==0) { NativeApu resumed; check(resumed.restore(apu.snapshot()),"captured APU snapshot"); apu=resumed; ++snapshots; }
            }
        }
    }
    check(at==input.size(),"trailing APU fixture bytes"); std::cout<<count<<" captured PSG contexts x two phases; ";
}
} // namespace

int main(int argc,char** argv) {
    try {
        check(argc==2 || argc==4,"expected ROM and optional APU fixture"); const auto rom=bytes(argv[1]); check(rom.size()==16+262144,"ROM size");
        reference::initialize_mix(); NativeApu apu;
        if(argc==4) { check(std::string(argv[2])=="--native-apu-captures","unknown APU command"); captures(apu,rom,argv[3]); }
        else sweeps(apu,rom);
        std::vector<std::uint8_t> prg(rom.begin()+16,rom.begin()+16+131072),chr(rom.begin()+16+131072,rom.end());
        auto image=std::make_shared<const NativeCartridgeImage>(prg,chr); if(argc==2) shared_clock(image,apu);
        std::cout<<comparisons<<" complete APU state/level comparisons; "<<writes<<" writes; "<<cycles
                 <<" CPU cycles; "<<transfers<<" DMA cycles; "<<snapshots<<" snapshots; "<<shared_ticks<<" shared ticks\n";
    } catch(const std::exception& e) { std::cerr<<e.what()<<'\n'; return 1; }
}
