#include "maze_scene.hpp"
#include <algorithm>
#include <cmath>

namespace golgo::host {
namespace {
constexpr float pi=3.14159265358979323846f,near_plane=0.08f;
struct Point {float x,y,z;std::uint32_t color;};
std::uint32_t shade(std::uint32_t color,float light) {
    const auto channel=[&](unsigned shift){return static_cast<unsigned>(std::clamp(((color>>shift)&255)*light,0.0f,255.0f));};
    return 0xff000000u|(channel(16)<<16)|(channel(8)<<8)|channel(0);
}
std::uint32_t blend_color(std::uint32_t a,std::uint32_t b,float t) {
    std::uint32_t color=0xff000000;
    for (unsigned shift:{0u,8u,16u}) color|=static_cast<unsigned>(((a>>shift)&255)*(1-t)+((b>>shift)&255)*t)<<shift;
    return color;
}
Point mix(const Point& a,const Point& b,float t) {
    return {a.x+(b.x-a.x)*t,a.y+(b.y-a.y)*t,a.z+(b.z-a.z)*t,blend_color(a.color,b.color,t)};
}
}
MazeCamera maze_camera_at(const MazeSceneInput& scene) {
    const float yaw=(scene.facing&3)*pi/2;
    // Stand toward the rear of the current cell: the original art shows a
    // front wall roughly a cell away, with side openings still in view.
    return {scene.x+0.5f-std::sin(yaw)*0.40f,scene.y+0.5f+std::cos(yaw)*0.40f,yaw};
}
MazeCamera MazeCameraTracker::update(const MazeSceneInput& scene,std::uint64_t frame) {
    const auto target=maze_camera_at(scene);
    if (!ready_ || floor_!=scene.floor || frame<frame_ || frame-frame_>15 ||
        std::abs(target.x-current_.x)+std::abs(target.z-current_.z)>2.5f) current_=target;
    else if (frame!=frame_) {
        const float amount=std::min(1.0f,0.32f*static_cast<float>(frame-frame_));
        float angle=std::remainder(target.yaw-current_.yaw,2*pi);
        current_.x+=(target.x-current_.x)*amount;current_.z+=(target.z-current_.z)*amount;current_.yaw+=angle*amount;
        if (std::abs(angle)<0.002f) current_.yaw=target.yaw;
    }
    ready_=true;floor_=scene.floor;frame_=frame;return current_;
}
int maze_render_height(MazeRenderResolution resolution,int pane_height) {
    switch (resolution) {case MazeRenderResolution::Portable240:return 240;case MazeRenderResolution::Standard480:return 480;case MazeRenderResolution::High720:return 720;default:return std::clamp(pane_height,240,960);}
}
static MazeSceneFrame build_architecture(const MazeSceneInput& scene,const MazeCamera& camera,MazeSceneBudget budget) {
    MazeSceneFrame out;
    if (!scene.active || !scene.width || !scene.height || scene.width>16 || scene.height>16 || scene.width*scene.height>256 || scene.x>=scene.width || scene.y>=scene.height) return out;
    budget.radius=std::min(budget.radius,3u);budget.max_triangles=std::min(budget.max_triangles,1024u);
    out.triangles.reserve(budget.max_triangles);
    if (scene.view==MazeViewKind::DoorCloseup) {
        // A front-facing plane close to the camera. Coordinates follow the
        // original alternate door page: wall to line 192, inset vertical
        // jambs, and the knob on the left. Rasterization remains on the GPU.
        const auto rectangle=[&](float x0,float y0,float x1,float y1,std::uint32_t color) {
            const MazeSceneVertex a{x0,y0,.2f,color},b{x1,y0,.2f,color},c{x1,y1,.2f,color},d{x0,y1,.2f,color};
            if (out.triangles.size()+2>budget.max_triangles) {out.truncated=true;return;}
            out.triangles.push_back({{a,b,c},.2f});out.triangles.push_back({{a,c,d},.2f});
        };
        rectangle(0,0,256,192,scene.wall_color);
        for (float x:{32.f,208.f}) {rectangle(x,0,x+8,192,scene.side_color);rectangle(x+6,0,x+8,192,scene.floor_color);++out.seam_panels;}
        for (unsigned i=0;i<16;++i) {
            const float a=i*2*pi/16,b=(i+1)*2*pi/16;
            if (out.triangles.size()+3>budget.max_triangles) {out.truncated=true;break;}
            const auto edge_color=[&](float angle){return shade(scene.floor_color,.58f-.16f*std::sin(angle)-.12f*std::cos(angle));};
            const MazeSceneVertex center{72,137,.19f,shade(scene.floor_color,.8f)},first{72+5.5f*std::cos(a),137+5.5f*std::sin(a),.19f,edge_color(a)},second{72+5.5f*std::cos(b),137+5.5f*std::sin(b),.19f,edge_color(b)};
            const MazeSceneVertex outer_a{72+7*std::cos(a),137+7*std::sin(a),.19f,shade(scene.floor_color,.75f-.20f*std::sin(a)-.12f*std::cos(a))},outer_b{72+7*std::cos(b),137+7*std::sin(b),.19f,shade(scene.floor_color,.75f-.20f*std::sin(b)-.12f*std::cos(b))};
            out.triangles.push_back({{center,first,second},.19f});
            out.triangles.push_back({{first,outer_a,outer_b},.19f});out.triangles.push_back({{first,outer_b,second},.19f});
        }
        // A separate keyhole below and slightly right of the knob, matching
        // the original artwork. No stem or escutcheon hangs from the knob.
        rectangle(75,147,77,149,shade(scene.side_color,.55f));
        rectangle(75.5f,149,76.5f,151,shade(scene.side_color,.45f));
        out.wall_faces=1;return out;
    }
    out.fall_active=scene.fall.active;
    const float eye=scene.fall.active ? (scene.fall.landing ? .75f+2.3f*(1-std::clamp(scene.fall.travel,0.f,1.f)) : .75f-2.3f*std::clamp(scene.fall.travel,0.f,1.f)) : .75f;
    const float sine=std::sin(camera.yaw),cosine=std::cos(camera.yaw);
    const auto quad=[&](std::array<Point,4> world,std::uint32_t color,float surface,bool emissive=false) {
        std::array<Point,4> points;unsigned index=0;
        for (auto p:world) {
            const float dx=p.x-camera.x,dz=p.z-camera.z,dy=p.y-eye;
            const float distance=dx*dx+dz*dz+dy*dy;
            // Baked-style vertex lighting: distance falloff, wall/floor
            // junction darkening, and a soft pool below each ceiling fixture.
            // No shadow map or pixel shader is required by small GPU targets.
            const float height=std::clamp(p.y/1.5f,0.f,1.f);
            const float junction=.76f+.24f*std::sin(height*pi);
            const float cx=std::floor(p.x)+.5f,cz=std::floor(p.z)+.5f;
            const float lx=p.x-cx,lz=p.z-cz,ly=1.49f-p.y;
            const float fixture=((static_cast<int>(std::floor(p.x))+static_cast<int>(std::floor(p.z)))&1)==0 ? .17f/(1+2*(lx*lx+lz*lz)+ly*ly) : 0;
            const float light=emissive ? 1.0f : surface*junction*(.42f+.63f/(1+.24f*distance)+fixture);
            points[index++]={dx*cosine+dz*sine,dy,dx*sine-dz*cosine,shade(p.color ? p.color : color,light)};
        }
        // Clip in camera space before division; no giant/inverted triangles
        // when a turn crosses a nearby wall or floor tile.
        std::array<Point,6> clipped;unsigned clipped_count=0;
        for (unsigned i=0;i<points.size();++i) {
            const auto& a=points[i];const auto& b=points[(i+1)%points.size()];
            const bool in_a=a.z>=near_plane,in_b=b.z>=near_plane;
            if (in_a) clipped[clipped_count++]=a;
            if (in_a!=in_b) clipped[clipped_count++]=mix(a,b,(near_plane-a.z)/(b.z-a.z));
        }
        if (clipped_count<3) return;
        for (unsigned i=1;i+1<clipped_count;++i) {
            MazeSceneTriangle triangle;const Point vertices[]{clipped[0],clipped[i],clipped[i+1]};
            // Match the original nearest wall (x32..224, y48..176), rather
            // than the narrow/tall tunnel produced by a square focal scale.
            for (unsigned j=0;j<3;++j) {const auto& p=vertices[j];triangle.vertices[j]={128+174*p.x/p.z,112-77*p.y/p.z,p.z,p.color};triangle.depth+=p.z/3;}
            const auto& a=triangle.vertices[0];const auto& b=triangle.vertices[1];const auto& c=triangle.vertices[2];
            if (std::abs((b.x-a.x)*(c.y-a.y)-(b.y-a.y)*(c.x-a.x))<.00001f) continue;
            if (std::max({a.x,b.x,c.x})<0 || std::min({a.x,b.x,c.x})>256 || std::max({a.y,b.y,c.y})<0 || std::min({a.y,b.y,c.y})>240) continue;
            if (out.triangles.size()>=budget.max_triangles) {out.truncated=true;continue;}
            out.triangles.push_back(triangle);
        }
    };
    const int radius=static_cast<int>(budget.radius);
    struct Cell {int x,y;float distance;};
    std::vector<Cell> cells;cells.reserve(49);
    for (int y=std::max(0,static_cast<int>(scene.y)-radius);y<std::min(static_cast<int>(scene.height),static_cast<int>(scene.y)+radius+1);++y)
        for (int x=std::max(0,static_cast<int>(scene.x)-radius);x<std::min(static_cast<int>(scene.width),static_cast<int>(scene.x)+radius+1);++x) {
            const float dx=x+.5f-camera.x,dz=y+.5f-camera.z;
            cells.push_back({x,y,dx*dx+dz*dz});
        }
    // Order convex grid cells rather than individual triangles. A long floor
    // triangle can have a farther centroid than a wall it actually occludes;
    // triangle-centroid sorting causes slivers during turns. Along any ray,
    // visited grid cells move monotonically away on each axis. Shared planes
    // are coplanar, and inward wall faces are submitted after their own floor.
    std::sort(cells.begin(),cells.end(),[](const auto& a,const auto& b){return a.distance>b.distance;});
    for (const auto& cell:cells) {
            const int x=cell.x,y=cell.y;
            const float x0=static_cast<float>(x),z0=static_cast<float>(y),x1=x0+1,z1=z0+1;
            const auto p=[](float x,float y,float z){return Point{x,y,z,0};};
            const bool shaft=scene.fall.active && x==static_cast<int>(scene.x) && y==static_cast<int>(scene.y);
            if (!shaft || scene.fall.landing || scene.fall.opening<=0) quad({p(x0,0,z0),p(x1,0,z0),p(x1,0,z1),p(x0,0,z1)},scene.floor_color,1);
            else {
                const float left=x0+.08f,right=x1-.08f,front=z0+.04f,back=z1-.02f;
                quad({p(x0,0,z0),p(left,0,z0),p(left,0,z1),p(x0,0,z1)},scene.floor_color,1);
                quad({p(right,0,z0),p(x1,0,z0),p(x1,0,z1),p(right,0,z1)},scene.floor_color,1);
                quad({p(left,0,z0),p(right,0,z0),p(right,0,front),p(left,0,front)},scene.floor_color,1);
                quad({p(left,0,back),p(right,0,back),p(right,0,z1),p(left,0,z1)},scene.floor_color,1);
                const float angle=std::clamp(scene.fall.opening,0.f,1.f)*pi*.5f,half=(right-left)*.5f,drop=-half*std::sin(angle),reach=half*std::cos(angle);
                quad({p(left,0,front),p(left+reach,drop,front),p(left+reach,drop,back),p(left,0,back)},scene.floor_color,.8f);
                quad({p(right-reach,drop,front),p(right,0,front),p(right,0,back),p(right-reach,drop,back)},scene.floor_color,.8f);
            }
            ++out.floor_tiles;
            quad({p(x0,.002f,z0),p(x1,.002f,z0),p(x1,.002f,z0+.012f),p(x0,.002f,z0+.012f)},scene.side_color,1);
            quad({p(x0,.002f,z0),p(x0+.012f,.002f,z0),p(x0+.012f,.002f,z1),p(x0,.002f,z1)},scene.side_color,1);out.seam_panels+=2;
            if (!(shaft && scene.fall.landing)) quad({p(x0,1.5f,z0),p(x1,1.5f,z0),p(x1,1.5f,z1),p(x0,1.5f,z1)},shade(scene.wall_color,0.47f),0.8f);++out.ceiling_tiles;
            if (shaft) {
                const float top=scene.fall.landing ? 4.5f : 0.f,bottom=scene.fall.landing ? 1.5f : -3.f;
                const auto material=shade(scene.side_color,.7f);
                quad({p(x0,bottom,z0),p(x1,bottom,z0),p(x1,top,z0),p(x0,top,z0)},material,1);
                quad({p(x1,bottom,z0),p(x1,bottom,z1),p(x1,top,z1),p(x1,top,z0)},material,.8f);
                quad({p(x0,bottom,z1),p(x0,bottom,z0),p(x0,top,z0),p(x0,top,z1)},material,.8f);
                quad({p(x1,bottom,z1),p(x0,bottom,z1),p(x0,top,z1),p(x1,top,z1)},material,.9f);
                // Shaft joints provide a stable depth/motion reference while
                // the camera moves past otherwise plain wall surfaces.
                const auto joint=shade(scene.wall_color,.42f);
                for (float level=bottom+.5f;level<top;level+=.5f) {
                    quad({p(x0,level,z0+.002f),p(x1,level,z0+.002f),p(x1,level+.012f,z0+.002f),p(x0,level+.012f,z0+.002f)},joint,1);
                    quad({p(x1-.002f,level,z0),p(x1-.002f,level,z1),p(x1-.002f,level+.012f,z1),p(x1-.002f,level+.012f,z0)},joint,1);
                    quad({p(x0+.002f,level,z1),p(x0+.002f,level,z0),p(x0+.002f,level+.012f,z0),p(x0+.002f,level+.012f,z1)},joint,1);
                    quad({p(x1,level,z1-.002f),p(x0,level,z1-.002f),p(x0,level+.012f,z1-.002f),p(x1,level+.012f,z1-.002f)},joint,1);
                }
            }
            if (((x+y)&1)==0) quad({p(x0+.35f,1.49f,z0+.46f),p(x0+.65f,1.49f,z0+.46f),p(x0+.65f,1.49f,z0+.54f),p(x0+.35f,1.49f,z0+.54f)},0xffffe6b0,1,true);
            const auto geometry=scene.geometry[y*scene.width+x];
            for (unsigned direction=0;direction<4;++direction) {
                const bool remembered=(scene.breached_edges[y*scene.width+x]&(1u<<direction))!=0;
                const unsigned edge=remembered ? 1 : (geometry>>(direction*2))&3;if (!edge) continue;
                // Each field describes its own approach. Back-face rejection
                // prevents an asymmetric reverse wall sealing an open approach.
                const float nx=direction==1 ? -1.0f : direction==3 ? 1.0f : 0;
                const float nz=direction==0 ? 1.0f : direction==2 ? -1.0f : 0;
                const float mx=x0+(direction==1 ? 1 : direction==3 ? 0 : .5f),mz=z0+(direction==2 ? 1 : direction==0 ? 0 : .5f);
                if ((camera.x-mx)*nx+(camera.z-mz)*nz<=0.001f) continue;
                const float ax=direction==0 || direction==2 ? x0 : mx,az=direction==1 || direction==3 ? z0 : mz;
                const float bx=direction==0 || direction==2 ? x1 : mx,bz=direction==1 || direction==3 ? z1 : mz;
                const auto panel=[&](float start,float end,float bottom,float top,std::uint32_t color,float light) {
                    // A nearby broad face needs interior vertices, otherwise
                    // equally lit corners interpolate to a flat solid color.
                    const unsigned parts=cell.distance<(budget.max_triangles<=512 ? .5f : 4.f) && end-start>.2f && top-bottom>.3f ? 2 : 1;
                    for (unsigned row=0;row<parts;++row) for (unsigned column=0;column<parts;++column) {
                        const float s=start+(end-start)*column/parts,e=start+(end-start)*(column+1)/parts;
                        const float b=bottom+(top-bottom)*row/parts,t=bottom+(top-bottom)*(row+1)/parts;
                        quad({p(ax+(bx-ax)*s,b,az+(bz-az)*s),p(ax+(bx-ax)*e,b,az+(bz-az)*e),p(ax+(bx-ax)*e,t,az+(bz-az)*e),p(ax+(bx-ax)*s,t,az+(bz-az)*s)},color,light);
                    }
                };
                // The NES palette distinguishes front/side views, not fixed
                // north/south and east/west world axes. Blend while turning.
                const auto color=blend_color(scene.side_color,scene.wall_color,std::abs(direction&1 ? sine : cosine));
                const bool drop=remembered || (x==static_cast<int>(scene.x) && y==static_cast<int>(scene.y) && direction==scene.facing && scene.drop_wall!=MazeDropWall::None);
                if (remembered || (drop && scene.drop_wall==MazeDropWall::Breached)) {
                    // Keep the lowered slab. Its irregular aperture reveals
                    // the corridor rendered earlier, rather than deleting the
                    // entire slab and leaving a mismatched NES sprite ring.
                    constexpr unsigned segments=24;
                    std::array<float,segments> angles{};
                    for (unsigned i=0;i<20;++i) angles[i]=i*2*pi/20;
                    const float corner=std::atan2(.75f,.5f);
                    angles[20]=corner;angles[21]=pi-corner;angles[22]=pi+corner;angles[23]=2*pi-corner;
                    std::sort(angles.begin(),angles.end());
                    std::array<float,segments+1> u{},v{},outer_u{},outer_v{};
                    for (unsigned i=0;i<=segments;++i) {
                        const float angle=angles[i%segments];
                        const float ripple=1+((i%segments)%3-1.f)*.055f;
                        u[i]=.5f+.22f*std::cos(angle)*ripple;v[i]=.75f+.52f*std::sin(angle)*ripple;
                        const float dx=std::cos(angle),dy=std::sin(angle);
                        const float extent=std::min(.5f/std::max(.001f,std::abs(dx)),.75f/std::max(.001f,std::abs(dy)));
                        outer_u[i]=.5f+dx*extent;outer_v[i]=.75f+dy*extent;
                    }
                    const auto wall_point=[&](float u,float v){return p(ax+(bx-ax)*u,v,az+(bz-az)*u);};
                    for (unsigned i=0;i<segments;++i) {
                        quad({wall_point(outer_u[i],outer_v[i]),wall_point(outer_u[i+1],outer_v[i+1]),wall_point(u[i+1],v[i+1]),wall_point(u[i],v[i])},color,1);
                        const float iu=.5f+(u[i]-.5f)*1.045f,iv=.75f+(v[i]-.75f)*1.045f;
                        const float ju=.5f+(u[i+1]-.5f)*1.045f,jv=.75f+(v[i+1]-.75f)*1.045f;
                        quad({wall_point(iu,iv),wall_point(ju,jv),wall_point(u[i+1],v[i+1]),wall_point(u[i],v[i])},shade(color,.25f),1);
                        ++out.breach_panels;
                    }
                }
                else if (edge==1) panel(0,1,drop ? 1.5f*(1-std::clamp(scene.drop_progress,0.f,1.f)) : 0,1.5f,color,1);
                else {
                    // Fields 2/3 are interactions on a solid wall. A ladder
                    // does not create a corridor behind the climbing surface.
                    // The original ladder art remains in the actor overlay.
                    panel(0,1,0,1.5f,color,1);
                    if (edge==3) {
                        // The original ordinary view has a narrow inset door
                        // in a full wall, not a portal spanning most of it.
                        // Its world placement naturally mirrors on reverse
                        // approaches, as the ROM's facing-dependent art does.
                        // The ROM places ordinary doors on the viewed right
                        // in every facing. World-axis reversal must move the
                        // whole door, not just its handle. South/west then
                        // mirror the hardware within that door ($9AE6/$9AEC).
                        const bool reverse=direction>=2;
                        const auto door_panel=[&](float start,float end,float bottom,float top,std::uint32_t material,float light) {
                            panel(reverse ? 1-end : start,reverse ? 1-start : end,bottom,top,material,light);
                        };
                        // Use the close-up's dark jamb with a bright inner
                        // lip, rather than an unrelated doubled black box.
                        door_panel(.585f,.835f,0,1.15f,scene.side_color,1);
                        door_panel(.5963f,.8237f,0,1.1387f,color,1);
                        door_panel(.5935f,.5963f,0,1.1387f,scene.floor_color,1);
                        door_panel(.8322f,.835f,0,1.15f,scene.floor_color,1);
                        door_panel(.5935f,.835f,1.1387f,1.1415f,scene.floor_color,1);
                        if (x==static_cast<int>(scene.x) && y==static_cast<int>(scene.y)) {
                        // A small round knob and separate keyhole. No black
                        // plate, extra crossbars or oversized square handle.
                        const unsigned facets=cell.distance<2.5f ? 12 : 6;
                        const auto point=[&](float u,float h){if (reverse) u=1-u;return p(ax+(bx-ax)*u,h,az+(bz-az)*u);};
                        // Ordinary-view ROM anchors differ from the close-up:
                        // the knob is around native Y=130, keyhole Y=135.
                        const float knob=reverse ? .770f : .653f;
                        const float key=knob+(reverse ? -.0056f : .0056f);
                        const auto metal=[&](float angle){return shade(scene.floor_color,.58f+.16f*std::sin(angle)-.12f*std::cos(angle));};
                        for (unsigned i=0;i<facets;++i) {
                            const float a=i*2*pi/facets,b=(i+1)*2*pi/facets;
                            auto center=point(knob,.528f),first=point(knob+.0073f*std::cos(a),.528f+.0165f*std::sin(a)),second=point(knob+.0073f*std::cos(b),.528f+.0165f*std::sin(b));
                            auto outer_a=point(knob+.0093f*std::cos(a),.528f+.021f*std::sin(a)),outer_b=point(knob+.0093f*std::cos(b),.528f+.021f*std::sin(b));
                            center.color=shade(scene.floor_color,.8f);first.color=metal(a);second.color=metal(b);
                            outer_a.color=shade(scene.floor_color,.75f+.20f*std::sin(a)-.12f*std::cos(a));
                            outer_b.color=shade(scene.floor_color,.75f+.20f*std::sin(b)-.12f*std::cos(b));
                            quad({center,first,second,center},scene.floor_color,1);
                            quad({first,outer_a,outer_b,second},scene.floor_color,1);
                        }
                        door_panel(key-.0014f,key+.0014f,.473f,.485f,shade(scene.side_color,.55f),1);
                        door_panel(key-.0007f,key+.0007f,.461f,.473f,shade(scene.side_color,.45f),1);
                        }
                    }
                }
                if (!drop || scene.drop_wall!=MazeDropWall::Lowering) {
                    panel(0,.008f,0,1.5f,scene.seam_color,1);panel(.992f,1,0,1.5f,scene.seam_color,1);
                    panel(0,1,0,.012f,scene.side_color,1);out.seam_panels+=3;
                }
                ++out.wall_faces;
            }
        }
    return out;
}
static void append_effects(MazeSceneFrame& out,const MazeSceneInput& scene,MazeSceneBudget budget) {
    if(!scene.active || !scene.width || !scene.height || scene.width>16 || scene.height>16 ||
       scene.width*scene.height>256 || scene.x>=scene.width || scene.y>=scene.height ||
       scene.view==MazeViewKind::DoorCloseup)return;
    budget.max_triangles=std::min(budget.max_triangles,1024u);
    // Screen-space effect positions follow the original hit/damage domain,
    // just like retained pixel-art actors. Layer these emissive GPU strips
    // after architecture, with HUD/compass composited by the host afterward.
    const auto strip=[&](float x0,float y0,float x1,float y1,std::uint32_t color) {
        const MazeSceneVertex a{x0,y0,.1f,color},b{x1,y0,.1f,color},c{x1,y1,.1f,color},d{x0,y1,.1f,color};
        if (out.triangles.size()+2>budget.max_triangles) {out.truncated=true;return;}
        out.triangles.push_back({{a,b,c},.1f});out.triangles.push_back({{a,c,d},.1f});
    };
    if (scene.laser_emitters) {
        // $B112's background fixture spans twelve heads on the original
        // sixteen-pixel grid, even while no damaging child beam is active.
        for (unsigned i=0;i<12;++i) {
            const float x=40.f+16*i;
            strip(x-4,39,x+4,42,scene.floor_color);
            strip(x-3,42,x+3,44,scene.side_color);
            strip(x-1.5f,44,x+1.5f,46,scene.floor_color);
        }
    }
    for (unsigned i=0;i<std::min<unsigned>(scene.laser_count,scene.lasers.size());++i) {
        const auto& beam=scene.lasers[i];
        if (!std::isfinite(beam.x) || !std::isfinite(beam.y) || !std::isfinite(beam.length) || beam.length<=0) continue;
        const float top=std::clamp(beam.y,0.f,192.f),bottom=std::clamp(beam.y+beam.length,0.f,192.f);
        if (bottom<=top) continue;
        strip(beam.x-2.5f,top,beam.x+2.5f,bottom,scene.floor_color);
        strip(beam.x-.8f,top,beam.x+.8f,bottom,0xfff5ffff);
        ++out.laser_beams;
    }
}
MazeSceneFrame build_maze_scene(const MazeSceneInput& scene,const MazeCamera& camera,MazeSceneBudget budget) {
    auto out=build_architecture(scene,camera,budget);append_effects(out,scene,budget);return out;
}
static bool same_architecture(const MazeSceneInput& a,const MazeSceneInput& b) {
    return a.active==b.active && a.floor==b.floor && a.width==b.width && a.height==b.height &&
        a.x==b.x && a.y==b.y && a.facing==b.facing && a.wall_color==b.wall_color &&
        a.side_color==b.side_color && a.floor_color==b.floor_color && a.seam_color==b.seam_color &&
        a.view==b.view && a.drop_wall==b.drop_wall && a.drop_progress==b.drop_progress &&
        a.fall.active==b.fall.active && a.fall.landing==b.fall.landing &&
        a.fall.opening==b.fall.opening && a.fall.travel==b.fall.travel &&
        a.geometry==b.geometry && a.breached_edges==b.breached_edges;
}
const MazeSceneFrame& MazeSceneBuilder::update(const MazeSceneInput& scene,const MazeCamera& camera,MazeSceneBudget budget) {
    budget.radius=std::min(budget.radius,3u);budget.max_triangles=std::min(budget.max_triangles,1024u);
    if(!ready_ || !same_architecture(input_,scene) || camera_.x!=camera.x || camera_.z!=camera.z ||
       camera_.yaw!=camera.yaw || budget_.radius!=budget.radius || budget_.max_triangles!=budget.max_triangles){
        frame_=build_architecture(scene,camera,budget);
        architecture_triangles_=frame_.triangles.size();architecture_truncated_=frame_.truncated;
        input_=scene;camera_=camera;budget_=budget;ready_=true;++builds_;
    }else{
        frame_.triangles.resize(architecture_triangles_);frame_.truncated=architecture_truncated_;frame_.laser_beams=0;
    }
    append_effects(frame_,scene,budget);return frame_;
}
}
