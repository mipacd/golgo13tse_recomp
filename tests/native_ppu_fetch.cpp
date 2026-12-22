#include "native_ppu_fetch.hpp"
#include "native_ppu_memory.hpp"
#include "native_ppu_registers.hpp"
#include "native_memory_bus.hpp"
#ifdef GOLGO_PPU_SPRITES_TEST
#include "native_ppu_sprites.hpp"
#endif

#include <array>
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
void check(bool ok, const char* label) {
    if (!ok) throw std::runtime_error(label);
}

struct NoDevices final : NativeBusDevices {
    std::uint8_t read_io(NativeMemoryBus&,std::uint16_t,std::uint8_t) override { throw std::runtime_error("unexpected CPU IO"); }
    void write_io(NativeMemoryBus&,NativeIoWrite) override { throw std::runtime_error("unexpected CPU IO"); }
    std::optional<std::uint8_t> peek_ppu_memory(const NativeMemoryBus&,std::uint16_t) const override { return {}; }
    void wait_for_vblank(NativeMemoryBus&) override { throw std::runtime_error("no clock in fetch test"); }
    void wait_for_sprite_zero_hit(NativeMemoryBus&) override { throw std::runtime_error("no clock in fetch test"); }
    void elapse_cpu_cycles(NativeMemoryBus&,std::uint16_t) override { throw std::runtime_error("no clock in fetch test"); }
};

// Independent cartridge wiring for the unchanged cycle-source fetches.
// No native mapping/memory/register operation is used by the oracle.
namespace reference {
struct Pixel { std::uint8_t color, palette; };
struct Ppu {
    std::uint16_t v=0, vbus=0, par_chr=0;
    std::uint8_t octal_latch=0,fetch_data=0,commit=0;
    std::uint8_t lo_plane=0,hi_plane=0,attribute=0,attr_latch=0;
    std::uint16_t bg_lo=0,bg_hi=0,attr_lo=0,attr_hi=0;
    std::array<std::uint8_t,2048> ciram{};
    unsigned dot=0,scanline=0,fine_x=0;
    bool rd=false,wr=false,ale=false,bg_table=false,sprite_table=false,sprite16=false;
    std::uint8_t load_tile=0,load_attr=0;
    std::uint16_t sprite_row=0;
    bool copy_v=false;
    std::uint16_t w2006_old_v=0,w2006_value=0;
    bool show_bg=false,show_bg8=false;
#ifdef GOLGO_PPU_SPRITES_TEST
    std::array<std::uint8_t,256> oam{};
    std::array<std::uint8_t,32> oam2{};
    std::uint8_t oam_addr=0,oam2_addr=0,oam2_reset=0;
    bool oam2_full=false,eval_wrapped=false,eval_nine=false,eval_odd_corrupt=false;
    std::uint8_t eval_tick=0,oam_buffer_in=0,oam_buffer=0,oam_latch=0;
    std::uint8_t spr_lo[8]{},spr_hi[8]{},spr_attr[8]{},spr_x[8]{};
    bool next_has_s0=false,cur_has_s0=false,oamc_disabled=false,oamc_disabled_now=false;
    bool oamc_pending=false,oamc_reenabled=false;
    std::uint8_t oamc_index=0;
    bool instant_bg=false,instant_spr=false,overflow=false,show_spr=false,show_spr8=false;
    bool skipped_dot=false,can_s0hit=false,s0hit_pending1=false;
#endif
} ppu;
struct Cart {
    unsigned chr_ciram=0;
    std::array<unsigned,8> chr_off{};
    std::array<bool,8> chr_write{};
    std::vector<std::uint8_t> chr;
} hw_cart;
NativeMapperState mapper;
bool on_line=true,on_render=true;
static bool render_line() { return on_line; }
static bool rendering() { return on_render; }
static int hw_prerender_line() { return 261; }
#ifdef GOLGO_PPU_SPRITES_TEST
bool on_eval=true;
static bool eval_rendering() { return on_eval; }
static bool pal_oam_refresh() { return false; }
std::array<std::uint8_t,256*240> hw_frame_bg{};
#endif
static unsigned hw_cart_ciram_a10(std::uint16_t address) {
    constexpr unsigned pages[4][4]={{0,0,0,0},{1,1,1,1},{0,1,0,1},{0,0,1,1}};
    return pages[mapper.control&3][(address>>10)&3]*1024;
}
static bool hw_cart_nt_read(std::uint16_t,bool,std::uint8_t*) { return false; }
static std::uint32_t hw_cart_chr_index(std::uint16_t address) {
    const unsigned bank=(mapper.control&0x10) ?
        (address<0x1000 ? mapper.chr_zero : mapper.chr_one) :
        ((mapper.chr_zero&0x1E)|(address>>12));
    return (bank&31)*4096+(address&4095);
}
static std::uint8_t hw_cart_chr_read(std::uint16_t address) { return hw_cart.chr[hw_cart_chr_index(address)]; }
#ifdef GOLGO_PPU_SPRITES_TEST
#include "ppu_sprite_reference.hpp"
#else
#include "ppu_fetch_reference.hpp"
#endif
} // namespace reference

