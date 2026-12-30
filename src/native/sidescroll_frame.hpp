#pragma once
#include "room_assets.hpp"
#include "room_tile_assets.hpp"
#include "scene_controller.hpp"
#include "screen_layout.hpp"
#include "tile_frame.hpp"
#include "sidescroll_sprites.hpp"

namespace golgo13::native {
// One captured band's world-space view. Camera is the original room camera;
// native_x locates that picture within the wider canvas without moving it.
struct SideScrollView {
    golgo::host::ScreenLayout layout{};
    int camera = 0, world_width = 0, world_left = 0;
    unsigned room = 256;
    bool sidescroll = false, dialogue = false;
    static SideScrollView capture(golgo::host::AspectRatio,
        const decomp::SceneController&, const decomp::RoomAssets&, unsigned scroll_x);
};

struct SideScrollBand {
    unsigned first_row = 0, end_row = 0;
    SideScrollView view;
    std::array<std::uint16_t, 32> colors{};
    std::vector<TileQuad> background;
    std::array<std::uint16_t,32> live_colors{};
    std::vector<TileQuad> sprites,hud,overlay_background,overlay_sprites;
    bool background_valid = false;
};

// Presentation-only scenery, sprite, dialogue and fixed HUD commands. No
// software color framebuffer, CPU hooks, platform handles or game-state writes.
// Dialogue is rebuilt from saved room owners, independently of frame history.
// Aspect-menu admission still requires complete host integration.
class SideScrollFrame {
public:
    explicit SideScrollFrame(golgo::host::AspectRatio aspect = golgo::host::AspectRatio::Native);
    bool set_aspect(golgo::host::AspectRatio) noexcept;
    golgo::host::AspectRatio aspect() const noexcept { return aspect_; }
    void invalidate() noexcept;
    void begin();
    void capture_sprites(const decomp::SceneController& scene) noexcept {sprites_.freeze(scene);}
    void append_sprites(const decomp::NativeCartridgeImage&,const decomp::NativeVideoReadView&,
        const decomp::NativePpuRegisterState&,const std::array<std::uint8_t,256>&,
        const std::array<std::uint16_t,32>&,unsigned first,unsigned end,unsigned source_first,
        decomp::BackgroundSource,const SceneryEdges*);
    void append(const decomp::SceneController&, const decomp::RoomAssets&,
        const decomp::RoomTileAssets&, const decomp::NativeVideoReadView&,
        const decomp::NativePpuRegisterState&, const std::array<std::uint16_t,32>&,
        unsigned first, unsigned end, unsigned source_first, decomp::BackgroundSource,
        const SceneryEdges* edges = nullptr);
    void complete();
    bool ready() const noexcept { return ready_; }
    const std::vector<SideScrollBand>& bands() const noexcept { return bands_; }
    const TileFrame& native_frame() const noexcept {return sprites_.native_frame();}
    bool extended_ready() const noexcept;
private:
    golgo::host::AspectRatio aspect_;
    bool ready_ = false;
    std::vector<SideScrollBand> bands_;
    SideScrollSprites sprites_;
    unsigned sprite_begin_=0;
};
} // namespace golgo13::native
