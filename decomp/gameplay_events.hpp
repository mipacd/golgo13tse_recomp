#pragma once
#include <array>
#include <cstdint>
namespace golgo13::decomp {
enum class GameplayEvent : std::uint8_t { Projectile, Damage, Grenade, TrapFall };
// Transient output of one committed update, never game continuation state.
struct GameplayEvents {
    std::array<std::uint16_t,4> counts{};
    void add(GameplayEvent event) noexcept {
        const auto index=static_cast<unsigned>(event);
        if(index<counts.size() && counts[index]!=65535)++counts[index];
    }
    bool empty() const noexcept {return counts==std::array<std::uint16_t,4>{};}
    bool operator==(const GameplayEvents& other) const noexcept {return counts==other.counts;}
};
} // namespace golgo13::decomp
