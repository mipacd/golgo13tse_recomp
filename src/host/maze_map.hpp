#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace golgo::host {
enum class MazeMapDisplay { Off, Overlay, Sidebar };
enum MazeMapFeature : std::uint8_t { MazeTrap=1, MazeEnemy=2, MazeClosedWall=4 };
struct MazeMapObservation {
    bool active=false,features_valid=false;
    std::uint16_t floor=0;
    std::uint8_t width=0,height=0,x=0,y=0,facing=0,geometry=0,features=0;
    bool movement_valid=false;
    // Optional complete live enemy observation for the current explored cell.
    // Direction bits are absolute N/E/S/W. Legacy view-only observers leave
    // this invalid; native owners can move/remove a marker across facings.
    bool enemy_directions_valid=false;
    std::uint8_t enemy_directions=0;
};
struct MazeMapCell {
    bool explored=false;
    std::uint8_t geometry=0;
    std::array<std::uint8_t,4> features{}; // N/E/S/W features; live enemy updates can cross facings.
    std::uint8_t known_edges=0,passages=0;
};
struct MazeMapFloor {
    std::uint16_t identity=0;
    std::uint8_t width=0,height=0;
    std::vector<MazeMapCell> cells;
};
// Portable exploration state. A floor identity describes geometry, not an act.
class MazeMap {
public:
    void observe(const MazeMapObservation& sample);
    bool available() const {return active_;}
    const MazeMapFloor* current_floor() const;
    unsigned x() const {return x_;} unsigned y() const {return y_;}
    unsigned facing() const {return facing_;}
    const std::vector<MazeMapFloor>& floors() const {return floors_;}
    std::vector<std::uint8_t> serialize() const;
    bool restore(const std::uint8_t* data,std::size_t length);
private:
    std::vector<MazeMapFloor> floors_;
    std::uint16_t current_=0;
    std::uint8_t x_=0,y_=0,facing_=0;
    bool active_=false;
    bool motion_ready_=false;
};
// Geometry fields 0/1/2/3 are open/wall/stair interaction/door route.
unsigned maze_edge(std::uint8_t geometry,unsigned facing);
class MazeMapCanvas {
public:
    virtual ~MazeMapCanvas()=default;
    virtual void rectangle(int x,int y,int width,int height,std::uint32_t color)=0;
};
// Portable map geometry shared by pixel and hardware presentation adapters.
void draw_maze_map(const MazeMap& map,MazeMapCanvas& canvas,
    int left,int top,int area_width,int area_height);
// Paint only the current floor and explored cells; caller supplies its canvas.
void paint_maze_map(const MazeMap& map,std::uint32_t* pixels,int width,int height,
                    int left,int top,int area_width,int area_height);
}
