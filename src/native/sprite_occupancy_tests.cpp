#include "sprite_occupancy.hpp"
#include <iostream>
#include <stdexcept>
using golgo13::native::SpriteOccupancy;
int main(){try{
    unsigned cases=0;
    for(unsigned pattern=0;pattern<256;++pattern)for(bool flip:{false,true})
    for(unsigned source=0;source<8;++source)for(unsigned width=1;width<=8-source;++width)
    for(unsigned x=0;x<32;++x){
        SpriteOccupancy::Row row{};SpriteOccupancy::paint(row,x,source,width,flip,pattern);
        for(unsigned bit=0;bit<64;++bit){
            bool expected=false;
            if(bit>=x && bit<x+width){const unsigned texel=source+bit-x;expected=(pattern>>(flip ? texel : 7-texel))&1;}
            if(SpriteOccupancy::test(row,bit)!=expected)throw std::runtime_error("Fragment opacity differs from independent per-texel reference");
        }++cases;
    }
    SpriteOccupancy::Row row{};
    for(unsigned x=0;x<560;++x){SpriteOccupancy::mark(row,x);if(!SpriteOccupancy::test(row,x))throw std::runtime_error("Claim bit missing");}
    for(unsigned word=0;word<17;++word)if(row[word]!=0xffffffffu)throw std::runtime_error("Full ownership word differs");
    if(row.back()!=0xffffu)throw std::runtime_error("Partial ownership word differs");
    for(unsigned x=0;x<560;++x)if(!SpriteOccupancy::test(row,x))throw std::runtime_error("Earlier claim overwritten");
    for(unsigned x=560;x<576;++x)if(SpriteOccupancy::test(row,x))throw std::runtime_error("Out-of-view bits claimed");
    row.fill(0);SpriteOccupancy::paint(row,552,0,8,false,255);
    for(unsigned x=0;x<576;++x)if(SpriteOccupancy::test(row,x)!=(x>=552 && x<560))throw std::runtime_error("Rightmost fragment exceeds row");
    std::cout<<cases<<" fragment patterns and full-width ownership passed\n";
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
