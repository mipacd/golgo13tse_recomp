#include "native_ppu_data_port.hpp"
#include "native_ppu_fetch.hpp"
#include "native_ppu_memory.hpp"
#include "native_memory_bus.hpp"

#include <array>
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
struct NoDevices final : NativeBusDevices {
    std::uint8_t read_io(NativeMemoryBus&,std::uint16_t,std::uint8_t) override { throw std::runtime_error("unexpected CPU IO"); }
    void write_io(NativeMemoryBus&,NativeIoWrite) override { throw std::runtime_error("unexpected CPU IO"); }
    std::optional<std::uint8_t> peek_ppu_memory(const NativeMemoryBus&,std::uint16_t) const override { return {}; }
    void wait_for_vblank(NativeMemoryBus&) override { throw std::runtime_error("data-port test has no scheduler"); }
    void wait_for_sprite_zero_hit(NativeMemoryBus&) override { throw std::runtime_error("data-port test has no scheduler"); }
    void elapse_cpu_cycles(NativeMemoryBus&,std::uint16_t) override { throw std::runtime_error("data-port test has no scheduler"); }
};

namespace reference {
struct Pixel { std::uint8_t color,palette; };
struct Ppu {
    std::uint16_t v=0,vbus=0,par_chr=0;
    std::uint8_t octal_latch=0,fetch_data=0,commit=0,lo_plane=0,hi_plane=0,attribute=0,attr_latch=0;
    std::uint16_t bg_lo=0,bg_hi=0,attr_lo=0,attr_hi=0;
    unsigned dot=0,scanline=0,fine_x=0;
    bool rd=false,wr=false,ale=false,bg_table=false,sprite_table=false,sprite16=false;
    std::uint8_t load_tile=0,load_attr=0; std::uint16_t sprite_row=0;
    bool copy_v=false; std::uint16_t w2006_old_v=0,w2006_value=0;
    bool show_bg=false,show_bg8=false;
    std::array<std::uint8_t,2048> ciram{};
    std::array<std::uint8_t,32> palette{};
    bool rd_sr=false,wr_sr=false,blnk_latch=false,pal_enable=false,pd_rb=false,rd_ale=false,wr_ale=false;
    bool db_par=false,tstep_latch=false,inc32=false,greyscale=false;
    std::uint8_t rl[5]{},wl[5]{};
    std::uint8_t read_buffer=0,write_data=0,io_bus=0;
} ppu;
struct Cart {
    unsigned chr_ciram=0;
    std::array<unsigned,8> chr_off{};
    std::array<bool,8> chr_write{};
    std::vector<std::uint8_t> chr;
} hw_cart;
NativeMapperState mapper;
bool sm_rest=false,on_render=true,on_line=true;
std::uint8_t refreshed=0;
static bool rendering() { return on_render; }
static bool render_line() { return on_line; }
static int hw_prerender_line() { return 261; }
static unsigned hw_cart_ciram_a10(std::uint16_t address) {
    constexpr unsigned pages[4][4]={{0,0,0,0},{1,1,1,1},{0,1,0,1},{0,0,1,1}};
    return pages[mapper.control&3][(address>>10)&3]*1024;
}
static bool hw_cart_nt_read(std::uint16_t,bool,std::uint8_t*) { return false; }
static bool hw_cart_nt_write(std::uint16_t,std::uint8_t) { return false; }
static void hw_cart_ppu_rd(bool) {}
static void hw_cart_ppu_data_read() {}
static void io_bus_refresh(std::uint8_t bits) { refreshed=bits; }
static std::uint32_t hw_cart_chr_index(std::uint16_t address) {
    const unsigned bank=(mapper.control&0x10) ? (address<0x1000 ? mapper.chr_zero : mapper.chr_one) :
        ((mapper.chr_zero&0x1E)|(address>>12));
    return (bank&31)*4096+(address&4095);
}
static std::uint8_t hw_cart_chr_read(std::uint16_t address) { return hw_cart.chr[hw_cart_chr_index(address)]; }
#include "ppu_data_port_reference.hpp"
} // namespace reference

