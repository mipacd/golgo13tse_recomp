#include "decensor.hpp"
#include "content_crc.hpp"
#include "ips_patch.hpp"
#include "cyc_mod.h"
#include "cyc_state.h"
#include "cyc_core.h"
#include "hw_internal.h"
#include <vector>
#include <fstream>
#include <filesystem>

namespace golgo::host {
namespace {
std::vector<std::uint8_t> original,restored;
std::uint32_t original_prg=0,restored_prg=0;
bool ready=false,enabled=false;
std::uint32_t prg_hash(const std::vector<std::uint8_t>& payload) {
    std::uint32_t value=2166136261u;
    for (std::size_t i=0;i<hw_cart.prg_len;++i) value=(value^payload[i])*16777619u;
    return value;
}
bool compatible(std::uint32_t stored,std::uint32_t current) {
    // Only this validated, geometry-preserving pair shares machine layout.
    return ready && (stored==original_prg || stored==restored_prg) &&
        (current==original_prg || current==restored_prg);
}
}
bool initialize_decensor(const std::string& patch_path,std::string& error) {
    ready=false; enabled=false; original.clear(); restored.clear();
    cyc_state_set_prg_compatibility(nullptr);
    if (!hw_cart.prg || !hw_cart.chr || hw_cart.prg_len!=131072 || hw_cart.info.chr_size!=131072) {
        error="DECENSOR REQUIRES THE SUPPORTED ORIGINAL ROM"; return false;
    }
    std::ifstream file(std::filesystem::u8path(patch_path),std::ios::binary|std::ios::ate);
    if(!file){error="PLACE DECENSOR.IPS BESIDE THE EXECUTABLE";return false;}
    const auto size=file.tellg();if(size<8 || size>4*1024*1024){error="INVALID DECENSOR.IPS SIZE";return false;}
    std::vector<std::uint8_t> patch(static_cast<std::size_t>(size));file.seekg(0);if(!file.read(reinterpret_cast<char*>(patch.data()),patch.size())){error="CANNOT READ DECENSOR.IPS";return false;}
    constexpr std::uint8_t header[]{78,69,83,26,8,16,16,0,0,0,0,0,0,0,0,0};
    std::vector<std::uint8_t> image(std::begin(header),std::end(header));
    image.insert(image.end(),hw_cart.prg,hw_cart.prg+hw_cart.prg_len);
    image.insert(image.end(),hw_cart.chr,hw_cart.chr+hw_cart.info.chr_size);
    if (content_crc32(image)!=0x9881d1b4u) { error="DECENSOR BASE ROM DOES NOT MATCH"; return false; }
    original.assign(image.begin()+16,image.end());
    std::vector<std::uint8_t> edited;if(!apply_ips(patch,image,edited,error))return false;image=std::move(edited);
    if (!std::equal(std::begin(header),std::end(header),image.begin())) {
        error="DECENSOR PATCH CHANGES CARTRIDGE HEADER"; return false;
    }
    restored.assign(image.begin()+16,image.end());
    original_prg=prg_hash(original); restored_prg=prg_hash(restored);
    ready=true; cyc_state_set_prg_compatibility(compatible); error.clear(); return true;
}
bool set_decensor(bool value,std::string& error) {
    if (!ready) { error="DECENSOR BASE ROM IS UNAVAILABLE"; return false; }
    const auto& payload=value ? restored : original;
    if (!cyc_mod_apply_cart_payload(payload.data(),payload.size())) { error="CANNOT APPLY DECENSOR CONTENT"; return false; }
    enabled=value; error.clear(); return true;
}
bool decensor_enabled() { return enabled; }
bool decensor_ready() { return ready; }
std::uint32_t decensor_payload_crc() {
    if (!hw_cart.prg || !hw_cart.chr) return 0;
    std::vector<std::uint8_t> current(hw_cart.prg,hw_cart.prg+hw_cart.prg_len);
    current.insert(current.end(),hw_cart.chr,hw_cart.chr+hw_cart.info.chr_size);
    return content_crc32(current);
}
bool decensor_compiled_prg() { return !hw_prg_modified; }
}
