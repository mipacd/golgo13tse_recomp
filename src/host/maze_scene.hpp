#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace golgo::host {
enum class MazeRenderResolution { Portable240, Standard480, High720, Window };
enum class MazeViewKind { Corridor, DoorCloseup };
enum class MazeDropWall { None, Lowering, Solid, Breached };
struct MazeLaserBeam {float x=0,y=0,length=0;};
struct MazeFallState {bool active=false,landing=false;float opening=0,travel=0;};
struct MazeSceneInput {
    bool active=false;
    std::uint16_t floor=0;
    unsigned width=0,height=0,x=0,y=0,facing=0;
    std::array<std::uint8_t,256> geometry{};
    std::array<std::uint8_t,256> breached_edges{};
    std::uint32_t wall_color=0xff889099;
    std::uint32_t side_color=0xff576471,floor_color=0xffb0c0cc,seam_color=0xff394652;
    MazeViewKind view=MazeViewKind::Corridor;
    MazeDropWall drop_wall=MazeDropWall::None;
    float drop_progress=1;
    std::array<MazeLaserBeam,15> lasers{};
    unsigned laser_count=0;
    bool laser_emitters=false;
    MazeFallState fall;
};
struct MazeCamera {float x=0,z=0,yaw=0;};
struct MazeSceneVertex {float x=0,y=0,z=0;std::uint32_t color=0;};
struct MazeSceneTriangle {std::array<MazeSceneVertex,3> vertices;float depth=0;};
struct MazeSceneBudget {unsigned radius=3,max_triangles=1024;};
struct MazeSceneFrame {
    std::vector<MazeSceneTriangle> triangles;
    unsigned floor_tiles=0,ceiling_tiles=0,wall_faces=0;
    unsigned breach_panels=0,seam_panels=0;
    unsigned laser_beams=0;
    bool fall_active=false;
    bool truncated=false;
};
// Projection and vertex lighting only; rasterization belongs to a GPU backend.
// Screen coordinates are normalized to the original 256x240 maze pane.
MazeSceneFrame build_maze_scene(const MazeSceneInput& scene,const MazeCamera& camera,
                               MazeSceneBudget budget={});
// Retains projected/lit architecture while screen-space lasers animate. All
// inputs affecting architecture are compared explicitly; no game state or
// GPU handles are owned here. The returned reference lasts until next update.
class MazeSceneBuilder {
public:
    const MazeSceneFrame& update(const MazeSceneInput&,const MazeCamera&,MazeSceneBudget budget={});
    void reset() noexcept {ready_=false;}
    std::uint64_t geometry_builds() const noexcept {return builds_;}
private:
    bool ready_=false,architecture_truncated_=false;
    MazeSceneInput input_{};
    MazeCamera camera_{};
    MazeSceneBudget budget_{};
    MazeSceneFrame frame_;
    std::size_t architecture_triangles_=0;
    std::uint64_t builds_=0;
};
MazeCamera maze_camera_at(const MazeSceneInput& scene);
class MazeCameraTracker {
public:
    MazeCamera update(const MazeSceneInput& scene,std::uint64_t frame);
    void reset() {ready_=false;}
private:
    bool ready_=false;
    std::uint16_t floor_=0;
    std::uint64_t frame_=0;
    MazeCamera current_{};
};
int maze_render_height(MazeRenderResolution resolution,int pane_height);
}
