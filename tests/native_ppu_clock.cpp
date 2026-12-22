#include "native_ppu.hpp"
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
struct NoDevices final : NativeBusDevices {
    std::uint8_t read_io(NativeMemoryBus&,std::uint16_t,std::uint8_t) override { throw std::runtime_error("unexpected CPU IO"); }
    void write_io(NativeMemoryBus&,NativeIoWrite) override { throw std::runtime_error("unexpected CPU IO"); }
    std::optional<std::uint8_t> peek_ppu_memory(const NativeMemoryBus&,std::uint16_t) const override { return {}; }
    void wait_for_vblank(NativeMemoryBus&) override { throw std::runtime_error("not a semantic host"); }
    void wait_for_sprite_zero_hit(NativeMemoryBus&) override { throw std::runtime_error("not a semantic host"); }
    void elapse_cpu_cycles(NativeMemoryBus&,std::uint16_t) override { throw std::runtime_error("not a semantic host"); }
};

namespace reference {
struct CycLine { std::uint16_t v; std::uint8_t fine_x,ctrl,mask; };
struct { unsigned align=0,tick=0; std::uint8_t data_bus=0; } hw;
struct { unsigned port=0; std::uint64_t dots=0; } hw_zapper;
struct { unsigned line=0,extra_scanlines=0; bool active=false; } hw_extra_timing;
unsigned hw_observe_line=0;
bool hw_observe_hit=false,hw_frame_done=false,hw_frame_end_hit=false,hw_isolated=false;
bool cyc_background_enabled=false;
std::uint8_t cyc_background_pipe[4]{};
using WriteHook=void(*)(unsigned,std::uint16_t,std::uint8_t,unsigned);
WriteHook content_write_hook=nullptr;
struct Cart {
    unsigned chr_ciram=0;
    std::uint32_t chr_off[8]{};
    bool chr_write[8]{},watch_cpu=false,clock_late=false;
    std::vector<std::uint8_t> chr;
} hw_cart;
NativeMapperState mapper;
std::uint64_t master_ticks=0,frames=0;
bool sampled_nmi=false,pending_nmi=false;
static bool hw_pal() { return false; }
static int hw_prerender_line() { return 261; }
static void hw_cart_ppu_rd(bool) {}
static void hw_cart_ppu_addr(std::uint16_t) {}
static void hw_cart_ppu_data_read() {}
static void hw_cart_cpu_clock() {}
static void hw_cart_cpu_clock_late() {}
static void clock_cpu_devices() {}
static void apu_sample_irq() {}
static void run_pal_tick(unsigned) { throw std::runtime_error("PAL outside this oracle"); }
static void cyc_render_background_output(unsigned,unsigned,bool) {}
static void hw_zapper_pixel(int,int,std::uint16_t) {}
static bool ppu_nmi_output();
static void cpu_nmi_input(bool level) {
    if(level && !sampled_nmi) pending_nmi=true; sampled_nmi=level;
}
static unsigned hw_cart_ciram_a10(std::uint16_t address) {
    constexpr unsigned pages[4][4]={{0,0,0,0},{1,1,1,1},{0,1,0,1},{0,0,1,1}};
    return pages[mapper.control&3][(address>>10)&3]*1024;
}
static bool hw_cart_nt_read(std::uint16_t,bool,std::uint8_t*) { return false; }
static bool hw_cart_nt_write(std::uint16_t,std::uint8_t) { return false; }
static std::uint32_t hw_cart_chr_index(std::uint16_t address) {
    const unsigned bank=(mapper.control&0x10) ? (address<0x1000 ? mapper.chr_zero : mapper.chr_one) :
        ((mapper.chr_zero&0x1E)|(address>>12));
    return (bank&31)*4096+(address&4095);
}
static std::uint8_t hw_cart_chr_read(std::uint16_t address) { return hw_cart.chr[hw_cart_chr_index(address)]; }
#include "ppu_clock_reference.hpp"
static bool ppu_nmi_output() { return ppu.nmi_enable && ppu.vblank; }
void account_frame() { if(hw_frame_end_hit) { ++frames; hw_frame_end_hit=false; } }
void ticks(unsigned count) {
    while(count--) { hw_clock_run_ticks(1); if(hw.tick==12) hw.tick=0; account_frame(); }
}
} // namespace reference