void seed_reference(const NativePpuDataPort& data,const NativePpuFetchPipeline& fetch,
    const NativePpuVideoBus& bus,const NativePpuRegisters& regs,const NativePpuMemory& video,
    const NativeMemoryBus& cpu) {
    auto& p=reference::ppu; p={}; const auto& d=data.state(); const auto& f=fetch.state();
    p.rd_sr=d.read_request; p.wr_sr=d.write_request; p.blnk_latch=d.blanked; p.pal_enable=d.palette_enabled;
    p.pd_rb=d.read_buffer_strobe; p.rd_ale=d.read_address_enable; p.wr_ale=d.write_address_enable;
    p.tstep_latch=d.write_increment_latch; p.db_par=d.data_to_pattern; p.write_data=d.write_data;
    for(unsigned i=0;i<5;++i) { p.rl[i]=d.read_latches[i]; p.wl[i]=d.write_latches[i]; }
    reference::sm_rest=d.resting;
    p.v=regs.state().address; p.inc32=(regs.state().control&4)!=0;
    p.read_buffer=regs.state().read_buffer; p.io_bus=regs.state().io_latch;
    p.bg_table=(regs.state().control&0x10)!=0; p.sprite_table=(regs.state().control&8)!=0;
    p.sprite16=(regs.state().control&0x20)!=0;
    p.vbus=bus.state().pins; p.octal_latch=bus.state().address_latch;
    p.rd=bus.state().read_enabled; p.ale=bus.state().address_enabled; p.wr=bus.state().write_enabled;
    p.par_chr=f.pattern_address; p.fetch_data=f.fetched_byte; p.commit=f.pending_commits;
    p.lo_plane=f.low_plane; p.hi_plane=f.high_plane; p.attribute=f.attribute; p.attr_latch=f.attribute_latch;
    p.bg_lo=f.pattern_low; p.bg_hi=f.pattern_high; p.attr_lo=f.attribute_low; p.attr_hi=f.attribute_high;
    p.ciram=video.state().nametables; p.palette=video.state().palette; reference::mapper=cpu.state().mapper;
}

void compare(const NativePpuDataPort& data,const NativePpuFetchPipeline& fetch,
    const NativePpuVideoBus& bus,const NativePpuRegisters& regs,const NativePpuMemory& video) {
    const auto& p=reference::ppu; const auto& d=data.state(); const auto& f=fetch.state();
    check(d.read_request==p.rd_sr && d.write_request==p.wr_sr && d.resting==reference::sm_rest,"data-port request/rest mismatch");
    for(unsigned i=0;i<5;++i) check(d.read_latches[i]==(p.rl[i]!=0) && d.write_latches[i]==(p.wl[i]!=0),"data-port latch mismatch");
    check(d.blanked==p.blnk_latch && d.palette_enabled==p.pal_enable && d.read_buffer_strobe==p.pd_rb &&
        d.read_address_enable==p.rd_ale && d.write_address_enable==p.wr_ale &&
        d.write_increment_latch==p.tstep_latch && d.data_to_pattern==p.db_par && d.write_data==p.write_data,
        "data-port signal mismatch");
    // The cycle model retains virtual v bit 14 in its 16-bit vbus member.
    // The native bus owns physical A0..13; compare the actual pin bits.
    check(bus.state().pins==(p.vbus&0x3FFF) && bus.state().address_latch==p.octal_latch &&
        bus.state().read_enabled==p.rd && bus.state().address_enabled==p.ale && bus.state().write_enabled==p.wr,
        "data-port physical bus mismatch");
    check(regs.state().address==p.v && regs.state().read_buffer==p.read_buffer && regs.state().io_latch==p.io_bus,
        "data-port register mismatch");
    check(video.state().nametables==p.ciram && video.state().palette==p.palette,"data-port memory mismatch");
    check(f.pattern_address==p.par_chr && f.fetched_byte==p.fetch_data && f.pending_commits==p.commit &&
        f.low_plane==p.lo_plane && f.high_plane==p.hi_plane && f.attribute==p.attribute && f.attribute_latch==p.attr_latch &&
        f.pattern_low==p.bg_lo && f.pattern_high==p.bg_hi && f.attribute_low==p.attr_lo && f.attribute_high==p.attr_hi,
        "data-port/background interaction mismatch");
}

