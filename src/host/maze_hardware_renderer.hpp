#pragma once
#include "maze_scene.hpp"
#include <memory>
#include <string>
struct SDL_Renderer;
struct SDL_Texture;
namespace golgo::host {
struct MazeHardwareStats {
    bool supported=false,active=false;
    int width=0,height=0;
    unsigned triangles=0;
    unsigned laser_beams=0;
    bool fall_active=false,fall_landing=false;
    float fall_travel=0;
    std::string status;
};
class MazeHardwareRenderer {
public:
    explicit MazeHardwareRenderer(SDL_Renderer* renderer);
    ~MazeHardwareRenderer();
    bool enable(bool value,std::string& error);
    bool enabled() const;
    void resolution(MazeRenderResolution value);
    MazeRenderResolution resolution() const;
    void reset_camera();
    // Returns a GPU render target, or nullptr to retain the original picture.
    SDL_Texture* draw(SDL_Texture* original,int width,int height,std::uint64_t frame);
    const MazeHardwareStats& stats() const;
private:
    struct Impl;std::unique_ptr<Impl> impl_;
};
}
