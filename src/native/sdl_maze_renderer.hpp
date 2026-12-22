#pragma once
#include "maze_scene.hpp"
#include "maze_sprite_overlay.hpp"
#include "health_bar.hpp"
#include <memory>
#include <string>
struct SDL_Renderer;
struct SDL_Texture;
namespace golgo13::native {
struct SdlMazeStats {
    bool supported=false,active=false,truncated=false;
    unsigned triangles=0,width=0,height=0;
    std::string error;
};
// GPU rasterization only. Software SDL renderers cannot enable this adapter.
class SdlMazeRenderer {
public:
    explicit SdlMazeRenderer(SDL_Renderer*);
    ~SdlMazeRenderer();
    const SdlMazeStats& stats() const noexcept;
    void reset();
    SDL_Texture* draw(const golgo::host::MazeSceneInput&,const MazeSpriteOverlay&,
        const std::vector<std::uint8_t>& characters,std::uint64_t frame,
        golgo::host::MazeRenderResolution,const std::vector<HudRectangle>& health,
        const std::vector<HudRectangle>& run);
private:
    struct Impl;std::unique_ptr<Impl> impl_;
};
}
