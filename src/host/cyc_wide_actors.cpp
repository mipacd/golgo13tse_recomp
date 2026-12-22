#include "wide_actors.hpp"
#include "edge_fill.hpp"
#include "wide_projectiles.hpp"
#include "wide_flight.hpp"
#include "cpu6502.h"
#include "cyc_mod.h"
#include "hw_internal.h"
#include "mod_function_hooks.h"
#include "mod_savestate.h"
#include <array>
#include <algorithm>
#include <cstring>
#include <cstdlib>

namespace golgo::host {
namespace {
constexpr int left_margin = 336, plane_width = 896;
struct WideActorState {
    std::array<std::uint8_t,64> entered{};
    std::array<std::uint16_t,plane_width*240> pixels{};
    std::uint8_t room = 255;
    std::array<std::uint8_t,240> frame_records{};
    std::uint8_t frame_count = 0;
} state;
bool enabled = false;
bool rom(unsigned address,std::uint8_t& value);
unsigned rom_word(unsigned address);
int signed_offset(std::uint8_t value) { return value<128 ? value : static_cast<int>(value)-256; }
std::uint8_t read(std::uint16_t address) { return cyc_mod_peek(address); }
unsigned word(std::uint16_t address) { return read(address) | read(address+1)<<8; }
void store(std::uint16_t address,unsigned value) { cyc_mod_poke(address,static_cast<std::uint8_t>(value)); }
bool scrolling() {
    const auto phase = hw.ram[0x14], bank = hw.ram[0xFB];
    return enabled && !cyc_mod_isolated() && phase>=3 && phase<=5 && (bank==0 || bank==6);
}
int camera() { return hw.ram[0x18]*256+hw.ram[0x19]; }
int actor_world_x(unsigned record) { return (read(record+9)&15)*256+read(record+10); }
bool in_view(int world_x,int padding=16) {
    const int scroll = camera();
    const auto layout = screen_layout(aspect_ratio(),true,scroll,wide_room_width(),hw.ram[0x14]==4);
    const int left = scroll-layout.native_x;
    return world_x>=left-padding && world_x<left+layout.width+padding;
}
int keep_actor(std::uint16_t) {
    if (!scrolling()) return 0;
    const auto record = word(0);
    if (record<0x310 || record>0x3F0 || (read(record)&0x80) || read(record+11)>=232 || !in_view(actor_world_x(record))) return 0;
    // Replaces only the hidden-object retirement test, not explicit death or
    // script-end removals. Keep the original flags and native visibility bit.
    cpu.y=0; cpu.a=0; cpu.z=1; cpu.n=0;
    return 1;
}
int suppress_duplicate(std::uint16_t) {
    if (!scrolling() || state.room!=hw.ram[0x17]) return 0;
    const auto offset = read(read(8) ? 0x103 : 0x102);
    return offset>=4 && !(offset&3) && state.entered[(offset-4)/4] ? 1 : 0;
}
int spawn_visible(std::uint16_t) {
    if (!scrolling()) return 0;
    if (state.room!=hw.ram[0x17]) { state.room=hw.ram[0x17]; state.entered.fill(0); }
    const auto list = word(static_cast<std::uint16_t>(0xB500+hw.ram[0x17]*2));
    if (list<0x8000 || list>=0xC000) return 0;
    const int scroll=camera();
    CycModRegs original{}; cyc_mod_regs(&original);
    std::array<std::uint8_t,16> scratch{};
    for (unsigned i=0;i<scratch.size();++i) scratch[i]=read(i);
    const auto left_cursor=read(0x102), right_cursor=read(0x103);
    for (unsigned i=0;i<63;++i) {
        const unsigned offset=4+i*4;
        const auto coordinate=read(list+offset+1);
        if (coordinate>=0xFE) break;
        const int world_x=coordinate*16;
        if (!in_view(world_x,0)) { state.entered[i]=0; continue; }
        if (state.entered[i] || (world_x>=scroll && world_x<scroll+256) || read(0x301)>=9) continue;
        const auto marker=read(list+offset+3);
        bool duplicate=false;
        for (unsigned slot=0;marker && slot<read(0x301);++slot)
            if (read(0x317+slot*16)==marker) duplicate=true;
        if (duplicate) { state.entered[i]=1; continue; }
        // These original initializers deliberately return before writing a
        // record on the wrong frame parity. $8117 still reserves a slot in
        // that case; treating the reservation as a completed wide spawn loses
        // the wave forever and can leave a stale ground object in the air.
        // Retry the added-area entry on its eligible frame instead.
        const unsigned selector=read(list+offset);
        const unsigned target=word(static_cast<std::uint16_t>(0x8158+((selector*2)&255)));
        const bool odd=read(0x10)&1;
        if (((target==0x8668 || target==0x877B) && odd) || (target==0x8708 && !odd)) continue;
        // Run the game's own initializer at a virtual edge. Its stored world
        // coordinates remain genuine; the real camera and caller are restored.
        const bool right=world_x>=scroll+256;
        const int virtual_camera=right ? world_x-256 : world_x;
        store(0,list); store(1,list>>8); store(8,right ? 1 : 0);
        store(right ? 0x103 : 0x102,offset);
        store(0x18,virtual_camera>>8); store(0x19,virtual_camera);
        const auto count=read(0x301);
        auto registers=original;
        const bool ok=cyc_mod_call_commit(0x8117,&registers);
        store(0x18,scroll>>8); store(0x19,scroll);
        if (ok && read(0x301)>count) {
            state.entered[i]=1;
            for (unsigned slot=count;slot<read(0x301) && slot<15;++slot) {
                const auto record=static_cast<std::uint16_t>(0x310+slot*16);
                const int x=actor_world_x(record)-scroll;
                if (x<0 || x>=256) store(record,read(record)&0x7F);
            }
        }
        if (!ok) break; // The call is atomic: a rejected initializer commits nothing.
    }
    for (unsigned i=0;i<scratch.size();++i) store(i,scratch[i]);
    store(0x102,left_cursor); store(0x103,right_cursor);
    cyc_mod_set_regs(&original);
    return 0; // Retain the original native-edge spawn pass as well.
}
constexpr int previous_bytes=4+1+64+plane_width*240*2;
constexpr int bytes=previous_bytes+241;
constexpr int old_plane_bytes=69+712*240*2;
constexpr int wa03_plane_bytes=69+864*240*2;
int save(std::uint8_t* output,int capacity) {
    if (capacity<bytes) return -1;
    std::memcpy(output,"WA05",4); output[4]=state.room;
    std::memcpy(output+5,state.entered.data(),64);
    std::memcpy(output+69,state.pixels.data(),state.pixels.size()*2);
    output[previous_bytes]=state.frame_count;
    std::memcpy(output+previous_bytes+1,state.frame_records.data(),240);
    return bytes;
}
int validate(const std::uint8_t* data,int length) {
    if (!length) return 1;
    if (!data) return 0;
    const bool current=length==bytes && (!std::memcmp(data,"WA05",4) || !std::memcmp(data,"WA04",4));
    const bool old3=length==wa03_plane_bytes+241 && !std::memcmp(data,"WA03",4);
    const bool old2=length==old_plane_bytes+241 && !std::memcmp(data,"WA02",4);
    const bool old1=length==old_plane_bytes && !std::memcmp(data,"WA01",4);
    if (!current && !old3 && !old2 && !old1) return 0;
    const int plane_end=current ? previous_bytes : old3 ? wa03_plane_bytes : old_plane_bytes;
    if (!old1 && data[plane_end]>15) return 0;
    for (unsigned i=5;i<69;++i) if (data[i]>1) return 0;
    for (int i=69;i<plane_end;i+=2) {
        std::uint16_t value; std::memcpy(&value,data+i,2);
        if (value>4095) return 0;
    }
    return 1;
}
int load(const std::uint8_t* data,int length) {
    if (!validate(data,length)) return 0;
    state={};
    if (!length) return 1;
    state.room=data[4]; std::memcpy(state.entered.data(),data+5,64);
    const bool current=length==bytes;
    if (current) std::memcpy(state.pixels.data(),data+69,state.pixels.size()*2);
    else {
        const bool old3=length==wa03_plane_bytes+241;
        const int old_width=old3 ? 864 : 712, shift=old3 ? 32 : 184;
        for (unsigned y=0;y<240;++y)
            std::memcpy(state.pixels.data()+y*plane_width+shift,data+69+y*old_width*2,old_width*2);
    }
    if (current || length==wa03_plane_bytes+241 || length==old_plane_bytes+241) {
        const int at=current ? previous_bytes : length==wa03_plane_bytes+241 ? wa03_plane_bytes : old_plane_bytes;
        state.frame_count=data[at];
        std::memcpy(state.frame_records.data(),data+at+1,240);
    }
    if (std::memcmp(data,"WA05",4) && state.room<128) {
        // Old captures may mark a parity-skipped initializer as complete.
        // Reconsider only those entries after import. Live marker matching
        // in spawn_visible prevents duplicating an aircraft already present.
        const auto list=rom_word(0xB500+state.room*2);
        for (unsigned i=0;list && i<63;++i) {
            std::uint8_t coordinate=255,selector=0;
            if (!rom(list+5+i*4,coordinate) || coordinate>=254 || !rom(list+4+i*4,selector)) break;
            const auto target=rom_word(0x8158+((selector*2)&255));
            if (target==0x8668 || target==0x877B) state.entered[i]=0;
        }
    }
    return 1;
}
struct Registration {
    Registration() {
        if (!nes_mod_register_function_entry_plugin("golgo.wide.spawn",0x801F,spawn_visible) ||
            !nes_mod_register_function_entry_plugin("golgo.wide.duplicate",0x8117,suppress_duplicate) ||
            !nes_mod_register_function_entry_plugin("golgo.wide.retain",0x8B08,keep_actor) ||
            !nes_mod_register_savestate_hook("golgo.wide-actors",save,load) ||
            !nes_mod_register_savestate_validator("golgo.wide-actors",validate)) std::abort();
    }
} registration;
bool rom(unsigned address,std::uint8_t& value) {
    if (address<0x8000 || address>=0xC000 || !hw_cart.prg || hw_cart.prg_len<7*16384) return false;
    value=hw_cart.prg[6*16384+(address&0x3FFF)]; return true;
}
unsigned rom_word(unsigned address) {
    std::uint8_t low,high;
    return rom(address,low) && rom(address+1,high) ? low | high<<8 : 0;
}
}
bool wide_actor_hitbox(std::uint16_t record,ActorHitbox& result) {
    result={};
    if (record<0x310 || record>0x3F0 || (record&15) || !(read(record)&64)) return false;
    const auto list=rom_word(0xA800+(read(record)&63)*2);
    if (list<0x8000 || list>=0xC000) return false;
    const auto image=rom_word(list+(read(record+5)&31)*2);
    if (image<0x8000 || image>=0xBFFF) return false;
    std::uint8_t extent=0;
    // $C355 copies this byte to record+15 only when the native renderer
    // draws the actor. Hidden actors may have zero or a stale prior extent.
    if (!rom(image+1,extent) || !extent) return false;
    result={actor_world_x(record),read(record+11),(extent&15)*4,(extent>>4)*4};
    return true;
}
void enable_wide_actors(bool value) {
    if (value && !enabled) state.pixels.fill(0);
    enabled=value;
    enable_wide_projectiles(value);
    enable_wide_flight(value);
    for (const char* id : {"golgo.wide.spawn","golgo.wide.duplicate","golgo.wide.retain"})
        nes_mod_set_function_hook_enabled(id,value);
}
int wide_room_width() {
    const unsigned record=hw.ram[0x2C] | hw.ram[0x2D]<<8;
    if (!hw_cart.prg || hw_cart.prg_len<16384 || record<0x8000 || record+2>=0xC000) return 4096;
    return scenery_view_width(hw.ram[0x14],hw.ram[0x17],((hw_cart.prg[(record+2)&0x3FFF]&15)+1)*256);
}
void reset_wide_actors() { state={}; reset_wide_projectiles(); reset_wide_flight(); }
void begin_wide_actor_frame() {
    begin_wide_projectile_frame();
    begin_wide_flight_frame();
    // CPU OAM is prepared with these records for the next DMA. Freeze the
    // same animation/world positions for the extended sprite plane, rather
    // than observing the following AI update partway through the picture.
    state.frame_count=enabled ? static_cast<std::uint8_t>(std::min<unsigned>(hw.ram[0x301],15)) : 0;
    std::memcpy(state.frame_records.data(),hw.ram+0x310,240);
}
void capture_wide_actor_row(unsigned y,int scroll) {
    auto* pixels=state.pixels.data()+y*plane_width;
    std::fill_n(pixels,plane_width,0);
    if (!enabled || y>=240 || !hw_cart.chr) return;
    capture_wide_projectile_row(y,scroll,left_margin,plane_width,pixels);
    capture_wide_flight_row(y,scroll,left_margin,plane_width,pixels);
    const auto count=state.frame_count;
    for (unsigned slot=0;slot<count;++slot) {
        const auto* record=state.frame_records.data()+slot*16;
        if (!(record[0]&0x40)) continue;
        const int x=((record[9]&15)*256+record[10])-scroll;
        const auto list=rom_word(0xA800+(record[0]&63)*2);
        const auto image=rom_word(list+(record[5]&31)*2);
        std::uint8_t sprites;
        if (!rom(image,sprites)) continue;
        sprites &= 31;
        if (!sprites) continue;
        for (unsigned sprite=0;sprite<sprites;++sprite) {
            std::uint8_t dy,tile,attr,dx;
            const auto address=image+2+sprite*4;
            if (!rom(address,dy) || !rom(address+1,tile) || !rom(address+2,attr) || !rom(address+3,dx)) continue;
            int row=static_cast<int>(y)-(record[11]+signed_offset(dy)+1);
            if (row<0 || row>=16) continue;
            if (attr&0x80) row=15-row;
            const unsigned pattern=(tile&1)*4096+(tile&254)*16+(row/8)*16+(row&7);
            const auto low=hw_cart_chr_index(pattern), high=hw_cart_chr_index(pattern+8);
            if (low>=hw_cart.chr_len || high>=hw_cart.chr_len) continue;
            for (int pixel=0;pixel<8;++pixel) {
                const int carry=unsigned(record[11])+dy>255 ? 1 : 0;
                const int destination=x+signed_offset(dx)+carry+pixel+left_margin;
                if (destination<0 || destination>=plane_width || (pixels[destination]&0x200)) continue;
                const unsigned bit=attr&0x40 ? pixel : 7-pixel;
                const unsigned color=((hw_cart.chr[low]>>bit)&1) | (((hw_cart.chr[high]>>bit)&1)<<1);
                if (!color) continue;
                unsigned palette=ppu.palette[16+(attr&3)*4+color]&63;
                if (ppu.greyscale) palette &= 0x30;
                pixels[destination]=static_cast<std::uint16_t>(palette | ppu.emphasis<<6 | 0x200 |
                    (attr&0x20 ? 0x400 : 0) | (!(record[0]&0x80) ? 0x800 : 0));
            }
        }
    }
}
void present_wide_actor_row(unsigned y,int native_x,int width,const bool* opaque,std::uint32_t* output) {
    for (int x=0;x<width;++x) {
        const int source=x-native_x+left_margin;
        if (source<0 || source>=plane_width) continue;
        const auto value=state.pixels[y*plane_width+source];
        // A hidden origin can still have sprite components crossing into the
        // native area. Draw those as well, until the original renderer takes
        // over the object, so crossing the old boundary never cuts it in half.
        if (x>=native_x && x<native_x+256 && !(value&0x800)) continue;
        if ((value&0x200) && (!(value&0x400) || !opaque[x])) output[x]=hw_palette_argb[value&511];
    }
}
}
