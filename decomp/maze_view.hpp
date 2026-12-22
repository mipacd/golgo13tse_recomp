#pragma once
#include <array>
#include <cstdint>
#include <optional>

namespace golgo13::decomp {
enum class MazeFacing : std::uint8_t { North, East, South, West };
struct MazePose {
    std::uint8_t x=0,y=0;
    MazeFacing facing=MazeFacing::North;
};

// Owned view geometry. Compatibility projection uses $00/$01, $8C-$AE;
// the calculation itself has no memory bus, CPU pointer or platform objects.
struct MazeMapViewState {
    std::uint8_t forward_step=0,side_step=0;
    std::array<std::uint8_t,3> field_selectors{};
    std::array<std::uint8_t,12> cell_bytes{};
    std::array<std::uint8_t,12> near_fields{};
    std::array<std::uint8_t,8> far_fields{};
};
struct MazeViewSample {
    MazeMapViewState view;
    std::array<std::uint8_t,12> offsets{};
};
class MazeViewSampler {
public:
    // The original view uses byte-wrapped offsets, including lookahead outside
    // the logical grid. Callers supply an explicit 256-byte sampling window.
    static std::optional<MazeViewSample> sample(std::uint8_t width,MazePose pose,
        const std::array<std::uint8_t,256>& window,
        const std::array<std::uint8_t,6>& selectors) noexcept;
};
}
