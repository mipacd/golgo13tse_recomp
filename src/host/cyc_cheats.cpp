#include "cheats.hpp"
#include "difficulty.hpp"
#include "cyc_maze_mode.hpp"
#include "cpu6502.h"
#include "cyc_core.h"
#include "cyc_mod.h"
#include "mod_function_hooks.h"
#include <cstdio>
#include <cstdlib>

namespace golgo::host {
namespace {
CheatSettings settings;
constexpr std::uint16_t health_low = 0x38, ammo_low = 0x3A;
std::uint16_t counter(std::uint16_t address) {
    const auto* ram = cyc_cpu_ram();
    return static_cast<std::uint16_t>(ram[address] | (ram[address+1] << 8));
}
void store_counter(std::uint16_t address, std::uint16_t value) {
    cyc_mod_poke(address, static_cast<std::uint8_t>(value));
    cyc_mod_poke(address+1, static_cast<std::uint8_t>(value >> 8));
}
int protect_health(std::uint16_t) {
    const auto before=counter(health_low);
    if(runtime_difficulty()!=Difficulty::Normal) {
        const unsigned original=(static_cast<unsigned>(before&255)-cpu.a)&255;
        const auto amount=player_damage(runtime_difficulty(),original);
        cpu.a=static_cast<std::uint8_t>(before-amount);cpu.c=(before&255)>=amount;
        cpu.z=cpu.a==0;cpu.n=cpu.a>>7;
    }
    const auto result = protect_counter_store(maze_challenge() ? CounterCheat::Off : settings.health, before, cpu.a, cpu.c != 0);
    if (cpu.a != result.value || bool(cpu.c) != result.carry) {
        cpu.z = result.value == 0; cpu.n = result.value >> 7; cpu.v = 0;
    }
    cpu.a = result.value; cpu.c = result.carry;
    return 0; // Execute the original store and all its remaining gameplay work.
}
int protect_ammo(std::uint16_t) {
    if(maze_challenge())return 0;
    const auto result = protect_counter_store(settings.bullets, counter(ammo_low), cpu.a, cpu.c != 0);
    if (cpu.a != result.value || bool(cpu.c) != result.carry) {
        cpu.z = result.value == 0; cpu.n = result.value >> 7; cpu.v = 0;
    }
    cpu.a = result.value; cpu.c = result.carry;
    return 0;
}
int passive_drain(std::uint16_t) {
    if(maze_challenge() && runtime_difficulty()!=Difficulty::Easy)return 0;
    const auto mode = runtime_difficulty()==Difficulty::Easy || (!maze_challenge() && settings.disable_passive_health_loss) ? CounterCheat::Infinite : settings.health;
    const auto value = cyc_mod_peek(health_low);
    cyc_mod_poke(health_low, static_cast<std::uint8_t>(credit_before_debit(mode, value)));
    return 0;
}
int health_trade(std::uint16_t) {
    if(maze_challenge())return 0;
    const auto value = cyc_mod_peek(health_low);
    cyc_mod_poke(health_low, static_cast<std::uint8_t>(credit_before_debit(settings.health, value)));
    return 0;
}
int ammo_debit(std::uint16_t) {
    if(maze_challenge())return 0;
    store_counter(ammo_low, credit_before_debit(settings.bullets, counter(ammo_low)));
    return 0;
}
struct Site { const char* id; std::uint16_t address; NESModFunctionEntryCallback callback; };
const Site sites[] = {
    {"golgo.cheats.ground-health", 0xF9CB, protect_health},
    {"golgo.cheats.panzoom-health", 0x841E, protect_health},
    {"golgo.cheats.maze-health", 0xB444, protect_health},
    {"golgo.cheats.passive-health", 0xE8CA, passive_drain},
    {"golgo.cheats.maze-health-trade", 0x8D5D, health_trade},
    {"golgo.cheats.room-ammo", 0xEEBA, protect_ammo},
    {"golgo.cheats.panzoom-ammo", 0xB048, ammo_debit},
    {"golgo.cheats.maze-ammo", 0x8DD6, ammo_debit},
};
struct RegisterSites {
    RegisterSites() {
        for (const auto& site : sites) {
            if (!nes_mod_register_function_entry_plugin(site.id, site.address, site.callback)) {
                std::fprintf(stderr, "Cannot register cheat hook %s\n", site.id);
                std::abort();
            }
        }
    }
} register_sites;
}
const CheatSettings& runtime_cheats() { return settings; }
void set_runtime_cheats(const CheatSettings& value) {
    settings = value;
    for (unsigned i = 0; i < sizeof(sites)/sizeof(sites[0]); ++i) {
        const bool enabled = i <= 2 ? settings.health != CounterCheat::Off || runtime_difficulty()!=Difficulty::Normal : i == 4 ? settings.health != CounterCheat::Off :
            i == 3 ? settings.health != CounterCheat::Off || settings.disable_passive_health_loss || runtime_difficulty()==Difficulty::Easy :
            settings.bullets != CounterCheat::Off;
        nes_mod_set_function_hook_enabled(sites[i].id, enabled);
    }
    seed_empty_cheat_counters();
}
void seed_empty_cheat_counters() {
    if(maze_challenge())return;
    const auto* ram = cyc_cpu_ram();
    const auto bank = ram[0xFB], phase = ram[0x14];
    const bool gameplay = (bank == 0 && phase >= 3 && phase <= 5) ||
        (bank == 2 && phase >= 0x10 && phase <= 0x13) || (bank == 4 && phase == 0x20) ||
        (bank == 5 && phase == 4);
    if (!gameplay) return; // $38 is reused as a cinematic position in phase six.
    if (settings.health != CounterCheat::Off && counter(health_low) == 0)
        store_counter(health_low, settings.health == CounterCheat::Infinite ? 200 : 1);
    if (settings.bullets != CounterCheat::Off && counter(ammo_low) == 0)
        store_counter(ammo_low, settings.bullets == CounterCheat::Infinite ? 400 : 1);
}
} // namespace golgo::host
