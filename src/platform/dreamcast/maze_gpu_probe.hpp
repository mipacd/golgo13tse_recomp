#pragma once
#include <cstdint>
// Separate presentation diagnostics; the existing gameplay probe ABI stays
// unchanged. These fields are never part of native game saves or preferences.
struct NativeMazeGpuProbe {
    std::uint32_t magic=0x474D4731,version=1,enabled=0,active=0;
    std::uint32_t presentations=0,triangles=0,tiles=0,rectangles=0;
    std::uint32_t truncated=0,budget_failures=0,floor=0,x=0,y=0,facing=0;
    std::uint32_t lasers=0,fall=0,drop_wall=0;
};
