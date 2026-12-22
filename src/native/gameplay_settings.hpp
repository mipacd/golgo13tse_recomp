#pragma once
#include "gameplay_rules.hpp"
#include "cheats.hpp"
#include "difficulty.hpp"
namespace golgo13::native {
inline bool valid_cheats(const golgo::host::CheatSettings& settings) noexcept {
    return static_cast<unsigned>(settings.health)<=2 && static_cast<unsigned>(settings.bullets)<=2;
}
inline decomp::GameplayRules gameplay_rules_for(const golgo::host::CheatSettings& settings,bool challenge=false,
    golgo::host::Difficulty difficulty=golgo::host::Difficulty::Normal) noexcept {
    return {static_cast<decomp::CounterProtection>(settings.health),static_cast<decomp::CounterProtection>(settings.bullets),
        settings.disable_passive_health_loss,challenge,static_cast<decomp::Difficulty>(difficulty)};
}
} // namespace golgo13::native
