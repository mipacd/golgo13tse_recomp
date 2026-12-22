#include "cyc_maze_mode.hpp"
#include "cyc_maze_map.hpp"
#include "cyc_maze_walls.hpp"
#include "cyc_mod.h"
#include "cyc_state.h"
#include "cyc_core.h"
#include "cpu6502.h"
#include "hw_internal.h"
#include "mod_function_hooks.h"
#include "mod_savestate.h"
#include <algorithm>
#include <cstdlib>
#include <cstring>

namespace golgo::host {
namespace {
MazeRunStatus run;
MazeDefinition definition;
bool boot_pending=false,patched=false;
bool encounter_pending=false;
int arrival=-1,pending_floor=-1;
int door_zone=-1,door_portal=-1;
std::uint32_t base_hash=0;
std::vector<std::uint8_t> base_payload;
constexpr const char* boot_id="golgo.maze-mode.boot";
constexpr const char* spawn_id="golgo.maze-mode.spawn";
constexpr const char* route_id="golgo.maze-mode.route";
std::uint32_t identity(std::uint32_t actual) {return patched ? base_hash : actual;}
bool generated() {return run.active && run.selection.stock<0;}
void hooks() {
 nes_mod_set_function_hook_enabled(boot_id,boot_pending);
 nes_mod_set_function_hook_enabled(spawn_id,true);
 nes_mod_set_function_hook_enabled(route_id,generated());
 nes_mod_set_function_hook_enabled("golgo.maze-mode.position",generated());
 for(const auto* id:{"golgo.maze-mode.door","golgo.maze-mode.destination","golgo.maze-mode.fall"})nes_mod_set_function_hook_enabled(id,generated());
}
bool install(std::string& error) {
 if(!generated())return true;
 if(base_payload.empty()) {
  base_hash=cyc_prg_hash();base_payload.assign(hw_cart.prg,hw_cart.prg+hw_cart.prg_len);
  base_payload.insert(base_payload.end(),hw_cart.chr,hw_cart.chr+hw_cart.info.chr_size);
 }
 auto payload=base_payload;
 const auto write=[&](unsigned address,unsigned value){payload[4*16384+(address&0x3fff)]=static_cast<std::uint8_t>(value);};
 unsigned pointer=0x9213;
 for(unsigned index=0;index<definition.floors.size();++index) {
  const auto& f=definition.floors[index];const unsigned desc=0x91cb+4*index;
  write(desc,pointer);write(desc+1,pointer>>8);write(desc+2,f.width);write(desc+3,f.height);
  write(0x9195+index,f.start_x);write(0x91a7+index,f.start_y);write(0x91b9+index,0);
  write(0x95e0+index,f.palette);
  for(unsigned i=0;i<f.width*f.height;++i)write(pointer++,f.geometry[i]);
 }
 // The reserved map interval ends at $956B, before palette-building code.
 if(pointer>0x956b || !cyc_mod_apply_cart_payload(payload.data(),payload.size())){error="CANNOT INSTALL MAZE DATA";return false;}
 patched=true;return true;
}
int boot(std::uint16_t) {
 if(!run.active || !boot_pending)return 0;
 // Mirror $DC0A's bank-four handoff after boot has initialized resources.
 // The hidden act selector always builds a scrolling scene; maze entry must
 // dispatch the original $8107 setup instead. It loads CHR, sound and HUD.
 const unsigned selector=run.selection.stock>=0 ? run.selection.stock : 0;
 hw.ram[0x14]=0x20;hw.ram[0xfb]=4;hw.ram[0x500]=0;
 hw.ram[0x501]=static_cast<std::uint8_t>(selector);hw.ram[0x502]=0;
 hw.ram[0x29]=static_cast<std::uint8_t>(0x78+selector);
 // The campaign grants bullets in its first scrolling-scene setup, which
 // standalone entry bypasses. Supply the same 400-round starting inventory.
 hw.ram[0x3a]=0x90;hw.ram[0x3b]=1;
 boot_pending=false;hooks();return 0;
}
int spawn(std::uint16_t) {
 if(cyc_mod_isolated() || hw.ram[0xfb]!=4 || hw.ram[0x14]!=0x20)return 0;
 // Original layouts already contain paired records facing each other across
 // each laser boundary. Their original directional loader is correct.
 if(!generated())return 0;
 if(hw.ram[0x501]>=definition.floors.size())return 0;
 if(hw.ram[0x301])return 1;
 const auto& floor=definition.floors[hw.ram[0x501]];
 const unsigned x=hw.ram[0x518],y=hw.ram[0x519],facing=hw.ram[0x51a];
 // Native ladder overlays already allocate their own objects. Door and
 // ladder views must remain free for interaction, including at zero grenades.
 for(const auto& p:floor.portals)if(p.x==x && p.y==y && p.facing==facing && p.kind!=MazeConnection::Fall)return 1;
 unsigned type=0;bool laser=false;
 for(const auto& e:floor.encounters) {
  if((e.type&63)==0x16){laser|=maze_laser_view(e,x,y,facing);continue;}
  if(e.x==x && e.y==y && (e.facing==facing || e.facing==255))type=e.type;
 }
 if(type==0xcf && (hw.ram[0x508]|hw.ram[0x50a]))type=0;
 // Replenishment enemies use the original type $11 reward (one grenade).
 // Reserve non-trap views, so no slab can hide the renewable supply enemy.
 if(!hw.ram[0x51f] && (!type || type==0xd1)) {
  type=0xd1;if(!(hw.ram[0x3a]|hw.ram[0x3b]))hw.ram[0x3a]=1;
 }
 const auto add=[](unsigned kind){const unsigned at=0x310+16*hw.ram[0x301]++;std::memset(hw.ram+at,0,16);hw.ram[at]=static_cast<std::uint8_t>(kind);};
 if(type)add(type);
 if(laser)add(0xd6);
 if(hw.ram[0x301]){hw.ram[0]=0x10;hw.ram[1]=3;}
 return 1;
}
const MazePortal* current_portal(bool fall=false) {
 if(!generated() || hw.ram[0xfb]!=4 || hw.ram[0x501]>=definition.floors.size())return nullptr;
 const auto& f=definition.floors[hw.ram[0x501]];
 for(const auto& p:f.portals)if(p.x==hw.ram[0x518] && p.y==hw.ram[0x519] && (fall ? p.kind==MazeConnection::Fall : p.kind!=MazeConnection::Fall && p.facing==hw.ram[0x51a]))return &p;
 return nullptr;
}
void arrive(const MazePortal& portal) {
 if(portal.kind==MazeConnection::Exit){run.finished=run.won=true;return;}
 hw.ram[0x501]=static_cast<std::uint8_t>(portal.destination);
 hw.ram[0x518]=static_cast<std::uint8_t>(portal.target_x);hw.ram[0x519]=static_cast<std::uint8_t>(portal.target_y);hw.ram[0x51a]=static_cast<std::uint8_t>(portal.target_facing);
 hw.ram[0x7e]=hw.ram[0x7f]=hw.ram[0x84]=0;arrival=-1;
 encounter_pending=true;
}
int route(std::uint16_t) {
 if(!generated() || hw.ram[0xfb]!=4 || hw.ram[0x501]>=definition.floors.size())return 0;
 hw.ram[0x7c]=hw.ram[0x7e]=hw.ram[0x7f]=hw.ram[0x84]=0;
 const auto* p=current_portal();if(!p)return 1;
 if(p->kind==MazeConnection::Door || p->kind==MazeConnection::Exit || p->kind==MazeConnection::InteriorDoor) {
  const auto& f=definition.floors[hw.ram[0x501]];door_zone=hw.ram[0x501];door_portal=static_cast<int>(p-f.portals.data());
  // Ordinary door approach: $0C blanks rendering before $0D builds the
  // zoomed page, then $10 waits for A or Down. No destination change yet.
  hw.ram[0x7c]=2;
 } else {
  // $A0D9 reads flags for these native interaction indices: two gives the
  // first ladder graphic, one the alternate. Both use the $16 input wait.
  hw.ram[0x82]=p->kind==MazeConnection::LadderUp ? 2 : 1;
 }
 return 1;
}
int door_confirm(std::uint16_t) {
 if(!generated() || hw.ram[0xfb]!=4 || hw.ram[0x500]!=0x12 || hw.ram[0x7c]!=2 || door_zone!=hw.ram[0x501] || door_portal<0)return 0;
 // Continue through the original destination-redraw composition ($8367),
 // including rendering-off, palette/OAM clear, descriptor reload and scroll.
 // This is a tail call at the existing frame-dispatch boundary; no synthetic
 // CPU stack or PPU packet is constructed by the adapter.
 cpu.pc=0x8367;return 0;
}
int destination(std::uint16_t) {
 if(!generated() || hw.ram[0xfb]!=4)return 0;
 const MazePortal* p=current_portal();
 if(door_zone>=0 && door_portal>=0 && unsigned(door_zone)<definition.floors.size() && unsigned(door_portal)<definition.floors[door_zone].portals.size())p=&definition.floors[door_zone].portals[door_portal];
 const bool door=p && (p->kind==MazeConnection::Door || p->kind==MazeConnection::InteriorDoor || p->kind==MazeConnection::Exit);
 if(p)arrive(*p);door_zone=door_portal=-1;
 // The generated destination redraw bypasses $82B4's ordinary door path.
 // Rejoin its sound tail ($82E9: LDA #$1C / JMP $C22C) on confirmation.
 // The existing JSR $8C1E return address then resumes $8C1B's descriptor
 // reload. This preserves the ROM sound queue and CPU execution timing;
 // approaching/cancelling a door and taking a ladder do not play it.
 if(door){cpu.pc=0x82e9;return 0;}
 return 1; // $8C18 continues into the original $917E descriptor/palette load.
}
int fall_destination(std::uint16_t) {
 const auto* p=current_portal(true);if(!p)return generated() && hw.ram[0xfb]==4 ? 1 : 0;
 arrive(*p);cpu.pc=0x917e;return 0; // Original fall landing continues after reload.
}
// The original initializer prepares palettes/descriptors first. A return
// observer is unnecessary: entry $917E follows the start-coordinate stores.
int position(std::uint16_t) {
 if(!generated() || arrival!=1 || hw.ram[0xfb]!=4 || hw.ram[0x501]>=definition.floors.size())return 0;
 const auto& f=definition.floors[hw.ram[0x501]];
 hw.ram[0x518]=static_cast<std::uint8_t>(f.end_x);hw.ram[0x519]=static_cast<std::uint8_t>(f.end_y);hw.ram[0x51a]=static_cast<std::uint8_t>(f.end_facing^2);arrival=-1;return 0;
}
constexpr unsigned state_size=28;
int save(std::uint8_t* output,int capacity) {
 if(capacity<int(state_size))return -1;std::memset(output,0,state_size);output[0]=2;
 output[1]=run.active;output[2]=run.entered;output[3]=run.finished;output[4]=run.won;output[5]=boot_pending;
 output[6]=static_cast<std::uint8_t>(run.selection.difficulty);output[7]=static_cast<std::uint8_t>(run.selection.stock+1);output[8]=run.selection.challenge;
 for(unsigned i=0;i<4;++i)output[9+i]=static_cast<std::uint8_t>(run.selection.seed>>(8*i));
 for(unsigned i=0;i<8;++i)output[13+i]=static_cast<std::uint8_t>(run.frames>>(8*i));
 output[21]=static_cast<std::uint8_t>(arrival+1);output[22]=static_cast<std::uint8_t>(pending_floor+1);output[23]=static_cast<std::uint8_t>(run.selection.generation);output[24]=static_cast<std::uint8_t>(door_zone+1);output[25]=static_cast<std::uint8_t>(door_portal+1);output[26]=encounter_pending;return state_size;
}
int validate(const std::uint8_t* p,int size) {
 if(!size)return 1;if(!p || !((size==25 && p[0]==1) || (size==state_size && p[0]==2)) || p[6]>2 || p[7]>18 || p[21]>2 || p[22]>4)return 0;
 if(p[0]==2 && (p[23]<1 || p[23]>3 || p[24]>8 || p[25]>16 || p[26]>1 || ((p[24]==0)!=(p[25]==0))))return 0;
 for(unsigned i:{1u,2u,3u,4u,5u,8u})if(p[i]>1)return 0;
 if(p[22] && (p[7] || p[22]>(1u<<p[6])))return 0;
 return p[12]==0 && !(p[4] && !p[3]) && !(p[3] && !p[1]);
}
int load(const std::uint8_t* p,int size) {
 if(!validate(p,size))return 0;leave_maze_mode();if(!size)return 1;
 run.active=p[1];run.entered=p[2];run.finished=p[3];run.won=p[4];boot_pending=p[5];
 run.selection.difficulty=static_cast<MazeDifficulty>(p[6]);run.selection.stock=int(p[7])-1;run.selection.challenge=p[8];
 run.selection.generation=p[0]==1 ? 1 : p[23];
 for(unsigned i=0;i<4;++i)run.selection.seed|=std::uint32_t(p[9+i])<<(8*i);
 for(unsigned i=0;i<8;++i)run.frames|=std::uint64_t(p[13+i])<<(8*i);arrival=int(p[21])-1;pending_floor=int(p[22])-1;
 if(p[0]==2){door_zone=int(p[24])-1;door_portal=int(p[25])-1;encounter_pending=p[26];}
 if(generated()){definition=generate_maze(run.selection);std::string error;if(!install(error))return 0;}
 hooks();return 1;
}
struct Registration {
 Registration() {
  if(!nes_mod_register_function_entry_plugin(boot_id,0xc074,boot) || !nes_mod_register_function_entry_plugin(spawn_id,0x8ad3,spawn) || !nes_mod_register_function_entry_plugin(route_id,0x96ea,route) || !nes_mod_register_function_entry_plugin("golgo.maze-mode.position",0x917e,position) || !nes_mod_register_function_entry_plugin("golgo.maze-mode.door",0x828a,door_confirm) || !nes_mod_register_function_entry_plugin("golgo.maze-mode.destination",0x8c1e,destination) || !nes_mod_register_function_entry_plugin("golgo.maze-mode.fall",0xa70f,fall_destination) || !nes_mod_register_savestate_hook("golgo.maze-mode",save,load) || !nes_mod_register_savestate_validator("golgo.maze-mode",validate))std::abort();
 }
} registration;
}
void initialize_maze_mode(){cyc_state_set_prg_identity(identity);hooks();}
const MazeRunStatus& maze_run(){return run;}
const MazeDefinition& maze_run_definition(){return definition;}
std::string maze_zone_label(){
 if(!generated() || hw.ram[0x501]>=definition.floors.size())return {};
 const auto& f=definition.floors[hw.ram[0x501]];return std::to_string(f.level+1)+"F-"+char('A'+f.segment);
}
bool maze_challenge(){return run.active && run.selection.challenge;}
void leave_maze_mode() {
 if(patched && !base_payload.empty())cyc_mod_apply_cart_payload(base_payload.data(),base_payload.size());
 patched=false;base_payload.clear();run={};definition={};boot_pending=encounter_pending=false;arrival=pending_floor=door_zone=door_portal=-1;hooks();nes_mod_set_function_hook_enabled("golgo.maze-mode.position",false);
}
bool start_maze_mode(MazeSelection selection,bool(*restart)(char*,std::size_t),std::string& error) {
 if(!restart || selection.stock>17 || selection.stock< -1 || static_cast<unsigned>(selection.difficulty)>2 || !hw_cart.prg || hw_cart.prg_len!=131072){error="UNSUPPORTED MAZE REQUEST";return false;}
 leave_maze_mode();run.active=true;run.selection=selection;run.selection.seed&=0xffffff;
 if(run.selection.generation>=2)run.selection.seed&=0x7fffff;
 if(run.selection.generation>=3)run.selection.seed&=0x3fffff;
 if(generated()){definition=generate_maze(run.selection);if(!validate_maze(definition,error) || !install(error)){leave_maze_mode();return false;}}
 boot_pending=true;hooks();nes_mod_set_function_hook_enabled("golgo.maze-mode.position",generated());
 char detail[256]{};if(!restart(detail,sizeof(detail))){leave_maze_mode();error=detail;return false;}
 // Reset only powers the CPU on; ROM boot and maze setup run normally.
 maze_map()=MazeMap{};clear_destroyed_maze_walls();return true;
}
void observe_maze_mode() {
 if(!run.active || run.finished)return;
 if(pending_floor>=0) {
  hw.ram[0x501]=static_cast<std::uint8_t>(pending_floor);pending_floor=-1;
  hw.ram[0x301]=0;hw.ram[0x500]=4;
  hw.ram[0x6f]=hw.ram[0x72]=hw.ram[0x84]=hw.ram[0x7c]=0;
 }
 const auto* ram=hw.ram;
 if(ram[0x500]==8)door_zone=door_portal=-1; // A cancelled zoom has returned.
 if(ram[0xfb]==4 && ram[0x14]==0x20 && ram[0x500]==8){
  // Entry and destination redraws do not call the ordinary move/turn loader.
  // Install exactly once after their native rendering composition completes.
  if(!run.entered || encounter_pending){spawn(0);encounter_pending=false;}
  run.entered=true;
 }
 if(!run.entered)return;
 ++run.frames;
 if(!(ram[0x38]|ram[0x39])){run.finished=true;run.won=false;}
 else if(run.selection.stock>=0 && ram[0x14]!=0x20 && (ram[0x29]<0x78 || ram[0x29]>=0x90) && ram[0xfb]!=4){run.finished=run.won=true;}
 if(generated() && !ram[0x51f] && !(ram[0x3a]|ram[0x3b]))hw.ram[0x3a]=1;
}
}