void compare(const NativePpuFetchPipeline& fetch, const NativePpuVideoBus& bus,
             const NativePpuRegisters& registers) {
    const auto& n=fetch.state(); const auto& p=reference::ppu;
    check(n.pattern_address==p.par_chr && n.fetched_byte==p.fetch_data && n.pending_commits==p.commit,
          "fetch address/data/commit mismatch");
    check(n.low_plane==p.lo_plane && n.high_plane==p.hi_plane && n.attribute==p.attribute &&
          n.attribute_latch==p.attr_latch,"fetch plane/attribute mismatch");
    check(n.pattern_low==p.bg_lo && n.pattern_high==p.bg_hi &&
          n.attribute_low==p.attr_lo && n.attribute_high==p.attr_hi,"fetch shifter mismatch");
    check(bus.state().pins==p.vbus && bus.state().address_latch==p.octal_latch &&
          bus.state().read_enabled==p.rd && bus.state().address_enabled==p.ale,"fetch bus mismatch");
    check(registers.state().address==p.v,"fetch scroll mismatch");
}

void seed_reference(const NativePpuFetchPipeline& fetch, const NativePpuVideoBus& bus,
    const NativePpuRegisters& registers, const NativePpuMemory& memory,
    const NativeMemoryBus& cartridge) {
    auto& p=reference::ppu; p={};
    const auto& n=fetch.state();
    p.par_chr=n.pattern_address; p.fetch_data=n.fetched_byte; p.commit=n.pending_commits;
    p.lo_plane=n.low_plane; p.hi_plane=n.high_plane; p.attribute=n.attribute; p.attr_latch=n.attribute_latch;
    p.bg_lo=n.pattern_low; p.bg_hi=n.pattern_high; p.attr_lo=n.attribute_low; p.attr_hi=n.attribute_high;
    p.vbus=bus.state().pins; p.octal_latch=bus.state().address_latch;
    p.rd=bus.state().read_enabled; p.ale=bus.state().address_enabled;
    p.v=registers.state().address; p.bg_table=(registers.state().control&0x10)!=0;
    p.sprite_table=(registers.state().control&8)!=0; p.sprite16=(registers.state().control&0x20)!=0;
    p.ciram=memory.state().nametables; reference::mapper=cartridge.state().mapper;
}

std::uint64_t steps=0,pixels=0,snapshots=0,patterns=0,bus_reads=0;
void step(NativePpuFetchPipeline& fetch, NativePpuVideoBus& bus, NativePpuRegisters& regs,
    const NativeMemoryBus& cpu,const NativePpuMemory& video,unsigned dot,bool prerender,
    bool on_line,bool rendering,NativePpuSpriteFetch sprite,bool resume=false) {
    auto& p=reference::ppu; p.dot=dot; p.scanline=prerender ? 261 : 0;
    p.load_tile=sprite.tile; p.load_attr=sprite.attributes; p.sprite_row=sprite.row;
    if (dot==0 || dot>=337) reference::bg_fetch_tail(); else reference::bg_fetch();
    fetch.fetch_dot(cpu,video,regs,bus,dot,prerender,sprite);
    compare(fetch,bus,regs);
    // Interrupt a fetch before its half-dot commit. Resuming a snapshot
    // must retain pending commits and the external address/data latch.
    if (resume) {
        NativePpuFetchPipeline restored; NativePpuVideoBus restored_bus; NativePpuRegisters restored_regs;
        check(restored.restore(fetch.snapshot()) && restored_bus.restore(bus.snapshot()) &&
              restored_regs.restore(regs.snapshot()),"mid-fetch restore rejected");
        fetch=restored; bus=restored_bus; regs=restored_regs; ++snapshots;
    }
    if (dot>=1 && dot<=256) {
        for (unsigned fine=0;fine<8;++fine)
        for (unsigned masks=0;masks<4;++masks) {
            p.fine_x=fine; p.show_bg=(masks&1)!=0; p.show_bg8=(masks&2)!=0;
            const auto expected=reference::compute_background_pixel();
            const auto actual=fetch.pixel(fine,dot,p.show_bg,p.show_bg8);
            check(actual.color==expected.color && actual.palette==expected.palette,"background pixel mismatch");
            check(actual.opaque()==(actual.color!=0) && actual.palette_address()==(actual.palette*4+actual.color),
                  "background pixel metadata mismatch"); ++pixels;
        }
    }
    reference::on_line=on_line; reference::on_render=rendering;
    reference::general_half_dot(); fetch.half_dot(regs,bus,dot,on_line,rendering,sprite);
    compare(fetch,bus,regs); ++steps;
}

