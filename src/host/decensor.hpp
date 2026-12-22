#pragma once
#include <cstdint>
#include <string>
namespace golgo::host {
bool initialize_decensor(const std::string& patch_path,std::string& error);
bool set_decensor(bool enabled,std::string& error);
bool decensor_enabled();
bool decensor_ready();
std::uint32_t decensor_payload_crc();
bool decensor_compiled_prg();
}
