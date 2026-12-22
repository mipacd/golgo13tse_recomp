#pragma once
// Platform-independent policies; KallistiOS calls live in console_main.cpp.
#include <algorithm>
#include <array>
#include <cstdint>
#include "../../host/input_feedback.hpp"

namespace golgo::dreamcast {
enum class VideoMode { Standard480, Anamorphic480, DreamHal720 };
struct PictureRect {int x,y,width,height;};
inline PictureRect picture_rect(VideoMode mode, bool extended) {
    // The logical 640x480 canvas is displayed as 16:9 in both wide modes.
    // Keep non-scrolling modes at a physical 4:3, centred inside that canvas.
    const int width=mode!=VideoMode::Standard480 && !extended ? 480 : 640;
    const int height=mode==VideoMode::Standard480 && extended ? 360 : 480;
    return {(640-width)/2,(480-height)/2,width,height};
}
inline std::uint32_t rumble_command(const host::FeedbackPulse& pulse) {
    const unsigned power=std::max(pulse.low,pulse.high);
    if(!power || !pulse.milliseconds)return 0x10; // Motor one, stopped.
    const unsigned level=std::clamp((power*7u+32767u)/65535u,1u,7u);
    // Maple word: continuous, motor 1, equal forward/back power, 32 Hz.
    // We stop explicitly using the pulse's millisecond deadline. No device-
    // dependent decay/inclination bits, which some official packs ignore.
    return 0x11u | (level<<8) | (level<<12) | (32u<<16);
}
using LcdImage=std::array<std::uint8_t,192>;
template<class Glyph> LcdImage hud_lcd(unsigned life,unsigned bullets,Glyph glyph) {
    LcdImage image{};
    const auto text=[&](int y,char label,unsigned value) {
        const char chars[]{label,' ',char('0'+std::min(value,999u)/100),char('0'+std::min(value,999u)/10%10),char('0'+std::min(value,999u)%10)};
        int x=5;
        for(char c:chars){
            const auto* g=glyph(c);
            if(g){
                for(int r=0;r<5;++r)for(int col=0;col<3;++col)if(g[r]&(4>>col)){
                    for(int dy=0;dy<2;++dy)for(int dx=0;dx<2;++dx){
                        const unsigned bit=(y+r*2+dy)*48+x+col*2+dx;
                        image[bit/8]|=std::uint8_t(0x80u>>(bit%8));
                    }
                }
            }
            x+=8;
        }
    };
    text(3,'L',life);text(19,'B',bullets);return image;
}
}
