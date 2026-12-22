#include "../src/host/maze_mode.hpp"
#include <cstdlib>
#include <iostream>
using namespace golgo::host;
void check(bool ok,const char* message){if(!ok){std::cerr<<message<<'\n';std::exit(1);}}
int main(){
 for(unsigned direction=0;direction<4;++direction){
  MazeEncounter laser{4,4,static_cast<std::uint8_t>(direction),0xd6};const int dx[]{0,1,0,-1},dy[]{-1,0,1,0};
  for(unsigned facing=0;facing<4;++facing){check(maze_laser_view(laser,4,4,facing)==(facing==direction),"laser leaks from source boundary");check(maze_laser_view(laser,4+dx[direction],4+dy[direction],facing)==(facing==(direction^2)),"laser leaks from reverse boundary");}
  check(!maze_laser_view(laser,4+2*dx[direction],4+2*dy[direction],direction^2),"laser extends into next cell");
 }
 for(unsigned difficulty=0;difficulty<3;++difficulty)for(unsigned seed=0;seed<1024;++seed){
  MazeSelection selection;selection.seed=seed*2654435761u&0x3fffff;selection.difficulty=static_cast<MazeDifficulty>(difficulty);
  const auto code=maze_password(selection);MazeSelection restored;check(code.size()==9 && code[1]=='-' && code[5]=='-',"password format");check(parse_maze_password(code,restored),"password rejected");check(restored.seed==selection.seed && restored.difficulty==selection.difficulty && restored.stock==-1,"password changes selection");
  const auto maze=generate_maze(selection),same=generate_maze(restored);std::string error;check(validate_maze(maze,error),error.c_str());check(maze.floors.size()==(difficulty==0 ? 1 : difficulty==1 ? 3 : 6),"difficulty zone count");
  unsigned falls=0,ladders=0;
  for(unsigned i=0;i<maze.floors.size();++i){const auto& f=maze.floors[i];check(f.geometry==same.floors[i].geometry && f.palette==same.floors[i].palette,"password not deterministic");check(f.encounters.size()>=5+9*difficulty,"difficulty encounter scaling");for(const auto& p:f.portals){falls+=p.kind==MazeConnection::Fall;ladders+=p.kind==MazeConnection::LadderUp;}}
  check(falls==difficulty && ladders>=(difficulty==0 ? 0 : difficulty==1 ? 1 : 4),"vertical routes missing");
  if(seed<64){selection.generation=2;selection.seed|=0x400000;check(parse_maze_password(maze_password(selection),restored) && restored.generation==2 && restored.seed==selection.seed,"v2 password changed");check(validate_maze(generate_maze(restored),error),"v2 maze changed");selection.generation=1;selection.seed|=0x800000;check(parse_maze_password(maze_password(selection),restored) && restored.generation==1 && restored.seed==selection.seed,"legacy password changed");check(validate_maze(generate_maze(restored),error),"legacy maze changed");}
 }
 for(unsigned stock=0;stock<18;++stock){MazeSelection s;s.stock=stock;MazeSelection r;check(parse_maze_password(maze_password(s),r) && r.stock==int(stock),"stock password roundtrip");}
 MazeSelection untouched;untouched.seed=123;check(!parse_maze_password("N-!!!-!!!",untouched) && untouched.seed==123,"invalid password mutated output");
 auto broken=generate_maze({});broken.floors[0].geometry.fill(0x55);std::string error;check(!validate_maze(broken,error),"disconnected maze accepted");
 broken=generate_maze({});for(auto& f:broken.floors)for(auto& e:f.encounters)if(e.type==0xcf)e.type=0xd1;check(!validate_maze(broken,error),"missing goggles accepted");
 broken=generate_maze({});auto& exit=broken.floors.back().portals.back();exit.kind=MazeConnection::Exit;exit.x=1;exit.y=1;exit.facing=0;exit.destination=-1;check(!validate_maze(broken,error),"interior exit accepted");
 check(maze_time(3606)=="01:00.00","timer rate");std::cout<<"3072 deterministic mazes: connectivity, supply components, palette uniqueness, difficulty, passwords passed\n";
}
