#pragma once
#include "console_model.hpp"

namespace golgo::dreamcast {
// Test-build telemetry, refreshed once per second by the platform host.
// F = logical updates/second, C/P = update/presentation milliseconds,
// U = missing audio frames/second, in hundreds of frames.
template<class Glyph>
LcdImage diagnostic_lcd(const std::array<unsigned,4>& values,Glyph glyph,
    const std::array<unsigned,4>* detail=nullptr,bool sound_page=false,bool maze_page=false) {
    LcdImage image{};
    constexpr char labels[]{'F','C','P','U','L','D','A','Q'};
    constexpr char sound_labels[]{'S','I','E','V'};
    constexpr char maze_labels[]{'M','O','G','B'};
    for(unsigned line=0;line<(detail ? 8u : 4u);++line){
        const unsigned value=std::min(line<4 ? values[line] : (*detail)[line-4],9999u);
        const char text[]{line>=4 && maze_page ? maze_labels[line-4] :
            sound_page && line>=4 ? sound_labels[line-4] : labels[line],' ',char('0'+value/1000),
            char('0'+value/100%10),char('0'+value/10%10),char('0'+value%10)};
        for(unsigned column=0;column<6;++column){
            const auto* shape=glyph(text[column]);
            if(!shape)continue;
            for(unsigned y=0;y<5;++y)for(unsigned x=0;x<3;++x){
                if(!(shape[y]&(4u>>x)))continue;
                const unsigned bit=(2+(line%4)*7+y)*48+
                    (detail ? (line/4)*24 : 12)+column*4+x;
                image[bit/8]|=std::uint8_t(0x80u>>(bit%8));
            }
        }
    }
    return image;
}
}
