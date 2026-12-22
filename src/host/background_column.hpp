#pragma once
#include <array>
#include <cstdint>

namespace golgo::host {
enum class BackgroundFormat { Room, PanZoom };
struct BackgroundSource {
    BackgroundFormat format = BackgroundFormat::Room;
    // Two packed descriptor-table selectors per 256-pixel room page.
    std::array<std::uint8_t,32> parameters{};
    std::uint16_t stream = 0;
    std::uint8_t descriptor_family = 0;
    std::uint8_t tile_family = 0;
};
struct BackgroundColumn {
    // Left/right 8-pixel columns, each spanning the 30 visible tile rows.
    std::array<std::array<std::uint8_t,30>,2> tiles{};
    // One background palette selector per vertical 16-pixel metatile.
    std::array<std::uint8_t,15> palettes{};
};
class BackgroundReader {
public:
    virtual ~BackgroundReader() = default;
    virtual bool read(unsigned bank,std::uint16_t address,std::uint8_t& value) const = 0;
};
// Decode a world-space 16-pixel column using the original room / pan-zoom
// descriptor formats. This owns no PPU or RAM and never changes bank mapping.
bool decode_background_column(const BackgroundReader& reader,const BackgroundSource& source,
                              unsigned world_column,BackgroundColumn& result);
}
