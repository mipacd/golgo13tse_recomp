#pragma once
#include <cstdint>
#include <vector>
namespace golgo::host {
inline std::uint32_t content_crc32(const std::vector<std::uint8_t>& data) {
    std::uint32_t crc=0xFFFFFFFFu;
    for (const auto byte:data) {
        crc^=byte;
        for (unsigned bit=0;bit<8;++bit) crc=(crc>>1)^((crc&1) ? 0xEDB88320u : 0);
    }
    return ~crc;
}
}
