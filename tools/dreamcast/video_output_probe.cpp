// Hardware-only high-resolution output diagnostic. No game, CPU interpreter,
// software rasterizer, ROM, SDL, FM or reference backend is linked.
#include <kos.h>
#include "video_output.hpp"
#include "linear_surface.h"
#include <cstdio>
KOS_INIT_FLAGS(INIT_DEFAULT);
extern "C" {
struct NativeVideoProbe {
    std::uint32_t magic=0x47565031,version=2,mode=2,width=448,height=704,bands=2;
    std::uint32_t frames=0,surfaces=0,status=0,top_color=0,bottom_color=0;
    std::uint32_t address=0,top_rows[8]{},bottom_rows[8]{},registers[6]{};
};
volatile NativeVideoProbe golgo_native_video_probe{};
}
namespace {
void quad(float x,float y,float width,float height,std::uint32_t color,float depth=1){
    alignas(32) pvr_vertex_t vertices[4]{};
    for(unsigned i=0;i<4;++i){auto& v=vertices[i];v.flags=i==3 ? PVR_CMD_VERTEX_EOL : PVR_CMD_VERTEX;
        v.x=x+((i&1) ? width : 0);v.y=y+((i&2) ? height : 0);v.z=depth;v.argb=color;}
    pvr_prim(vertices,sizeof(vertices));
}
}
int main(){
    vid_set_mode(DM_640x480,PM_RGB565);pvr_init_params_t parameters{};
    parameters.opb_sizes[PVR_LIST_OP_POLY]=PVR_BINSIZE_32;parameters.vertex_buf_size=512*1024;parameters.opb_overflow_count=2;
    if(pvr_init(&parameters)!=0){golgo_native_video_probe.status=1;return 1;}
    golgo13::dreamcast::VideoOutput output;std::string error;
    if(!output.set_mode(golgo13::dreamcast::VideoMode::DreamHal720,error)){
        std::printf("Video probe: %s\n",error.c_str());golgo_native_video_probe.status=2;return 2;
    }
    pvr_poly_cxt_t context;pvr_poly_cxt_col(&context,PVR_LIST_OP_POLY);context.gen.culling=PVR_CULLING_NONE;
    pvr_poly_hdr_t header;pvr_poly_compile(&header,&context);pvr_set_bg_color(0,0,0);
    for(;;){
        for(unsigned band=0;band<2;++band){
            if(!output.begin_band(band)){golgo_native_video_probe.status=3;return 3;}
            pvr_list_begin(PVR_LIST_OP_POLY);pvr_prim(&header,sizeof(header));
            // Different full-band colors make an accidental 480-line crop,
            // wrong VRAM bank, pitch or second-band address easy to detect.
            quad(0,0,448,352,band ? 0xff2040e0 : 0xffe04020);
            for(unsigned row=0;row<11;++row)for(unsigned col=0;col<14;++col)
                if((row+col)&1)quad(col*32.f,row*32.f,16,16,0xff40e040,2);
            pvr_vertex_t v{};v.z=3;v.argb=0xffffff20;
            v.flags=PVR_CMD_VERTEX;v.x=128;v.y=48;pvr_prim(&v,sizeof(v));
            v.x=320;v.y=80;pvr_prim(&v,sizeof(v));
            v.flags=PVR_CMD_VERTEX_EOL;v.x=224;v.y=288;pvr_prim(&v,sizeof(v));
            pvr_list_finish();if(!output.finish_band()){golgo_native_video_probe.status=4;return 4;}
        }
        output.finish_frame();++golgo_native_video_probe.frames;
        golgo_native_video_probe.surfaces=golgo_pvr_linear_surfaces();
        // Diagnostic readback only; presentation never reads or resamples pixels.
        const auto address=output.scanout_address();golgo_native_video_probe.address=address;
        const volatile auto* pixels=reinterpret_cast<volatile std::uint16_t*>(PVR_RAM_BASE+address);
        for(unsigned row=0;row<8;++row){
            golgo_native_video_probe.top_rows[row]=pixels[row*640+10];
            golgo_native_video_probe.bottom_rows[row]=pixels[(row+352)*640+10];
        }
        constexpr unsigned offsets[]={0x44,0x48,0x4c,0x5c,0xe8,0xf4};
        for(unsigned i=0;i<6;++i)golgo_native_video_probe.registers[i]=
            *reinterpret_cast<volatile std::uint32_t*>(0xa05f8000+offsets[i]);
    }
}
