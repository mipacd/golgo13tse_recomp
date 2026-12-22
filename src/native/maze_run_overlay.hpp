#pragma once
#include "frame_runtime.hpp"

namespace golgo13::native {
// Portable UI commands. Console hosts submit these rectangles to the GPU;
// the desktop host can paint the identical command list into its UI canvas.
class MazeRunOverlay {
public:
    void update(const FrameRuntime& game,bool map_open=false);
    void paint(std::array<std::uint32_t,256*240>& pixels) const noexcept;
    const std::vector<HudRectangle>& rectangles() const noexcept {return rectangles_;}
private:
    std::vector<HudRectangle> rectangles_;
    void text(unsigned x,unsigned y,const std::string& value,std::uint32_t color,unsigned scale=1);
};
}
