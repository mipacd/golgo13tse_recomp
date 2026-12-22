#pragma once
#include "../../decomp/game_viewport.hpp"

namespace golgo::host {
enum class AspectRatio { Native, Wide16x9, Wide21x9 };
struct ScreenLayout {
    int width = 256;
    int native_x = 0;
    bool extended = false;
};
// Presentation extent, separate from the ROM's page allocation. The first
// city room's last two metatile columns lie beyond the sky/exit scenery.
// Keep this exception local: other rooms retain their full decoded extent.
inline int scenery_view_width(int phase, int room, int allocated_width) {
    return golgo13::decomp::room_scenery_width(phase, room, allocated_width);
}
// Preserve square NES pixels. 427 is the nearest whole-pixel width to 240*16/9.
inline ScreenLayout screen_layout(AspectRatio aspect, bool sidescroll, int camera, int world_width = 0,
                                  bool auto_scroll = false) {
    const auto view = golgo13::decomp::game_viewport(
        static_cast<golgo13::decomp::ViewportAspect>(aspect), sidescroll, camera, world_width, auto_scroll);
    return {view.width, view.native_x, view.extended};
}
}
