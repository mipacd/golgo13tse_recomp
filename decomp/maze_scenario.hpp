#pragma once
#include "maze_world.hpp"
#include <memory>

namespace golgo13::decomp {
enum class MazePortalKind : std::uint8_t { Door, LadderUp, LadderDown, Fall, Exit, InteriorDoor };
struct MazeScenarioPortal {
    MazePose source{},target{};
    MazePortalKind kind=MazePortalKind::Door;
    std::uint8_t destination=0;
    bool door() const noexcept {return kind==MazePortalKind::Door || kind==MazePortalKind::InteriorDoor || kind==MazePortalKind::Exit;}
};
struct MazeScenarioEncounter {std::uint8_t x=0,y=0,facing=0,type=0;};
struct MazeScenarioRoom {
    std::vector<MazeScenarioPortal> portals;
    std::vector<MazeScenarioEncounter> encounters;
};
struct MazeScenarioPortalKey {std::uint8_t room=0,index=0;};
struct MazeScenarioSpawns {std::array<std::uint8_t,2> types{};};
// Owned generated/authored data, separate from immutable original assets.
// Geometry, encounters and portals never become executable cartridge bytes.
class MazeScenario {
public:
    MazeScenario(std::shared_ptr<const MazeWorld> world,std::vector<MazeScenarioRoom> rooms,bool challenge=false);
    bool challenge() const noexcept {return challenge_;}
    const MazeWorld& world() const noexcept {return *world_;}
    std::shared_ptr<const MazeWorld> world_data() const noexcept {return world_;}
    std::optional<MazeScenarioPortalKey> portal(unsigned room,MazePose pose,bool fall=false) const noexcept;
    const MazeScenarioPortal* portal(MazeScenarioPortalKey key) const noexcept;
    MazeScenarioSpawns spawns(unsigned room,MazePose pose,bool goggles,unsigned grenades) const noexcept;
private:
    std::shared_ptr<const MazeWorld> world_;
    std::vector<MazeScenarioRoom> rooms_;
    bool challenge_=false;
};
}