void seed_reference(const NativePpu& native,const NativeMemoryBus& cpu) {
    auto& p=reference::ppu; p={}; const auto& c=native.clock(); const auto& r=native.registers().state();
    reference::hw.align=c.alignment; reference::hw.tick=c.cpu_tick;
    reference::master_ticks=c.master_ticks; reference::frames=c.completed_frames;
    reference::sampled_nmi=c.sampled_nmi; reference::pending_nmi=c.pending_nmi;
    reference::hw_frame_end_hit=false; reference::mapper=cpu.state().mapper;
    p.scanline=c.scanline; p.dot=c.dot; p.odd_frame=c.odd_frame; p.skipped_dot=c.skipped_dot;
    p.nmi_enable=(r.control&0x80)!=0; p.inc32=(r.control&4)!=0; p.sprite16=(r.control&0x20)!=0;
    p.sprite_table=(r.control&8)!=0; p.bg_table=(r.control&0x10)!=0;
    p.greyscale=c.grayscale; p.emphasis=c.emphasis; p.show_bg8=c.show_left_background; p.show_spr8=c.show_left_sprites;
    p.show_bg=c.show_background; p.show_spr=c.show_sprites; p.eval_bg=c.evaluate_background; p.eval_spr=c.evaluate_sprites;
    p.instant_bg=c.instant_background; p.instant_spr=c.instant_sprites; p.render_count=c.rendering_dots;
    p.w2001_value=c.mask_value; p.w2001_delay=c.mask_delay; p.w2001_oam_delay=c.mask_oam_delay;
    p.w2001_emph_delay=c.mask_color_delay; p.w2001_was_rendering=c.mask_was_rendering;
    p.w2005_value=c.scroll_value; p.w2005_delay=c.scroll_delay; p.w2006_delay=c.address_delay;
    p.copy_v=c.address_copy.landed; p.w2006_old_v=c.address_copy.old_address; p.w2006_value=c.address_copy.new_address;
    p.v=r.address; p.t=r.temporary_address; p.fine_x=r.fine_x; p.addr_latch=r.second_write;
    p.vblank=(r.status&0x80)!=0; p.s0hit=(r.status&0x40)!=0; p.overflow=(r.status&0x20)!=0;
    p.s0hit_late=c.late_sprite_zero; p.overflow_late=c.late_overflow;
    p.s0hit_pending1=c.hit_pending_first; p.s0hit_pending2=c.hit_pending_second;
    p.vset=c.vset; p.vset_latch1=c.vset_first; p.vset_latch2=c.vset_second;
    p.vblank_pending=c.vblank_pending; p.read2002=c.status_read_pending;
    p.io_bus=r.io_latch; p.io_decay_clock=c.io_decay_clock; p.io_decay_next=c.io_next_deadline;
    std::copy(c.io_deadlines.begin(),c.io_deadlines.end(),p.io_decay_deadline);
    p.read_buffer=r.read_buffer; p.oam_addr=r.oam_address;
    const auto& b=native.video_bus().state(); p.vbus=b.pins; p.octal_latch=b.address_latch; p.ale=b.address_enabled; p.rd=b.read_enabled; p.wr=b.write_enabled;
    const auto& d=native.data_port().state(); reference::sm_rest=d.resting;
    p.rd_sr=d.read_request; p.wr_sr=d.write_request;
    for(unsigned i=0;i<5;++i) { p.rl[i]=d.read_latches[i]; p.wl[i]=d.write_latches[i]; }
    p.pd_rb=d.read_buffer_strobe; p.rd_ale=d.read_address_enable; p.wr_ale=d.write_address_enable;
    p.db_par=d.data_to_pattern; p.tstep_latch=d.write_increment_latch; p.blnk_latch=d.blanked; p.pal_enable=d.palette_enabled; p.write_data=d.write_data;
    const auto& f=native.fetch().state(); p.par_chr=f.pattern_address; p.fetch_data=f.fetched_byte; p.commit=f.pending_commits;
    p.lo_plane=f.low_plane; p.hi_plane=f.high_plane; p.attribute=f.attribute; p.attr_latch=f.attribute_latch;
    p.bg_lo=f.pattern_low; p.bg_hi=f.pattern_high; p.attr_lo=f.attribute_low; p.attr_hi=f.attribute_high;
    const auto& s=native.sprites().state(); std::copy(s.secondary_oam.begin(),s.secondary_oam.end(),p.oam2);
    p.oam2_addr=s.secondary_address; p.oam2_full=s.secondary_full; p.oam2_reset=s.reset_countdown;
    p.eval_tick=s.evaluation_byte; p.eval_wrapped=s.evaluation_wrapped; p.eval_nine=s.ninth_sprite; p.eval_odd_corrupt=s.odd_disable;
    p.sprite_row=s.row; p.oam_buffer_in=s.buffer_input; p.oam_buffer=s.buffer; p.oam_latch=s.cpu_read_latch;
    for(unsigned i=0;i<8;++i) { p.spr_lo[i]=s.units[i].low_plane; p.spr_hi[i]=s.units[i].high_plane; p.spr_attr[i]=s.units[i].attributes; p.spr_x[i]=s.units[i].x; }
    p.load_tile=s.loading_tile; p.load_attr=s.loading_attributes; p.next_has_s0=s.next_has_sprite_zero;
    p.cur_has_s0=s.current_has_sprite_zero; p.can_s0hit=s.can_sprite_zero_hit;
    p.oamc_disabled=s.corruption_disabled; p.oamc_disabled_now=s.corruption_disabled_now; p.oamc_pending=s.corruption_pending;
    p.oamc_reenabled=s.corruption_reenabled; p.oamc_index=s.corruption_row;
    p.palc_disabled=c.palette_disabled; p.palc_v_left=c.palette_address_left;
    std::copy(c.color_pipeline.begin(),c.color_pipeline.end(),p.color);
    const auto& m=native.memory().state(); std::copy(m.nametables.begin(),m.nametables.end(),p.ciram);
    std::copy(m.palette.begin(),m.palette.end(),p.palette); std::copy(m.oam.begin(),m.oam.end(),p.oam);
    std::copy(native.frame().indices.begin(),native.frame().indices.end(),reference::hw_frame_index);
    std::copy(native.frame().background_opaque.begin(),native.frame().background_opaque.end(),reference::hw_frame_bg);
    for(unsigned i=0;i<240;++i) { const auto& l=native.frame().lines[i]; reference::hw_frame_lines[i]={l.address,l.fine_x,l.control,l.mask}; }
    reference::dot_kind=static_cast<std::uint8_t>(c.dot_path);
}

