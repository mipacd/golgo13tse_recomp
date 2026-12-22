#pragma once
#include "game_viewport.hpp"
#include <array>
#include <cstdint>

namespace golgo13::decomp {
// Simulation positions are independent of the byte-sized OAM projection.
enum class ProjectileKind : std::uint8_t {Ground,Flying,Underwater};
struct SideScrollProjectile {
    std::int32_t world_x=0;
    std::uint8_t y=240,attributes=0;
    bool active=false;
    void clear() noexcept {*this={};}
    bool valid() const noexcept {
        return active ? y<232 && world_x>=-65536 && world_x<=131071 : world_x==0 && y==240 && attributes==0;
    }
};
struct SideScrollProjectileState {
    std::array<SideScrollProjectile,4> shots{};
    std::uint8_t room=255;
    std::uint16_t camera=0;
    ProjectileKind kind=ProjectileKind::Ground;
    bool active() const noexcept {return room!=255;}
    unsigned capacity() const noexcept {return kind==ProjectileKind::Underwater ? 2 : 4;}
    unsigned first_sprite() const noexcept {return kind==ProjectileKind::Ground ? 8 : kind==ProjectileKind::Flying ? 5 : 7;}
    unsigned projected_count() const noexcept {return kind==ProjectileKind::Flying ? 4 : 2;}
    std::uint8_t tile() const noexcept {return kind==ProjectileKind::Ground ? 0xbe : kind==ProjectileKind::Flying ? 0x16 : 0x3c;}
    int speed() const noexcept {return kind==ProjectileKind::Ground ? 6 : kind==ProjectileKind::Flying ? 8 : 4;}
    unsigned hit_width() const noexcept {return kind==ProjectileKind::Ground ? 8 : 16;}
    bool valid() const noexcept {
        if(static_cast<unsigned>(kind)>2 || (!active() && kind!=ProjectileKind::Ground))return false;
        if(room!=255 && room>=79)return false;
        if(room==255 && camera)return false;
        for(unsigned i=0;i<shots.size();++i)if(!shots[i].valid() || ((room==255 || i>=capacity()) && shots[i].active))return false;
        return true;
    }
};
struct SideScrollProjectileFrame {
    std::uint8_t room=255;
    ActorViewport viewport{};
    ProjectileKind kind=ProjectileKind::Ground;
};
} // namespace golgo13::decomp
