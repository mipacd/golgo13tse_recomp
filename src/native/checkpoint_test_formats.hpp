#pragma once
// Test-only conversion of a current writer's frozen prefixes into older files.
// Never used by game save/load or the build's production runtime.
#include <cstdint>
#include <stdexcept>
#include <vector>
namespace golgo13::native::test {
inline std::vector<std::uint8_t> checkpoint_version(std::vector<std::uint8_t> bytes,unsigned target) {
    if(bytes.size()<36 || target<1 || target>bytes[8])throw std::runtime_error("Invalid legacy fixture version");
    while(bytes[8]>target) {
        const unsigned version=bytes[8];
        if(version==11) {
            if(bytes.size()<47 || bytes[bytes.size()-2]!=11 || bytes.back()!=0)throw std::runtime_error("Invalid flight fixture tail");
            const auto prefix=bytes[bytes.size()-11];
            if(prefix<6 || prefix>10 || target>prefix)throw std::runtime_error("No requested flight prefix");
            bytes.resize(bytes.size()-11);bytes[8]=prefix;continue;
        }
        if(version==10) {
            if(bytes.size()<71 || bytes[bytes.size()-2]!=35 || bytes.back()!=0)
                throw std::runtime_error("Invalid vehicle-projectile fixture tail");
            const auto prefix=bytes[bytes.size()-35];
            if(prefix<6 || prefix>8 || target>prefix)throw std::runtime_error("No requested vehicle-projectile prefix");
            bytes.resize(bytes.size()-35);bytes[8]=prefix;continue;
        }
        if(version==9) {
            if(bytes.size()<70 || bytes[bytes.size()-2]!=34 || bytes.back()!=0)
                throw std::runtime_error("Invalid ground-projectile fixture tail");
            const auto prefix=bytes[bytes.size()-34];
            if(prefix<6 || prefix>8 || target>prefix)throw std::runtime_error("No requested ground-projectile prefix");
            bytes.resize(bytes.size()-34);bytes[8]=prefix;continue;
        }
        if(version==8) {
            if(bytes.size()<48 || bytes[bytes.size()-2]!=12 || bytes.back()!=0 || bytes[bytes.size()-12]>1)
                throw std::runtime_error("Invalid wide-spawn fixture tail");
            const bool maze_run=bytes[bytes.size()-12]!=0;
            if(target==7 && !maze_run)throw std::runtime_error("No maze-run prefix for version seven");
            bytes.resize(bytes.size()-12);bytes[8]=maze_run ? 7 : 6;continue;
        }
        const std::size_t tail=version>=4 ? bytes[bytes.size()-2]+256u*bytes.back() : version==3 ? 18 : 141;
        if(tail>bytes.size()-36)throw std::runtime_error("Invalid legacy fixture tail");
        bytes.resize(bytes.size()-tail);--bytes[8];
    }
    const auto little=[&](unsigned at,std::uint32_t value){for(unsigned i=0;i<4;++i)bytes[at+i]=static_cast<std::uint8_t>(value>>(8*i));};
    little(12,static_cast<std::uint32_t>(bytes.size()-36));std::uint32_t crc=~0u;
    for(std::size_t at=36;at<bytes.size();++at){crc^=bytes[at];for(unsigned bit=0;bit<8;++bit)crc=(crc>>1)^((crc&1) ? 0xedb88320u : 0);}
    little(16,~crc);return bytes;
}
}