void sweeps(NativeMemoryBus& cpu,NativePpuMemory& video) {
    NativePpuFetchPipeline fetch; NativePpuVideoBus bus; NativePpuRegisters regs;
    // Every v value, both background tables, every fetch step and fine X.
    for (unsigned address=0;address<32768;++address)
    for (unsigned table=0;table<2;++table) {
        NativePpuRegisterState r; r.address=static_cast<std::uint16_t>(address); r.control=table ? 0x10 : 0;
        check(regs.restore(r),"register seed");
        NativePpuFetchState f; f.pattern_address=static_cast<std::uint16_t>((address*37)&0x1FFF);
        f.pattern_low=static_cast<std::uint16_t>(address*73); f.pattern_high=static_cast<std::uint16_t>(~address);
        f.attribute_low=static_cast<std::uint16_t>(address*17); f.attribute_high=static_cast<std::uint16_t>(address*11);
        f.attribute_latch=address&3; check(fetch.restore(f),"fetch seed");
        check(bus.restore({static_cast<std::uint16_t>(address&0x3FFF),static_cast<std::uint8_t>(address>>3),false,true}),"bus seed");
        seed_reference(fetch,bus,regs,video,cpu);
        for (unsigned dot=1;dot<=8;++dot) {
            bus.set_signals((dot&1)==0,(dot&1)!=0);
            reference::ppu.rd=bus.state().read_enabled; reference::ppu.ale=bus.state().address_enabled;
            step(fetch,bus,regs,cpu,video,dot,false,true,true,{},(address&255)==0);
        }
    }
    // All scanline dots, all ALE/RD combinations, both scanline types,
    // all shift gates, pending-commit combinations, and sprite tile context.
    for (unsigned dot=0;dot<=340;++dot)
    for (unsigned signals=0;signals<4;++signals)
    for (unsigned gates=0;gates<8;++gates)
    for (unsigned commits=0;commits<16;++commits) {
        const unsigned seed=dot*31+signals*259+gates*1021+commits*8191;
        NativePpuRegisterState r; r.address=seed&0x7FFF; r.control=static_cast<std::uint8_t>(seed);
        check(regs.restore(r),"dot register seed");
        NativePpuFetchState f; f.pattern_address=seed&0x1FFF; f.pending_commits=commits;
        f.fetched_byte=seed>>3; f.low_plane=seed>>5; f.high_plane=seed>>7;
        f.attribute=(seed>>1)&3; f.attribute_latch=(seed>>4)&3;
        f.pattern_low=seed*53; f.pattern_high=seed*23; f.attribute_low=seed*37; f.attribute_high=seed*17;
        check(fetch.restore(f),"dot fetch seed");
        check(bus.restore({static_cast<std::uint16_t>(seed&0x3FFF),static_cast<std::uint8_t>(seed>>7),
                           (signals&1)!=0,(signals&2)!=0}),"dot bus seed");
        seed_reference(fetch,bus,regs,video,cpu);
        step(fetch,bus,regs,cpu,video,dot,(gates&4)!=0,(gates&1)!=0,(gates&2)!=0,
             {static_cast<std::uint8_t>(seed),static_cast<std::uint8_t>(seed>>4),static_cast<std::uint8_t>(seed>>9)});
    }
    // Explicit external bus reads include A13 aliases above $3EFF: those
    // select CIRAM, not the internal palette decoder used by CPU $2007.
    for (unsigned wiring=0;wiring<8;++wiring) {
    auto machine=cpu.snapshot(); machine.mapper.control=static_cast<std::uint8_t>(0x0C|(wiring&3)|((wiring&4)<<2));
    machine.mapper.chr_zero=0x17; machine.mapper.chr_one=0x0C; check(cpu.restore(machine),"bus mapper seed");
    for (unsigned address=0;address<16384;++address)
    for (unsigned read=0;read<2;++read) {
        const NativePpuVideoBusState b{static_cast<std::uint16_t>(address),static_cast<std::uint8_t>(address*71),read!=0,false};
        check(bus.restore(b),"external bus seed"); seed_reference(fetch,bus,regs,video,cpu);
        const auto expected=reference::vram_fetch(); const auto actual=bus.fetch(cpu,video);
        check(actual==expected && bus.state().pins==reference::ppu.vbus,"external video bus read mismatch");
        ++bus_reads;
    }
    }
    // Sprite/background PAR is physically shared. Sweep table/size bits,
    // row wrapping, vertical flip and tile parity without sprite-output
    // admission assumptions. The row includes unsigned offscreen values.
    for (unsigned control=0;control<64;++control)
    for (unsigned row=0;row<256;++row)
    for (unsigned flip=0;flip<2;++flip)
    for (unsigned parity=0;parity<2;++parity) {
        auto r=regs.snapshot(); r.control=control; r.address=(row*257)&0x7FFF;
        check(regs.restore(r),"PAR registers");
        auto f=fetch.snapshot(); f.pattern_address=(row*53+control*73)&0x1FFF;
        check(fetch.restore(f),"PAR seed"); seed_reference(fetch,bus,regs,video,cpu);
        const unsigned dot=parity ? 320 : 257;
        const NativePpuSpriteFetch sprite{static_cast<std::uint8_t>(row*2+parity),
                                         static_cast<std::uint8_t>(flip*0x80),
                                         static_cast<std::uint16_t>(row ? 0xFF00|row : 0)};
        reference::ppu.dot=dot; reference::ppu.load_tile=sprite.tile;
        reference::ppu.load_attr=sprite.attributes; reference::ppu.sprite_row=sprite.row;
        reference::par_context(); fetch.select_pattern_context(regs,dot,sprite);
        compare(fetch,bus,regs); ++patterns;
    }
    auto f=fetch.snapshot(); const auto saved=f;
    f.pattern_address=0x2000; check(!fetch.restore(f),"invalid PAR accepted");
    f=saved; f.pending_commits=16; check(!fetch.restore(f),"invalid commits accepted");
    f=saved; f.attribute=4; check(!fetch.restore(f),"invalid attribute accepted");
    f=saved; f.attribute_latch=4; check(!fetch.restore(f),"invalid attribute latch accepted");
    check(fetch.state().pattern_address==saved.pattern_address && fetch.state().pending_commits==saved.pending_commits &&
          fetch.state().attribute==saved.attribute && fetch.state().attribute_latch==saved.attribute_latch,"invalid restore mutated state");
    const auto bs=bus.snapshot(); auto invalid=bs; invalid.pins=0x4000;
    check(!bus.restore(invalid) && bus.state().pins==bs.pins,"invalid bus restore mutated state");
}

