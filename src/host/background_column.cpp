#include "background_column.hpp"

namespace golgo::host {
bool decode_background_column(const BackgroundReader& reader,const BackgroundSource& source,
                              unsigned world_column,BackgroundColumn& result) {
    const bool pan_zoom = source.format == BackgroundFormat::PanZoom;
    const unsigned bank = pan_zoom ? 2 : 0;
    const unsigned page = world_column/16, band = world_column%16;
    if (!pan_zoom && page >= 16) return false;
    auto word = [&](std::uint16_t address,std::uint16_t& value) {
        std::uint8_t low,high;
        if (!reader.read(7,address,low) || !reader.read(7,static_cast<std::uint16_t>(address+1),high)) return false;
        value = static_cast<std::uint16_t>(low | high<<8); return true;
    };
    std::uint16_t reference_base,tile_base;
    if (!word(static_cast<std::uint16_t>((pan_zoom ? 0xC75B : 0xCF74)+source.descriptor_family*2),reference_base) ||
        !word(static_cast<std::uint16_t>((pan_zoom ? 0xC7DC : 0xD028)+source.tile_family*2),tile_base)) return false;
    BackgroundColumn decoded;
    for (unsigned strip = 0; strip < 2; ++strip) {
        std::uint8_t descriptor;
        std::uint16_t address;
        if (pan_zoom) address = static_cast<std::uint16_t>(source.stream+(page&3)*32+band*2+strip);
        else {
            const auto packed = source.parameters[page*2+strip];
            address = static_cast<std::uint16_t>(0x84B5+(packed>>4)*256+(packed&15)*16+band);
        }
        if (!reader.read(bank,address,descriptor)) return false;
        // Each descriptor selects a page and an eight-reference block. The
        // upper strip supplies seven metatiles; the lower supplies eight.
        const auto references = static_cast<std::uint16_t>(reference_base+(descriptor>>5)*256+(descriptor&31)*8);
        for (unsigned index = 0; index < (strip ? 8u : 7u); ++index) {
            std::uint8_t reference;
            if (!reader.read(bank,static_cast<std::uint16_t>(references+index),reference)) return false;
            const unsigned row = (strip ? 7 : 0)+index;
            decoded.palettes[row] = reference>>6;
            for (unsigned part = 0; part < 4; ++part) {
                if (!reader.read(2,static_cast<std::uint16_t>(tile_base+(reference&63)*4+part),
                                 decoded.tiles[part&1][row*2+part/2])) return false;
            }
        }
    }
    result = decoded;
    return true;
}
}
