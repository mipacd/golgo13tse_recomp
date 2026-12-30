#pragma once
#include "sidescroll_frame.hpp"
#include "health_bar.hpp"
#include <SDL.h>
#include <unordered_map>

namespace golgo13::native {
// Bounded tile cache for the handheld copy renderer. Only immutable asset
// tiles are decoded here; the full scene is always composed by the GPU.
class SdlTileCopyAtlas {
public:
    explicit SdlTileCopyAtlas(SDL_Renderer* renderer):renderer_(renderer){}
    ~SdlTileCopyAtlas(){if(texture_)SDL_DestroyTexture(texture_);}
    SdlTileCopyAtlas(const SdlTileCopyAtlas&)=delete;
    SdlTileCopyAtlas& operator=(const SdlTileCopyAtlas&)=delete;
    bool prepare(const SideScrollFrame&,const decomp::NativeCartridgeImage&,const std::vector<HudRectangle>&);
    bool layer(const std::vector<TileQuad>&,const std::array<std::uint16_t,32>&,float xscale=1);
    bool rectangle(float x,float y,float w,float h,std::uint32_t color);
    bool submit();
    unsigned decoded() const noexcept{return decoded_;}
    unsigned copies() const noexcept{return copies_;}
private:
    using Key=std::uint64_t;
    struct KeyHash {std::size_t operator()(Key key) const noexcept{return std::size_t(key)^std::size_t(key>>32);}};
    static constexpr unsigned extent=512,columns=extent/8,capacity=columns*columns;
    static constexpr Key solid=Key{1}<<63;
    static Key tile_key(const TileQuad&,const std::array<std::uint16_t,32>&);
    void copy(const SDL_Rect&,const SDL_FRect&);
    SDL_Renderer* renderer_;SDL_Texture* texture_=nullptr;
    std::unordered_map<Key,unsigned,KeyHash> cache_,frame_;
    std::vector<std::uint32_t> pixels_;
    std::vector<SDL_Vertex> vertices_;
    std::uint64_t identity_=0;bool identified_=false;
    unsigned decoded_=0,copies_=0;
};
}
