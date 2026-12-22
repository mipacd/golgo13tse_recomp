#include "../src/host/destroyed_maze_walls.hpp"
#include <cstdlib>
#include <iostream>
using namespace golgo::host;
void check(bool condition,const char* message) {if (!condition) {std::cerr<<message<<'\n';std::exit(1);}}
int main() {
 DestroyedMazeWalls walls;
 walls.remember(0x9503,7,6,0);
 check(walls.contains(0x9503,7,5,2),"reverse approach not shared");
 check(!walls.contains(0x9503,7,6,1) && !walls.contains(0x9504,7,6,0),"other edge/floor affected");
 walls.remember(0x9503,7,5,2);check(walls.size()==1,"duplicate reverse edge");
 walls.remember(0x9503,4,3,1);check(walls.contains(0x9503,5,3,3),"east/west identity");
 const auto bytes=walls.serialize();DestroyedMazeWalls loaded;
 check(loaded.restore(bytes.data(),bytes.size()) && loaded.serialize()==bytes,"save roundtrip");
 for (unsigned n=0;n<bytes.size();++n) {check(!loaded.restore(bytes.data(),n),"truncated save accepted");check(loaded.serialize()==bytes,"bad restore changed memory");}
 auto corrupt=bytes;corrupt.back()=4;check(!loaded.restore(corrupt.data(),corrupt.size()),"invalid edge accepted");
 walls.remember(0x9503,16,6,0);check(walls.size()==2,"invalid coordinate accepted");
 walls.clear();check(!walls.size(),"clear failed");
 std::cout<<"destroyed maze wall identity/serialization tests passed\n";
}
