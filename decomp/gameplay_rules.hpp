#pragma once
#include <cstdint>
#include <optional>

namespace golgo13::decomp {
enum class CounterProtection : std::uint8_t { Off, Infinite, NeverZero };
enum class Difficulty : std::uint8_t { Easy, Normal, Hard };
struct EnemyDamageState {
    std::uint8_t half_damage=0,expected_health=0,type=0;
    bool valid() const noexcept {return half_damage<=1 && type<=63 && (!half_damage || expected_health!=0);}
    unsigned apply(Difficulty mode,std::uint8_t kind,std::uint8_t health,unsigned damage=1) noexcept {
        if(mode!=Difficulty::Hard){*this={};return mode==Difficulty::Easy ? damage*2 : damage;}
        if(type!=kind || expected_health!=health)half_damage=0;
        const unsigned units=damage+half_damage,amount=units/2;
        half_damage=static_cast<std::uint8_t>(units%2);type=kind;
        expected_health=static_cast<std::uint8_t>(health>amount ? health-amount : 0);
        if(!expected_health)half_damage=0;
        return amount;
    }
};

// Immutable for a complete semantic update. Returning a value makes previews
// independent of host state and avoids side effects during admission checks.
// Challenge runs can override cheats without changing the user's preferences.
struct GameplayRules {
    CounterProtection health=CounterProtection::Off;
    CounterProtection ammunition=CounterProtection::Off;
    bool disable_passive_health_loss=false;
    bool challenge=false;
    Difficulty difficulty=Difficulty::Normal;
    bool valid() const noexcept {
        return static_cast<unsigned>(health)<=2 && static_cast<unsigned>(ammunition)<=2 && static_cast<unsigned>(difficulty)<=2;
    }
    std::uint8_t player_damage(std::uint8_t amount) const noexcept {
        return difficulty==Difficulty::Easy ? static_cast<std::uint8_t>((unsigned(amount)+1)/2) :
            difficulty==Difficulty::Hard ? static_cast<std::uint8_t>(amount>127 ? 255 : unsigned(amount)*2) : amount;
    }
    bool protects_health() const noexcept {return !challenge && health!=CounterProtection::Off;}
    bool protects_ammunition() const noexcept {return !challenge && ammunition!=CounterProtection::Off;}
    static std::optional<std::uint16_t> debit(CounterProtection mode,std::uint16_t before,unsigned amount) noexcept {
        if(mode==CounterProtection::Off)return std::nullopt;
        if(mode==CounterProtection::Infinite)return before ? before : 1;
        return before>amount ? static_cast<std::uint16_t>(before-amount) : 1;
    }
    std::optional<std::uint16_t> health_debit(std::uint16_t before,unsigned amount) const noexcept {
        return debit(challenge ? CounterProtection::Off : health,before,amount);
    }
    std::optional<std::uint16_t> ammunition_debit(std::uint16_t before) const noexcept {
        return debit(challenge ? CounterProtection::Off : ammunition,before,1);
    }
    std::optional<std::uint8_t> passive_health_debit(std::uint8_t before) const noexcept {
        if(difficulty==Difficulty::Easy)return before;
        if(challenge)return std::nullopt;
        if(disable_passive_health_loss)return before;
        const auto result=debit(health,before,1);
        return result ? std::optional<std::uint8_t>(static_cast<std::uint8_t>(*result)) : std::nullopt;
    }
};
} // namespace golgo13::decomp
