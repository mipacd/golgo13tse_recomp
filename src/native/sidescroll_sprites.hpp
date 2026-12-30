#pragma once
#include "tile_frame.hpp"
#include "flight_player.hpp"
#include "sidescroll_projectiles.hpp"
#include <memory>
namespace golgo13::decomp {class SceneController;class NativeCartridgeImage;}
namespace golgo13::native {
struct SideScrollBand;
// Presentation snapshots follow the same pre-update boundary as CPU OAM/DMA.
// Priority/opacity become tile commands; the GPU still rasterizes all color.
class SideScrollSprites {
public:
    SideScrollSprites();
    ~SideScrollSprites();
    void begin(){native_.begin();}
    void freeze(const decomp::SceneController&) noexcept;
    void append(SideScrollBand&,const TileBand&,const decomp::NativeCartridgeImage&,
        const decomp::NativeVideoReadView&,const decomp::NativePpuRegisterState&,
        const std::array<std::uint8_t,256>& oam, bool reveal_left = false);
    TileFrame& native_frame() noexcept {return native_;}
    const TileFrame& native_frame() const noexcept {return native_;}
private:
    struct Actor {std::uint8_t type=0,variant=0,y=240,oam=0;int world_x=0;};
    struct Fragment {TileQuad quad;unsigned priority=0;bool occluded=false,hud=false,behind=false,world=false;};
    std::array<Actor,15> actors_{};
    unsigned count_=0,room_=256,phase_=0;
    std::array<std::uint8_t,2> room_chr_{};
    decomp::FlightPlayerState flight_{};
    decomp::SideScrollProjectileState projectiles_{};
    std::vector<Fragment> fragments_;
    TileFrame native_;
    struct Workspace;
    std::unique_ptr<Workspace> workspace_;
};
} // namespace golgo13::native
