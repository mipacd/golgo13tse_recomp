#pragma once
#include "shader_pipeline.hpp"
#include <SDL.h>

namespace golgo13::native {
// Optional desktop presentation. Owns no game state or CPU framebuffer. The
// caller first draws the ordinary frame, then supplies its game texture/pane;
// menus and the maze sidebar remain readable outside the filtered game pane.
class SdlShaderRenderer {
public:
    explicit SdlShaderRenderer(SDL_Renderer* renderer);
    bool supported() const {return pipeline_.supported();}
    unsigned passes() const {return pipeline_.passes();}
    bool load(const golgo::host::ShaderPlan& plan,std::string& error){return pipeline_.load(plan,error);}
    bool draw(SDL_Texture* input,SDL_FRect logical_pane,std::uint64_t frame,std::string& error);
    bool copy(SDL_Texture* input,SDL_FRect logical_pane,std::string& error);
    void reset_temporal(){pipeline_.reset_temporal();}
private:
    SDL_Renderer* renderer_;
    golgo::host::ShaderPipeline pipeline_;
};
} // namespace golgo13::native
