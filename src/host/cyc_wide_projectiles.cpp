#include "wide_projectiles.hpp"
#include "difficulty.hpp"
#include "input_feedback.hpp"
#include "wide_actors.hpp"
#include "wide_flight.hpp"
#include "edge_fill.hpp"
#include "cyc_mod.h"
#include "hw_internal.h"
#include "mod_function_hooks.h"
#include "mod_savestate.h"
#include <array>
#include <algorithm>
#include <cstring>
#include <cstdlib>
#include <utility>

namespace golgo::host {
namespace {
// CPU OAM remains the ROM's allocation interface. Outside the native screen
// its Y is hidden to prevent wrapped sprites and false 8-bit collisions;
// allocation temporarily reserves those slots while the ROM fires a new shot.
struct Projectile {
    int world_x = 0;
    std::uint8_t y = 240, tile = 0, attributes = 0;
    bool active = false;
    int projected_camera = 0;
};
class ProjectileSystem {
public:
    std::array<Projectile,4> shots{}, frame{};
    int last_camera = 0;
    std::uint8_t room = 255, phase = 0;
    void reset() { *this = {}; }
    unsigned first() const { return phase==3 ? 0x58 : phase==4 ? 0x4C : 0x54; }
    unsigned count() const { return phase==5 ? 2 : 4; }
    unsigned address(unsigned i) const { return 0x200+first()+i*4; }
    bool virtual_slot(unsigned i) const { return phase==3 && i>=2; }
} system;
bool enabled = false;
std::uint8_t read(unsigned a) { return cyc_mod_peek(static_cast<std::uint16_t>(a)); }
void write(unsigned a,unsigned v) { cyc_mod_poke(static_cast<std::uint16_t>(a),static_cast<std::uint8_t>(v)); }
int camera() { return hw.ram[0x18]*256+hw.ram[0x19]; }
bool scrolling() {
    return enabled && !cyc_mod_isolated() && hw.ram[0x14]>=3 && hw.ram[0x14]<=5 &&
        (hw.ram[0xFB]==0 || hw.ram[0xFB]==6);
}
void synchronize() {
    if (system.room!=hw.ram[0x17] || system.phase!=hw.ram[0x14]) {
        system.reset(); system.room=hw.ram[0x17]; system.phase=hw.ram[0x14]; system.last_camera=camera();
    }
}
bool native(const Projectile& shot) {
    const int x=shot.world_x-camera();
    return x>=0 && x<=248;
}
void project(unsigned i) {
    // Ground actor allocation starts at OAM $60 ($C347). The firing search
    // can borrow $60/$64 when free, but those slots belong to actors again
    // on the next frame. Keep borrowed shots entirely in the extended plane.
    if (system.virtual_slot(i)) return;
    const auto& shot=system.shots[i]; const auto a=system.address(i);
    write(a,shot.active && native(shot) ? shot.y : 240);
    write(a+3,shot.world_x-camera());
}
void adopt(unsigned i) {
    const auto a=system.address(i);
    system.shots[i]={camera()+read(a+3),read(a),read(a+1),read(a+2),true,camera()};
}
bool native_shot(unsigned i) {
    const auto a=system.address(i);
    const unsigned tile=system.phase==3 ? 0xBE : system.phase==4 ? 0x16 : 0x3C;
    return !system.virtual_slot(i) && read(a)<232 && read(a+1)==tile;
}
int fire(std::uint16_t routine) {
    if (!scrolling()) return 0;
    synchronize();
    std::array<std::uint8_t,4> old_y{};
    std::array<std::uint8_t,8> borrowed{};
    if (system.phase==3) for (unsigned j=0;j<8;++j) borrowed[j]=read(0x260+j);
    for (unsigned i=0;i<system.count();++i) {
        if (!system.shots[i].active && native_shot(i)) adopt(i);
        old_y[i]=read(system.address(i));
        if (system.shots[i].active) write(system.address(i),system.shots[i].y);
    }
    CycModRegs regs{}; cyc_mod_regs(&regs);
    const bool ok=cyc_mod_call_commit_hooked(routine,&regs);
    for (unsigned i=0;i<system.count();++i) {
        if (!ok) { write(system.address(i),old_y[i]); continue; }
        const unsigned tile=system.phase==3 ? 0xBE : system.phase==4 ? 0x16 : 0x3C;
        if (!system.shots[i].active && old_y[i]>=232 && read(system.address(i))<232 && read(system.address(i)+1)==tile) {
            feedback_event(FeedbackEvent::Projectile); // Only after the isolated fire call commits.
            adopt(i);
            // Interpret the muzzle offset before byte wrapping at either edge.
            const bool left=system.phase!=4 && (read(0x36)&16);
            const int muzzle=system.phase==4 ? 8 : left ? (system.phase==3 ? -16 : -12) : 24;
            system.shots[i].world_x=wide_player_world_x()+muzzle;
        }
        project(i);
    }
    if (system.phase==3) for (unsigned j=0;j<8;++j) write(0x260+j,borrowed[j]);
    if (!ok) return 0;
    cyc_mod_set_regs(&regs); return 1;
}
int move(std::uint16_t) {
    if (!scrolling()) return 0;
    synchronize();
    const int scroll=camera();
    const auto layout=screen_layout(aspect_ratio(),true,scroll,wide_room_width(),hw.ram[0x14]==4);
    const int left=scroll-layout.native_x, right=std::min(left+layout.width,wide_room_width());
    for (unsigned i=0;i<system.count();++i) {
        auto& shot=system.shots[i];
        if (!shot.active && native_shot(i)) adopt(i);
        if (!shot.active) continue;
        const int speed=system.phase==3 ? 6 : system.phase==4 ? 8 : 4;
        shot.world_x+=(shot.attributes&64 ? -speed : speed)+(scroll-shot.projected_camera);
        shot.projected_camera=scroll;
        if (shot.world_x+8<=left || shot.world_x>=right) shot.active=false;
        project(i);
    }
    system.last_camera=scroll;
    return 1;
}
int damage(std::uint16_t routine) {
    if (!scrolling()) return 0;
    synchronize();
    std::array<bool,4> visible{};
    for (unsigned i=0;i<system.count();++i)
        visible[i]=!system.virtual_slot(i) && system.shots[i].active && native(system.shots[i]);
    CycModRegs regs{}; cyc_mod_regs(&regs);
    if (!cyc_mod_call_commit(routine,&regs)) return 0;
    // Respect shots consumed by the original native collision pass.
    for (unsigned i=0;i<system.count();++i)
        if (visible[i] && read(system.address(i))>=232) system.shots[i].active=false;
    for (unsigned slot=0;slot<std::min<unsigned>(read(0x301),15);++slot) {
        const unsigned a=0x310+slot*16, health=read(a+6);
        ActorHitbox box;
        if ((health&240) || !(health&15) || (health&15)==15 ||
            !wide_actor_hitbox(static_cast<std::uint16_t>(a),box)) continue;
        for (unsigned i=0;i<system.count();++i) {
            auto& shot=system.shots[i];
            // Native/native pairs already passed through $F804/$FA8E.
            if (!shot.active || (!system.virtual_slot(i) && native(shot) && (read(a)&128))) continue;
            const int shot_width=system.phase==3 ? 8 : 16;
            if (shot.world_x>=box.x+box.width || shot.world_x+shot_width<box.x ||
                shot.y>=box.y+box.height || shot.y+4<box.y) continue;
            // $FA8E: one damage point, fifteen-frame cooldown. The original
            // actor AI observes zero health and runs its own death/reward flow.
            const auto amount=enemy_hit(a,1,health&15,0);
            write(a+6,((health&15)>amount ? (health&15)-amount : 0)|240);
            shot.active=false; project(i); break;
        }
    }
    cyc_mod_set_regs(&regs); return 1;
}
constexpr int bytes=4+4+2+8*9;
void put16(std::uint8_t* p,unsigned v) { p[0]=v&255; p[1]=(v>>8)&255; }
int save(std::uint8_t* out,int capacity) {
    if (capacity<bytes) return -1;
    std::memcpy(out,"WP01",4); put16(out+4,system.last_camera); out[6]=system.room; out[7]=system.phase;
    out[8]=out[9]=0;
    for (unsigned j=0;j<8;++j) {
        const auto& s=j<4 ? system.shots[j] : system.frame[j-4]; auto* p=out+10+j*9;
        put16(p,static_cast<unsigned>(s.world_x+512)); p[2]=s.y; p[3]=s.tile; p[4]=s.attributes; p[5]=s.active; p[6]=0;
        put16(p+7,s.projected_camera);
    }
    return bytes;
}
int validate(const std::uint8_t* in,int length) {
    if (!length) return 1;
    if (!in || length!=bytes || std::memcmp(in,"WP01",4) || in[7]>5 || (in[7] && in[7]<3)) return 0;
    for (unsigned j=0;j<8;++j) if (in[10+j*9+5]>1) return 0;
    return 1;
}
int load(const std::uint8_t* in,int length) {
    if (!validate(in,length)) return 0;
    system.reset(); if (!length) return 1;
    system.last_camera=in[4]|in[5]<<8; system.room=in[6]; system.phase=in[7];
    for (unsigned j=0;j<8;++j) {
        auto& s=j<4 ? system.shots[j] : system.frame[j-4]; const auto* p=in+10+j*9;
        s={int(p[0]|p[1]<<8)-512,p[2],p[3],p[4],p[5]!=0,int(p[7]|p[8]<<8)};
    }
    return 1;
}
struct Registration {
    Registration() {
        for (auto site : {std::pair<const char*,unsigned>{"golgo.wide.fire-ground",0xEEC9},
            {"golgo.wide.fire-flying",0xF470},{"golgo.wide.fire-underwater",0xF23D}})
            if (!nes_mod_register_function_entry_plugin(site.first,site.second,fire)) std::abort();
        for (auto site : {std::pair<const char*,unsigned>{"golgo.wide.move-ground",0xF634},
            {"golgo.wide.move-flying",0xF698},{"golgo.wide.move-underwater",0xF664}})
            if (!nes_mod_register_function_entry_plugin(site.first,site.second,move)) std::abort();
        if (!nes_mod_register_function_entry_plugin("golgo.wide.shot-damage",0xFA8E,damage) ||
            !nes_mod_register_savestate_hook("golgo.wide-projectiles",save,load) ||
            !nes_mod_register_savestate_validator("golgo.wide-projectiles",validate)) std::abort();
    }
} registration;
}
void reset_wide_projectiles() { system.reset(); }
void enable_wide_projectiles(bool value) {
    if (!value) system.reset();
    enabled=value;
    for (const char* id : {"golgo.wide.fire-ground","golgo.wide.fire-flying","golgo.wide.fire-underwater",
        "golgo.wide.move-ground","golgo.wide.move-flying","golgo.wide.move-underwater","golgo.wide.shot-damage"})
        nes_mod_set_function_hook_enabled(id,value);
}
void begin_wide_projectile_frame() {
    if (!enabled || hw.ram[0x14]!=system.phase || hw.ram[0x17]!=system.room) { system.frame={}; return; }
    system.frame=system.shots;
}
void capture_wide_projectile_row(unsigned y,int scroll,int margin,int width,std::uint16_t* pixels) {
    if (!enabled || !hw_cart.chr || !ppu.show_spr) return;
    for (const auto& s:system.frame) {
        if (!s.active) continue;
        int row=int(y)-int(s.y)-1;
        if (row<0 || row>=16) continue;
        if (s.attributes&128) row=15-row;
        const unsigned pattern=(s.tile&1)*4096+(s.tile&254)*16+(row/8)*16+(row&7);
        const auto low=hw_cart_chr_index(pattern), high=hw_cart_chr_index(pattern+8);
        if (low>=hw_cart.chr_len || high>=hw_cart.chr_len) continue;
        for (int x=0;x<8;++x) {
            const int destination=s.world_x-scroll+margin+x;
            if (destination<0 || destination>=width || (pixels[destination]&512)) continue;
            const unsigned bit=s.attributes&64 ? x : 7-x;
            const unsigned c=((hw_cart.chr[low]>>bit)&1)|(((hw_cart.chr[high]>>bit)&1)<<1);
            if (!c) continue;
            unsigned color=ppu.palette[16+(s.attributes&3)*4+c]&63;
            if (ppu.greyscale) color&=48;
            pixels[destination]=static_cast<std::uint16_t>(color|ppu.emphasis<<6|512|2048|(s.attributes&32 ? 1024 : 0));
        }
    }
}
}
