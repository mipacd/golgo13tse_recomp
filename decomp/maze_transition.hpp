#pragma once
#include "maze_view.hpp"
#include <array>
#include <cstdint>
#include <optional>
#include <vector>

namespace golgo13::decomp {
// Byte arithmetic is intentional: the original ladders and falls can adjust
// coordinates across a boundary before the destination descriptor is loaded.
struct MazeCoordinateChange {
    enum class Kind : std::uint8_t { Preserve, Set, Add };
    Kind kind=Kind::Preserve;
    std::uint8_t value=0;
    std::uint8_t apply(std::uint8_t previous) const noexcept;
    bool changes() const noexcept {return kind!=Kind::Preserve;}
};
struct MazeArrival {
    std::uint8_t selector=0;
    MazePose pose{};
};
struct MazeTransition {
    MazeCoordinateChange room,x,y;
    // One original fall passes through two selector increments. Keep both
    // publications while the compatibility snapshot is still in use.
    std::uint8_t room_steps=0;
    bool reverse_facing=false;
    bool reload_descriptor=true;
    std::optional<std::uint8_t> campaign_room;
    MazeArrival arrive(std::uint8_t selector,MazePose pose) const noexcept;
};

// Immutable semantic destinations. Handler words are kept solely for the
// existing RAM/save projection and checked reference admission, never executed.
class MazeTransitionCatalog {
public:
    struct Decision {MazeTransition transition;std::uint16_t compatibility_handler=0;};
    explicit MazeTransitionCatalog(const std::vector<std::uint8_t>& program);
    const Decision* interaction(std::uint8_t index) const noexcept;
    const Decision* fall(std::uint8_t selector) const noexcept;
    std::uint8_t graphic_flags(std::uint8_t index) const noexcept {return graphic_flags_[index];}
    static std::optional<Decision> stock_interaction(unsigned index) noexcept;
    static std::optional<Decision> stock_fall(unsigned selector) noexcept;
private:
    std::array<std::optional<Decision>,22> interactions_{};
    std::array<std::optional<Decision>,18> falls_{};
    std::array<std::uint8_t,256> graphic_flags_{};
};
}