std::vector<std::uint8_t> bytes(const char* path) {
    std::ifstream in(path,std::ios::binary); check(static_cast<bool>(in),"cannot open input");
    return {std::istreambuf_iterator<char>(in),std::istreambuf_iterator<char>()};
}

void captures(NativeMemoryBus& cpu,NativePpuMemory& video,const char* path) {
    const auto input=bytes(path); std::size_t at=0;
    auto byte=[&]() { check(at<input.size(),"truncated fixture"); return input[at++]; };
    auto little=[&](unsigned n) { unsigned value=0; for (unsigned i=0;i<n;++i) value|=static_cast<unsigned>(byte())<<(8*i); return value; };
    auto array=[&](auto& data) { for(auto& x:data) x=byte(); };
    for (const char c:std::string("G13PPU1\0",8)) check(byte()==static_cast<std::uint8_t>(c),"fixture header");
    const auto count=little(4); check(count>0,"empty captures");
    for (unsigned index=0;index<count;++index) {
        const auto length=little(2); for(unsigned i=0;i<length;++i) byte();
        byte(); byte(); // CPU X and initial PRG bank: no CPU is executed here.
        auto machine=cpu.snapshot(); array(machine.cpu_ram); array(machine.cartridge_ram);
        machine.mapper.control=byte(); machine.mapper.chr_zero=byte();
        machine.mapper.chr_one=byte(); machine.mapper.program=byte(); check(cpu.restore(machine),"capture mapper");
        NativePpuMemoryState v; array(v.nametables); array(v.palette); array(v.oam); check(video.restore(v),"capture video");
        NativePpuRegisterState r;
        r.control=byte(); r.mask=byte(); r.status=byte(); r.oam_address=byte();
        r.address=little(2); r.temporary_address=little(2); r.second_write=byte()!=0;
        r.fine_x=byte(); r.read_buffer=byte();
        NativePpuRegisters regs; check(regs.restore(r),"capture registers");
        NativePpuFetchPipeline fetch; NativePpuVideoBus bus;
        seed_reference(fetch,bus,regs,video,cpu);
        // Controlled background-only raster, not a recovered FCEUX beam.
        // Prefetch two tiles, then advance 240 lines with ordinary v/t
        // reloads. No CPU writes, sprite evaluation or mask timing is assumed.
        for (unsigned line=0;line<241;++line) {
            const unsigned start=line==0 ? 321 : 0;
            for (unsigned dot=start;dot<=340;++dot) {
                bus.set_signals((dot&1)==0,(dot&1)!=0);
                reference::ppu.rd=bus.state().read_enabled; reference::ppu.ale=bus.state().address_enabled;
                if (dot<=256 || dot>=321) {
                    step(fetch,bus,regs,cpu,video,dot,line==0,true,true,{},dot==6);
                } else {
                    reference::ppu.dot=dot; reference::on_line=true; reference::on_render=true;
                    reference::general_half_dot(); fetch.half_dot(regs,bus,dot,true,true,{}); compare(fetch,bus,regs);
                }
                if (dot==256) { reference::increment_y(); regs.increment_vertical(); }
                if (dot==257) {
                    reference::ppu.v=static_cast<std::uint16_t>((reference::ppu.v&~0x041F)|(r.temporary_address&0x041F));
                    regs.reload_horizontal();
                }
            }
        }
    }
    check(at==input.size(),"trailing fixture bytes");
    std::cout<<count<<" captured mapper/video contexts; ";
}
#ifdef GOLGO_PPU_SPRITES_TEST
std::uint64_t sprite_steps=0,compositions=0,sprite_snapshots=0;