std::uint64_t clocks=0,halves=0,samples=0,snapshots=0,stores=0;
void half(NativePpuDataPort& data,NativePpuFetchPipeline& fetch,NativePpuVideoBus& bus,
    NativePpuRegisters& regs,NativePpuMemory& video,const NativeMemoryBus& cpu,NativePpuAddressCopy copy={}) {
    reference::ppu.copy_v=copy.landed; reference::ppu.w2006_old_v=copy.old_address; reference::ppu.w2006_value=copy.new_address;
    reference::data_sm_half(); data.clock_half_dot(cpu,video,regs,bus,copy);
    compare(data,fetch,bus,regs,video); ++halves;
}

void clock(NativePpuDataPort& data,NativePpuFetchPipeline& fetch,NativePpuVideoBus& bus,
    NativePpuRegisters& regs,NativePpuMemory& video,const NativeMemoryBus& cpu,unsigned dot,bool blanked,
    bool background=false,bool resume=false,NativePpuAddressCopy copy={}) {
    auto& p=reference::ppu; p.dot=dot; p.scanline=0;
    reference::data_sm_dot(blanked); data.clock_dot(regs,bus,dot,blanked);
    compare(data,fetch,bus,regs,video);
    if(background && !blanked && (dot<=256 || dot>=321)) {
        if(dot==0 || dot>=337) reference::bg_fetch_tail(); else reference::bg_fetch();
        fetch.fetch_dot(cpu,video,regs,bus,dot,false,{}); compare(data,fetch,bus,regs,video);
    }
    reference::data_sm_dot_end(); data.clock_dot_end(cpu,video,regs,bus);
    compare(data,fetch,bus,regs,video);
    if(resume) {
        NativePpuDataPort d; NativePpuFetchPipeline f; NativePpuVideoBus b; NativePpuRegisters r; NativePpuMemory v;
        check(d.restore(data.snapshot()) && f.restore(fetch.snapshot()) && b.restore(bus.snapshot()) &&
            r.restore(regs.snapshot()) && v.restore(video.snapshot()),"data-port snapshot rejected");
        data=d; fetch=f; bus=b; regs=r; video=v; ++snapshots;
    }
    if(background) {
        reference::on_line=true; reference::on_render=!blanked;
        reference::general_half_dot(); fetch.half_dot(regs,bus,dot,true,!blanked,{});
    }
    half(data,fetch,bus,regs,video,cpu,copy); ++clocks;
}

void sample(NativePpuDataPort& data,NativePpuFetchPipeline& fetch,NativePpuVideoBus& bus,
    NativePpuRegisters& regs,NativePpuMemory& video,const NativeMemoryBus& cpu,bool gray) {
    reference::ppu.greyscale=gray; reference::refreshed=0;
    const auto expected=reference::sample_data_read(); const auto actual=data.sample_read(cpu,video,regs,bus,gray);
    check(actual.value==expected && actual.refreshed_bits==reference::refreshed,"data-port CPU sample mismatch");
    compare(data,fetch,bus,regs,video); ++samples;
}

NativePpuDataPortState settled() {
    NativePpuDataPortState d; d.read_latches={false,true,false,true,false};
    d.write_latches=d.read_latches; d.resting=true; return d;
}

