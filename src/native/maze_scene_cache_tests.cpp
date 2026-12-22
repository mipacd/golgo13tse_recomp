#include "maze_scene.hpp"
#include <iostream>
#include <stdexcept>
using namespace golgo::host;
namespace {
void require(bool value,const char* why){if(!value)throw std::runtime_error(why);}
void equal(const MazeSceneFrame& a,const MazeSceneFrame& b){
    require(a.floor_tiles==b.floor_tiles && a.ceiling_tiles==b.ceiling_tiles && a.wall_faces==b.wall_faces &&
        a.breach_panels==b.breach_panels && a.seam_panels==b.seam_panels && a.laser_beams==b.laser_beams &&
        a.fall_active==b.fall_active && a.truncated==b.truncated && a.triangles.size()==b.triangles.size(),"Cached maze metadata differs");
    for(std::size_t i=0;i<a.triangles.size();++i){
        require(a.triangles[i].depth==b.triangles[i].depth,"Cached triangle order/depth differs");
        for(unsigned j=0;j<3;++j){const auto& x=a.triangles[i].vertices[j];const auto& y=b.triangles[i].vertices[j];
            require(x.x==y.x && x.y==y.y && x.z==y.z && x.color==y.color,"Cached projection or lighting differs");}
    }
}
void checks(){
    MazeSceneInput base;base.active=true;base.floor=0xb830;base.width=3;base.height=3;base.x=1;base.y=1;
    base.geometry.fill(0x55);base.geometry[4]=0x56;
    auto camera=maze_camera_at(base);MazeSceneBuilder cache;
    const auto compare=[&](const auto& input,const auto& view,MazeSceneBudget budget=MazeSceneBudget{}){
        const auto expected=build_maze_scene(input,view,budget);equal(cache.update(input,view,budget),expected);
    };
    compare(base,camera);require(cache.geometry_builds()==1,"Initial architecture was not built");
    for(unsigned frame=0;frame<200;++frame){
        auto beams=base;beams.laser_emitters=frame%3!=0;beams.laser_count=frame%16;
        for(unsigned i=0;i<beams.laser_count;++i)beams.lasers[i]={40.f+i*12,float(frame%120),float(frame%117)};
        compare(beams,camera);require(cache.geometry_builds()==1,"Laser animation rebuilt unchanged corridor");
    }
    const auto change=[&](auto mutate){
        compare(base,camera);auto input=base;mutate(input);const auto before=cache.geometry_builds();
        compare(input,camera);require(cache.geometry_builds()==before+1,"Architecture change reused stale geometry");
    };
    change([](auto& s){s.active=false;});change([](auto& s){++s.floor;});
    change([](auto& s){s.width=4;});change([](auto& s){s.height=4;});
    change([](auto& s){s.x=0;});change([](auto& s){s.y=0;});change([](auto& s){s.facing=1;});
    change([](auto& s){s.geometry[4]=0xff;});change([](auto& s){s.breached_edges[4]=1;});
    change([](auto& s){++s.wall_color;});change([](auto& s){++s.side_color;});
    change([](auto& s){++s.floor_color;});change([](auto& s){++s.seam_color;});
    change([](auto& s){s.view=MazeViewKind::DoorCloseup;});
    change([](auto& s){s.drop_wall=MazeDropWall::Solid;});change([](auto& s){s.drop_progress=.4f;});
    change([](auto& s){s.fall.active=true;});change([](auto& s){s.fall.landing=true;});
    change([](auto& s){s.fall.opening=.5f;});change([](auto& s){s.fall.travel=.5f;});
    change([](auto& s){s.width=0;});change([](auto& s){s.x=5;});
    for(unsigned component=0;component<3;++component){
        compare(base,camera);auto moved=camera;
        if(component==0)moved.x+=.1f;else if(component==1)moved.z+=.1f;else moved.yaw+=.1f;
        const auto before=cache.geometry_builds();compare(base,moved);
        require(cache.geometry_builds()==before+1,"Camera change reused stale projection");
    }
    for(unsigned limit:{0u,1u,2u,50u,1024u})for(unsigned radius:{0u,1u,3u}){
        compare(base,camera,{radius,limit});
        auto beams=base;beams.laser_emitters=true;beams.laser_count=15;beams.lasers.fill({128,48,116});
        const auto before=cache.geometry_builds();compare(beams,camera,{radius,limit});compare(base,camera,{radius,limit});
        require(cache.geometry_builds()==before,"Effect truncation invalidated architecture");
    }
    compare(base,camera);const auto before=cache.geometry_builds();cache.reset();compare(base,camera);
    require(cache.geometry_builds()==before+1,"Reset retained a stale cache");
}
}
int main(){try{checks();std::cout<<"Maze cache: animated effects, exact geometry, camera/material/fall/door invalidation and budgets passed\n";}
catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
