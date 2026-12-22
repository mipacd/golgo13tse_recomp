// Optional diagnostic executable. Uses the shipping PowerVR tile renderer,
// synthetic graphics and tile-only output; it never renders a CPU framebuffer.
#include <kos.h>
#include "tile_renderer.hpp"
#include "tile_probe_scene.hpp"
#include <memory>
KOS_INIT_FLAGS(INIT_DEFAULT);
int main() {
    vid_set_mode(DM_640x480,PM_RGB565);
    pvr_init_params_t parameters{};
    parameters.opb_sizes[PVR_LIST_OP_POLY]=PVR_BINSIZE_32;
    parameters.opb_sizes[PVR_LIST_PT_POLY]=PVR_BINSIZE_32;
    parameters.vertex_buf_size=512*1024;parameters.opb_overflow_count=2;
    if(pvr_init(&parameters)!=0)return 1;
    auto image=golgo13::native::test::tile_probe_assets();
    auto display=std::make_unique<golgo13::native::FrameDevices>();
    golgo13::native::TileFrame frame;
    golgo13::native::test::tile_probe_scene(*display,frame,image,false);
    auto renderer=std::make_unique<golgo13::dreamcast::TileRenderer>();
    if(!renderer->initialize(*image))return 2;
    const golgo13::native::HealthBarOverlay no_hud;
    for(;;)renderer->present(frame,no_hud);
}
