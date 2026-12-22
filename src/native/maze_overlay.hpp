#pragma once
#include "maze_map.hpp"
#include "overworld_map.hpp"
#include "health_bar.hpp"
#include <memory>
#include <string>
namespace golgo13::native {
// Derived UI commands. Dreamcast submits these rectangles directly to PowerVR;
// it never rasterizes a map-sized color image or reads back the game framebuffer.
class MapOverlay final : private golgo::host::MazeMapCanvas {
public:
    // Hardware host reserves 1 MiB for vertices; leave 32 KiB for list/header
    // overhead. Stock layout bounds are checked against this budget in tests.
    static constexpr std::size_t maximum_stock_rectangles=7936;
    void update(std::shared_ptr<const golgo::host::MazeMap> state);
    void update_sidebar(std::shared_ptr<const golgo::host::MazeMap> state,unsigned width,const std::string& password={});
    void update(std::shared_ptr<const golgo::host::OverworldMap> state,int pan_x=0,int pan_y=0);
    void clear() noexcept {state_.reset();world_.reset();rectangles_.clear();sidebar_width_=0;sidebar_password_.clear();}
    const std::vector<HudRectangle>& rectangles() const noexcept {return rectangles_;}
    void paint(std::array<std::uint32_t,256*240>& pixels) const noexcept;
private:
    std::shared_ptr<const golgo::host::MazeMap> state_;
    std::shared_ptr<const golgo::host::OverworldMap> world_;
    int pan_x_=0,pan_y_=0;
    unsigned sidebar_width_=0;
    std::string sidebar_password_;
    std::vector<HudRectangle> rectangles_;
    void rectangle(int x,int y,int w,int h,std::uint32_t color) override;
    void text(int x,int y,const char* value,std::uint32_t color);
};
using MazeMapOverlay=MapOverlay; // Existing maze-only callers retain their API.
}
