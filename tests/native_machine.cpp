#include "native_machine.hpp"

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
void check(bool ok, const char* label) { if (!ok) throw std::runtime_error(label); }

#include "native_machine_reference.hpp"

#include "native_machine_checks.hpp"

void sweeps() {
    for(unsigned alignment=0;alignment<4;++alignment) {
        reset(alignment);
        // Exercise both CPU bus latches, all CPU windows and physical RAM
        // mirroring. Writes to open regions still drive the external latch.
        for(unsigned address=0;address<65536;address+=31) {
            read(static_cast<std::uint16_t>(address));
            if(address<0x2000 || (address>=0x4020 && address<0x8000))
                write(static_cast<std::uint16_t>(address),static_cast<std::uint8_t>(address>>3));
        }
        write(0x4018,0xE7); read(0x4015,true);
        check(native->state().data_bus==0xE7,"status read changed external CPU latch");
        for(unsigned value=0;value<32;++value) {
            mapper_word(0x8000,value,true);
            mapper_word(0xA000,value,true); mapper_word(0xC000,31-value,true);
            mapper_word(0xE000,value,true);
            read(0x8000); read(0xBFFF); read(0xC000); read(0xFFFF);
            write(0x6000,value); read(0x6000);
        }
        // Every PPU register value at the actual CPU access slot, including
        // previous-data-bus effects during register-handler internal ticks.
        for(unsigned reg=0;reg<8;++reg) for(unsigned value=0;value<256;++value) {
            write(0x4018,static_cast<std::uint8_t>(value*73));
            write(static_cast<std::uint16_t>(0x3FF8+reg),static_cast<std::uint8_t>(value),value==31);
            read(static_cast<std::uint16_t>(0x2000+reg),value==127);
        }
        // All OAM pages; pending CPU addresses make DMA/controller/status
        // aliases observable, including driven reads masking controller bits.
        for(unsigned page=0;page<256;++page) {
            write(0x2001,0); write(0x2003,static_cast<std::uint8_t>(page));
            write(0x4014,static_cast<std::uint8_t>(page),page%64==0);
            read(static_cast<std::uint16_t>(0x4015+page%3),page%64==0);
            compare_machine(*native,true);
        }
        // DMC/OAM overlap and repeated PPU reads. Choose all three readable
        // PPU ports as held addresses, plus controller/status and ROM.
        constexpr std::uint16_t held[]={0x2002,0x2004,0x2007,0x4015,0x4016,0x4017,0xC078};
        for(auto address:held) for(unsigned offset=0;offset<32;++offset) {
            auto s=native->apu().snapshot(); s.dmc.enabled=s.dmc.playing=s.dmc.dma_pending=s.dmc.dma_halt=true;
            s.dmc.address=static_cast<std::uint16_t>(0xFFE0+offset); s.dmc.bytes_remaining=1;
            s.dmc.have_buffer=false; s.dmc.timer=100; s.dmc.start_delay=0;
            s.dmc.irq_enabled=true; s.dmc.loop=false;
            seed_apu(s); write(0x4014,0); read(address,offset==31);
        }
        native->set_held_buttons(0x96,0x35);
        // Native logical buttons are A in bit zero; original takes A in bit seven.
        reference::apu.buttons[0]=0x69; reference::apu.buttons[1]=0xAC;
        write(0x4016,1); read(0); write(0x4016,0);
        for(unsigned i=0;i<12;++i) { read(0x4016); read(0x4017); }
        resume();
        // Live mixed bus stream crosses several frame/IRQ boundaries with
        // real DMA stalls and complete original/native video comparisons.
        write(0x4010,0xCF); write(0x4012,0xFF); write(0x4013,0x20); write(0x4015,0x1F);
        write(0x2000,0xB2); write(0x2001,0x1E);
        for(unsigned i=0;i<90000;++i) {
            if(i%2048==0) write(0x4014,2);
            else if(i%997==0) write(0x4017,static_cast<std::uint8_t>(i));
            else if(i%211==0) read(0x2002);
            else if(i%173==0) write(0x2005,static_cast<std::uint8_t>(i));
            else if(i%127==0) read(0x4015);
            else read(0xC078,false,NativeCycleKind::Fetch);
            if(i%4096==0) { compare_machine(*native,true); resume(); }
        }
        compare_machine(*native,true);
        // Invalid restore is atomic across memory and both devices.
        for(unsigned bad=0;bad<8;++bad) {
            auto state=std::make_unique<NativeMachineSnapshot>(native->snapshot());
            state->memory.cpu_ram[0]^=1;
            if(bad==0) state->machine.kind=static_cast<NativeCycleKind>(4);
            if(bad==1) state->machine.phase=static_cast<NativeCyclePhase>(3);
            if(bad==2) state->memory.mapper.serial_shift=0;
            if(bad==3) state->ppu.clock.dot=341;
            if(bad==4) state->apu.dmc.bits=0;
            if(bad==5) state->memory.open_bus^=1;
            if(bad==6) state->machine.mapper_write_cycle=state->machine.cpu_cycles+1;
            if(bad==7) state->ppu.clock.cpu_tick=0;
            check(!native->restore(*state),"invalid machine snapshot accepted"); ++invalid_restores;
            compare_machine(*native,true);
        }
    }
}

