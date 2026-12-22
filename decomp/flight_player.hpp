#pragma once
#include "game_viewport.hpp"
#include <cstdint>
namespace golgo13::decomp {
// Extended helicopter position, independent of its byte-sized native sprite
// anchor. World X is committed with viewport X for collision and room events.
struct FlightPlayerState {
    std::uint8_t room=255;
    std::uint16_t viewport_x=24;
    std::int32_t world_x=0;
    bool scripted=false;
    bool active() const noexcept {return room!=255;}
    bool valid() const noexcept {
        if(!active())return viewport_x==24 && world_x==0 && !scripted;
        return room<79 && viewport_x>=24 && viewport_x<=528 && world_x>=-65536 && world_x<=131071;
    }
};
struct FlightPlayerFrame {
    std::uint8_t room=255;
    ActorViewport viewport{};
};
} // namespace golgo13::decomp
