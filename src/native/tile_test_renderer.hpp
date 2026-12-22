#pragma once
// Test-only command rasterizer. Shipping GPU hosts do not compile this helper.
#include "tile_frame.hpp"
#include <algorithm>
#include <stdexcept>
#include <string>

namespace golgo13::native::test {
inline void verify_tiles(const TileFrame& frame,const std::vector<std::uint8_t>& chr,
                         const std::array<std::uint16_t,256*240>& expected) {
    if(!frame.ready())throw std::runtime_error("Incomplete tile frame published");
    std::array<std::uint16_t,256*240> actual{};
    unsigned next=0;
    for(const auto& band:frame.bands()) {
        if(band.first_row!=next || band.end_row>240)throw std::runtime_error("Tile bands are not contiguous");
        next=band.end_row;
        std::fill(actual.begin()+band.first_row*256,actual.begin()+band.end_row*256,band.colors[0]);
        for(const auto& q:band.quads) {
            if(!q.width || !q.height || q.x+q.width>256 || q.y<band.first_row || q.y+q.height>band.end_row ||
               q.source_x+q.width>8 || q.source_y+q.height>8 || q.palette>7 || q.tile*16u+15>=chr.size())
                throw std::runtime_error("Invalid tile command");
            for(unsigned dy=0;dy<q.height;++dy)for(unsigned dx=0;dx<q.width;++dx) {
                const auto sx=q.flip_x ? 7-q.source_x-dx : q.source_x+dx;
                const auto at=q.tile*16+q.source_y+dy,bit=7-sx;
                const auto color=((chr[at]>>bit)&1)|(((chr[at+8]>>bit)&1)<<1);
                if(color)actual[(q.y+dy)*256+q.x+dx]=band.colors[q.palette*4+color];
            }
        }
    }
    if(next!=240)throw std::runtime_error("Incomplete tile frame coverage");
    for(unsigned i=0;i<actual.size();++i)if(actual[i]!=expected[i])
        throw std::runtime_error("Tile command mismatch at "+std::to_string(i%256)+","+std::to_string(i/256));
}
} // namespace golgo13::native::test
