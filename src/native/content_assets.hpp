#pragma once
#include "native_memory_bus.hpp"
#include <memory>
#include <string>
#include <vector>

namespace golgo13::native {
// External content only: no IPS payload is embedded or required by the build.
// Native logic supports the known text/graphics patch, not arbitrary patched
// machine code. Validate the resulting pair before admitting a content variant.
std::shared_ptr<const decomp::NativeCartridgeImage> make_decensor_assets(
    const decomp::NativeCartridgeImage& original,const std::vector<std::uint8_t>& patch,
    std::string& error);
bool read_decensor_file(const std::string& path,std::vector<std::uint8_t>& patch,std::string& error);
} // namespace golgo13::native
