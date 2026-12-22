#include "../src/host/overworld_map.hpp"
#include <cstdlib>
#include <iostream>
using namespace golgo::host;
void require(bool value,const char* message) {if (!value) {std::cerr<<message<<'\n';std::exit(1);}}
int main() {
    for(unsigned x=0;x<256;++x) {
        OverworldMap precise,copy;precise.observe({MapMode::Ground,1,1,2048,256+x});
        const auto bytes=precise.serialize();
        require(copy.restore(bytes.data(),bytes.size()) && copy.serialize()==bytes && copy.player_fraction()==precise.player_fraction(),"exact player position lost in portable map");
    }
    {
        OverworldMap layout;
        layout.observe({MapMode::Ground,1,1,2048,2000});
        layout.observe({MapMode::Ground,2,2,2048,48,MapDirection::Right});
        require(layout.find(2)->x==8 && layout.find(2)->y==0,"right exit appends corridor to the right");
        layout.observe({MapMode::Ground,2,2,2048,1800});
        layout.observe({MapMode::Scene,6,6,256,128,MapDirection::Up});
        require(layout.find(6)->x==15 && layout.find(6)->y==-1,"Up door places scene above its entrance cell");
        auto bytes=layout.serialize();OverworldMap copy;
        require(copy.restore(bytes.data(),bytes.size()) && copy.find(6)->y==-1,"negative map coordinates survive save/load");
        layout.observe({MapMode::Ground,2,2,2048,1800,MapDirection::Down});
        require(layout.find(2)->x==8 && layout.find(2)->y==0,"returning from scene preserves corridor position");
        layout.observe({MapMode::Ground,1,1,2048,2000,MapDirection::Left});
        require(layout.find(1)->x==0 && layout.find(1)->y==0,"left return preserves original corridor");
        OverworldMap legacy;legacy.observe({MapMode::Ground,1,1,2048,2000});legacy.observe({MapMode::Ground,2,2,2048,48});
        bytes=legacy.serialize();bytes[10]=static_cast<std::uint8_t>(legacy.player_fraction()*255);bytes.erase(bytes.begin()+11);bytes[3]='1';
        for (unsigned i=0;i<bytes[4];++i) bytes[11+i*10+9]-=16; // OM01 Y has no bias.
        require(copy.restore(bytes.data(),bytes.size()),"old map layout remains loadable");
        copy.orient_connections({MapDirection::Right});
        require(copy.find(2)->x==8 && copy.find(2)->y==0 && copy.find(1)->discovered==128,"legacy reflow keeps discovery");
        OverworldMap water;water.observe({MapMode::Underwater,10,10,2048,1000});
        water.observe({MapMode::Underwater,11,11,2048,800,MapDirection::Down});
        require(water.find(11)->y==1,"underwater lower passage remains below");
    }
    OverworldMap map;
    map.observe({MapMode::Ground,1,1,2048,48});
    require(map.available() && map.find(1)->discovered==1,"initial reveal");
    map.observe({MapMode::Ground,1,1,2048,600});
    require(map.find(1)->discovered==5,"reveal only visited cells, not hidden corridor");
    map.observe({MapMode::Transition});
    map.observe({MapMode::Scene,6,6,2048,600});
    require(map.find(6)->cells==1 && map.find(6)->compact && map.connections().size()==1,"station is one cell with an observed door");
    map.observe({MapMode::Ground,1,1,2048,600});
    require(map.connections().size()==1,"reverse transition deduplicates");
    map.observe({MapMode::Maze});
    require(!map.available(),"maze excludes overlay");
    map.observe({MapMode::Transition});
    map.observe({MapMode::Ground,1,24,2048,700});
    require(map.rooms().size()==2 && map.find(1)->discovered==5 && map.connections().back().maze,"act alias and maze roundtrip retain exploration");
    auto saved=map.serialize();OverworldMap restored;
    require(restored.restore(saved.data(),saved.size()),"portable snapshot roundtrip");
    require(restored.find(1)->discovered==5 && restored.connections().size()==2 && restored.current_cell()==2,"snapshot preserves discovery and links");
    for (std::size_t length=0;length<saved.size();++length) require(!restored.restore(saved.data(),length),"reject truncated snapshot");
    auto bad=saved;bad[12+2]=17;
    require(!restored.restore(bad.data(),bad.size()) && restored.find(1)->discovered==5,"reject invalid extent atomically");
    restored.detach();restored.observe({MapMode::Underwater,10,10,2048,50});
    require(restored.connections().size()==2 && restored.find(1)->discovered==5,"teleport/restart retains reveal without invented connection");
    restored.observe({MapMode::Hidden});restored.observe({MapMode::Assassination,88,9,4096,500});
    require(restored.find(88)->cells==1 && restored.connections().size()==2,"assassination is compact and separate from flight");
    std::cout<<"Overworld map exploration, transitions, aliases and snapshot validation passed\n";
}
