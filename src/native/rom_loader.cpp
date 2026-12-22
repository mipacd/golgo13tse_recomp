#include "rom_loader.hpp"
#include "content_crc.hpp"
#include <algorithm>
#include <array>
#include <fstream>
#include <stdexcept>
#include <string>

namespace golgo13::native {
namespace {
constexpr std::size_t bank_bytes=131072,rom_bytes=16+2*bank_bytes;
constexpr std::array<std::uint8_t,16> canonical_header{{78,69,83,26,8,16,16,0,0,0,0,0,0,0,0,0}};
std::string lower_extension(const std::filesystem::path& path){
    auto value=path.extension().u8string();
    for(auto& c:value)if(c>='A' && c<='Z')c=char(c-'A'+'a');
    return value;
}
}
std::shared_ptr<const decomp::NativeCartridgeImage> decode_cartridge_rom(const std::vector<std::uint8_t>& bytes){
    if(bytes.size()<16 || !std::equal(canonical_header.begin(),canonical_header.begin()+4,bytes.begin()))
        throw std::runtime_error("Not an iNES ROM file.");
    if(bytes[6]&4)throw std::runtime_error("Trainer ROMs are unsupported. Use an unmodified North American ROM.");
    if((bytes[7]&12)!=0 || ((bytes[6]>>4)|(bytes[7]&0xf0))!=1 || bytes[4]!=8 || bytes[5]!=16)
        throw std::runtime_error("Unsupported cartridge layout. Use the North American iNES release of Golgo 13: Top Secret Episode.");
    if(bytes.size()!=rom_bytes)throw std::runtime_error("The ROM is truncated or has unexpected trailing data.");
    // Ignore dump-header metadata when identifying the supported program and
    // graphics. This checksum is a compatibility check, not authentication.
    auto normalized=bytes;std::copy(canonical_header.begin(),canonical_header.end(),normalized.begin());
    if(golgo::host::content_crc32(normalized)!=0x9881d1b4u)
        throw std::runtime_error("Unsupported ROM revision. Use an unmodified North American Golgo 13: Top Secret Episode ROM.");
    return std::make_shared<const decomp::NativeCartridgeImage>(
        std::vector<std::uint8_t>(bytes.begin()+16,bytes.begin()+16+bank_bytes),
        std::vector<std::uint8_t>(bytes.begin()+16+bank_bytes,bytes.end()));
}
std::shared_ptr<const decomp::NativeCartridgeImage> load_cartridge_rom(const std::filesystem::path& path){
    std::ifstream file(path,std::ios::binary|std::ios::ate);
    if(!file)throw std::runtime_error("Cannot open ROM: "+path.u8string());
    const auto size=file.tellg();
    if(size<16 || size>static_cast<std::streamoff>(rom_bytes+512))throw std::runtime_error("Invalid ROM size: "+path.u8string());
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));file.seekg(0);
    if(!file.read(reinterpret_cast<char*>(bytes.data()),bytes.size()))throw std::runtime_error("Cannot read ROM: "+path.u8string());
    return decode_cartridge_rom(bytes);
}
std::filesystem::path find_cartridge_rom(const std::filesystem::path& directory){
    const auto preferred=directory/"golgo13tse.nes";
    if(std::filesystem::is_regular_file(preferred))return preferred;
    std::vector<std::filesystem::path> files;
    for(const auto& entry:std::filesystem::directory_iterator(directory))
        if(entry.is_regular_file() && lower_extension(entry.path())==".nes")files.push_back(entry.path());
    std::sort(files.begin(),files.end());
    for(const auto& path:files){try{load_cartridge_rom(path);return path;}catch(const std::runtime_error&){}}
    if(files.size()==1)return files.front(); // Report its specific validation error.
    throw std::runtime_error("Place your unmodified North American Golgo 13: Top Secret Episode ROM (.nes) beside the game executable, then launch again. No supported ROM was found in: "+directory.u8string());
}
}