std::uint64_t comparisons=0,accesses=0,snapshots=0,frame_checks=0;
void compare(const NativePpu& n,bool full_frame=false) {
    const auto& p=reference::ppu; const auto& c=n.clock(); const auto& r=n.registers().state();
    auto eq=[&](auto a,auto b,const char* label) {
        if(a!=b) { std::cerr<<"at tick "<<c.master_ticks<<" beam "<<c.scanline<<':'<<c.dot<<" "<<label<<" native "<<+a<<" original "<<+b<<'\n'; throw std::runtime_error(label); }
    };
#define E(a,b) eq(a,b,#a)
    E(c.dot,p.dot); E(c.scanline,p.scanline); E(c.odd_frame,p.odd_frame); E(c.skipped_dot,p.skipped_dot);
    E(c.cpu_tick,reference::hw.tick); E(c.master_ticks,reference::master_ticks); E(c.completed_frames,reference::frames);
    E(c.sampled_nmi,reference::sampled_nmi); E(c.pending_nmi,reference::pending_nmi);
    E(static_cast<unsigned>(c.dot_path),reference::dot_kind);
    E((r.control&0x80)!=0,p.nmi_enable); E((r.control&4)!=0,p.inc32); E((r.control&0x20)!=0,p.sprite16);
    E((r.control&8)!=0,p.sprite_table); E((r.control&0x10)!=0,p.bg_table);
    E(c.grayscale,p.greyscale); E(c.emphasis,p.emphasis); E(c.show_left_background,p.show_bg8); E(c.show_left_sprites,p.show_spr8);
    E(c.show_background,p.show_bg); E(c.show_sprites,p.show_spr); E(c.evaluate_background,p.eval_bg); E(c.evaluate_sprites,p.eval_spr);
    E(c.instant_background,p.instant_bg); E(c.instant_sprites,p.instant_spr); E(c.rendering_dots,p.render_count);
    E(c.mask_value,p.w2001_value); E(c.mask_delay,p.w2001_delay); E(c.mask_oam_delay,p.w2001_oam_delay);
    E(c.mask_color_delay,p.w2001_emph_delay); E(c.mask_was_rendering,p.w2001_was_rendering);
    E(c.scroll_value,p.w2005_value); E(c.scroll_delay,p.w2005_delay); E(c.address_delay,p.w2006_delay);
    E(c.address_copy.landed,p.copy_v); E(c.address_copy.old_address,p.w2006_old_v); E(c.address_copy.new_address,p.w2006_value);
    E(r.address,p.v); E(r.temporary_address,p.t); E(r.fine_x,p.fine_x); E(r.second_write,p.addr_latch);
    E((r.status&0x80)!=0,p.vblank); E((r.status&0x40)!=0,p.s0hit); E((r.status&0x20)!=0,p.overflow);
    E(c.late_sprite_zero,p.s0hit_late); E(c.late_overflow,p.overflow_late); E(c.hit_pending_first,p.s0hit_pending1); E(c.hit_pending_second,p.s0hit_pending2);
    E(c.vset,p.vset); E(c.vset_first,p.vset_latch1); E(c.vset_second,p.vset_latch2); E(c.vblank_pending,p.vblank_pending); E(c.status_read_pending,p.read2002);
    E(r.io_latch,p.io_bus); E(c.io_decay_clock,p.io_decay_clock); E(c.io_next_deadline,p.io_decay_next);
    check(std::equal(c.io_deadlines.begin(),c.io_deadlines.end(),p.io_decay_deadline),"IO deadlines"); E(r.read_buffer,p.read_buffer); E(r.oam_address,p.oam_addr);
    const auto& b=n.video_bus().state(); E(b.pins,p.vbus&0x3FFF); E(b.address_latch,p.octal_latch); E(b.read_enabled,p.rd); E(b.address_enabled,p.ale); E(b.write_enabled,p.wr);
    const auto& d=n.data_port().state(); E(d.resting,reference::sm_rest); E(d.read_request,p.rd_sr); E(d.write_request,p.wr_sr);
    for(unsigned i=0;i<5;++i) { E(d.read_latches[i],p.rl[i]); E(d.write_latches[i],p.wl[i]); }
    E(d.read_buffer_strobe,p.pd_rb); E(d.read_address_enable,p.rd_ale); E(d.write_address_enable,p.wr_ale); E(d.data_to_pattern,p.db_par);
    E(d.write_increment_latch,p.tstep_latch); E(d.blanked,p.blnk_latch); E(d.palette_enabled,p.pal_enable); E(d.write_data,p.write_data);
    const auto& f=n.fetch().state(); E(f.pattern_address,p.par_chr); E(f.fetched_byte,p.fetch_data); E(f.pending_commits,p.commit);
    E(f.low_plane,p.lo_plane); E(f.high_plane,p.hi_plane); E(f.attribute,p.attribute); E(f.attribute_latch,p.attr_latch);
    E(f.pattern_low,p.bg_lo); E(f.pattern_high,p.bg_hi); E(f.attribute_low,p.attr_lo); E(f.attribute_high,p.attr_hi);
    const auto& s=n.sprites().state(); check(std::equal(s.secondary_oam.begin(),s.secondary_oam.end(),p.oam2),"secondary OAM");
    E(s.secondary_address,p.oam2_addr); E(s.secondary_full,p.oam2_full); E(s.reset_countdown,p.oam2_reset); E(s.evaluation_byte,p.eval_tick);
    E(s.evaluation_wrapped,p.eval_wrapped); E(s.ninth_sprite,p.eval_nine); E(s.odd_disable,p.eval_odd_corrupt); E(s.row,p.sprite_row);
    E(s.buffer_input,p.oam_buffer_in); E(s.buffer,p.oam_buffer); E(s.cpu_read_latch,p.oam_latch);
    for(unsigned i=0;i<8;++i) { E(s.units[i].low_plane,p.spr_lo[i]); E(s.units[i].high_plane,p.spr_hi[i]); E(s.units[i].attributes,p.spr_attr[i]); E(s.units[i].x,p.spr_x[i]); }
    E(s.loading_tile,p.load_tile); E(s.loading_attributes,p.load_attr); E(s.next_has_sprite_zero,p.next_has_s0); E(s.current_has_sprite_zero,p.cur_has_s0); E(s.can_sprite_zero_hit,p.can_s0hit);
    E(s.corruption_disabled,p.oamc_disabled); E(s.corruption_disabled_now,p.oamc_disabled_now); E(s.corruption_pending,p.oamc_pending);
    E(s.corruption_reenabled,p.oamc_reenabled); E(s.corruption_row,p.oamc_index); E(c.palette_disabled,p.palc_disabled); E(c.palette_address_left,p.palc_v_left);
    check(std::equal(c.color_pipeline.begin(),c.color_pipeline.end(),p.color),"color pipeline");
    const auto& m=n.memory().state(); check(std::equal(m.nametables.begin(),m.nametables.end(),p.ciram),"CIRAM");
    check(std::equal(m.palette.begin(),m.palette.end(),p.palette),"palette"); check(std::equal(m.oam.begin(),m.oam.end(),p.oam),"OAM");
    if(c.scanline<240) {
        const auto& line=n.frame().lines[c.scanline]; const auto& original=reference::hw_frame_lines[c.scanline];
        E(line.address,original.v); E(line.fine_x,original.fine_x); E(line.control,original.ctrl); E(line.mask,original.mask);
        if(c.dot>=1 && c.dot<=256) E(n.frame().background_opaque[c.scanline*256+c.dot-1],reference::hw_frame_bg[c.scanline*256+c.dot-1]);
        if(c.dot>=4 && c.dot<=259) E(n.frame().indices[c.scanline*256+c.dot-4],reference::hw_frame_index[c.scanline*256+c.dot-4]);
    }
    if(full_frame) {
        check(std::equal(n.frame().indices.begin(),n.frame().indices.end(),reference::hw_frame_index),"complete frame indices");
        check(std::equal(n.frame().background_opaque.begin(),n.frame().background_opaque.end(),reference::hw_frame_bg),"complete frame opacity"); ++frame_checks;
    }
    E(r.mask,static_cast<std::uint8_t>(p.greyscale|(p.show_bg8<<1)|(p.show_spr8<<2)|(p.show_bg<<3)|(p.show_spr<<4)|(p.emphasis<<5)));
#undef E
    ++comparisons;
}

