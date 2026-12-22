#pragma once
#include <algorithm>
#include <cstdint>

namespace golgo13::decomp {
// Shared presentation/gameplay geometry. These values are host policy and
// derived camera bounds, not ROM RAM fields or serialized simulation state.
enum class ViewportAspect : std::uint8_t { Native, Wide16x9, Wide21x9 };
struct GameViewport {
    int width = 256, native_x = 0;
    bool extended = false;
    int world_left(int camera) const noexcept { return camera - native_x; }
    bool retains(int camera, int world_x, unsigned world_y, int padding = 16) const noexcept {
        return extended && world_y < 232 && world_x >= world_left(camera) - padding &&
            world_x < world_left(camera) + width + padding;
    }
};
inline int room_scenery_width(int phase, int room, int allocated_width) noexcept {
    return phase == 3 && room == 1 && allocated_width == 2048 ? 2016 : allocated_width;
}
inline GameViewport game_viewport(ViewportAspect aspect, bool sidescroll, int camera,
                                 int world_width = 0, bool auto_scroll = false) noexcept {
    GameViewport result;
    result.width = aspect == ViewportAspect::Wide16x9 ? 427 : aspect == ViewportAspect::Wide21x9 ? 560 : 256;
    result.extended = sidescroll && result.width > 256 && (world_width == 0 || world_width >= result.width);
    const int margin = (result.width - 256) / 2;
    result.native_x = result.extended ? (auto_scroll ? 0 : std::clamp(camera, 0, margin)) : margin;
    if (result.extended && world_width >= result.width) {
        const int left = std::clamp(camera - result.native_x, 0, world_width - result.width);
        result.native_x = camera - left;
    }
    return result;
}
struct ActorViewport {
    GameViewport view;
    int camera = 0;
    int scenery_width = 0;
    bool retains(int x, unsigned y) const noexcept { return view.retains(camera, x, y); }
};
} // namespace golgo13::decomp
