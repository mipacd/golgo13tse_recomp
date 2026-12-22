#pragma once

#include "room_tile_assets.hpp"

namespace golgo13::decomp {

// Immutable scenery for assassination/pan-and-zoom scenes. The four-page
// panorama wraps independently of side-scrolling room parameter pages.
class PanoramaAssets {
public:
    struct Descriptor {
        std::uint16_t background_stream = 0;
        std::uint8_t palette = 0, banks = 0;
        std::array<std::uint8_t, 128> columns{};
        bool immutable_stream = false;
    };
    explicit PanoramaAssets(const std::vector<std::uint8_t>& program);
    const Descriptor* descriptor(std::uint8_t raw_room) const noexcept;
    std::optional<std::uint8_t> stream_byte(std::uint16_t stream, std::uint8_t offset) const noexcept;
    const RoomTileAssets::StripFamily* strips(std::uint8_t family) const noexcept;
    const RoomTileAssets::TileSet* tiles(std::uint8_t family) const noexcept;
    std::optional<RoomTileAssets::Reference> reference(std::uint16_t base, std::uint8_t offset) const noexcept;
    std::optional<RoomTileAssets::Column> column(std::uint16_t stream,
        std::uint8_t layout_family, std::uint8_t tile_family, unsigned index) const noexcept;
private:
    std::array<Descriptor, 26> descriptors_{};
    std::array<RoomTileAssets::StripFamily, 3> strips_{};
    std::array<RoomTileAssets::TileSet, 13> tiles_{};
    bool valid_ = false;
};
}