void seed_sprites(const NativePpuSpritePipeline& sprites,const NativePpuFetchPipeline& fetch,
    const NativePpuVideoBus& bus,const NativePpuRegisters& regs,const NativePpuMemory& video,
    const NativeMemoryBus& cpu) {
    seed_reference(fetch,bus,regs,video,cpu);
    auto& p=reference::ppu; const auto& s=sprites.state();
    p.oam=video.state().oam; p.oam_addr=regs.state().oam_address; p.overflow=(regs.state().status&0x20)!=0;
    p.oam2=s.secondary_oam; p.oam2_addr=s.secondary_address; p.oam2_full=s.secondary_full; p.oam2_reset=s.reset_countdown;
    p.eval_tick=s.evaluation_byte; p.eval_wrapped=s.evaluation_wrapped; p.eval_nine=s.ninth_sprite; p.eval_odd_corrupt=s.odd_disable;
    p.sprite_row=s.row; p.oam_buffer_in=s.buffer_input; p.oam_buffer=s.buffer; p.oam_latch=s.cpu_read_latch;
    p.load_tile=s.loading_tile; p.load_attr=s.loading_attributes;
    p.next_has_s0=s.next_has_sprite_zero; p.cur_has_s0=s.current_has_sprite_zero;
    p.oamc_disabled=s.corruption_disabled; p.oamc_disabled_now=s.corruption_disabled_now;
    p.oamc_pending=s.corruption_pending; p.oamc_index=s.corruption_row; p.oamc_reenabled=s.corruption_reenabled;
    p.can_s0hit=s.can_sprite_zero_hit;
    for(unsigned i=0;i<8;++i) {
        p.spr_lo[i]=s.units[i].low_plane; p.spr_hi[i]=s.units[i].high_plane;
        p.spr_attr[i]=s.units[i].attributes; p.spr_x[i]=s.units[i].x;
    }
}

void compare_sprites(const NativePpuSpritePipeline& sprites,const NativePpuFetchPipeline& fetch,
    const NativePpuVideoBus& bus,const NativePpuRegisters& regs,const NativePpuMemory& video) {
    compare(fetch,bus,regs); const auto& p=reference::ppu; const auto& s=sprites.state();
    check(s.secondary_oam==p.oam2 && s.secondary_address==p.oam2_addr && s.secondary_full==p.oam2_full &&
          s.reset_countdown==p.oam2_reset,"secondary OAM mismatch");
    check(s.evaluation_byte==p.eval_tick && s.evaluation_wrapped==p.eval_wrapped && s.ninth_sprite==p.eval_nine &&
          s.odd_disable==p.eval_odd_corrupt && s.row==p.sprite_row,"sprite evaluator mismatch");
    check(s.buffer_input==p.oam_buffer_in && s.buffer==p.oam_buffer && s.cpu_read_latch==p.oam_latch,
          "sprite OAM buffer/latch mismatch");
    check(s.loading_tile==p.load_tile && s.loading_attributes==p.load_attr &&
          s.next_has_sprite_zero==p.next_has_s0 && s.current_has_sprite_zero==p.cur_has_s0,"sprite loading latch mismatch");
    check(s.corruption_disabled==p.oamc_disabled && s.corruption_disabled_now==p.oamc_disabled_now &&
          s.corruption_pending==p.oamc_pending && s.corruption_row==p.oamc_index &&
          s.corruption_reenabled==p.oamc_reenabled,"OAM corruption state mismatch");
    check(s.can_sprite_zero_hit==p.can_s0hit,"sprite-zero admission mismatch");
    check(regs.state().oam_address==p.oam_addr && ((regs.state().status&0x20)!=0)==p.overflow &&
          video.state().oam==p.oam,"primary OAM/address/overflow mismatch");
    for(unsigned i=0;i<8;++i) check(s.units[i].low_plane==p.spr_lo[i] && s.units[i].high_plane==p.spr_hi[i] &&
        s.units[i].attributes==p.spr_attr[i] && s.units[i].x==p.spr_x[i],"sprite output unit mismatch");
}

void sprite_dot(NativePpuSpritePipeline& sprites,NativePpuFetchPipeline& fetch,NativePpuVideoBus& bus,
    NativePpuRegisters& regs,NativePpuMemory& video,const NativeMemoryBus& cpu,
    NativePpuSpriteTiming t,bool background_fetch=false,bool resume=false) {
    auto& p=reference::ppu;
    p.dot=t.dot; p.scanline=t.scanline; p.instant_bg=t.instant_rendering; p.instant_spr=false;
    p.skipped_dot=t.skipped_dot; reference::on_eval=t.evaluation_enabled;
    reference::on_line=t.scanline<240 || t.scanline==261; reference::on_render=t.rendering;
    p.rd=bus.state().read_enabled; p.ale=bus.state().address_enabled;
    p.oam_latch=p.oam_buffer; if(p.oam2_reset>0) --p.oam2_reset;
    sprites.begin_dot();
    if(reference::on_line) {
        reference::sprite_evaluation();
        if(reference::on_eval && (t.dot==63 || t.dot==255 || t.dot==339)) p.oam2_reset=3;
    }
    sprites.evaluate_dot(cpu,video,regs,fetch,bus,t);
    compare_sprites(sprites,fetch,bus,regs,video);
    if(background_fetch && reference::on_line && t.evaluation_enabled && (t.dot<=256 || t.dot>=321)) {
        if(t.dot==0 || t.dot>=337) reference::bg_fetch_tail(); else reference::bg_fetch();
        fetch.fetch_dot(cpu,video,regs,bus,t.dot,t.scanline==261,sprites.fetch_context());
        compare_sprites(sprites,fetch,bus,regs,video);
    }
    if(resume) {
        NativePpuSpritePipeline restored; NativePpuFetchPipeline f; NativePpuVideoBus b; NativePpuRegisters r;
        NativePpuMemory v;
        check(restored.restore(sprites.snapshot()) && f.restore(fetch.snapshot()) && b.restore(bus.snapshot()) &&
              r.restore(regs.snapshot()) && v.restore(video.snapshot()),"sprite snapshot rejected");
        sprites=restored; fetch=f; bus=b; regs=r; video=v; ++sprite_snapshots;
    }
    if(t.dot>=1 && t.dot<=256 && reference::on_line) {
        if(t.scanline<240) {
            p.show_bg=t.rendering; p.show_bg8=true; p.show_spr=t.rendering; p.show_spr8=true;
            p.fine_x=regs.state().fine_x; p.s0hit_pending1=false;
            const auto expected=reference::compute_background_pixel();
            const auto bg=fetch.pixel(p.fine_x,t.dot,p.show_bg,p.show_bg8);
            const auto actual=sprites.compose_pixel(bg,t.dot,p.show_bg,p.show_spr,p.show_spr8,t.skipped_dot);
            check(actual.color==expected.color && actual.palette==expected.palette &&
                  actual.request_sprite_zero_hit==p.s0hit_pending1,"sprite priority/hit mismatch"); ++compositions;
        }
        reference::shift_sprites(); sprites.shift_output(t.rendering,t.skipped_dot);
    }
    reference::general_half_dot();
    fetch.half_dot(regs,bus,t.dot,reference::on_line,t.rendering,sprites.fetch_context());
    sprites.half_dot(t.evaluation_enabled,t.rendering);
    compare_sprites(sprites,fetch,bus,regs,video); ++sprite_steps;
}

