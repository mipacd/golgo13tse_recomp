#pragma once
#include "maze_mode.hpp"
#include "maze_scenario.hpp"

namespace golgo13::native {
struct MazeRunProgress {
    static constexpr std::uint64_t maximum_frames=(~std::uint64_t(0))/100000;
    std::uint64_t frames=0;
    bool entered=false,finished=false,won=false;
    void observe(bool standard_view,bool completed,std::uint16_t health) noexcept;
    bool valid(bool active,bool completed) const noexcept;
};
// Canonical run/password metadata for stock and generated entries.
bool canonical_maze_selection(golgo::host::MazeSelection& selection) noexcept;
// Immutable authored run data. Reconstructible from its canonical selection;
// no original program/character bytes are modified or duplicated.
class GeneratedMaze {
public:
    GeneratedMaze(golgo::host::MazeSelection selection,const decomp::MazeWorld& stock);
    GeneratedMaze(golgo::host::MazeSelection selection,std::array<std::uint8_t,6> selectors);
    const golgo::host::MazeDefinition& definition() const noexcept {return definition_;}
    std::shared_ptr<const decomp::MazeScenario> scenario() const noexcept {return scenario_;}
private:
    golgo::host::MazeDefinition definition_;
    std::shared_ptr<const decomp::MazeScenario> scenario_;
};
}
