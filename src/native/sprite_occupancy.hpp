#pragma once
#include <array>
#include <cstdint>

namespace golgo13::native {
// Boolean sprite/background ownership only, never a color framebuffer.
// Thirty-two-bit words avoid software 64-bit shifts on the reduced targets.
struct SpriteOccupancy {
    static constexpr unsigned columns=560,words=(columns+31)/32;
    using Row=std::array<std::uint32_t,words>;
    static bool test(const Row& row,unsigned x) noexcept {return (row[x/32]>>(x&31))&1;}
    static void mark(Row& row,unsigned x) noexcept {row[x/32]|=std::uint32_t{1}<<(x&31);}
    // Tile fragments satisfy 1<=width<=8, source_x+width<=8, x+width<=560.
    // Bit zero in the destination corresponds to the leftmost screen pixel.
    static void paint(Row& row,unsigned x,unsigned source_x,unsigned width,bool flip,std::uint8_t pattern) noexcept {
        unsigned bits=pattern;
        if(!flip){
            bits=((bits&0x55u)<<1)|((bits>>1)&0x55u);
            bits=((bits&0x33u)<<2)|((bits>>2)&0x33u);
            bits=((bits&0x0fu)<<4)|((bits>>4)&0x0fu);
        }
        const unsigned mask=(bits>>source_x)&((1u<<width)-1),shift=x&31,word=x/32;
        row[word]|=mask<<shift;
        if(shift+width>32)row[word+1]|=mask>>(32-shift);
    }
};
}
