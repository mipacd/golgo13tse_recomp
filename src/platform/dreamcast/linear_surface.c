/* Platform-only adapter for the pinned KOS SDK, whose legacy RTT API lacks
   sized linear-framebuffer targets. The game and portable modules use no KOS
   internals. Link with --wrap=pvr_begin_queued_render; omission fails to link.

   Retain KOS's fenced RTT scheduling (no automatic scanout swap), but let its
   original render setup write one bounded surface in the 32-bit framebuffer
   address space. Textures normally use the interleaved 64-bit address space.
   No SDK function is copied or replaced wholesale. */
#include <dc/pvr.h>
#include <dc/video.h>
#include "pvr_internal.h"
#include "linear_surface.h"

static volatile unsigned active, width_px, height_px, completed;
static volatile uint32_t linear_address;
static unsigned expected;
void __real_pvr_begin_queued_render(void);

void __wrap_pvr_begin_queued_render(void) {
    if(!active) {__real_pvr_begin_queued_render();return;}
    /* This executes in KOS's render-start interrupt. All prior GPU work was
       fenced before publishing active; only this surface can be queued. */
    volatile pvr_frame_buffers_t *frame=&pvr_state.frame_buffers[pvr_state.view_target^1];
    const uint32_t old_frame=frame->frame,old_x=pvr_state.pclip_x,old_y=pvr_state.pclip_y;
    const int old_w=pvr_state.w,old_h=pvr_state.h,old_texture=pvr_state.curr_to_texture;
    frame->frame=linear_address;
    pvr_state.w=width_px;pvr_state.h=height_px;
    pvr_state.pclip_x=(width_px-1)<<16;pvr_state.pclip_y=(height_px-1)<<16;
    pvr_state.curr_to_texture=0; /* Hardware framebuffer addressing, not RTT's bit 24. */
    __real_pvr_begin_queued_render();
    pvr_state.curr_to_texture=old_texture; /* KOS must still suppress page flipping. */
    pvr_state.w=old_w;pvr_state.h=old_h;
    pvr_state.pclip_x=old_x;pvr_state.pclip_y=old_y;frame->frame=old_frame;
    ++completed;
}
int golgo_pvr_begin_linear_surface(uint32_t address,unsigned width,unsigned height) {
    if(active || !width || !height || width>640 || height>480 || (width&31) ||
       (height&31) || (address&31) || address>=PVR_RAM_SIZE ||
       width*height*2>PVR_RAM_SIZE-address || vid_mode->pm!=PM_RGB565)return -1;
    pvr_wait_ready();pvr_wait_render_done();
    if(pvr_state.w!=640 || pvr_state.h!=480 || pvr_state.tw!=20 || pvr_state.th!=15)return -1;
    linear_address=address;width_px=width;height_px=height;expected=completed+1;active=1;
    uint32_t stride=width,rows=height;
    /* The bookkeeping pointer is never used as the hardware render address:
       the mandatory wrapped setup selects linear_address before ISP_START. */
    pvr_scene_begin_txr((pvr_ptr_t)PVR_RAM_INT_BASE,&stride,&rows);
    return 0;
}
int golgo_pvr_finish_linear_surface(void) {
    if(!active)return -1;
    pvr_scene_finish();pvr_wait_ready();pvr_wait_render_done();
    active=0;return completed==expected ? 0 : -1;
}
unsigned golgo_pvr_linear_surfaces(void) {return completed;}