void tick(NativePpu& n,const NativeMemoryBus& cpu,unsigned count,bool each=true) {
    if(each) while(count--) { reference::ticks(1); n.run_master_ticks(cpu,1); compare(n); }
    else { reference::ticks(count); n.run_master_ticks(cpu,count); compare(n,true); }
}

void access(NativePpu& n,const NativeMemoryBus& cpu,NativePpuRegister reg,int value,std::uint8_t previous=0) {
    // Controlled device-handler slot at tick one. NativeMachine tests use
    // the original CPU bus slot at tick zero and finish complete cycles.
    if(n.clock().cpu_tick!=1) tick(n,cpu,(13-n.clock().cpu_tick)%12);
    if(value<0) {
        const auto expected=reference::ppu_read(static_cast<std::uint16_t>(0x2000+static_cast<unsigned>(reg)));
        const auto actual=n.read_register(cpu,reg); check(actual==expected,"CPU register result");
    } else {
        reference::hw.data_bus=previous;
        reference::ppu_write(static_cast<std::uint16_t>(0x2000+static_cast<unsigned>(reg)),static_cast<std::uint8_t>(value));
        n.write_register(cpu,reg,static_cast<std::uint8_t>(value),previous);
    }
    reference::account_frame(); compare(n,true); ++accesses;
}