NativePpuSpriteState sprite_seed(unsigned seed) {
    NativePpuSpriteState s;
    for(unsigned i=0;i<32;++i) s.secondary_oam[i]=static_cast<std::uint8_t>(seed*13+i*37);
    s.secondary_address=(seed>>2)&31; s.secondary_full=(seed&1)!=0; s.reset_countdown=(seed>>7)&3;
    s.evaluation_byte=(seed>>9)&3; s.evaluation_wrapped=(seed&4)!=0; s.ninth_sprite=(seed&8)!=0;
    s.odd_disable=(seed&16)!=0; s.row=seed*31; s.buffer_input=seed*17; s.buffer=seed*41; s.cpu_read_latch=seed*13;
    s.loading_tile=seed*7; s.loading_attributes=seed*11; s.next_has_sprite_zero=(seed&32)!=0;
    s.current_has_sprite_zero=(seed&64)!=0; s.corruption_pending=(seed&128)!=0;
    s.corruption_row=seed%33; s.corruption_reenabled=(seed&256)!=0; s.can_sprite_zero_hit=(seed&512)!=0;
    for(unsigned i=0;i<8;++i) s.units[i]={static_cast<std::uint8_t>(seed*3+i*17),static_cast<std::uint8_t>(seed*7+i*31),
        static_cast<std::uint8_t>(seed*11+i*5),static_cast<std::uint8_t>(seed*13+i*7)};
    return s;
}

