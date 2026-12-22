#pragma once
#include <cstdint>
#include <vector>
#include <cstddef>

namespace golgo::host {
enum class MapMode { Hidden, Transition, Maze, Ground, Underwater, Scene, Assassination };
enum class MapDirection : std::uint8_t { Unknown, Left, Right, Up, Down };
struct MapObservation {
    MapMode mode=MapMode::Hidden;
    std::uint8_t area=0, room=0;
    unsigned width=256;
    int player_x=0;
    MapDirection entry_direction=MapDirection::Unknown;
};
struct MapRoom {
    std::uint8_t area=0, room=0, cells=1;
    bool compact=false;
    std::uint16_t discovered=0;
    int x=0,y=0;
};
struct MapConnection {
    std::uint8_t from=0,to=0,from_cell=0,to_cell=0;
    bool maze=false;
    MapDirection direction=MapDirection::Unknown;
};
// Exploration and topology only: no SDL, cartridge reads or platform ABI data.
// Coordinates describe a schematic graph, not an inferred geographic atlas.
class OverworldMap {
public:
    void observe(const MapObservation& observation);
    void detach(); // Restart/legacy load: retain exploration, forget adjacency.
    bool available() const { return available_; }
    unsigned current_area() const { return current_; }
    unsigned current_cell() const { return cell_; }
    double player_fraction() const { return fraction_; }
    const std::vector<MapRoom>& rooms() const { return rooms_; }
    const std::vector<MapConnection>& connections() const { return connections_; }
    const MapRoom* find(unsigned area) const;
    std::vector<std::uint8_t> serialize() const;
    bool restore(const std::uint8_t* data,std::size_t length);
    void orient_connections(const std::vector<MapDirection>& directions);
private:
    void rebuild_layout();
    std::vector<MapRoom> rooms_;
    std::vector<MapConnection> connections_;
    bool available_=false,linked_=false,through_maze_=false;
    unsigned current_=0,cell_=0;
    double fraction_=0.5;
};
}
