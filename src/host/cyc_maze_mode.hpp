#pragma once
#include "maze_mode.hpp"
#include <cstddef>
namespace golgo::host {
struct MazeRunStatus {
 bool active=false,entered=false,finished=false,won=false;
 MazeSelection selection;
 std::uint64_t frames=0;
};
const MazeRunStatus& maze_run();
const MazeDefinition& maze_run_definition();
std::string maze_zone_label();
bool start_maze_mode(MazeSelection selection,bool(*restart)(char*,std::size_t),std::string& error);
void leave_maze_mode();
void observe_maze_mode();
bool maze_challenge();
void initialize_maze_mode();
}
