#include "../platform/dreamcast/diagnostic_lcd.hpp"
#include "console_policy.hpp"
#include <iostream>
#include <stdexcept>

int main() {
    using golgo::dreamcast::diagnostic_lcd;
    using golgo13::native::console_glyph;
    try {
        const std::array<unsigned,4> values{60,23,2,170},details{15,6,2,734};
        const auto legacy=diagnostic_lcd(values,console_glyph);
        const auto expanded=diagnostic_lcd(values,console_glyph,&details);
        const auto sound=diagnostic_lcd(values,console_glyph,&details,true);
        const auto maze=diagnostic_lcd(values,console_glyph,&details,false,true);
        // Each expanded half must be a translation of a standalone display;
        // this checks labels, values, and every pixel, including row spacing.
        const auto right=diagnostic_lcd(details,console_glyph);
        const auto bit=[](const auto& image,unsigned x,unsigned y){
            const auto index=y*48+x;return (image[index/8]>>(7-index%8))&1;
        };
        for(unsigned y=0;y<32;++y)for(unsigned x=0;x<24;++x){
            // The labels differ on the right; numeric columns start at x=8.
            if(bit(expanded,x,y)!=bit(legacy,x+12,y) ||
                bit(sound,x,y)!=bit(expanded,x,y) ||
                bit(maze,x,y)!=bit(expanded,x,y) ||
                (x>=8 && (bit(expanded,x+24,y)!=bit(right,x+12,y) ||
                    bit(sound,x+24,y)!=bit(expanded,x+24,y) || bit(maze,x+24,y)!=bit(expanded,x+24,y))))
                throw std::runtime_error("VMU diagnostic columns overlap or shift");
        }
        constexpr char labels[]{'S','I','E','V'};
        constexpr char maze_labels[]{'M','O','G','B'};
        for(unsigned row=0;row<4;++row)for(unsigned y=0;y<5;++y)for(unsigned x=0;x<3;++x)
            if(bit(sound,24+x,2+row*7+y)!=unsigned((console_glyph(labels[row])[y]>>(2-x))&1) ||
               bit(maze,24+x,2+row*7+y)!=unsigned((console_glyph(maze_labels[row])[y]>>(2-x))&1))
                throw std::runtime_error("VMU sound labels are incorrect");
        const std::array<unsigned,4> capped{9999,9999,9999,9999},large{10000,12345,65535,999999};
        if(diagnostic_lcd(capped,console_glyph,&capped)!=diagnostic_lcd(large,console_glyph,&large))
            throw std::runtime_error("VMU diagnostic values overflow their columns");
        std::cout<<"VMU timing columns and saturation passed\n";
    } catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
}
