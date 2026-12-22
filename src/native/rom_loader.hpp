#pragma once
#include "native_memory_bus.hpp"
#include <filesystem>
#include <memory>
#include <vector>

namespace golgo13::native {
// Decode user-supplied cartridge data in memory. No extracted assets or ROM
// payload are generated, installed, or compiled into the executable.
std::shared_ptr<const decomp::NativeCartridgeImage> decode_cartridge_rom(const std::vector<std::uint8_t>& bytes);
std::shared_ptr<const decomp::NativeCartridgeImage> load_cartridge_rom(const std::filesystem::path& path);
std::filesystem::path find_cartridge_rom(const std::filesystem::path& directory);
}
