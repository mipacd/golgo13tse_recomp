#include "../src/host/cheats.hpp"
#include "../src/host/difficulty.hpp"
#include "../src/host/ips_patch.hpp"
#include <algorithm>
#include <cstdlib>
#include <iostream>
using namespace golgo::host;
namespace {
unsigned checks = 0;
void require(bool ok) { ++checks; if (!ok) { std::cerr << "Cheat rule failure at " << checks << '\n'; std::exit(1); } }
}
int main() {
    {
        const std::vector<std::uint8_t> source(16,0),patch{'P','A','T','C','H',0,0,2,0,2,7,8,0,0,8,0,0,0,3,9,'E','O','F'};
        std::vector<std::uint8_t> result;std::string error;require(apply_ips(patch,source,result,error) && result[2]==7 && result[3]==8 && result[8]==9 && result[10]==9);
        const auto saved=result;auto malformed=patch;malformed.pop_back();require(!apply_ips(malformed,source,result,error) && result==saved);
        malformed=patch;malformed[7]=255;require(!apply_ips(malformed,source,result,error) && result==saved);
    }
    for(unsigned damage=0;damage<256;++damage){
        require(player_damage(Difficulty::Easy,damage)==(damage+1)/2);
        require(player_damage(Difficulty::Normal,damage)==damage);
        require(player_damage(Difficulty::Hard,damage)==std::min(255u,damage*2));
        EnemyDamage hits;unsigned total=0;for(unsigned hit=0;hit<10;++hit)total+=hits.apply(Difficulty::Hard,damage);require(total==damage*5);
    }
    require(health_bar_width(200)==85 && health_bar_width(100)==42 && health_bar_width(0)==0);
    require(health_bar_color(200)!=health_bar_color(100) && health_bar_color(100)!=health_bar_color(50));
    for (unsigned hp = 0; hp <= 200; ++hp) {
        for (unsigned damage = 0; damage <= 255; ++damage) {
            for (auto mode : {CounterCheat::Off, CounterCheat::Infinite, CounterCheat::NeverZero}) {
                const auto result = protect_counter_store(mode, hp, static_cast<std::uint8_t>(hp-damage), hp >= damage);
                const unsigned stored = result.carry ? result.value : 0;
                const auto expected = mode == CounterCheat::Infinite ? std::max(1u, hp) :
                    mode == CounterCheat::NeverZero ? (hp > damage ? hp-damage : 1u) : (hp >= damage ? hp-damage : 0u);
                require(stored == expected);
            }
        }
    }
    for (unsigned ammo = 0; ammo <= 400; ++ammo) {
        for (auto mode : {CounterCheat::Off, CounterCheat::Infinite, CounterCheat::NeverZero}) {
            const auto result = protect_counter_store(mode, ammo, static_cast<std::uint8_t>(ammo-1), (ammo & 255) != 0);
            auto high = ammo >> 8;
            if (!result.carry) high = (high - 1) & 255;
            const unsigned stored = high & 128 ? 0 : (high << 8) | result.value;
            const unsigned expected = mode == CounterCheat::Infinite ? std::max(1u, ammo) :
                mode == CounterCheat::NeverZero ? std::max(1u, ammo ? ammo-1 : 0u) : (ammo ? ammo-1 : 0u);
            require(stored == expected);
            if (mode != CounterCheat::Off || ammo) {
                const auto credited = credit_before_debit(mode, ammo);
                require(credited-1u == expected);
            }
        }
    }
    std::cout << "Cheat rules: " << checks << " arithmetic, borrow and floor checks passed\n";
}
