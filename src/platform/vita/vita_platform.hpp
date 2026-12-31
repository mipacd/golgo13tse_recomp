#pragma once
namespace golgo13::native::vita {
inline constexpr const char* data_directory="ux0:data/Golgo13Recomp";
inline constexpr const char* rom_file="ux0:data/Golgo13Recomp/golgo13tse.nes";
inline constexpr const char* patch_file="ux0:data/Golgo13Recomp/decensor.ips";
void initialize();
void log(const char* format,...);
}
