#pragma once
#include <cstdint>
#include <optional>

namespace golgo13::decomp {
// Offsets from the player's facing. These are live views of the same enemy,
// not four independent spawns. Stock $8B69 rotations preserve this relation.
enum class MazeEnemyView : std::uint8_t { Front, Right, Behind, Left };
constexpr std::optional<MazeEnemyView> maze_enemy_view(std::uint8_t type) noexcept {
    switch(type&63){
    case 1:case 6:case 10:case 17:case 39:case 40:return MazeEnemyView::Front;
    case 7:case 11:return MazeEnemyView::Behind;
    case 8:case 12:return MazeEnemyView::Right;
    case 9:case 13:return MazeEnemyView::Left;
    default:return std::nullopt;
    }
}
}