std::vector<std::uint8_t> bytes(const char* path) {
    std::ifstream in(path,std::ios::binary); check(static_cast<bool>(in),"cannot open input");
    return {std::istreambuf_iterator<char>(in),std::istreambuf_iterator<char>()};
}

void sweeps(NativePpu& n,NativeMemoryBus& cpu) {
    for(unsigned align=0;align<4;++align) {
        n.power_on(align); reference::hw.align=align; reference::hw.tick=0; reference::master_ticks=0;
        reference::frames=0; reference::sampled_nmi=reference::pending_nmi=false; reference::hw_frame_end_hit=false;
        reference::mapper=cpu.state().mapper; reference::ppu_power_on(); compare(n,true);
        tick(n,cpu,256); access(n,cpu,NativePpuRegister::Control,0xB0,0x13); access(n,cpu,NativePpuRegister::Mask,0x1E,0x82);
        tick(n,cpu,3*341*262*4);
        auto saved=std::make_unique<NativePpuSnapshot>(n.snapshot());
        auto restored=std::make_unique<NativePpu>(); check(restored->restore(*saved),"clock snapshot rejected");
        n=*restored; ++snapshots; tick(n,cpu,1024); compare(n,true);
    }
    auto base=std::make_unique<NativePpuSnapshot>(n.snapshot());
    for(unsigned align=0;align<4;++align)
    for(unsigned value=0;value<256;++value)
    for(unsigned which=0;which<8;++which)
    for(unsigned position=0;position<4;++position)
    for(unsigned toggle=0;toggle<2;++toggle) {
        auto& s=*base; s.clock.alignment=align; s.clock.cpu_tick=1;
        s.clock.dot=position==1 ? 256 : position==3 ? 339 : 0;
        s.clock.scanline=position<2 ? 0 : position==2 ? 241 : 261;
        s.clock.mask_delay=s.clock.mask_oam_delay=s.clock.mask_color_delay=0;
        s.clock.scroll_delay=s.clock.address_delay=0; s.clock.address_copy.landed=false;
        s.registers.address=(value*257)&0x7FFF; s.registers.temporary_address=(value*73)&0x7FFF;
        s.registers.second_write=toggle!=0; s.registers.io_latch=value; s.registers.read_buffer=value^0xA5;
        s.registers.status=static_cast<std::uint8_t>((value&7)<<5);
        s.bus.pins=static_cast<std::uint16_t>((value&1)!=0 ? 0x3F00|(value&31) : value*31);
        s.clock.io_decay_clock=0; s.clock.io_deadlines.fill(1786830); s.clock.io_next_deadline=1786830;
        check(n.restore(s),"register-matrix seed"); seed_reference(n,cpu);
        access(n,cpu,static_cast<NativePpuRegister>(which),value,static_cast<std::uint8_t>(value*73+0xA5));
        tick(n,cpu,24,false);
        access(n,cpu,static_cast<NativePpuRegister>(which),-1);
    }
    // Read-sensitive vblank/pre-render edges and palette corruption trigger
    // positions, with all alignments and old bus bytes at the register boundary.
    for(unsigned align=0;align<4;++align)
    for(unsigned line:{0u,240u,241u,260u,261u})
    for(unsigned dot:{0u,1u,2u,63u,64u,255u,256u,257u,339u,340u})
    for(unsigned mode=0;mode<8;++mode) {
        auto& s=*base; s.clock.alignment=align; s.clock.cpu_tick=1; s.clock.dot=dot; s.clock.scanline=line;
        s.clock.palette_disabled=(mode&1)!=0; s.clock.palette_address_left=(mode&2)!=0;
        s.registers.address=static_cast<std::uint16_t>(0x3F00|(mode*3));
        s.clock.show_background=s.clock.show_sprites=true; s.clock.show_left_background=s.clock.show_left_sprites=true;
        s.clock.grayscale=false; s.clock.emphasis=0; s.registers.mask=0x1E;
        s.clock.io_decay_clock=100; for(unsigned i=0;i<8;++i) s.clock.io_deadlines[i]=101+(i&1); s.clock.io_next_deadline=101;
        check(n.restore(s),"edge seed"); seed_reference(n,cpu);
        access(n,cpu,(mode&4)!=0 ? NativePpuRegister::Status : NativePpuRegister::Mask,(mode&4)!=0 ? -1 : 0,0xFF);
        tick(n,cpu,48); access(n,cpu,NativePpuRegister::Mask,0xFF,0); tick(n,cpu,48);
    }
    auto saved=std::make_unique<NativePpuSnapshot>(n.snapshot());
    auto invalid=std::make_unique<NativePpuSnapshot>(*saved);
    for(unsigned bad=0;bad<8;++bad) {
        *invalid=*saved;
        if(bad==0) invalid->clock.dot=341;
        if(bad==1) invalid->clock.alignment=4;
        if(bad==2) invalid->clock.cpu_tick=12;
        if(bad==3) invalid->registers.fine_x=8;
        if(bad==4) invalid->sprites.secondary_address=32;
        if(bad==5) invalid->frame.indices[123]=512;
        if(bad==6) invalid->frame.background_opaque[456]=2;
        if(bad==7) invalid->clock.address_delay=6;
        check(!n.restore(*invalid),"invalid connected snapshot accepted"); compare(n,true);
    }
}
void captures(NativePpu& n,NativeMemoryBus& cpu,const char* path) {
    const auto input=bytes(path); std::size_t at=0;
    auto byte=[&]() { check(at<input.size(),"truncated clock fixture"); return input[at++]; };
    auto little=[&](unsigned size) { unsigned value=0; for(unsigned i=0;i<size;++i) value|=static_cast<unsigned>(byte())<<(8*i); return value; };
    auto array=[&](auto& values) { for(auto& value:values) value=byte(); };
    for(const char c:std::string("G13PPU1\0",8)) check(byte()==static_cast<std::uint8_t>(c),"clock fixture header");
    const auto count=little(4); check(count>0,"empty clock fixtures");
    for(unsigned index=0;index<count;++index) {
        const auto length=little(2); for(unsigned i=0;i<length;++i) byte(); byte(); byte();
        auto machine=cpu.snapshot(); array(machine.cpu_ram); array(machine.cartridge_ram);
        machine.mapper.control=byte(); machine.mapper.chr_zero=byte(); machine.mapper.chr_one=byte(); machine.mapper.program=byte();
        check(cpu.restore(machine),"clock capture mapper");
        auto captured=std::make_unique<NativePpuSnapshot>();
        array(captured->memory.nametables); array(captured->memory.palette); array(captured->memory.oam);
        auto& r=captured->registers; r.control=byte(); r.mask=byte(); r.status=byte(); r.oam_address=byte();
        r.address=little(2); r.temporary_address=little(2); r.second_write=byte()!=0; r.fine_x=byte(); r.read_buffer=byte();
        auto& c=captured->clock; c.scanline=261;
        c.show_background=c.evaluate_background=c.instant_background=(r.mask&8)!=0;
        c.show_sprites=c.evaluate_sprites=c.instant_sprites=(r.mask&16)!=0;
        c.show_left_background=(r.mask&2)!=0; c.show_left_sprites=(r.mask&4)!=0;
        c.grayscale=(r.mask&1)!=0; c.emphasis=r.mask>>5; c.mask_value=r.mask;
        c.rendering_dots=(r.mask&0x18)!=0 ? 5 : 0;
        c.late_sprite_zero=(r.status&0x40)!=0; c.late_overflow=(r.status&0x20)!=0;
        captured->bus.pins=r.address&0x3FFF; captured->bus.address_latch=static_cast<std::uint8_t>(r.address);
        for(unsigned alignment=0;alignment<4;++alignment) {
            c.alignment=alignment;
            check(n.restore(*captured),"clock capture seed"); seed_reference(n,cpu); compare(n,true);
            tick(n,cpu,1024);
            // Controlled handler intervals, scheduled here at tick one.
            // This script is controlled device input, not restored game code.
            for(unsigned op=0;op<32;++op) {
                const auto reg=static_cast<NativePpuRegister>(op&7);
                const int value=op%3==0 ? -1 : static_cast<std::uint8_t>(op*73+index);
                access(n,cpu,reg,value,static_cast<std::uint8_t>(op*29+alignment));
                if(op%7==0) {
                    auto saved=std::make_unique<NativePpuSnapshot>(n.snapshot());
                    auto resumed=std::make_unique<NativePpu>(); check(resumed->restore(*saved),"captured clock snapshot rejected");
                    n=*resumed; ++snapshots;
                }
                if(op%11==0) {
                    check(n.take_nmi_edge()==reference::pending_nmi,"NMI edge consume mismatch"); reference::pending_nmi=false;
                }
                tick(n,cpu,17);
            }
            tick(n,cpu,2*341*262*4); compare(n,true);
        }
    }
    check(at==input.size(),"trailing clock fixture bytes");
    std::cout<<count<<" captured video contexts x four alignments; ";
}
} // namespace

