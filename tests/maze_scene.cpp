#include "../src/host/maze_scene.hpp"
#include <cmath>
#include <cstdlib>
#include <iostream>
using namespace golgo::host;
void check(bool value,const char* message) {if (!value) {std::cerr<<message<<'\n';std::exit(1);}}
int main() {
    {
        MazeSceneInput room;room.active=true;room.width=room.height=1;room.geometry[0]=1;
        const auto contains=[](const MazeSceneFrame& mesh,float x,float y) {
            for (const auto& t:mesh.triangles) {
                const auto cross=[&](unsigned a,unsigned b){const auto& p=t.vertices[a];const auto& q=t.vertices[b];return (q.x-p.x)*(y-p.y)-(q.y-p.y)*(x-p.x);};
                const float a=cross(0,1),b=cross(1,2),c=cross(2,0);
                const auto& p=t.vertices[0];const auto& q=t.vertices[1];const auto& r=t.vertices[2];
                const float area=(q.x-p.x)*(r.y-p.y)-(q.y-p.y)*(r.x-p.x);
                if (std::abs(area)>.01f && ((a>=-.001f&&b>=-.001f&&c>=-.001f)||(a<=.001f&&b<=.001f&&c<=.001f))) return true;
            }
            return false;
        };
        auto mesh=build_maze_scene(room,maze_camera_at(room));
        check(contains(mesh,128,110) && contains(mesh,40,110),"calibrated near wall is too narrow");
        check(mesh.seam_panels>0,"floor/wall seams absent");
        room.geometry[0]=0;room.breached_edges[0]=1;
        mesh=build_maze_scene(room,maze_camera_at(room),{2,512});
        check(mesh.breach_panels==24 && !mesh.truncated,"remembered aperture missing on an originally open edge");
        room.breached_edges[0]=0;
        room.geometry[0]=2;mesh=build_maze_scene(room,maze_camera_at(room));
        check(contains(mesh,128,110) && contains(mesh,100,90),"ladder interaction opens a false portal");
        room.geometry[0]=3;mesh=build_maze_scene(room,maze_camera_at(room));
        check(contains(mesh,100,90) && contains(mesh,40,110),"door omitted surrounding wall");
        room.geometry[0]=1;
        room.drop_wall=MazeDropWall::Breached;mesh=build_maze_scene(room,maze_camera_at(room));
        check(mesh.breach_panels==24 && !contains(mesh,128,110),"breach does not reveal actual corridor");
        check(contains(mesh,40,110) && contains(mesh,33,50),"blast removed slab or its corners");
        room.view=MazeViewKind::DoorCloseup;mesh=build_maze_scene(room,maze_camera_at(room));
        check(contains(mesh,20,80) && mesh.wall_faces==1 && mesh.seam_panels==2,"hardware door closeup missing");
        room.view=MazeViewKind::Corridor;room.laser_count=1;room.lasers[0]={100,48,116};
        mesh=build_maze_scene(room,maze_camera_at(room));check(mesh.laser_beams==1 && contains(mesh,100,100),"background laser invisible");
        room.laser_count=0;check(build_maze_scene(room,maze_camera_at(room)).laser_beams==0,"removed laser persists");
    }
    MazeSceneInput input;input.active=true;input.floor=1;input.width=input.height=8;input.x=input.y=4;
    input.geometry.fill(0x55);
    for (unsigned facing=0;facing<4;++facing) {
        input.facing=facing;
        auto camera=maze_camera_at(input);
        for (unsigned turn=0;turn<12;++turn) {
            camera.yaw+=.13f;const auto frame=build_maze_scene(input,camera);
            check(!frame.triangles.empty(),"missing visible geometry");
            check(frame.floor_tiles==49 && frame.ceiling_tiles==49,"bounded floors and ceilings");
            check(frame.triangles.size()<=1024 && !frame.truncated,"default triangle budget exhausted");
            for (const auto& triangle:frame.triangles) {
                check(triangle.depth>0,"invalid face depth");
                for (const auto& v:triangle.vertices) check(std::isfinite(v.x)&&std::isfinite(v.y)&&v.z>=.079f,"invalid near clipping");
            }
        }
    }
    const auto portable=build_maze_scene(input,maze_camera_at(input),{2,512});
    check(portable.floor_tiles==25 && portable.triangles.size()<=512,"portable budget");
    for (unsigned geometry:{0x55u,0xaau,0xffu}) for (unsigned facing=0;facing<4;++facing) {
        input.geometry.fill(static_cast<std::uint8_t>(geometry));input.facing=facing;
        const auto detailed=build_maze_scene(input,maze_camera_at(input),{2,512});
        check(!detailed.truncated && detailed.triangles.size()<=512,"near-face lighting exhausted portable budget");
    }
    check(build_maze_scene(input,maze_camera_at(input),{3,1}).truncated,"explicit triangle limit");
    MazeCameraTracker tracker;const auto start=tracker.update(input,100);++input.x;
    const auto paused=tracker.update(input,100);check(paused.x==start.x,"paused camera drift");
    const auto moved=tracker.update(input,101);check(moved.x>start.x && moved.x<maze_camera_at(input).x,"movement interpolation");
    tracker.reset();check(tracker.update(input,101).x==maze_camera_at(input).x,"load reset");
    check(maze_render_height(MazeRenderResolution::Portable240,1000)==240 && maze_render_height(MazeRenderResolution::Standard480,200)==480 && maze_render_height(MazeRenderResolution::High720,200)==720,"quality sizes");
    check(maze_render_height(MazeRenderResolution::Window,2000)==960,"window budget");
    input.width=17;check(build_maze_scene(input,{}).triangles.empty(),"invalid floor accepted");
    input.width=input.height=8;input.x=input.y=4;input.geometry.fill(0);input.fall.active=true;
    for (bool landing:{false,true}) for (float t:{0.f,.25f,.5f,.75f,1.f}) {
        input.fall.landing=landing;input.fall.opening=1;input.fall.travel=t;
        const auto falling=build_maze_scene(input,maze_camera_at(input),{2,512});
        check(falling.fall_active && !falling.triangles.empty() && !falling.truncated,"fall/landing missing from portable geometry");
    }
    std::cout<<"maze scene tests passed\n";
}
