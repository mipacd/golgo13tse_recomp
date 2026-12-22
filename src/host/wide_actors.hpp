#pragma once
#include <cstdint>

namespace golgo::host {
struct ActorHitbox {
    int x = 0, y = 0, width = 0, height = 0;
};
// Resolve the current bank-six animation, independent of native OAM visibility.
bool wide_actor_hitbox(std::uint16_t record, ActorHitbox& result);
int wide_room_width();
void enable_wide_actors(bool enabled);
void reset_wide_actors();
void begin_wide_actor_frame();
void capture_wide_actor_row(unsigned y, int camera);
void present_wide_actor_row(unsigned y, int native_x, int width,
                            const bool* background_opaque, std::uint32_t* output);
}
