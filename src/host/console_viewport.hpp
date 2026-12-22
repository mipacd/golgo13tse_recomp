#pragma once
#include <algorithm>
#include <array>

namespace golgo::host {
enum class ConsoleDisplay : unsigned { Standard480, Anamorphic480, DreamHal720 };

// Physical output and the game's logical camera aspect are independent.
// Coordinates use a 480-line reference plane, then map to the scanout raster.
// DreamHAL's active samples occupy 448/465 of the 1280-wide signal and 704
// lines. Preserve square physical proportions within that active rectangle.
class ConsoleViewport {
public:
    explicit ConsoleViewport(ConsoleDisplay mode=ConsoleDisplay::Standard480):mode_(mode){}
    unsigned width() const noexcept {return mode_==ConsoleDisplay::DreamHal720 ? 448 : 640;}
    unsigned height() const noexcept {return mode_==ConsoleDisplay::DreamHal720 ? 704 : 480;}
    unsigned bands() const noexcept {return mode_==ConsoleDisplay::DreamHal720 ? 2 : 1;}
    float reference_width() const noexcept {
        return mode_==ConsoleDisplay::Standard480 ? 640.f : mode_==ConsoleDisplay::Anamorphic480 ?
            480.f*16/9 : (448.f*1280/465)*(480.f/704);
    }
    std::array<float,2> point(float x,float y,unsigned band=0) const noexcept {
        if(mode_==ConsoleDisplay::Standard480)return {x,y};
        return {x*(width()/reference_width()),y*(height()/480.f)-band*352.f};
    }
    std::array<float,4> native_pane(float camera_width=320) const noexcept {
        const float sy=std::min(reference_width()/camera_width,2.f),sx=sy*1.25f;
        return {(reference_width()-256*sx)/2,(480-240*sy)/2,256*sx,240*sy};
    }
private:
    ConsoleDisplay mode_;
};
}