void sprite_sweeps(NativeMemoryBus& cpu,NativePpuMemory& video) {
    NativePpuMemoryState initial=video.snapshot();
    for(unsigned i=0;i<256;++i) initial.oam[i]=static_cast<std::uint8_t>((i*53+(i>>2))&((i&3)==2 ? 0xE3 : 0xFF));
    NativePpuSpritePipeline sprites; NativePpuFetchPipeline fetch; NativePpuVideoBus bus; NativePpuRegisters regs;
    for(unsigned dot=0;dot<=340;++dot)
    for(unsigned flags=0;flags<64;++flags)
    for(unsigned signals=0;signals<4;++signals) {
        const auto seed=dot*1031+flags*257+signals*8191;
        auto s=sprite_seed(seed); s.corruption_disabled=(flags&8)!=0; s.corruption_disabled_now=(flags&16)!=0;
        check(sprites.restore(s) && video.restore(initial),"sprite sweep seed");
        NativePpuRegisterState r; r.address=seed&0x7FFF; r.control=seed; r.oam_address=seed>>4; r.fine_x=seed&7;
        check(regs.restore(r),"sprite register seed");
        NativePpuFetchState f; f.pattern_address=seed&0x1FFF; f.pending_commits=(seed>>5)&15;
        f.fetched_byte=seed; f.pattern_low=seed*17; f.pattern_high=seed*23;
        check(fetch.restore(f) && bus.restore({static_cast<std::uint16_t>(seed&0x3FFF),static_cast<std::uint8_t>(seed>>8),
              (signals&1)!=0,(signals&2)!=0}),"sprite bus seed");
        seed_sprites(sprites,fetch,bus,regs,video,cpu);
        sprite_dot(sprites,fetch,bus,regs,video,cpu,{dot,(flags&32)!=0 ? 261u : (seed%240),
            (flags&1)!=0,(flags&2)!=0,(flags&4)!=0,(seed&1024)!=0},false,(seed&255)==0);
        check(regs.state().io_latch==0,"internal OAM stepping drove CPU IO latch");
    }
    // Every scanline/Y pair and height, with both ordinary selection and
    // secondary-OAM-full overflow selection at the first even evaluator dot.
    for(unsigned line=0;line<240;++line)
    for(unsigned y=0;y<256;++y)
    for(unsigned variant=0;variant<4;++variant) {
        NativePpuSpriteState s; s.buffer=y; s.secondary_full=(variant&1)!=0;
        check(sprites.restore(s) && video.restore(initial),"range seed");
        NativePpuRegisterState r; r.control=(variant&2)!=0 ? 0x20 : 0; check(regs.restore(r),"range registers");
        check(fetch.restore({}) && bus.restore({}),"range fetch seed");
        seed_sprites(sprites,fetch,bus,regs,video,cpu);
        sprite_dot(sprites,fetch,bus,regs,video,cpu,{66,line,true,true,true,false});
    }
    // Exhaust tile values, both sprite sizes/tables, both flips and the
    // critical row boundaries through all eight output-unit loading groups.
    for(unsigned tile=0;tile<256;++tile)
    for(unsigned row:{0u,7u,8u,15u,16u,255u,65535u})
    for(unsigned flips=0;flips<4;++flips)
    for(unsigned control:{0u,8u,0x20u,0x28u}) {
        NativePpuSpriteState s;
        for(unsigned i=0;i<8;++i) {
            s.secondary_oam[i*4]=static_cast<std::uint8_t>(127-row);
            s.secondary_oam[i*4+1]=static_cast<std::uint8_t>(tile);
            s.secondary_oam[i*4+2]=static_cast<std::uint8_t>(flips<<6);
            s.secondary_oam[i*4+3]=static_cast<std::uint8_t>(i*29);
        }
        check(sprites.restore(s) && video.restore(initial),"load seed");
        NativePpuRegisterState r; r.control=control; r.address=0x735F; check(regs.restore(r),"load registers");
        check(fetch.restore({}) && bus.restore({}),"load fetch seed");
        seed_sprites(sprites,fetch,bus,regs,video,cpu);
        for(unsigned dot=257;dot<=320;++dot) {
            bus.set_signals((dot&1)==0,(dot&1)!=0);
            sprite_dot(sprites,fetch,bus,regs,video,cpu,{dot,127,true,true,true,false},false,dot==262 && (tile&31)==0);
        }
    }
    // Output priority and hit edges: every dot, mask/skip combination and
    // competing output slot. Pixel backgrounds are independently seeded.
    for(unsigned dot=1;dot<=256;++dot)
    for(unsigned flags=0;flags<128;++flags)
    for(unsigned slot=0;slot<8;++slot) {
        NativePpuSpriteState s; s.current_has_sprite_zero=(flags&16)!=0; s.can_sprite_zero_hit=(flags&32)!=0;
        s.units[slot]={static_cast<std::uint8_t>((flags&1)!=0 ? 0x80 : 0),
            static_cast<std::uint8_t>((flags&2)!=0 ? 0x80 : 0),static_cast<std::uint8_t>(flags),
            static_cast<std::uint8_t>((flags&4)!=0 ? 1 : 0)};
        check(sprites.restore(s) && fetch.restore({}) && bus.restore({}),"pixel seed");
        seed_sprites(sprites,fetch,bus,regs,video,cpu);
        auto& p=reference::ppu; p.dot=dot; p.scanline=0; p.show_bg=(flags&8)!=0;
        p.show_bg8=true; p.show_spr=(flags&64)!=0; p.show_spr8=(flags&4)==0; p.skipped_dot=(flags&1)!=0;
        p.bg_lo=0x8000; p.bg_hi=0; p.attr_lo=0x80; p.attr_hi=0;
        const auto expected=reference::compute_background_pixel();
        const auto actual=sprites.compose_pixel(p.show_bg ? NativePpuBackgroundPixel{1,1} : NativePpuBackgroundPixel{},
            dot,p.show_bg,p.show_spr,p.show_spr8,p.skipped_dot);
        check(actual.color==expected.color && actual.palette==expected.palette &&
            actual.request_sprite_zero_hit==p.s0hit_pending1 && sprites.state().can_sprite_zero_hit==p.can_s0hit,
            "exhaustive sprite composition mismatch"); ++compositions;
    }
    const auto before=sprites.snapshot();
    for(unsigned bad=0;bad<4;++bad) {
        auto s=before;
        if(bad==0) s.secondary_address=32;
        if(bad==1) s.reset_countdown=4;
        if(bad==2) s.evaluation_byte=4;
        if(bad==3) s.corruption_row=33;
        check(!sprites.restore(s),"invalid sprite snapshot accepted");
        check(sprites.state().secondary_address==before.secondary_address && sprites.state().reset_countdown==before.reset_countdown &&
            sprites.state().evaluation_byte==before.evaluation_byte && sprites.state().corruption_row==before.corruption_row,
            "invalid sprite snapshot mutated state");
    }
}

