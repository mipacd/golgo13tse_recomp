#pragma once
#include "test_route_input.hpp"
namespace golgo13::native::test {
// Approach conversations without shooting their actors. Other modes retain
// the ordinary campaign navigation, including aimed pan/zoom encounters.
inline std::uint8_t dialogue_input(const decomp::SceneController& scene,unsigned tick) {
    const auto input=campaign_input(scene,tick);
    return scene.opening().state().prg_bank_shadow==0 && scene.phase()==decomp::GameplayPhase::RoomCode0 ?
        static_cast<std::uint8_t>(input & ~1u) : input;
}
}
