#pragma once
#include <filesystem>
#include <map>
#include <string>
#include <vector>
namespace golgo::host {
enum class ShaderScaleKind { Source, Viewport, Absolute };
enum class ShaderFramebuffer { RGBA8, Float16, SRGB8 };
struct ShaderScale { ShaderScaleKind kind=ShaderScaleKind::Source; float value=1; };
struct ShaderPass {
    std::filesystem::path path;
    std::string source,alias,wrap="clamp_to_edge";
    bool linear=false,mipmap=false;
    ShaderScale x,y;
    unsigned frame_mod=0;
    ShaderFramebuffer framebuffer=ShaderFramebuffer::RGBA8;
    std::vector<unsigned> lookup_indices;
    std::map<std::string,float> parameters;
};
struct ShaderLookup { std::string name; std::filesystem::path path; bool linear=true,mipmap=false; std::string wrap="clamp_to_edge"; };
struct ShaderPlan { std::vector<ShaderPass> passes; std::vector<ShaderLookup> lookups; };
std::vector<std::string> shader_catalog(const std::filesystem::path& directory);
bool load_shader_plan(const std::filesystem::path& directory,const std::vector<std::string>& selections,ShaderPlan& output,std::string& error);
}
