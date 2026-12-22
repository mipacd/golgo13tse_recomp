#pragma once
#include "native_video_view.hpp"
#include "native_ppu_registers.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <vector>

namespace golgo13::native {
struct HudRectangle {
    unsigned x=0,y=0,width=0,height=0;
    std::uint32_t color=0;
};

// Derived presentation only. Capture the four original health sprites while
// their CHR/palette/display band is valid; never read a final-frame screenshot
// or infer glyphs from bright scenery behind the HUD. No game state is changed.
class HealthBarOverlay {
public:
    static constexpr unsigned x=14,y=19,width=85,height=10;
    void begin() noexcept {glyphs_.fill(false);rectangles_.clear();}
    void capture(const decomp::NativeVideoReadView& video,
        const decomp::NativePpuRegisterState& registers,
        const std::array<std::uint8_t,256>& oam,
        const std::array<std::uint16_t,32>& colors,unsigned first,unsigned end);
    void complete(std::uint16_t health,bool gameplay);
    bool counter_visible() const noexcept {return std::any_of(glyphs_.begin(),glyphs_.end(),[](bool ink){return ink;});}
    const std::vector<HudRectangle>& rectangles() const noexcept {return rectangles_;}
    void paint(std::array<std::uint32_t,256*240>& pixels) const noexcept;
    static bool gameplay(unsigned route,unsigned phase) noexcept;
private:
    std::array<bool,width*height> glyphs_{};
    std::vector<HudRectangle> rectangles_;
};
} // namespace golgo13::native