int main(int argc,char** argv) {
    try {
        check(argc==2 || argc==4,"expected ROM and optional clock fixture"); const auto rom=bytes(argv[1]);
        check(rom.size()==16+131072+131072 && rom[0]=='N' && rom[1]=='E' && rom[2]=='S' && rom[3]==0x1A && rom[4]==8 && rom[5]==16 && (rom[6]&4)==0,"unexpected ROM");
        const std::vector<std::uint8_t> prg(rom.begin()+16,rom.begin()+16+131072);
        reference::hw_cart.chr.assign(rom.begin()+16+131072,rom.end());
        auto image=std::make_shared<const NativeCartridgeImage>(prg,reference::hw_cart.chr);
        NoDevices devices; NativeMemoryBus cpu(image,devices); auto native=std::make_unique<NativePpu>();
        if(argc==4) {
            check(std::string(argv[2])=="--native-ppu-clock-captures","unknown clock command"); captures(*native,cpu,argv[3]);
        } else sweeps(*native,cpu);
        std::cout<<comparisons<<" full-state comparisons; "<<accesses<<" timed register accesses; "<<snapshots
                 <<" connected snapshots; "<<frame_checks<<" complete frame-buffer checks\n";
    } catch(const std::exception& e) { std::cerr<<e.what()<<'\n'; return 1; }
}
