#include "console_viewport.hpp"
#include <cmath>
#include <iostream>
#include <stdexcept>
using namespace golgo::host;
namespace {
void check(bool good,const char* why){if(!good)throw std::runtime_error(why);}
void near(float a,float b,const char* why){check(std::abs(a-b)<.001f,why);}
void checks(){
    const ConsoleViewport standard;
    check(standard.width()==640 && standard.height()==480 && standard.bands()==1,"standard raster changed");
    check(standard.native_pane()==std::array<float,4>{0,0,640,480},"standard native pane changed");
    for(const auto mode:{ConsoleDisplay::Standard480,ConsoleDisplay::Anamorphic480,ConsoleDisplay::DreamHal720}){
        const ConsoleViewport view(mode);const auto w=view.reference_width();
        const auto first=view.point(0,0),last=view.point(w,480);
        near(first[0],0,"left raster origin");near(first[1],0,"top raster origin");
        near(last[0],view.width(),"right raster extent");near(last[1],view.height(),"bottom raster extent");
        // A native scene remains 4:3 physically, even on anamorphic scanout.
        const auto pane=view.native_pane();const auto a=view.point(pane[0],pane[1]),b=view.point(pane[0]+pane[2],pane[1]+pane[3]);
        const float physical_x_per_sample=mode==ConsoleDisplay::Standard480 ? 1.f : mode==ConsoleDisplay::Anamorphic480 ? 4.f/3 : 1280.f/465;
        near((b[0]-a[0])*physical_x_per_sample/(b[1]-a[1]),4.f/3,"native physical aspect distorted");
        near(pane[0]*2+pane[2],w,"native pane not centered");
        for(float camera:{320.f,427.f,560.f}){
            const auto p=view.native_pane(camera);
            check(p[0]>=-.001f && p[1]>=-.001f && p[0]+p[2]<=w+.001f && p[1]+p[3]<=480.001f,"camera pane outside output");
        }
        if(mode==ConsoleDisplay::DreamHal720){
            check(view.width()==448 && view.height()==704 && view.bands()==2,"720p active raster wrong");
            const float seam=352.f*480/704;
            near(view.point(0,seam,0)[1],352,"top band seam");
            near(view.point(0,seam,1)[1],0,"bottom band seam");
            for(float y:{-10.f,0.f,70.f,240.f,400.f,480.f,500.f}){
                const auto upper=view.point(123,y,0),lower=view.point(123,y,1);
                near(upper[0],lower[0],"band horizontal drift");near(upper[1]-lower[1],352,"band vertical discontinuity");
            }
        }
    }
}
}
int main(){try{checks();std::cout<<"Console physical aspects, centered cameras and band seams passed\n";}
catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
