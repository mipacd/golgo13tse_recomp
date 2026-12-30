#pragma once
#include <SDL.h>

namespace golgo13::native {
// SDL disables its default batching when the renderer is chosen explicitly.
// GXM must submit the tile stream together, rather than begin/end a GPU scene
// for each rectangle. This must run before SDL_CreateRenderer.
inline bool enable_sdl_frame_batching(){
    return SDL_SetHintWithPriority(SDL_HINT_RENDER_BATCHING,"1",SDL_HINT_OVERRIDE)==SDL_TRUE &&
        SDL_GetHintBoolean(SDL_HINT_RENDER_BATCHING,SDL_FALSE)==SDL_TRUE;
}
}
