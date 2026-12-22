#include "video_output.hpp"
#include "linear_surface.h"
#include <dc/sq.h>
extern "C" {
#include "video_module.h"
}

namespace golgo13::dreamcast {
namespace {
// Keep the initialized TA/render width. Scanout displays only the first 448
// pixels of each padded row, avoiding driver/emulator assumptions about 640.
constexpr unsigned scanout_stride=640;
constexpr unsigned surface_bytes=scanout_stride*704*2;
}
VideoOutput::~VideoOutput(){shutdown();}
bool VideoOutput::set_mode(VideoMode mode,std::string& error){
    error.clear();
    if(static_cast<unsigned>(mode)>2 || band_open_){error="INVALID VIDEO TRANSITION";return false;}
    if(mode==mode_)return true;
    if(mode==VideoMode::DreamHal720 && vid_check_cable()!=CT_VGA){error="720P REQUIRES VGA";return false;}
    pvr_wait_ready();pvr_wait_render_done();vid_waitvbl();
    if(mode==VideoMode::DreamHal720){
        if(!allocation_){
            allocation_=pvr_mem_malloc(2*surface_bytes+64);
            if(!allocation_){error="720P FRAMEBUFFER ALLOCATION FAILED";return false;}
            const auto offset=(std::uintptr_t(allocation_)-PVR_RAM_INT_BASE+63)&~std::uintptr_t(63);
            if(offset+2*surface_bytes>PVR_RAM_SIZE){pvr_mem_free(allocation_);allocation_=nullptr;error="UNSUPPORTED VRAM ALLOCATION";return false;}
            // One interleaved allocation reserves two contiguous equal spans,
            // one in each 32-bit VRAM bank. Neither span overlaps textures.
            addresses_={std::uint32_t(offset/2),std::uint32_t(offset/2+0x400000)};
            for(auto address:addresses_)sq_clr(reinterpret_cast<void*>(PVR_RAM_BASE+address),surface_bytes);
        }
        STARTUP_Adopt_KOS_Video(vid_check_cable(),0);
        STARTUP_720p_VGA_PVR(FB_RGB565);
        // FB_R_SIZE: 448 visible pixels, 704 lines, skip the 192-pixel tail.
        *reinterpret_cast<volatile std::uint32_t*>(0xa05f805c)=
            ((1+(scanout_stride-448)/2)<<20)|(703<<10)|(448/2-1);
        // Retain the initialized 640x480 TA matrices. Each GPU band is only
        // 640x352 including padding; scanout shows 448x704 active pixels.
        front_=0;vid_set_start(addresses_[front_]);
    }else vid_set_mode(DM_640x480,PM_RGB565);
    mode_=mode;rendered_bands_=0;return true;
}
bool VideoOutput::begin_band(unsigned band){
    if(band_open_ || band!=rendered_bands_ || band>=bands())return false;
    if(mode_==VideoMode::DreamHal720){
        if(golgo_pvr_begin_linear_surface(addresses_[front_^1]+band*scanout_stride*352*2,scanout_stride,352)!=0)return false;
    }else {pvr_wait_ready();pvr_scene_begin();}
    band_open_=true;return true;
}
bool VideoOutput::finish_band(){
    if(!band_open_)return false;
    bool good=true;
    if(mode_==VideoMode::DreamHal720)good=golgo_pvr_finish_linear_surface()==0;
    else pvr_scene_finish();
    band_open_=false;if(good)++rendered_bands_;return good;
}
void VideoOutput::finish_frame(){
    if(band_open_ || rendered_bands_!=bands())return;
    if(mode_==VideoMode::DreamHal720){vid_waitvbl();front_^=1;vid_set_start(addresses_[front_]);}
    rendered_bands_=0;
}
void VideoOutput::shutdown(){
    if(!allocation_)return;
    pvr_wait_ready();pvr_wait_render_done();vid_waitvbl();
    if(mode_==VideoMode::DreamHal720)vid_set_mode(DM_640x480,PM_RGB565);
    pvr_mem_free(allocation_);allocation_=nullptr;mode_=VideoMode::Standard480;
}
}
