// Original-device oracle scaffold, shared by machine and startup checks.
namespace reference {
enum HwCycleKind { HW_READ, HW_WRITE, HW_FETCH, HW_IDLE };
HwCycleKind observed_cycle_kind=HW_READ;
enum { HW_MIRROR_SCREEN_A, HW_MIRROR_SCREEN_B, HW_MIRROR_VERTICAL, HW_MIRROR_HORIZONTAL };
constexpr std::uint32_t MMC5_PRG_OPEN = 0x80000000;
constexpr unsigned NES_FDS_MAPPER = 20;
struct CycLine { std::uint16_t v; std::uint8_t fine_x, ctrl, mask; };
struct CpuBus {
    unsigned align=0, tick=0;
    std::uint64_t cycles=0;
    std::uint16_t cpu_addr=0;
    std::uint8_t data_bus=0, internal_bus=0, data_driven=0, irq_line=0;
    bool cpu_reading=true;
    std::uint8_t ram[2048]{};
} hw;
struct { unsigned port=0; std::uint64_t dots=0,light_until=0; bool trigger=false; } hw_zapper;
struct { unsigned line=0,extra_scanlines=0; bool active=false; } hw_extra_timing;
struct { unsigned phase=0; } hw_region_timing;
struct Mapper {
    std::uint8_t shift=0,shift_count=0,ctrl=12,chr0=0,chr1=0,prg=0,a12=0;
    std::uint64_t last_write_cycle=0;
};
struct Cartridge {
    unsigned mapper=1,chr_ciram=0,prg_slots=32,chr_pages=128,wram_len=8192;
    unsigned mirroring=0,wram_bank=0;
    bool watch_cpu=false,clock_late=false,wram_readable=true,wram_writable=true;
    struct { unsigned submapper=0; bool vertical=false; } info;
    std::uint32_t prg_off[8]{},chr_off[8]{};
    bool chr_write[8]{};
    Mapper m;
    std::vector<std::uint8_t> prg,chr;
    std::uint8_t wram[8192]{};
} hw_cart;
struct { bool on=true; float pulse_mix[31]{},tnd_mix[203]{}; } audio;
unsigned hw_observe_line=0,hw_dma_stalls=0;
bool hw_observe_hit=false,hw_frame_done=false,hw_frame_end_hit=false,hw_isolated=false;
bool cyc_background_enabled=false,cyc_trace_enabled=false,cpu_opcode_fetch=false;
unsigned hw_isolated_cycles=0,hw_isolated_budget=0,hw_isolated_io_writes=0;
std::uint8_t cyc_background_pipe[4]{};
using WriteHook=void(*)(unsigned,std::uint16_t,std::uint8_t,unsigned);
WriteHook content_write_hook=nullptr;
std::uint64_t master_ticks=0,frames=0,apu_cycles=0;
bool sampled_nmi=false,pending_nmi=false;
static bool hw_pal() { return false; }
static int hw_prerender_line() { return 261; }
static void hw_cart_ppu_rd(bool) {}
static void hw_cart_ppu_addr(std::uint16_t) {}
static void hw_cart_ppu_data_read() {}
static void hw_cart_cpu_clock() {}
static void hw_cart_cpu_clock_late() {}
static void run_pal_tick(unsigned) { throw std::runtime_error("PAL outside machine test"); }
static void cyc_render_background_output(unsigned,unsigned,bool) {}
static void hw_zapper_pixel(int,int,std::uint16_t) {}
static void cyc_trace_dma(bool) {}
using AccessObserver=void(*)(std::uint16_t,std::uint8_t,bool);
AccessObserver access_observer=nullptr;
static void cyc_trace_access(std::uint16_t a,std::uint8_t v,bool w) { if(access_observer) access_observer(a,v,w); }
using CycleObserver=void(*)(bool,std::uint8_t);
CycleObserver cycle_observer=nullptr;
static void cyc_trace_cycle_end(bool done,std::uint8_t v) { if(cycle_observer) cycle_observer(done,v); }
static void hw_cart_cpu_read_snoop(std::uint16_t,std::uint8_t) {}
static void hw_code_store(std::uint8_t* ptr,unsigned,std::uint8_t v) { *ptr=v; }
static bool hw_cart_irq() { return false; }
static bool ppu_nmi_output();
static void clock_cpu_devices();
void apu_cycle(); void apu_sample_irq();
std::uint8_t apu_read_status(); std::uint8_t apu_read_controller(int);
std::uint8_t hw_bus_read(std::uint16_t); void hw_bus_write(std::uint16_t,std::uint8_t);
bool hw_oam_dma_active();
static void mmc1_write(std::uint16_t,std::uint8_t);
static void record_irq_sample() {}
void (*nmi_observer)(bool)=nullptr;
static void cpu_nmi_input(bool level) {
    if(nmi_observer) nmi_observer(level);
    if (level && !sampled_nmi) pending_nmi=true;
    sampled_nmi=level;
}
static void account_frame() { if(hw_frame_end_hit) { ++frames; hw_frame_end_hit=false; } }
static unsigned hw_cart_ciram_a10(std::uint16_t address) {
    constexpr unsigned pages[4][4]={{0,0,0,0},{1,1,1,1},{0,1,0,1},{0,0,1,1}};
    return pages[hw_cart.mirroring][(address>>10)&3]*1024;
}
static bool hw_cart_nt_read(std::uint16_t,bool,std::uint8_t*) { return false; }
static bool hw_cart_nt_write(std::uint16_t,std::uint8_t) { return false; }
static std::uint32_t hw_cart_chr_index(std::uint16_t address) {
    return hw_cart.chr_off[(address>>10)&7]+(address&1023);
}
static std::uint8_t hw_cart_chr_read(std::uint16_t address) { return hw_cart.chr[hw_cart_chr_index(address)]; }
static std::uint8_t hw_cart_prg_read(std::uint16_t address) { return hw_cart.prg[hw_cart.prg_off[(address>>12)&7]+(address&4095)]; }
static bool hw_cart_cpu_read(std::uint16_t address,std::uint8_t* value) {
    if(address<0x6000 || !hw_cart.wram_readable) return false;
    *value=hw_cart.wram[address&8191]; return true;
}
static void hw_cart_cpu_write(std::uint16_t address,std::uint8_t value) {
    if(address>=0x8000) mmc1_write(address,value);
    else if(address>=0x6000 && hw_cart.wram_writable) hw_cart.wram[address&8191]=value;
}
#include "machine_reference.hpp"
static bool ppu_nmi_output() { return ppu.nmi_enable && ppu.vblank; }
bool hw_oam_dma_active() { return apu.oam_dma!=0; }

void power_on(unsigned alignment) {
    hw={}; hw.align=alignment;
    hw_cart.m={}; std::memset(hw_cart.wram,0,sizeof(hw_cart.wram)); mmc1_reset();
    ppu_power_on(); apu_power_on();
    master_ticks=frames=apu_cycles=0; sampled_nmi=pending_nmi=false;
    hw_frame_end_hit=hw_frame_done=false; hw_dma_stalls=0;
    for(unsigned i=0;i<2048;++i) hw.ram[i]=((i&2)==0)!=((i&31)>=16) ? 0xF0 : 0x0F;
    if(alignment==2) ppu_half_dot();
    apu_cycle(); ++apu_cycles; hw.tick=1; master_ticks=1;
}
} // namespace reference
