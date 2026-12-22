#include "../platform/dreamcast/tile_sampling.hpp"
#include <algorithm>
#include <cmath>
#include <iostream>
#include <stdexcept>
int main() {
    try {
        unsigned samples=0;
        for(unsigned tile=0;tile<8192;++tile)for(unsigned source=0;source<8;++source)
            for(unsigned width=1;width<=8-source;++width)for(unsigned flip=0;flip<2;++flip)for(unsigned x:{0u,1u})for(float center:{0.f,.5f}) {
                golgo13::native::TileQuad q;q.tile=tile;q.x=x;q.source_x=source;q.width=width;q.height=1;q.flip_x=flip;
                const auto uv=golgo13::dreamcast::tile_atlas_coordinates(q);
                const float left=x*2.5f,span=width*2.5f;
                for(unsigned screen=static_cast<unsigned>(std::ceil(std::max(0.f,left-center)));screen+center<left+span;++screen) {
                    const float t=(screen+center-left)/span;
                    const auto sampled=static_cast<unsigned>(std::floor((uv.u0+(uv.u1-uv.u0)*t)*512));
                    const unsigned local=source+static_cast<unsigned>(std::floor((screen+center)/2.5f))-x;
                    const unsigned expected=(tile%32)*16+4+(flip ? 7-local : local);
                    if(golgo13::dreamcast::tile_atlas_page(tile)!=tile/1024)
                        throw std::runtime_error("Atlas tile page is incorrect");
                    if(sampled!=expected)throw std::runtime_error("Clipped/flipped atlas U sample crossed a texel boundary");
                    ++samples;
                }
            }
        for(unsigned tile=0;tile<8192;++tile)for(unsigned source=0;source<8;++source)
            for(unsigned height=1;height<=8-source;++height) {
                golgo13::native::TileQuad q;q.tile=tile;q.width=1;q.source_y=source;q.height=height;
                const auto uv=golgo13::dreamcast::tile_atlas_coordinates(q);
                for(unsigned row=0;row<height*2;++row) {
                    const float t=row/(height*2.f);
                    const unsigned sampled=static_cast<unsigned>(std::floor((uv.v0+(uv.v1-uv.v0)*t)*512));
                    if(sampled!=((tile%1024)/32)*16+4+source+row/2)throw std::runtime_error("Clipped atlas V sample crossed a texel boundary");
                    ++samples;
                }
            }
        std::cout<<"Atlas point sampling: "<<samples<<" samples across all tiles, source spans and horizontal flips passed\n";
    }catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
}