void sprite_captures(NativeMemoryBus& cpu,NativePpuMemory& video,const char* path) {
    const auto input=bytes(path); std::size_t at=0;
    auto byte=[&]() { check(at<input.size(),"truncated sprite fixture"); return input[at++]; };
    auto little=[&](unsigned n) { unsigned value=0; for(unsigned i=0;i<n;++i) value|=static_cast<unsigned>(byte())<<(8*i); return value; };
    auto array=[&](auto& data) { for(auto& x:data) x=byte(); };
    for(const char c:std::string("G13PPU1\0",8)) check(byte()==static_cast<std::uint8_t>(c),"sprite fixture header");
    const auto count=little(4); check(count>0,"empty sprite captures");
    for(unsigned index=0;index<count;++index) {
        const auto length=little(2); for(unsigned i=0;i<length;++i) byte();
        byte(); byte(); auto machine=cpu.snapshot(); array(machine.cpu_ram); array(machine.cartridge_ram);
        machine.mapper.control=byte(); machine.mapper.chr_zero=byte(); machine.mapper.chr_one=byte(); machine.mapper.program=byte();
        check(cpu.restore(machine),"sprite captured mapper");
        NativePpuMemoryState v; array(v.nametables); array(v.palette); array(v.oam); check(video.restore(v),"sprite captured video");
        NativePpuRegisterState r; r.control=byte(); r.mask=byte(); r.status=byte(); r.oam_address=byte();
        r.address=little(2); r.temporary_address=little(2); r.second_write=byte()!=0; r.fine_x=byte(); r.read_buffer=byte();
        NativePpuRegisters regs; check(regs.restore(r),"sprite captured registers");
        NativePpuSpritePipeline sprites; NativePpuFetchPipeline fetch; NativePpuVideoBus bus;
        seed_sprites(sprites,fetch,bus,regs,video,cpu);
        // Controlled pre-render/visible raster. Internal sprite state starts
        // empty; captured primary OAM and mapper are retained independently.
        for(unsigned line=0;line<241;++line) {
            const unsigned scanline=line==0 ? 261 : line-1;
            for(unsigned dot=0;dot<=340;++dot) {
                if(scanline==261 && dot==1) { sprites.arm_sprite_zero_hit(); reference::ppu.can_s0hit=true; }
                // Explicit controlled signal events, not emulated $2001
                // instruction timing: exercise stop, delayed disable and
                // both restart-corruption policies through actual hooks.
                if(scanline==20 && dot==65) {
                    sprites.note_rendering_disabled(true); reference::ppu.oamc_disabled_now=true;
                }
                if(scanline==20 && dot==67) {
                    sprites.note_rendering_disabled(false); reference::ppu.oamc_disabled=true;
                }
                if(scanline==20 && dot==73 && (index&1)!=0) {
                    sprites.note_corruption_suppressed_on_restart(); reference::ppu.oamc_reenabled=true;
                }
                const bool enabled=!(scanline==20 && dot>=67 && dot<73);
                bus.set_signals((dot&1)==0,(dot&1)!=0);
                sprite_dot(sprites,fetch,bus,regs,video,cpu,{dot,scanline,enabled,enabled,enabled,false},true,(dot&63)==6);
                if(dot==256) { reference::increment_y(); regs.increment_vertical(); }
                if(dot==257) { reference::ppu.v=static_cast<std::uint16_t>((reference::ppu.v&~0x041F)|(r.temporary_address&0x041F)); regs.reload_horizontal(); }
            }
        }
    }
    check(at==input.size(),"trailing sprite fixture bytes");
    std::cout<<count<<" captured sprite/video contexts; ";
}
#endif
} // namespace

int main(int argc,char** argv) {
    try {
        check(argc==2 || argc==4,"expected ROM and optional --native-ppu-fetch-captures fixture");
        const auto rom=bytes(argv[1]);
        check(rom.size()==16+131072+131072 && rom[0]=='N' && rom[1]=='E' && rom[2]=='S' && rom[3]==0x1A &&
              rom[4]==8 && rom[5]==16 && (rom[6]&4)==0,"unexpected cartridge layout");
        const std::vector<std::uint8_t> prg(rom.begin()+16,rom.begin()+16+131072);
        reference::hw_cart.chr.assign(rom.begin()+16+131072,rom.end());
        auto image=std::make_shared<const NativeCartridgeImage>(prg,reference::hw_cart.chr);
        NoDevices devices; NativeMemoryBus cpu(image,devices); NativePpuMemory video;
        if (argc==4) {
#ifdef GOLGO_PPU_SPRITES_TEST
            check(std::string(argv[2])=="--native-ppu-sprite-captures","unknown command");
            sprite_captures(cpu,video,argv[3]);
#else
            check(std::string(argv[2])=="--native-ppu-fetch-captures","unknown command");
            captures(cpu,video,argv[3]);
#endif
        } else {
            NativePpuMemoryState v; for(unsigned i=0;i<v.nametables.size();++i) v.nametables[i]=static_cast<std::uint8_t>(i*29+(i>>5));
            check(video.restore(v),"video seed");
#ifdef GOLGO_PPU_SPRITES_TEST
            sprite_sweeps(cpu,video);
#else
            sweeps(cpu,video);
#endif
        }
#ifdef GOLGO_PPU_SPRITES_TEST
        std::cout<<sprite_steps<<" sprite dot/half-dot comparisons; "<<compositions<<" compositions; "<<sprite_snapshots<<" mid-dot snapshots\n";
#else
        std::cout<<steps<<" fetch/half-dot comparisons; "<<pixels<<" pixel comparisons; "<<snapshots
                 <<" mid-fetch snapshots; "<<patterns<<" sprite PAR selections; "<<bus_reads<<" external bus reads\n";
#endif
    } catch(const std::exception& e) { std::cerr<<e.what()<<'\n'; return 1; }
}
