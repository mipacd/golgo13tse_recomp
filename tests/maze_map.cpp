#include "../src/host/maze_map.hpp"
#include <algorithm>
#include <cstdlib>
#include <iostream>
using namespace golgo::host;
void require(bool value,const char* message) {if (!value) {std::cerr<<message<<'\n';std::exit(1);}}
int main() {
    {
        MazeMap continuous,resumed;
        continuous.observe({true,true,1,2,1,0,0,0,4,0,true});
        const auto bytes=continuous.serialize();
        require(resumed.restore(bytes.data(),bytes.size()),"active map restore failed");
        const MazeMapObservation next{true,true,1,2,1,1,0,0,64,0,true};
        continuous.observe(next);resumed.observe(next);
        require(resumed.serialize()==continuous.serialize(),"first crossing after load lost passage evidence");
        require(resumed.current_floor()->cells[0].passages&2,"restored crossing did not open its actual boundary");
    }
    {
        MazeMap stairs;
        stairs.observe({true,true,1,2,1,0,0,1,8,0,false});
        stairs.observe({true,true,1,2,1,1,0,3,64,0,false});
        require(maze_edge(stairs.current_floor()->cells[0].geometry,1)==2,"neighbor's solid wall erased ladder marker");
        std::vector<std::uint32_t> image(80*40,0xff000000);paint_maze_map(stairs,image.data(),80,40,0,0,80,40);
        require(image[20*80+40]==0xff67d8c8,"solid wall painted over known stairs");
    }
    {
        // Actual Act 3 B2F bytes. North from (2,2) is open even though
        // the reverse field in (2,1) is blocked; R22 painted a false wall.
        const std::array<std::uint8_t,16> geometry{0x45,0x11,0x45,0x15,0x51,0x44,0x11,0x44,0x44,0x11,0x30,0x35,0x51,0x54,0x6F,0xD7};
        MazeMap b2f;
        for (unsigned i=0;i<geometry.size();++i) b2f.observe({true,true,0x955B,4,4,static_cast<std::uint8_t>(i%4),static_cast<std::uint8_t>(i/4),0,geometry[i],0});
        b2f.observe({true,true,0x955B,4,4,2,2,0,0x30,0});
        std::vector<std::uint32_t> image(160*160,0xff000000);
        paint_maze_map(b2f,image.data(),160,160,0,0,160,160);
        require(image[80*160+100]!=0xffc3d5df,"open approach is not blocked by neighbor's reverse field");
        require(image[40*160+100]==0xffc3d5df,"observed B2F north wall missing from aligned grid");
        require(image[78*160+100]!=0xffc3d5df,"inset wall reintroduced on an open passage");
        require(image[120*160+100]==0xffffc574,"real door retained next to asymmetric passages");
        const auto current=b2f.serialize();std::vector<std::uint8_t> legacy(current.begin(),current.begin()+15);legacy[3]='1';
        for(unsigned i=0;i<16;++i) legacy.insert(legacy.end(),current.begin()+15+i*8,current.begin()+21+i*8);
        MazeMap loaded;
        require(loaded.restore(legacy.data(),legacy.size()),"MM01 maps remain loadable");
        image.assign(160*160,0xff000000);paint_maze_map(loaded,image.data(),160,160,0,0,160,160);
        require(image[80*160+100]!=0xffc3d5df,"old discovery gets corrected edges without reexploration");
        MazeMap trap;trap.observe({true,true,1,2,1,1,0,3,0,0});
        trap.observe({true,true,1,2,1,0,0,1,4,MazeTrap|MazeClosedWall});
        image.assign(80*40,0xff000000);paint_maze_map(trap,image.data(),80,40,0,0,80,40);
        require(image[20*80+40]==0xffc3d5df,"closed drop wall overrides otherwise open approach");
        trap.observe({true,true,1,2,1,1,0,3,64,MazeTrap|MazeClosedWall});
        trap.observe({true,true,1,2,1,0,0,1,0,0});
        image.assign(80*40,0xff000000);paint_maze_map(trap,image.data(),80,40,0,0,80,40);
        require(image[20*80+40]!=0xffc3d5df,"blasted drop wall opens shared edge");
        MazeMap walked;walked.observe({true,true,1,2,1,0,0,1,0,0,true});
        walked.observe({true,true,1,2,1,1,0,3,0x40,0,true});
        image.assign(80*40,0xff000000);paint_maze_map(walked,image.data(),80,40,0,0,80,40);
        require(image[20*80+40]!=0xffc3d5df,"real traversal became a phantom wall on backtracking");
        walked.observe({true,true,1,2,1,1,0,3,0x40,0,true});
        image.assign(80*40,0xff000000);paint_maze_map(walked,image.data(),80,40,0,0,80,40);
        require(image[20*80+40]!=0xffc3d5df,"later reverse observation blocked confirmed passage");
        MazeMap views;
        for(unsigned i=0;i<16;++i) for(unsigned f=0;f<4;++f) {
            const unsigned x=i%4,y=i/4,expected=maze_edge(geometry[i],f);
            views.observe({true,true,0x955b,4,4,static_cast<std::uint8_t>(x),static_cast<std::uint8_t>(y),static_cast<std::uint8_t>(f),geometry[i],0});
            image.assign(160*160,0xff000000);paint_maze_map(views,image.data(),160,160,0,0,160,160);
            const unsigned px=std::min(159u,x*40+(f==1 ? 40 : f==3 ? 0 : 20)),py=std::min(159u,y*40+(f==0 ? 0 : f==2 ? 40 : 20));
            const auto pixel=image[py*160+px];
            require(expected ? pixel==(expected==1 ? 0xffc3d5df : expected==2 ? 0xff67d8c8 : 0xffffc574) : pixel!=0xffc3d5df,"B2F current view contradicts aligned map boundary");
        }
    }
    require(maze_edge(0xE4,0)==0 && maze_edge(0xE4,1)==1 && maze_edge(0xE4,2)==2 && maze_edge(0xE4,3)==3,"ROM forward-field compass permutation");
    MazeMap map;map.observe({true,true,0x9503,8,8,7,6,0,0x74,MazeTrap});
    require(map.available() && map.current_floor()->cells[55].explored && !map.current_floor()->cells[54].explored,"only visited cell revealed");
    map.observe({true,true,0x9503,8,8,7,6,0,0x75,MazeTrap});
    map.observe({true,true,0x9503,8,8,7,6,1,0x74,0});
    require(maze_edge(map.current_floor()->cells[55].geometry,0)==1,"turning retains last observed dynamic trap wall");
    map.observe({true,true,0x9503,8,8,6,2,2,0x43,MazeEnemy});
    require(map.current_floor()->cells[22].features[2]==MazeEnemy && map.current_floor()->cells[55].features[0]==MazeTrap,"observed view markers persist");
    map.observe({true,true,0x9503,8,8,6,2,2,0x43,0});
    require(!map.current_floor()->cells[22].features[2],"defeated/absent enemy clears when view observed");
    map.observe({true,true,0x9543,4,6,1,1,1,0xE4,0});
    require(map.floors().size()==2 && !map.current_floor()->cells[0].explored,"floor discovery isolated");
    auto bytes=map.serialize();MazeMap restored;
    require(restored.restore(bytes.data(),bytes.size()) && restored.floors().size()==2 && restored.facing()==1,"snapshot preserves floors and facing");
    std::vector<std::uint32_t> symbols(320*240,0xff000000);
    paint_maze_map(restored,symbols.data(),320,240,0,0,320,240);
    require(std::count(symbols.begin(),symbols.end(),0xffc3d5df)>0 && std::count(symbols.begin(),symbols.end(),0xff67d8c8)>0 && std::count(symbols.begin(),symbols.end(),0xffffc574)>0,"wall, stair and door symbols rendered");
    for (std::size_t n=0;n<bytes.size();++n) require(!restored.restore(bytes.data(),n),"reject truncation atomically");
    auto bad=bytes;bad[9]=4;require(!restored.restore(bad.data(),bad.size()) && restored.facing()==1,"invalid facing rejected");
    map.observe({true,true,0x9503,8,8,7,6,0,0x74,MazeTrap});
    require(map.floors().size()==2 && map.current_floor()->cells[55].explored,"floor return retains discovery");
    std::vector<std::uint32_t> image(320*240,0xff000000);
    paint_maze_map(map,image.data(),320,240,0,0,320,240);
    require(std::count(image.begin(),image.end(),0xffff3939)>10,"red facing arrow rendered");
    map.observe({});require(!map.available(),"leaving maze hides map");
    std::cout<<"Maze discovery, compass edges, features, floor isolation, snapshots and arrow passed\n";
}
