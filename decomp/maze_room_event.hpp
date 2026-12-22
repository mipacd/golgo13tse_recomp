#pragma once
#include <cstdint>
#include <optional>

namespace golgo13::decomp {
// Semantic actions, independent of the original function addresses. Only the
// cartridge decoder and compatibility-state projection use those addresses.
enum class MazeRoomEventHandler : std::uint8_t {
    Stop, North, East, South, West,
    ExitOrSpawnGateA, WestOrSpawnGateA, EnterRoute,
    FirstViewPlanOrSpawn, WestOrSpawnGateB,
    ExitOrSpawnGateB, SecondViewPlanOrSpawn,
    FixedExit, FixedViewPlanExit
};

inline std::optional<MazeRoomEventHandler> classify_maze_room_event(std::uint16_t address) {
    switch (address) {
    case 0x85D3: return MazeRoomEventHandler::Stop;
    case 0x85D8: return MazeRoomEventHandler::North;
    case 0x85DF: return MazeRoomEventHandler::East;
    case 0x85E6: return MazeRoomEventHandler::South;
    case 0x85ED: return MazeRoomEventHandler::West;
    case 0x85F4: return MazeRoomEventHandler::ExitOrSpawnGateA;
    case 0x860D: return MazeRoomEventHandler::WestOrSpawnGateA;
    case 0x861D: return MazeRoomEventHandler::EnterRoute;
    case 0x8629: return MazeRoomEventHandler::FirstViewPlanOrSpawn;
    case 0x8657: return MazeRoomEventHandler::WestOrSpawnGateB;
    case 0x866A: return MazeRoomEventHandler::ExitOrSpawnGateB;
    case 0x8680: return MazeRoomEventHandler::SecondViewPlanOrSpawn;
    case 0x86AB: return MazeRoomEventHandler::FixedExit;
    case 0x86B4: return MazeRoomEventHandler::FixedViewPlanExit;
    default: return std::nullopt;
    }
}
} // namespace golgo13::decomp