void sweeps(NativeMemoryBus& cpu,NativePpuMemory& video) {
    NativePpuDataPort data; NativePpuFetchPipeline fetch; NativePpuVideoBus bus; NativePpuRegisters regs;
    // All ten chain bits, two request bits and seven strobe/context bits.
    for(unsigned bits=0;bits<(1u<<19);++bits) {
        NativePpuDataPortState d;
        for(unsigned i=0;i<5;++i) { d.read_latches[i]=(bits&(1u<<i))!=0; d.write_latches[i]=(bits&(1u<<(5+i)))!=0; }
        d.read_request=(bits&(1u<<10))!=0; d.write_request=(bits&(1u<<11))!=0;
        d.blanked=(bits&(1u<<12))!=0; d.palette_enabled=(bits&(1u<<13))!=0;
        d.read_buffer_strobe=(bits&(1u<<14))!=0; d.read_address_enable=(bits&(1u<<15))!=0;
        d.write_address_enable=(bits&(1u<<16))!=0; d.write_increment_latch=(bits&(1u<<17))!=0;
        d.data_to_pattern=(bits&(1u<<18))!=0; d.write_data=bits>>7;
        check(data.restore(d) && fetch.restore({}),"chain seed");
        NativePpuRegisterState r; r.address=bits&0x7FFF; r.control=bits>>8; r.io_latch=bits>>11; r.read_buffer=bits>>9;
        check(regs.restore(r) && bus.restore({static_cast<std::uint16_t>((bits*13)&0x3FFF),static_cast<std::uint8_t>(bits>>4),
            (bits&1)!=0,(bits&2)!=0,(bits&4)!=0}),"chain bus seed");
        seed_reference(data,fetch,bus,regs,video,cpu);
        half(data,fetch,bus,regs,video,cpu,{(bits&8)!=0,static_cast<std::uint16_t>(bits&0x7FFF),
            static_cast<std::uint16_t>((bits*37)&0x7FFF)});
        clock(data,fetch,bus,regs,video,cpu,bits%341,(bits&16)!=0,false,(bits&1023)==0);
    }
    for(unsigned address=0;address<32768;++address)
    for(unsigned mode=0;mode<8;++mode) {
        check(data.restore(settled()) && fetch.restore({}),"access seed");
        NativePpuRegisterState r; r.address=address; r.control=(mode&1)!=0 ? 4 : 0;
        r.read_buffer=address>>4; r.io_latch=address>>2;
        check(regs.restore(r) && bus.restore({static_cast<std::uint16_t>((address*17)&0x3FFF),
            static_cast<std::uint8_t>(address),false,false}),"access bus seed");
        seed_reference(data,fetch,bus,regs,video,cpu);
        if((mode&2)!=0) {
            data.begin_write(regs,static_cast<std::uint8_t>(address^0xA7));
            reference::ppu.write_data=reference::ppu.io_bus=static_cast<std::uint8_t>(address^0xA7);
            data.request_write(); reference::ppu.wr_sr=true; reference::sm_rest=false;
        } else {
            sample(data,fetch,bus,regs,video,cpu,(address&1)!=0);
            data.request_read(); reference::ppu.rd_sr=true; reference::sm_rest=false;
        }
        for(unsigned step=0;step<8;++step)
            clock(data,fetch,bus,regs,video,cpu,(address+step)%341,(mode&4)!=0,true,(address&1023)==0 && step==2);
        check(data.resting(),"data-port did not settle after single access");
    }
    // External store decoder: four mirrorings, all addresses, both write
    // signal states and values crossing palette's six-bit storage limit.
    for(unsigned mirror=0;mirror<4;++mirror) {
        auto machine=cpu.snapshot(); machine.mapper.control=0x0C|mirror; check(cpu.restore(machine),"store mirroring");
        for(unsigned address=0;address<16384;++address)
        for(unsigned mode=0;mode<8;++mode) {
            check(bus.restore({static_cast<std::uint16_t>(address),static_cast<std::uint8_t>(address*37),false,false,(mode&1)!=0}),"store bus");
            seed_reference(data,fetch,bus,regs,video,cpu);
            const auto value=static_cast<std::uint8_t>((mode>>1)*85);
            reference::vram_store(value); bus.store(cpu,video,value);
            compare(data,fetch,bus,regs,video); ++stores;
        }
    }
    auto d=settled(); d.read_request=true;
    const auto before=data.snapshot(); check(!data.restore(d),"inconsistent resting cache accepted");
    // Rejection is atomic, including both latch arrays and pending strobes.
    seed_reference(data,fetch,bus,regs,video,cpu); compare(data,fetch,bus,regs,video);
    check(data.state().resting==before.resting && data.state().read_latches==before.read_latches &&
          data.state().write_latches==before.write_latches,"invalid restore mutated chain");
}

std::vector<std::uint8_t> bytes(const char* path) {
    std::ifstream in(path,std::ios::binary); check(static_cast<bool>(in),"cannot open input");
    return {std::istreambuf_iterator<char>(in),std::istreambuf_iterator<char>()};
}

