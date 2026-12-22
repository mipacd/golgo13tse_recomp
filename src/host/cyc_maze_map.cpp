#include "cyc_maze_map.hpp"
#include "hw_internal.h"
#include "mod_savestate.h"
#include <cstdlib>
#include <cstring>

namespace golgo::host {
namespace {
MazeMap exploration;
std::uint8_t rom(unsigned address) {return hw_cart.prg[4*16384+(address&0x3FFF)];}
MazeMapObservation sample() {
    MazeMapObservation out;
    const auto* ram=hw.ram;
    if (ram[0xFB]!=4 || ram[0x14]!=0x20 || !hw_cart.prg || hw_cart.prg_len<5*16384 || ram[0x501]>=18) return out;
    const unsigned descriptor=0x91CB+4*ram[0x501],pointer=rom(descriptor)+256u*rom(descriptor+1);
    out.floor=static_cast<std::uint16_t>(pointer);out.width=rom(descriptor+2);out.height=rom(descriptor+3);
    if (ram[0x514]+256u*ram[0x515]!=pointer || ram[0x516]!=out.width || ram[0x517]!=out.height || pointer<0x8000 || pointer+out.width*out.height>0xC000 || ram[0x518]>=out.width || ram[0x519]>=out.height || ram[0x51A]>3) return {};
    out.active=true;out.x=ram[0x518];out.y=ram[0x519];out.facing=ram[0x51A];out.geometry=rom(pointer+out.y*out.width+out.x);
    out.movement_valid=ram[0x72]==0;
    // Only stable ordinary/alternate input views have object records belonging
    // to this pose. Turn/redraw frames can still hold the preceding view's list.
    // $08 dispatches $8188: ordinary input/object/navigation gameplay. $0A
    // is the $81CC turn animation and can retain objects from the old facing.
    out.features_valid=ram[0x500]==0x08 || ram[0x500]==0x10;
    if (out.features_valid) for (unsigned i=0;i<ram[0x301] && i<15;++i) {
        const unsigned at=0x310+i*16,type=ram[at]&0x3F;
        switch (type) {
        case 1:case 6:case 0x0A:case 0x11:case 0x27:case 0x28:out.features|=MazeEnemy;break;
        case 3:
            out.geometry&=static_cast<std::uint8_t>(~(3u<<(out.facing*2)));
            if (!((ram[at]&0x80) && !(ram[at+10]&0x80))) {
                out.geometry|=static_cast<std::uint8_t>(1u<<(out.facing*2));out.features|=MazeTrap|MazeClosedWall;
            }
            break;
        case 5:case 7:case 8:case 9:case 0x0B:case 0x0C:case 0x0D:case 0x16:case 0x17:case 0x18:case 0x19:case 0x1A:case 0x2C:out.features|=MazeTrap;break;
        default:break;
        }
    }
    return out;
}
int save(std::uint8_t* output,int capacity) {const auto data=exploration.serialize();if (capacity<0 || data.size()>static_cast<unsigned>(capacity)) return -1;std::memcpy(output,data.data(),data.size());return static_cast<int>(data.size());}
int validate(const std::uint8_t* data,int length) {MazeMap candidate;return !length || (length>0 && candidate.restore(data,static_cast<unsigned>(length)));}
int load(const std::uint8_t* data,int length) {if (!length) {exploration.observe({});return 1;}return length>0 && exploration.restore(data,static_cast<unsigned>(length));}
struct Registration {Registration() {if (!nes_mod_register_savestate_hook("golgo.maze-map",save,load) || !nes_mod_register_savestate_validator("golgo.maze-map",validate)) std::abort();}} registration;
}
MazeMap& maze_map() {return exploration;}
void observe_maze_frame() {exploration.observe(sample());}
}
