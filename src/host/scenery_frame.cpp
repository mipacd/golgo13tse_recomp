#include "scenery_frame.hpp"
#include <algorithm>
#include <cstring>

namespace golgo::host {
void SceneryFrame::save(std::uint8_t* out) const {
    for (const auto& row : rows) {
        std::memcpy(out,row.patterns.data(),512); out += 512;
        std::memcpy(out,row.palette.data(),16); out += 16;
        std::memcpy(out,row.source.parameters.data(),32); out += 32;
        *out++ = row.source.descriptor_family; *out++ = row.source.tile_family;
        for (auto value : {row.camera,row.world_width,row.vertical}) {
            *out++ = static_cast<std::uint8_t>(value); *out++ = static_cast<std::uint8_t>(value>>8);
        }
        *out++ = row.phase; *out++ = row.control; *out++ = row.mask; *out++ = row.program_bank;
    }
}
void SceneryFrame::load(const std::uint8_t* in) {
    for (auto& row : rows) {
        row = {};
        std::memcpy(row.patterns.data(),in,512); in += 512;
        std::memcpy(row.palette.data(),in,16); in += 16;
        std::memcpy(row.source.parameters.data(),in,32); in += 32;
        row.source.descriptor_family = *in++; row.source.tile_family = *in++;
        for (auto* value : {&row.camera,&row.world_width,&row.vertical}) {
            *value = static_cast<std::uint16_t>(in[0] | in[1]<<8); in += 2;
        }
        row.phase = *in++; row.control = *in++; row.mask = *in++; row.program_bank = *in++;
    }
}
bool SceneryFrame::validate(const std::uint8_t* in) {
    for (unsigned y=0;y<240;++y,in+=row_bytes) {
        for (unsigned i=512;i<528;++i) if (in[i]>63) return false;
        const unsigned world_width = in[564] | in[565]<<8;
        const unsigned vertical = in[566] | in[567]<<8;
        if (world_width>4096 || vertical>255) return false;
    }
    return true;
}
void SceneryRenderer::paint(const SceneryRow& row,int native_x,int width,
                           std::uint32_t* output,const std::uint32_t* colors,bool* opaque) {
    if (!source_ready_ || source_.parameters != row.source.parameters ||
        source_.descriptor_family != row.source.descriptor_family || source_.tile_family != row.source.tile_family) {
        source_ = row.source; source_ready_ = true; status_.fill(0);
    }
    for (int x=0;x<width;++x) {
        if (x>=native_x && x<native_x+256) continue;
        const int world_x = row.camera+x-native_x;
        if (!row.sidescroll() || !(row.mask&8) || row.vertical>=240 || world_x<0 || world_x>=row.world_width) continue;
        const unsigned index = static_cast<unsigned>(world_x)/16;
        if (index>=columns_.size()) continue;
        if (!status_[index]) status_[index] = decode_background_column(reader_,row.source,index,columns_[index]) ? 1 : 2;
        if (status_[index]!=1) continue;
        const auto& column = columns_[index];
        const auto tile = column.tiles[(world_x>>3)&1][row.vertical>>3];
        const unsigned bit = 7-(world_x&7);
        const unsigned color = ((row.patterns[tile*2]>>bit)&1) | (((row.patterns[tile*2+1]>>bit)&1)<<1);
        if (opaque) opaque[x] = color!=0;
        const unsigned palette_index = color ? column.palettes[row.vertical>>4]*4+color : 0;
        unsigned palette = row.palette[palette_index];
        if (row.mask&1) palette &= 0x30;
        output[x] = colors[palette | (row.mask>>5)<<6];
    }
}
}