std::vector<std::uint8_t> bytes(const char* path) {
    std::ifstream in(path,std::ios::binary); check(static_cast<bool>(in),"cannot open ROM");
    return {std::istreambuf_iterator<char>(in),std::istreambuf_iterator<char>()};
}

void captures(const char* path) {
    const auto input=bytes(path); std::size_t at=0;
    auto byte=[&]() { check(at<input.size(),"truncated machine fixture"); return input[at++]; };
    auto little=[&](unsigned n) { unsigned v=0; for(unsigned i=0;i<n;++i) v|=static_cast<unsigned>(byte())<<(8*i); return v; };
    auto array=[&](auto& values) { for(auto& v:values) v=byte(); };
    auto name=[&]() { std::string n; const auto length=little(2); for(unsigned i=0;i<length;++i) n+=static_cast<char>(byte()); return n; };
    auto header=[&](const char* h) { for(unsigned i=0;i<8;++i) check(byte()==static_cast<std::uint8_t>(h[i]),"machine fixture header"); };
    struct Capture {
        std::string name;
        NativeMemoryState memory;
        NativePpuMemoryState video;
        NativePpuRegisterState registers;
        std::uint8_t enabled=0;
        std::array<std::uint8_t,16> audio{};
    };
    header("G13PPU1"); const auto count=little(4); check(count>0 && count<=256,"machine capture count");
    std::vector<Capture> contexts(count);
    for(auto& c:contexts) {
        c.name=name(); byte(); byte(); // Semantic fixture's X and bank observations.
        array(c.memory.cpu_ram); array(c.memory.cartridge_ram);
        auto& m=c.memory.mapper; m.control=byte(); m.chr_zero=byte(); m.chr_one=byte(); m.program=byte();
        array(c.video.nametables); array(c.video.palette); array(c.video.oam);
        auto& r=c.registers; r.control=byte(); r.mask=byte(); r.status=byte(); r.oam_address=byte();
        r.address=little(2); r.temporary_address=little(2); r.second_write=byte()!=0; r.fine_x=byte(); r.read_buffer=byte();
    }
    header("G13APU1"); check(little(4)==count,"machine audio count");
    for(auto& c:contexts) { check(name()==c.name,"machine audio/video pairing"); c.enabled=byte(); array(c.audio); }
    check(at==input.size(),"trailing machine fixture bytes");
    for(const auto& context:contexts) for(unsigned alignment=0;alignment<4;++alignment) {
        reset(alignment);
        auto s=std::make_unique<NativeMachineSnapshot>(native->snapshot());
        s->memory=context.memory; s->ppu.memory=context.video; s->ppu.registers=context.registers;
        s->ppu.clock={}; auto& c=s->ppu.clock; const auto& r=s->ppu.registers;
        c.scanline=261; c.alignment=alignment; c.cpu_tick=1; c.master_ticks=1;
        c.show_background=c.evaluate_background=c.instant_background=(r.mask&8)!=0;
        c.show_sprites=c.evaluate_sprites=c.instant_sprites=(r.mask&16)!=0;
        c.show_left_background=(r.mask&2)!=0; c.show_left_sprites=(r.mask&4)!=0;
        c.grayscale=(r.mask&1)!=0; c.emphasis=r.mask>>5; c.mask_value=r.mask;
        c.rendering_dots=(r.mask&0x18)!=0 ? 5 : 0;
        c.late_sprite_zero=(r.status&0x40)!=0; c.late_overflow=(r.status&0x20)!=0;
        s->ppu.bus.pins=r.address&0x3FFF; s->ppu.bus.address_latch=static_cast<std::uint8_t>(r.address);
        NativeApu controlled;
        reference::apu_power_on();
        controlled.write_register(NativeApuRegister::Status,context.enabled);
        reference::apu_write(0x4015,context.enabled);
        for(unsigned reg=0;reg<16;++reg) {
            controlled.write_register(static_cast<NativeApuRegister>(0x4000+reg),context.audio[reg]);
            reference::apu_write(static_cast<std::uint16_t>(0x4000+reg),context.audio[reg]);
        }
        s->apu=controlled.snapshot(); s->machine.apu_cycles=0; reference::apu_cycles=0;
        check(native->restore(*s),"captured machine context rejected");
        const auto& m=context.memory.mapper;
        reference::hw_cart.m.ctrl=m.control; reference::hw_cart.m.chr0=m.chr_zero;
        reference::hw_cart.m.chr1=m.chr_one; reference::hw_cart.m.prg=m.program;
        reference::mmc1_apply();
        std::copy(context.memory.cpu_ram.begin(),context.memory.cpu_ram.end(),reference::hw.ram);
        std::copy(context.memory.cartridge_ram.begin(),context.memory.cartridge_ram.end(),reference::hw_cart.wram);
        seed_reference(native->ppu(),native->memory()); compare_machine(*native,true);
        for(unsigned i=0;i<36000;++i) {
            if(i%4096==0) { write(0x4014,2); read(0x2002,true); }
            else if(i%997==0) { write(0x4016,1); write(0x4016,0); }
            else if(i%503==0) { read(0x4016); read(0x4017); }
            else if(i%311==0) write(0x2005,static_cast<std::uint8_t>(i));
            else if(i%173==0) read(0x2007);
            else if(i%127==0) read(0x4015);
            else read(0xC078,false,NativeCycleKind::Fetch);
            if(i%8192==0) { resume(); compare_machine(*native,true); }
        }
        compare_machine(*native,true);
    }
    std::cout<<count<<" captured memory/video/audio contexts x four alignments; ";
}
} // namespace

int main(int argc,char** argv) {
    try {
        check(argc==2 || argc==4,"expected ROM path and optional machine fixture"); const auto rom=bytes(argv[1]);
        check(rom.size()==262160 && rom[4]==8 && rom[5]==16 && !(rom[6]&4),"unexpected ROM");
        reference::hw_cart.prg.assign(rom.begin()+16,rom.begin()+16+131072);
        reference::hw_cart.chr.assign(rom.begin()+16+131072,rom.end());
        image=std::make_shared<const NativeCartridgeImage>(reference::hw_cart.prg,reference::hw_cart.chr);
        if(argc==4) {
            check(std::string(argv[2])=="--native-machine-captures","unknown machine command"); captures(argv[3]);
        } else sweeps();
        std::cout<<comparisons<<" complete device-state comparisons; "<<accesses<<" CPU accesses; "
                 <<total_stalls<<" stolen DMA cycles; "<<snapshots<<" snapshot resumes; "<<frame_checks
                 <<" complete frame-buffer comparisons; "<<invalid_restores<<" atomic invalid restores\n";
    } catch(const std::exception& e) { std::cerr<<e.what()<<'\n'; return 1; }
}
