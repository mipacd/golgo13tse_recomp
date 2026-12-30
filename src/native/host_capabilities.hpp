#pragma once

namespace golgo13::native {
// Counts follow the existing ordered portable settings enums. A platform can
// admit only a prefix without exposing unsupported modes or accepting them
// through a copied desktop settings file.
struct HostCapabilities {
    unsigned aspects=3,audio_layouts=4,maze_resolutions=4;
    bool keyboard=true,window_modes=true,match_refresh=true;
    bool maze_3d=true,direct_widescreen=false;
};
constexpr HostCapabilities vita_capabilities() noexcept {return {2,2,2,false,false,false,false,true};}
constexpr HostCapabilities host_capabilities() noexcept {
#ifdef GOLGO_PLATFORM_VITA
    return vita_capabilities();
#else
    return {};
#endif
}
} // namespace golgo13::native
