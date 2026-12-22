#pragma once
#include <string>
#include <vector>
namespace golgo13::native {
// Preference envelope bounds, independent of SDL/GLSL. Resource paths and
// preset semantics are validated by the full host when it loads the chain.
inline bool valid_shader_selection(const std::vector<std::string>& paths) noexcept {
    if(paths.size()>16)return false;
    std::size_t total=0;
    for(const auto& path:paths){
        if(path.empty() || path.size()>512 || (total+=path.size())>4096)return false;
        for(unsigned char byte:path)if(byte<32 || byte==127)return false;
    }
    return true;
}
} // namespace golgo13::native
