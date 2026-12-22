#pragma once
#include <algorithm>
#include <cstdint>

namespace golgo::host {
enum class Difficulty {Easy,Normal,Hard};
inline unsigned player_damage(Difficulty mode,unsigned damage) {
 return !damage ? 0 : mode==Difficulty::Easy ? (damage+1)/2 : mode==Difficulty::Hard ? std::min(255u,damage*2) : damage;
}
// Carry half a damage point between hits instead of rounding every Hard hit
// up to one. A one-HP opponent therefore needs two hits on Hard.
struct EnemyDamage {
 unsigned remainder=0;
 unsigned apply(Difficulty mode,unsigned damage) {
  if(mode!=Difficulty::Hard){remainder=0;return mode==Difficulty::Easy ? damage*2 : damage;}
  const unsigned units=damage+remainder;remainder=units%2;return units/2;
 }
};
inline unsigned health_bar_width(unsigned health){return std::min(200u,health)*85/200;}
inline std::uint32_t health_bar_color(unsigned health){return health>100 ? 0x32bd54 : health>50 ? 0xe9bd32 : 0xd63b35;}
Difficulty runtime_difficulty();
void set_difficulty(Difficulty mode);
void observe_difficulty();
// Shared with native and extended-view projectile collisions.
unsigned enemy_hit(unsigned address,unsigned damage,unsigned health,unsigned family);
}
