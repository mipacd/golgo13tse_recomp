#pragma once
#include "maze_view.hpp"
#include <cstddef>
#include <vector>

namespace golgo13::decomp {
struct MazeLayout {
    // Stable layout ID. Stock data uses the original map address; consumers
    // compare it for exploration/save identity rather than dereferencing it.
    std::uint16_t identity=0;
    std::uint8_t width=0,height=0,palette=0;
    MazePose start{};
    std::array<std::uint8_t,256> sampling_window{};
    bool valid() const noexcept {return width && width<=16 && height && height<=16;}
    std::optional<std::uint8_t> cell(unsigned x,unsigned y) const noexcept {
        if(!valid() || x>=width || y>=height)return std::nullopt;
        return sampling_window[y*width+x];
    }
};

// Immutable geometry shared by view sampling and exploration. The asset
// constructor decodes stock data; authored/generated worlds need no ROM patch.
class MazeWorld {
public:
    explicit MazeWorld(const std::vector<std::uint8_t>& program);
    MazeWorld(std::vector<MazeLayout> layouts,std::array<std::uint8_t,6> selectors);
    const MazeLayout* layout(unsigned selector) const noexcept;
    std::size_t layout_count() const noexcept {return layouts_.size();}
    std::optional<MazeViewSample> sample(unsigned selector,MazePose pose) const noexcept;
    const std::array<std::uint8_t,6>& selectors() const noexcept {return selectors_;}
private:
    std::vector<MazeLayout> layouts_;
    std::array<std::uint8_t,6> selectors_{};
};
}
