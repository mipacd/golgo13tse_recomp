#pragma once
#include "shader_preset.hpp"
#include <cstdint>
#include <memory>
struct SDL_Renderer;
struct SDL_Texture;
namespace golgo::host {
enum class ShaderCoordinates {NormalizedViewport,LogicalSDL};
// Top-left destination. LogicalSDL retains fractional SDL scaling/cropping;
// normalized coordinates preserve the existing shared pipeline interface.
struct ShaderDestination {float x=0,y=0,width=1,height=1;ShaderCoordinates coordinates=ShaderCoordinates::NormalizedViewport;};
// SDL/OpenGL adapter. Parsing and chain descriptions stay platform independent.
class ShaderPipeline {
public:
    ShaderPipeline(); ~ShaderPipeline();
    void initialize(SDL_Renderer* renderer);
    bool supported() const;
    bool load(const ShaderPlan& plan,std::string& error);
    bool draw(SDL_Texture* input,int width,int height,std::uint64_t frame,std::string& error,ShaderDestination destination={});
    // Stock GPU blit, independent of filter passes and temporal history.
    bool copy(SDL_Texture* input,int width,int height,std::string& error,ShaderDestination destination={});
    unsigned passes() const;
    void clear();
    void reset_temporal();
private:
    struct Impl; std::unique_ptr<Impl> impl_;
};
}
