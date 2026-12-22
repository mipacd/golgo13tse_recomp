#include "frame_runtime.hpp"

namespace golgo13::native {
namespace {
bool same(const golgo::host::MazeSelection& a,const golgo::host::MazeSelection& b) noexcept {
    return a.stock==b.stock && a.seed==b.seed && a.difficulty==b.difficulty && a.challenge==b.challenge && a.generation==b.generation;
}
}
bool FrameCheckpoint::valid_maze_run() const noexcept {
    const auto& maze=session.scene.maze;
    if(!maze_run_progress.valid(bool(maze_run_selection),generated_maze ? maze.scenario_completed : maze_run_progress.won))return false;
    if(!maze_run_selection)return !generated_maze && !maze.scenario_portal && !maze.scenario_completed;
    auto canonical=*maze_run_selection;
    if(!canonical_maze_selection(canonical) || !same(canonical,*maze_run_selection))return false;
    if(bool(generated_maze)!=(canonical.stock<0))return false;
    const bool active=session.scene.opening.prg_bank_shadow==4 && session.scene.phase_state.phase==decomp::GameplayPhase::BankFourHandoff;
    if(generated_maze) {
        if(!same(canonical,generated_maze->definition().selection) || !active)return false;
        const auto* layout=generated_maze->scenario()->world().layout(maze.selector);
        if(!layout || maze.map_address!=layout->identity || maze.width!=layout->width || maze.height!=layout->height ||
            maze.grid_x>=layout->width || maze.grid_y>=layout->height || maze.facing>=4)return false;
        if(maze.scenario_portal && !generated_maze->scenario()->portal(*maze.scenario_portal))return false;
    } else {
        if(maze.scenario_portal || maze.scenario_completed)return false;
        if(maze_run_progress.won) {
            const auto pending=session.scene.room.pending_room;
            if(active || session.scene.opening.prg_bank_shadow==4 || (pending>=0x78 && pending<0x90))return false;
        } else if(!maze_run_progress.finished && !active)return false;
    }
    return true;
}
}
