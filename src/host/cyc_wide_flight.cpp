#include "wide_flight.hpp"
#include "wide_actors.hpp"
#include "edge_fill.hpp"
#include "cyc_mod.h"
#include "hw_internal.h"
#include "mod_function_hooks.h"
#include "mod_savestate.h"
#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstring>

namespace golgo::host {
namespace {
// The ROM keeps helicopter X in $023B, an eight-bit OAM anchor. Own the
// widescreen coordinate separately; RAM remains a safe native projection.
struct FlightState {
    int x=24,frame_x=24;
    std::uint8_t room=255,frame_proxy=0,last_proxy=0;
    bool ready=false,frame_ready=false;
    std::array<std::uint8_t,20> sprites{};
} flight;
bool enabled=false;
int camera() { return hw.ram[0x18]*256+hw.ram[0x19]; }
ScreenLayout layout(int scroll) { return screen_layout(aspect_ratio(),true,scroll,wide_room_width(),true); }
bool active() {
    return enabled && !cyc_mod_isolated() && hw.ram[0x14]==4 &&
        (hw.ram[0xFB]==0 || hw.ram[0xFB]==6) && layout(camera()).extended;
}
void write(unsigned address,unsigned value) { cyc_mod_poke(static_cast<std::uint16_t>(address),static_cast<std::uint8_t>(value)); }
int signed_byte(unsigned byte) { return byte<128 ? static_cast<int>(byte) : static_cast<int>(byte)-256; }
int move_player(std::uint16_t routine) {
    if (!active()) return 0;
    const auto view=layout(camera());
    const bool fresh=!flight.ready || flight.room!=hw.ram[0x17];
    int x=fresh ? 24 : flight.x;
    const auto buttons=hw.ram[0x10B],old_x=hw.ram[0x23B];
    if (camera()>=wide_room_width()-view.width) {
        // $F61E supplies Right on odd game ticks to $CDE0/$D0AB. At the
        // visible right boundary that cadence belongs to the flyby, independently of
        // player input and the projected anchor's previous value. Inferring
        // it from a RAM delta loses steps when other engine work adjusts X.
        if (hw.ram[0x10]&1) ++x;
        // The native camera can still travel inside the clamped wide view;
        // waiting for page $0F adds an apparent stall before the flyby.
    } else x+=(buttons&64) ? -2 : (buttons&128) ? 1 : 0;
    x=std::clamp(x,24,view.width-32);
    const int proxy=std::clamp(x-view.native_x,24,224);
    write(0x23B,proxy); write(0x10B,buttons&63);
    CycModRegs regs{}; cyc_mod_regs(&regs);
    const bool ok=cyc_mod_call_commit(routine,&regs);
    write(0x10B,buttons);
    if (!ok) { write(0x23B,old_x); return 0; }
    flight.x=x; flight.room=hw.ram[0x17]; flight.ready=true; flight.last_proxy=proxy;
    cyc_mod_set_regs(&regs); return 1;
}
int contact(std::uint16_t routine) {
    if (!active() || !flight.ready || flight.room!=hw.ram[0x17]) return 0;
    const auto flag=hw.ram[0x119];
    write(0x119,0); // Avoid collisions with the clamped native proxy.
    CycModRegs regs{}; cyc_mod_regs(&regs);
    const bool ok=cyc_mod_call_commit(routine,&regs);
    write(0x119,flag);
    if (!ok) return 0;
    if (flag && hw.ram[0x11A]<224) {
        const int x=wide_player_world_x()+signed_byte((hw.ram[0x11B]-hw.ram[0x23B])&255);
        const int y=hw.ram[0x11A],extent=hw.ram[0x11C];
        for (unsigned i=0;i<std::min<unsigned>(hw.ram[0x301],15);++i) {
            const unsigned address=0x310+i*16;
            ActorHitbox box;
            if (wide_actor_hitbox(static_cast<std::uint16_t>(address),box) &&
                x<box.x+box.width && x+(extent&15)*4>=box.x &&
                y<box.y+box.height && y+(extent>>4)*4>=box.y)
                write(address+4,hw.ram[address+4]|flag);
        }
    }
    cyc_mod_set_regs(&regs); return 1;
}
constexpr int bytes=33;
int save(std::uint8_t* out,int capacity) {
    if (capacity<bytes) return -1;
    std::memcpy(out,"WF02",4); out[4]=flight.ready; out[5]=flight.frame_ready;
    out[6]=flight.room; out[7]=flight.frame_proxy;
    out[8]=flight.x; out[9]=flight.x>>8; out[10]=flight.frame_x; out[11]=flight.frame_x>>8;
    std::memcpy(out+12,flight.sprites.data(),20); out[32]=flight.last_proxy; return bytes;
}
int validate(const std::uint8_t* in,int length) {
    return !length || (in && ((length==bytes && !std::memcmp(in,"WF02",4)) ||
        (length==32 && !std::memcmp(in,"WF01",4))) && in[4]<=1 && in[5]<=1 &&
        (in[8]|in[9]<<8)<=560 && (in[10]|in[11]<<8)<=560);
}
int load(const std::uint8_t* in,int length) {
    if (!validate(in,length)) return 0;
    flight={}; if (!length) return 1;
    flight.ready=in[4]; flight.frame_ready=in[5]; flight.room=in[6]; flight.frame_proxy=in[7];
    flight.x=in[8]|in[9]<<8; flight.frame_x=in[10]|in[11]<<8;
    flight.last_proxy=length==bytes ? in[32] : in[7];
    std::memcpy(flight.sprites.data(),in+12,20); return 1;
}
struct Registration {
    Registration() {
        if (!nes_mod_register_function_entry_plugin("golgo.wide.flight-movement",0xF39E,move_player) ||
            !nes_mod_register_function_entry_plugin("golgo.wide.flight-contact",0xF804,contact) ||
            !nes_mod_register_savestate_hook("golgo.wide-flight",save,load) ||
            !nes_mod_register_savestate_validator("golgo.wide-flight",validate)) std::abort();
    }
} registration;
}
void enable_wide_flight(bool value) {
    enabled=value;
    for (const char* id : {"golgo.wide.flight-movement","golgo.wide.flight-contact"}) nes_mod_set_function_hook_enabled(id,value);
}
void reset_wide_flight() { flight={}; }
// frame_ready is latched before raster capture. The audio tick temporarily
// maps bank five during scanlines, without changing the gameplay picture.
bool wide_flight_picture() { return enabled && flight.frame_ready && flight.room==hw.ram[0x17] && hw.ram[0x14]==4; }
int wide_player_world_x() {
    return active() && flight.ready && flight.room==hw.ram[0x17] ? camera()-layout(camera()).native_x+flight.x : camera()+hw.ram[0x23B];
}
void begin_wide_flight_frame() {
    flight.frame_ready=active() && flight.ready && flight.room==hw.ram[0x17];
    if (hw.ram[0x14]!=4) flight.ready=false;
    flight.frame_x=flight.x; flight.frame_proxy=hw.ram[0x23B];
    std::memcpy(flight.sprites.data(),hw.ram+0x238,20);
}
void capture_wide_flight_row(unsigned y,int scroll,int margin,int width,std::uint16_t* pixels) {
    if (!wide_flight_picture() || !hw_cart.chr || !ppu.show_spr) return;
    const auto view=layout(scroll);
    // Keep the captured coordinate inside the currently selected canvas.
    const int anchor=std::clamp(flight.frame_x,24,view.width-32)-view.native_x;
    for (unsigned i=0;i<20;i+=4) {
        const auto* sprite=flight.sprites.data()+i;
        int row=int(y)-sprite[0]-1; if (row<0 || row>=16) continue;
        const auto tile=sprite[1],attr=sprite[2];
        if (attr&128) row=15-row;
        const unsigned pattern=(tile&1)*4096+(tile&254)*16+(row/8)*16+(row&7);
        const auto low=hw_cart_chr_index(pattern),high=hw_cart_chr_index(pattern+8);
        if (low>=hw_cart.chr_len || high>=hw_cart.chr_len) continue;
        for (int x=0;x<8;++x) {
            const int at=anchor+signed_byte((sprite[3]-flight.frame_proxy)&255)+margin+x;
            if (at<0 || at>=width || (pixels[at]&512)) continue;
            const int bit=attr&64 ? x : 7-x;
            const unsigned color=((hw_cart.chr[low]>>bit)&1)|(((hw_cart.chr[high]>>bit)&1)<<1);
            if (!color) continue;
            unsigned palette=ppu.palette[16+(attr&3)*4+color]&63;
            if (ppu.greyscale) palette&=48;
            pixels[at]=static_cast<std::uint16_t>(palette|ppu.emphasis<<6|512|2048|(attr&32 ? 1024 : 0));
        }
    }
}
}
