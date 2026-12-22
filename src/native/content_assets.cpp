#include "content_assets.hpp"
#include "content_crc.hpp"
#include "ips_patch.hpp"
#include <algorithm>
#include <fstream>

namespace golgo13::native {
std::shared_ptr<const decomp::NativeCartridgeImage> make_decensor_assets(
    const decomp::NativeCartridgeImage& original,const std::vector<std::uint8_t>& patch,
    std::string& error) {
    error.clear();
    constexpr std::array<std::uint8_t,16> header{{78,69,83,26,8,16,16,0,0,0,0,0,0,0,0,0}};
    std::vector<std::uint8_t> image(std::begin(header),std::end(header));
    image.insert(image.end(),original.program_data().begin(),original.program_data().end());
    image.insert(image.end(),original.character_data().begin(),original.character_data().end());
    if(golgo::host::content_crc32(image)!=0x9881D1B4u){error="DECENSOR BASE ASSETS DO NOT MATCH";return {};}
    std::vector<std::uint8_t> edited;
    if(!golgo::host::apply_ips(patch,image,edited,error))return {};
    if(!std::equal(std::begin(header),std::end(header),edited.begin())){
        error="DECENSOR PATCH CHANGES CARTRIDGE HEADER";return {};
    }
    auto result=std::make_shared<const decomp::NativeCartridgeImage>(
        std::vector<std::uint8_t>(edited.begin()+16,edited.begin()+16+131072),
        std::vector<std::uint8_t>(edited.begin()+16+131072,edited.end()));
    // Fingerprints describe supported content, without replacement text or
    // graphical payload. Equivalent IPS encodings remain acceptable.
    constexpr std::array<std::uint64_t,2> supported{{0xF219EAA37D480772ull,0x33A4CEA26F36D136ull}};
    if(result->identity()!=supported){error="UNSUPPORTED NATIVE DECENSOR CONTENT";return {};}
    return result;
}
bool read_decensor_file(const std::string& path,std::vector<std::uint8_t>& output,std::string& error) {
    error.clear();std::ifstream file(path,std::ios::binary|std::ios::ate);
    if(!file){error="DECENSOR.IPS NOT FOUND";return false;}
    const auto size=file.tellg();
    if(size<8 || size>4*1024*1024){error="INVALID DECENSOR.IPS SIZE";return false;}
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));file.seekg(0);
    if(!file.read(reinterpret_cast<char*>(bytes.data()),bytes.size())){error="CANNOT READ DECENSOR.IPS";return false;}
    output=std::move(bytes);return true;
}
} // namespace golgo13::native
