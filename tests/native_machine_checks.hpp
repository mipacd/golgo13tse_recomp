// Named device comparisons and controlled bus fixtures shared by native tests.
#include "native_machine_ppu_seed.inc"
std::uint64_t comparisons=0,accesses=0,snapshots=0,frame_checks=0,total_stalls=0,invalid_restores=0;
#include "native_machine_ppu_checks.inc"

void compare_machine(const NativeMachine& machine,bool full=false) {
    const auto& m=machine.state(); const auto& hw=reference::hw;
    auto eq=[&](auto a,auto b,const char* label) {
        if(a!=b) { std::cerr<<"cycle "<<m.cpu_cycles<<" addr "<<std::hex<<m.cpu_address<<std::dec
            <<" "<<label<<" native "<<+a<<" original "<<+b<<'\n'; throw std::runtime_error(label); }
    };
#define E(a,b) eq(a,b,#a)
    E(m.cpu_cycles,hw.cycles); E(m.apu_cycles,reference::apu_cycles);
    E(m.cpu_address,hw.cpu_addr); E(m.data_bus,hw.data_bus); E(m.internal_bus,hw.internal_bus);
    E(m.data_driven,hw.data_driven); E(m.sampled_irq,hw.irq_line!=0);
    E(m.dma_stalls,reference::hw_dma_stalls); E(m.mapper_write_cycle,reference::hw_cart.m.last_write_cycle);
    const auto& memory=machine.memory().state(); const auto& mapper=reference::hw_cart.m;
    E(memory.open_bus,m.data_bus);
    E(memory.mapper.control,mapper.ctrl); E(memory.mapper.program,mapper.prg);
    E(memory.mapper.chr_zero,mapper.chr0); E(memory.mapper.chr_one,mapper.chr1);
    const unsigned sentinel=(0x10u>>mapper.shift_count)|(mapper.shift& (31u&~((1u<<(5-mapper.shift_count))-1)));
    E(memory.mapper.serial_shift,sentinel);
    check(std::equal(memory.cpu_ram.begin(),memory.cpu_ram.end(),hw.ram),"CPU RAM");
    check(std::equal(memory.cartridge_ram.begin(),memory.cartridge_ram.end(),reference::hw_cart.wram),"cartridge RAM");
    const auto& s=machine.apu().state();
#include "machine_apu_checks.inc"
    compare_ppu(machine.ppu(),full);
#undef E
}

std::shared_ptr<const NativeCartridgeImage> image;
std::unique_ptr<NativeMachine> native;

void reset(unsigned alignment=0) {
    native=std::make_unique<NativeMachine>(image,alignment);
    reference::power_on(alignment); compare_machine(*native,true);
}
void resume() {
    auto state=std::make_unique<NativeMachineSnapshot>(native->snapshot());
    auto restored=std::make_unique<NativeMachine>(image);
    check(restored->restore(*state),"machine snapshot rejected");
    native=std::move(restored); ++snapshots; compare_machine(*native,true);
}

std::uint8_t read(std::uint16_t address,bool snapshot=false,NativeCycleKind kind=NativeCycleKind::Read) {
    reference::hw_cycle_start(address,kind==NativeCycleKind::Fetch ? reference::HW_FETCH : reference::HW_READ);
    native->begin_cycle(address,kind); total_stalls+=native->state().dma_stalls;
    compare_machine(*native); if(snapshot) resume();
    const auto expected=reference::hw_read(address); const auto value=native->read_cycle_data();
    check(value==expected,"CPU read result"); compare_machine(*native);
    if(snapshot) resume();
    reference::hw_cycle_finish(true); native->finish_cycle(); compare_machine(*native);
    ++accesses; return value;
}
void write(std::uint16_t address,std::uint8_t value,bool snapshot=false) {
    reference::hw_cycle_start(address,reference::HW_WRITE);
    native->begin_cycle(address,NativeCycleKind::Write); compare_machine(*native);
    reference::hw_write(address,value); native->write_cycle_data(value); compare_machine(*native);
    if(snapshot) resume();
    reference::hw_cycle_finish(true); native->finish_cycle(); compare_machine(*native); ++accesses;
}
void mapper_word(std::uint16_t address,std::uint8_t value,bool rmw=false) {
    for(unsigned bit=0;bit<5;++bit) {
        write(address,value>>bit);
        if(rmw) write(address,0x80); // Consecutive RMW write must be ignored.
        else read(0);
    }
}
void seed_apu(const NativeApuState& s) {
    auto snapshot=std::make_unique<NativeMachineSnapshot>(native->snapshot()); snapshot->apu=s;
    check(native->restore(*snapshot),"APU conflict seed rejected");
#include "machine_apu_seed.inc"
    compare_machine(*native);
}

