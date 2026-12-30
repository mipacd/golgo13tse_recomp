#pragma once

#include "native_ppu_registers.hpp"
#include "native_video_view.hpp"
#include "scene_display.hpp"
#include <array>
#include <cstdint>
#include <vector>

namespace golgo13::native {
class SceneryEdges;

// A clipped rectangle of an immutable 8x8 asset tile. Palette groups 0..3
// are background; 4..7 are sprites. Coordinates remain in the game's pane.
struct TileQuad {
    std::uint16_t tile=0,x=0,y=0;
    std::uint8_t source_x=0,source_y=0,width=0,height=0,palette=0;
    bool flip_x=false;
};

// Optional unclaimed sprite fragments for replacement scene renderers. A
// fragment contains only nonzero texels; occlusion records the old background,
// independently of OAM ownership. This lets a renderer remove a replaced
// object before deciding which underlying sprite owns a pixel.
struct SpriteTileFragment {
    TileQuad quad;
    std::uint8_t slot=0;
    bool occluded=false;
};

struct TileBand {
    unsigned first_row=0,end_row=0;
    std::uint8_t mask=0;
    std::array<std::uint16_t,32> colors{};
    std::vector<TileQuad> quads;
    std::vector<SpriteTileFragment> sprite_layers;
};

// Presentation data only: no CPU, platform handles, borrowed RAM pointers,
// or save-state ownership. Commands capture mapping/scroll/OAM at each band.
// Backdrop colors and transparent texels let GPU hosts draw the same picture
// without composing all 61,440 color pixels on the CPU.
class TileFrame {
public:
    void begin();
    void append(const decomp::NativeVideoReadView& video,
                const decomp::NativePpuRegisterState& registers,
                const std::array<std::uint8_t,256>& oam,
                const std::array<std::uint16_t,32>& colors,
                unsigned first,unsigned end,unsigned source_first,
                decomp::BackgroundSource source,const SceneryEdges* edges=nullptr);
    void complete() noexcept {bands_.resize(used_);ready_=true;}
    bool ready() const noexcept {return ready_;}
    const std::vector<TileBand>& bands() const noexcept {return bands_;}
    void capture_sprite_layers(bool value) noexcept {capture_sprite_layers_=value;}
private:
    std::vector<TileBand> bands_;
    unsigned used_=0;
    bool ready_=false;
    bool capture_sprite_layers_=false;
};
// Rare native fallback for a frame that mixes extended and native bands.
// Mapping, priority and per-band palette changes are already captured here.
void raster_native_tiles(const TileFrame&,const std::vector<std::uint8_t>& chr,
    std::array<std::uint16_t,256*240>& pixels);

} // namespace golgo13::native
