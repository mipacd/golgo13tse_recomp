#include "difficulty.hpp"
#include "cheats.hpp"
#include "cyc_core.h"
#include "cyc_mod.h"
#include "cpu6502.h"
#include "mod_function_hooks.h"
#include "mod_savestate.h"
#include <array>
#include <cstdlib>
#include <cstring>

namespace golgo::host {
namespace {
Difficulty mode=Difficulty::Normal;
struct Hit {std::uint8_t health=0,type=0,remainder=0;};
std::array<Hit,48> hits{};
std::array<std::uint8_t,6> scene{};
const char* ids[]={"golgo.difficulty.side-enemy","golgo.difficulty.pan-enemy-a","golgo.difficulty.pan-enemy-b","golgo.difficulty.maze-enemy"};
int enemy(std::uint16_t address) {
 const auto* r=cyc_cpu_ram();unsigned at=0,health=0,family=0;
 if(address==0xfac6) {
  if(r[0x14]<3 || r[0x14]>5 || (r[0xfb]!=0 && r[0xfb]!=6))return 0;
  at=r[0]+256*r[1];health=cyc_mod_peek(at+6)&15;
 } else if(address==0xab63 || address==0xaf96) {
  if(r[0xfb]!=1 || r[0x14]<0x10 || r[0x14]>0x13)return 0;
  at=r[0]+256*r[1];health=cyc_mod_peek(at+6);family=1;
 } else {
  if(r[0xfb]!=4 || r[0x14]!=0x20)return 0;
  at=0x300+r[0x6b];const auto type=cyc_mod_peek(at)&63;
  if(type!=1 && type!=6 && type!=10 && type!=17 && type!=39 && type!=40)return 0;
  if(enemy_hit(at,1,1,2)==0){cpu.c=1;return 1;}
  return 0;
 }
 const unsigned amount=enemy_hit(at,1,health,family);
 cpu.a=static_cast<std::uint8_t>(health>amount ? health-amount : 0);cpu.z=cpu.a==0;cpu.n=cpu.a>>7;
 return 0;
}
constexpr int bytes=1+6+48*3;
int save(std::uint8_t* out,int capacity){if(capacity<bytes)return -1;out[0]=1;std::memcpy(out+1,scene.data(),6);for(unsigned i=0;i<48;++i){out[7+i*3]=hits[i].health;out[8+i*3]=hits[i].type;out[9+i*3]=hits[i].remainder;}return bytes;}
int validate(const std::uint8_t* p,int size){if(!size)return 1;if(!p || size!=bytes || p[0]!=1)return 0;for(unsigned i=0;i<48;++i)if(p[9+i*3]>1)return 0;return 1;}
int load(const std::uint8_t* p,int size){if(!validate(p,size))return 0;hits={};scene={};if(size){std::memcpy(scene.data(),p+1,6);for(unsigned i=0;i<48;++i)hits[i]={p[7+i*3],p[8+i*3],p[9+i*3]};}return 1;}
struct Register {
 Register(){const unsigned sites[]={0xfac6,0xab63,0xaf96,0x8e9c};for(unsigned i=0;i<4;++i)if(!nes_mod_register_function_entry_plugin(ids[i],sites[i],enemy))std::abort();if(!nes_mod_register_savestate_hook("golgo.difficulty",save,load) || !nes_mod_register_savestate_validator("golgo.difficulty",validate))std::abort();}
} registration;
}
Difficulty runtime_difficulty(){return mode;}
void set_difficulty(Difficulty value){mode=value;hits={};for(const auto* id:ids)nes_mod_set_function_hook_enabled(id,mode!=Difficulty::Normal);set_runtime_cheats(runtime_cheats());}
unsigned enemy_hit(unsigned address,unsigned damage,unsigned health,unsigned family){
 if(address<0x310 || address>=0x400 || (address&15) || family>2)return damage;
 auto& hit=hits[family*16+(address-0x310)/16];const auto type=static_cast<std::uint8_t>(cyc_mod_peek(address)&63);
 if(hit.health!=health || hit.type!=type)hit={static_cast<std::uint8_t>(health),type,0};
 EnemyDamage scaled;scaled.remainder=hit.remainder;const auto amount=scaled.apply(mode,damage);hit.remainder=scaled.remainder;hit.health=static_cast<std::uint8_t>(health>amount ? health-amount : 0);return amount;
}
void observe_difficulty(){
 const auto* r=cyc_cpu_ram();const bool maze=r[0xfb]==4;const std::array<std::uint8_t,6> current{r[0xfb],r[0x14],maze ? r[0x501] : r[0x17],std::uint8_t(maze ? r[0x518] : 0),std::uint8_t(maze ? r[0x519] : 0),std::uint8_t(maze ? r[0x51a] : 0)};
 if(current!=scene){hits={};scene=current;}
 for(unsigned i=0;i<15;++i)if(i>=r[0x301] || !r[0x310+16*i])for(unsigned f=0;f<3;++f)hits[f*16+i]={};
}
}