void captures(NativeMemoryBus& cpu,NativePpuMemory& video,const char* path) {
    const auto input=bytes(path); std::size_t at=0;
    auto byte=[&]() { check(at<input.size(),"truncated data-port fixture"); return input[at++]; };
    auto little=[&](unsigned n) { unsigned value=0; for(unsigned i=0;i<n;++i) value|=static_cast<unsigned>(byte())<<(8*i); return value; };
    auto array=[&](auto& values) { for(auto& value:values) value=byte(); };
    for(const char c:std::string("G13PPU1\0",8)) check(byte()==static_cast<std::uint8_t>(c),"data-port fixture header");
    const auto count=little(4); check(count>0,"empty data-port captures");
    for(unsigned index=0;index<count;++index) {
        const auto length=little(2); for(unsigned i=0;i<length;++i) byte(); byte(); byte();
        auto machine=cpu.snapshot(); array(machine.cpu_ram); array(machine.cartridge_ram);
        machine.mapper.control=byte(); machine.mapper.chr_zero=byte(); machine.mapper.chr_one=byte(); machine.mapper.program=byte();
        check(cpu.restore(machine),"captured data-port mapper");
        NativePpuMemoryState v; array(v.nametables); array(v.palette); array(v.oam); check(video.restore(v),"captured data-port memory");
        NativePpuRegisterState r; r.control=byte(); r.mask=byte(); r.status=byte(); r.oam_address=byte();
        r.address=little(2); r.temporary_address=little(2); r.second_write=byte()!=0; r.fine_x=byte(); r.read_buffer=byte();
        NativePpuRegisters regs; check(regs.restore(r),"captured data-port registers");
        NativePpuDataPort data; check(data.restore(settled()),"captured data-port idle chain");
        NativePpuVideoBus bus; NativePpuFetchPipeline fetch; seed_reference(data,fetch,bus,regs,video,cpu);
        for(unsigned i=0;i<4096;++i) {
            if(i%37==0) {
                sample(data,fetch,bus,regs,video,cpu,(i&1)!=0);
                data.request_read(); reference::ppu.rd_sr=true; reference::sm_rest=false;
            }
            if(i%53==0) {
                data.begin_write(regs,static_cast<std::uint8_t>(i*71+index));
                reference::ppu.write_data=reference::ppu.io_bus=static_cast<std::uint8_t>(i*71+index);
                data.request_write(); reference::ppu.wr_sr=true; reference::sm_rest=false;
            }
            clock(data,fetch,bus,regs,video,cpu,i%341,(i%97)<32,true,i%17==0,
                {i%131==0,static_cast<std::uint16_t>((i*41)&0x7FFF),static_cast<std::uint16_t>((i*73)&0x7FFF)});
        }
        check(video.state().oam==v.oam,"data-port changed primary OAM");
    }
    check(at==input.size(),"trailing data-port fixture bytes");
    std::cout<<count<<" captured mapper/video contexts; ";
}
} // namespace

int main(int argc,char** argv) {
    try {
        check(argc==2 || argc==4,"expected ROM and optional data-port fixture");
        const auto rom=bytes(argv[1]);
        check(rom.size()==16+131072+131072 && rom[0]=='N' && rom[1]=='E' && rom[2]=='S' && rom[3]==0x1A &&
            rom[4]==8 && rom[5]==16 && (rom[6]&4)==0,"unexpected cartridge layout");
        const std::vector<std::uint8_t> prg(rom.begin()+16,rom.begin()+16+131072);
        reference::hw_cart.chr.assign(rom.begin()+16+131072,rom.end());
        auto image=std::make_shared<const NativeCartridgeImage>(prg,reference::hw_cart.chr);
        NoDevices devices; NativeMemoryBus cpu(image,devices); NativePpuMemory video;
        if(argc==4) {
            check(std::string(argv[2])=="--native-ppu-data-port-captures","unknown data-port command");
            captures(cpu,video,argv[3]);
        } else {
            NativePpuMemoryState v;
            for(unsigned i=0;i<2048;++i) v.nametables[i]=static_cast<std::uint8_t>(i*29+(i>>5));
            for(unsigned i=0;i<32;++i) v.palette[i]=(i*13)&63;
            check(video.restore(v),"data-port memory seed"); sweeps(cpu,video);
        }
        std::cout<<clocks<<" dot/end comparisons; "<<halves<<" half-dot comparisons; "<<samples
                 <<" CPU samples; "<<snapshots<<" in-flight snapshots; "<<stores<<" external stores\n";
    } catch(const std::exception& e) { std::cerr<<e.what()<<'\n'; return 1; }
}
