#pragma once
#include <kos.h>
#include "tile_frame.hpp"
#include "health_bar.hpp"
#include "maze_overlay.hpp"
#include "native_memory_bus.hpp"
#include "maze_scene.hpp"
#include "maze_sprite_overlay.hpp"
#include "sidescroll_frame.hpp"
#include "video_output.hpp"
#include "console_viewport.hpp"
#include <array>
#include <algorithm>

namespace golgo13::dreamcast {
// PowerVR owns all color rasterization. The shared command builder resolves
// clipping/priority; immutable CHR tiles occupy one hardware palette atlas.
class TileRenderer {
public:
    struct MazeStats {bool active=false,truncated=false,budget_exceeded=false;unsigned triangles=0,tiles=0,rectangles=0;};
    // Developer probe only: CPU tile-stream time and submitted command bytes.
    // render_ns is reserved (zero); no driver/GPU duration is inferred here.
    struct SubmissionStats {std::uint64_t submission_ns=0,render_ns=0;std::uint32_t vertex_bytes=0;};
    bool initialize(const decomp::NativeCartridgeImage& image);
    void set_output(VideoOutput* output) noexcept {output_=output;}
    void set_aspect(golgo::host::AspectRatio aspect) noexcept {
        const float width=aspect==golgo::host::AspectRatio::Wide16x9 ? 427.f : aspect==golgo::host::AspectRatio::Wide21x9 ? 560.f : 320.f;
        viewport_=golgo::host::ConsoleViewport(output_ ? static_cast<golgo::host::ConsoleDisplay>(output_->mode()) : golgo::host::ConsoleDisplay::Standard480);
        native_sy_=std::min(viewport_.reference_width()/width,2.f);native_sx_=native_sy_*1.25f;
        native_x_=(viewport_.reference_width()-256*native_sx_)/2;native_y_=(480-240*native_sy_)/2;
    }
    std::array<float,4> native_pane() const noexcept {return {native_x_,native_y_,256*native_sx_,240*native_sy_};}
    void set_sidebar(const native::MapOverlay* sidebar) noexcept {sidebar_=sidebar;}
    void present(const native::TileFrame& frame,const native::HealthBarOverlay& health_bar,const std::vector<native::HudRectangle>& overlay={});
    bool present_sidescroll(const native::SideScrollFrame&,const native::HealthBarOverlay&);
    void present_map(const native::MazeMapOverlay& overlay,const std::vector<native::HudRectangle>& extra={});
    void present_overlay(const std::vector<native::HudRectangle>& rectangles,const std::vector<native::HudRectangle>& extra={});
    bool present_maze(const golgo::host::MazeSceneFrame& scene,const native::MazeSpriteOverlay& artwork,
        const native::HealthBarOverlay& health_bar,const std::vector<native::HudRectangle>& overlay={});
    const MazeStats& maze_stats() const noexcept {return maze_stats_;}
    const SubmissionStats& submission_stats() const noexcept {return submission_stats_;}
    void shutdown();
private:
    VideoOutput* output_=nullptr;
    golgo::host::ConsoleViewport viewport_;
    unsigned output_band_=0;
    bool canvas_pass_=false;
    std::array<std::array<std::uint32_t,4>,64> uploaded_palettes_{};
    std::array<bool,64> palette_valid_{};
    bool palette_format_set_=false;
    void upload_palettes(const std::array<std::array<std::uint32_t,4>,64>&,unsigned);
    void begin_scene();
    void end_scene();
    template<class Draw> bool render_bands(Draw&& draw);
    void rectangle(float,float,float,float,float,std::uint32_t,float=0,float=0,float=0,float=0);
    void draw_frame(const native::TileFrame&,const native::HealthBarOverlay&,const std::vector<native::HudRectangle>&);
    bool draw_sidescroll(const native::SideScrollFrame&,const native::HealthBarOverlay&);
    bool draw_maze(const golgo::host::MazeSceneFrame&,const native::MazeSpriteOverlay&,const native::HealthBarOverlay&,const std::vector<native::HudRectangle>&);
    void draw_overlay(const std::vector<native::HudRectangle>&,const std::vector<native::HudRectangle>&);
    float native_x_=0,native_y_=0,native_sx_=2.5f,native_sy_=2.f;
    const native::MapOverlay* sidebar_=nullptr;
    void draw_sidebar();
    pvr_ptr_t atlas_=nullptr;
    pvr_ptr_t sidescroll_canvas_=nullptr;
    pvr_poly_hdr_t sidescroll_header_{};
    pvr_poly_hdr_t backdrop_{};
    alignas(32) pvr_poly_hdr_t headers_[8*64]{};
    MazeStats maze_stats_;
    SubmissionStats submission_stats_;
};
} // namespace golgo13::dreamcast
