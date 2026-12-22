#include "cyc_maze_walls.hpp"
#include "cyc_maze_mode.hpp"
#include "hw_internal.h"
#include "mod_savestate.h"
#include <cstdlib>
#include <cstring>

namespace golgo::host {
namespace {
DestroyedMazeWalls memory;
bool enabled=true,painted=false;
MazeWallKey painted_pose;
std::uint8_t rom(unsigned address) {return hw_cart.prg[4*16384+(address&0x3fff)];}
std::uint8_t& tile(unsigned address) {return ppu.ciram[hw_cart_ciram_a10(address)|(address&0x3ff)];}
// Rebuild the original lowered slab, then replay the ROM explosion's readback
// rectangles. The source nametable retains the unobstructed corridor. No
// screenshot, palette, enemy, or whole-room state is cached in wall memory.
void paint_native_breach() {
    for (unsigned row=6;row<=21;++row) for (unsigned x=4;x<28;++x) tile(0x2800+row*32+x)=3;
    unsigned index=0;
    for (unsigned visit=0;visit<32 && index!=0xff;++visit) {
        const unsigned descriptor=0xA40F+4*index;
        const unsigned address=rom(descriptor)+256u*rom(descriptor+1),control=rom(descriptor+2);
        const unsigned count=(control&63) ? control&63 : 64,step=(control&128) ? 32 : 1;
        for (unsigned i=0;i<count;++i) tile(address+i*step)=tile((address&0x23ff)+i*step);
        index=rom(descriptor+3);
    }
}
int save(std::uint8_t* output,int capacity) {
    const auto data=memory.serialize();
    if (capacity<0 || data.size()>static_cast<unsigned>(capacity)) return -1;
    std::memcpy(output,data.data(),data.size());return static_cast<int>(data.size());
}
int validate(const std::uint8_t* data,int length) {
    DestroyedMazeWalls candidate;return !length || (length>0 && candidate.restore(data,static_cast<unsigned>(length)));
}
int load(const std::uint8_t* data,int length) {
    painted=false;
    if (!length) {memory.clear();return 1;} // Old saves must not inherit future destruction.
    return length>0 && memory.restore(data,static_cast<unsigned>(length));
}
struct Registration {
    Registration() {
        if (!nes_mod_register_savestate_hook("golgo.maze-walls",save,load) ||
            !nes_mod_register_savestate_validator("golgo.maze-walls",validate)) std::abort();
    }
} registration;
}
void set_remember_maze_walls(bool value) {enabled=value;painted=false;}
bool remember_maze_walls_enabled() {return enabled || maze_challenge();}
bool remember_maze_walls_preference() {return enabled;}
const DestroyedMazeWalls& destroyed_maze_walls() {return memory;}
void clear_destroyed_maze_walls() {memory.clear();painted=false;}
void observe_destroyed_maze_walls() {
    const auto* ram=hw.ram;
    if (!remember_maze_walls_enabled() || ram[0xfb]!=4 || ram[0x14]!=0x20 || ram[0x500]!=8 ||
        !hw_cart.prg || hw_cart.prg_len<5*16384 || ram[0x501]>=18) {painted=false;return;}
    const unsigned descriptor=0x91cb+4*ram[0x501];
    const unsigned floor=rom(descriptor)+256u*rom(descriptor+1),width=rom(descriptor+2),height=rom(descriptor+3);
    const unsigned x=ram[0x518],y=ram[0x519],facing=ram[0x51a];
    if (!width || !height || width>16 || height>16 || x>=width || y>=height || facing>3 ||
        ram[0x514]+256u*ram[0x515]!=floor || ram[0x516]!=width || ram[0x517]!=height) {painted=false;return;}
    const MazeWallKey pose{static_cast<std::uint16_t>(floor),static_cast<std::uint8_t>(x),static_cast<std::uint8_t>(y),static_cast<std::uint8_t>(facing)};
    if (!(pose==painted_pose)) painted=false;
    for (unsigned slot=0;slot<ram[0x301] && slot<15;++slot) {
        auto* object=hw.ram+0x310+16*slot;
        if ((object[0]&63)!=3) continue;
        if (object[8]==7 && (object[0]&0x80) && !(object[10]&0x80)) memory.remember(pose.floor,x,y,facing);
        else if (memory.contains(pose.floor,x,y,facing) && object[8]>0 && object[8]<4) {
            // $A3B8's terminal path selects original graphic $0B, clears
            // movement blocking, and advances to the idle breached stage.
            // Let stage zero prepare its palette/defaults first. Stage five
            // normally positions the final sprite at ($40,$2F); do not reuse
            // stale grenade or previous-view object coordinates on a revisit.
            object[0]|=0xc0;object[1]=0x2f;object[2]=0x40;
            object[8]=6;object[9]&=0x1f;object[10]&=0x1f;object[11]=0xff;
        }
    }
    if (!painted && memory.contains(pose.floor,x,y,facing)) {
        paint_native_breach();painted=true;painted_pose=pose;
    }
}
}
