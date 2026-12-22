#pragma once
#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace golgo::host {
enum class MazeDifficulty {Easy,Normal,Hard};
struct MazeSelection {
 MazeDifficulty difficulty=MazeDifficulty::Normal;
 std::uint32_t seed=0;
 int stock=-1;
 bool challenge=false;
 unsigned generation=3;
};
enum class MazeConnection {Door,LadderUp,LadderDown,Fall,Exit,InteriorDoor};
struct MazePortal {
 unsigned x=0,y=0,facing=0;
 MazeConnection kind=MazeConnection::Door;
 int destination=-1;
 unsigned target_x=0,target_y=0,target_facing=0;
};
struct MazeEncounter {std::uint8_t x=0,y=0,facing=0,type=0;};
// A laser occupies one boundary, not every edge of its source cell.
inline bool maze_laser_view(const MazeEncounter& laser,unsigned x,unsigned y,unsigned facing) {
 if(laser.facing>3 || facing>3)return false;
 if(x==laser.x && y==laser.y && facing==laser.facing)return true;
 constexpr int dx[]{0,1,0,-1},dy[]{-1,0,1,0};
 return int(x)==int(laser.x)+dx[laser.facing] && int(y)==int(laser.y)+dy[laser.facing] && facing==(laser.facing^2);
}
struct MazeFloorDefinition {
 unsigned width=0,height=0,palette=0;
 unsigned start_x=0,start_y=0,end_x=0,end_y=0,end_facing=0;
 // One native map descriptor is one zone. Multiple zones can share a floor.
 unsigned level=0,segment=0;
 std::array<std::uint8_t,256> geometry{};
 std::vector<MazeEncounter> encounters;
 std::vector<MazePortal> portals;
 unsigned edge(unsigned x,unsigned y,unsigned facing) const {return (geometry[y*width+x]>>(2*facing))&3;}
};
struct MazeDefinition {MazeSelection selection;std::vector<MazeFloorDefinition> floors;};
// Seven symbols plus formatting hyphens. The payload distinguishes legacy and
// current generators from stock entrances; challenge remains a run option.
std::string maze_password(const MazeSelection& selection);
bool parse_maze_password(const std::string& text,MazeSelection& selection);
MazeDefinition generate_maze(MazeSelection selection);
bool validate_maze(const MazeDefinition& maze,std::string& error);
std::string maze_time(std::uint64_t frames);
}
