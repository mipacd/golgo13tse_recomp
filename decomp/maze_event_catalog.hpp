#pragma once
#include "maze_room_event.hpp"
#include <array>
#include <cstdint>
#include <optional>
#include <vector>

namespace golgo13::decomp {

// Immutable cartridge data, decoded once. A room event is either an authored
// gameplay action or a ladder/interaction index; no CPU address is executable.
class MazeEventCatalog {
public:
    struct Decision {
        std::uint8_t selection=0;
        std::optional<MazeRoomEventHandler> action;
        std::uint16_t compatibility_handler=0;
        bool interaction() const noexcept {return (selection&0x80)!=0;}
        std::uint8_t interaction_index() const noexcept {return selection&0x7f;}
    };
    struct Trigger {std::uint8_t cell=0,facing=0,selection=0;};
    struct Room {
        std::uint8_t width=0,height=0;
        // Retained only for the existing explicit RAM/save projection.
        std::array<std::uint16_t,3> compatibility_lists{};
        std::vector<Trigger> triggers;
        bool valid=false;
    };
    explicit MazeEventCatalog(const std::vector<std::uint8_t>& program);
    const Room* room(unsigned selector) const noexcept;
    std::optional<Decision> lookup(unsigned selector,unsigned x,unsigned y,std::uint8_t facing) const noexcept;
private:
    std::array<Room,18> rooms_{};
    std::array<std::optional<Decision>,128> actions_{};
};
}
