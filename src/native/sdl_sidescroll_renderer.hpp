#pragma once
#include "sidescroll_frame.hpp"
#include "health_bar.hpp"
#include <memory>
#include <string>
struct SDL_Renderer;struct SDL_Texture;
namespace golgo13::native {
struct SdlSideScrollStats {bool supported=false,active=false;unsigned width=0,height=0,quads=0;std::string error;};
// Three immutable alpha-mask atlases let SDL color the original two-bit tiles
// on the GPU. No per-frame CHR recoloring or wide CPU color raster is used.
class SdlSideScrollRenderer {
public:
    explicit SdlSideScrollRenderer(SDL_Renderer*);
    ~SdlSideScrollRenderer();
    const SdlSideScrollStats& stats() const noexcept;
    SDL_Texture* draw(const SideScrollFrame&,const decomp::NativeCartridgeImage&,
        const std::vector<HudRectangle>& health={},unsigned target_width=0,unsigned target_height=0);
private:
    struct Impl;std::unique_ptr<Impl> impl_;
};
}
