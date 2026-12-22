#include "../src/host/refresh_presenter.hpp"
#include "../src/host/screen_layout.hpp"
#include <array>
#include <cstdlib>
#include <iostream>
using namespace golgo::host;
void require(bool condition,const char* message) { if (!condition) { std::cerr<<message<<'\n'; std::exit(1); } }
int main() {
    const double step=1.0/60.0988138974;
    FrameAccumulator sampled;
    sampled.advance(0,step,true);
    require(std::abs(sampled.alpha(step/2)-0.5)<1e-8,"interpolation must include CPU/render time since the logic sample");
    require(sampled.alpha(step*2)==1,"late composition must not extrapolate beyond the latest picture");
    sampled.advance(0,step,false);
    require(sampled.alpha(step)==0,"paused interpolation must stay reset");
    for (auto aspect : {AspectRatio::Wide16x9,AspectRatio::Wide21x9}) {
        for (int camera : {1,8,32,80}) {
            const auto flight=screen_layout(aspect,true,camera,4096,true);
            require(camera-flight.native_x==camera,"flight camera must scroll from the first pixel");
        }
        const auto trimmed=screen_layout(aspect,true,1792,scenery_view_width(3,1,2048));
        require(1792-trimmed.native_x+trimmed.width==2016,"city camera must end at the sky boundary");
        require(trimmed.native_x+256==trimmed.width+32,"unused original tail must be cropped");
        require(scenery_view_width(4,1,2048)==2048 && scenery_view_width(3,2,2048)==2048,"room exception must not trim other scenes");
    }
    for (int hz : {20,30,60,120,144,240,360,1000}) {
        FrameAccumulator clock; int updates=0;
        for (int i=0;i<hz*60;++i) updates+=clock.advance(1.0/hz,step,true);
        require(std::abs(updates-60/step)<=3,"display refresh must not change gameplay speed");
        require(clock.advance(10,step,false)==0,"pause must not accumulate gameplay");
        require(clock.advance(10,step,true)==1,"resume must not catch up paused time");
        require(clock.advance(2,step,true)==1,"long stalls must not create a catch-up burst");
    }
    FrameInterpolator images;
    std::array<std::uint32_t,2> first{0xFF000000,0xFF123456},second{0xFF808080,0xFF123456};
    images.push(first.data(),2,1,1); images.push(second.data(),2,1,1);
    const auto* half=images.present(second.data(),0.5,true);
    require(half[0]==0xFF404040 && half[1]==0xFF123456,"intermediate pictures must blend motion and preserve static pixels");
    require(images.blended(),"additional refresh frames must be interpolated");
    require(images.present(second.data(),0.5,false)==second.data(),"paused/default pictures must be current and exact");
    images.push(first.data(),2,1,2);
    require(images.present(first.data(),0.5,true)==first.data(),"scene changes must reset interpolation");
    images.reset(); images.push(second.data(),2,1,2);
    require(images.present(second.data(),0.5,true)==second.data(),"load/reset must discard previous pictures");
    std::cout<<"Fixed gameplay timing at eight refresh rates, pause/stall resets and intermediate image checks passed\n";
}
