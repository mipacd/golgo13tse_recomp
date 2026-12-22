#pragma once
#include "room_assets.hpp"
#include "room_tile_assets.hpp"
#include "panorama_assets.hpp"
#include "scene_controller.hpp"
#include <array>
#include <optional>

namespace golgo13::native {
// Read-only rendering policy for one captured band. No game RAM/PPU writes,
// borrowed video pointers or persistent exploration state are owned here.
class SceneryEdges {
public:
    struct Tile { std::uint8_t graphic=0,palette=0,x=0,y=0; };
    SceneryEdges() = default;
    SceneryEdges(bool enabled,const decomp::SceneController* scene,
        const decomp::RoomAssets* rooms,const decomp::RoomTileAssets* tiles,unsigned scroll_x,
        const decomp::PanoramaAssets* panoramas=nullptr);
    bool active() const noexcept {return active_;}
    bool reveal(unsigned x) const noexcept;
    unsigned boundary(unsigned x) const noexcept;
    unsigned row_boundary(unsigned y) const noexcept;
    std::optional<Tile> replacement(unsigned x,unsigned local_y,unsigned screen_y=0) const noexcept;
    bool mask_row(unsigned index,unsigned sprite_y,unsigned sprite_x,unsigned tile,unsigned attributes,
        unsigned height,std::uint8_t low,std::uint8_t high,const std::array<std::uint16_t,32>& colors) const noexcept;
private:
    bool active_=false,decode_=false,panorama_=false;
    unsigned camera_=0,right_repair_=256;
    std::array<unsigned,4> indices_{};
    std::array<std::optional<decomp::RoomTileAssets::Column>,4> columns_{};
    const decomp::RoomTileAssets::Column* column(unsigned x) const noexcept;
};
}
