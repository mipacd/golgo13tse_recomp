#include "maze_room.hpp"
#include <cassert>
#include <initializer_list>

namespace golgo13::decomp {
namespace {
bool bytes_match(BootBus& bus, std::uint16_t address,
    std::initializer_list<std::uint8_t> bytes) {
    for (const auto value : bytes)
        if (bus.read(address++) != value) return false;
    return true;
}
}

bool MazeRoomManager::redraw_builds_view(BootBus& bus) const {
    const auto dispatch = MazeRedrawDispatch::read(bus, state_.redraw_requested);
    return dispatch && dispatch->handler == MazeRedrawHandler::RebuildView;
}

bool MazeRoomManager::supports_native_frame_12_branch(BootBus& bus) const {
    if (state_.frame_state != 0x12 || bus.read(0x80E9) != 0x8A ||
        bus.read(0x80EA) != 0x82) return false;
    const auto dispatch = MazeRedrawDispatch::read(bus, state_.redraw_requested);
    if (!dispatch) return false;
    using Handler = MazeRedrawHandler;
    switch (dispatch->handler) {
    case Handler::Idle:
        return bus.read(0x82B3) == 0x60;
    case Handler::TurnAndReturn:
        if (!bytes_match(bus, 0x82EE, {0xA9,1,0x8D,0,5,0xAD,0x1A,5,
            0x18,0x69,2,0x29,3,0x8D,0x1A,5})) return false;
        break;
    case Handler::ReturnAndResume:
        if (!bytes_match(bus, 0x8305, {0x20,0xFE,0x82})) return false;
        if (!bytes_match(bus, 0x8308, {0xA9,2,0x8D,0,5,0x60})) return false;
        break;
    case Handler::Resume:
        return bytes_match(bus, 0x8308, {0xA9,2,0x8D,0,5,0x60});
    case Handler::ReturnToRoom:
        break;
    case Handler::RebuildView:
        return false; // Complete view/audio admission belongs to the scene.
    }
    return bytes_match(bus, 0x82FE, {0xA9,0,0x85,0xFB,0x85,0x14,0x60});
}

std::optional<std::uint8_t> MazeRoomManager::try_advance_redraw_branch(BootBus& bus) {
    if (!supports_native_frame_12_branch(bus)) return std::nullopt;
    const auto dispatch = MazeRedrawDispatch::read(bus, state_.redraw_requested);
    advance_frame_state_12_branch(bus);
    return dispatch->entry_x;
}

void MazeRoomManager::advance_frame_state_12_branch(BootBus& bus) {
    const auto dispatch = MazeRedrawDispatch::read(bus, state_.redraw_requested);
    assert(dispatch); // Public checked entry or scene preflight resolved it.
    if (!dispatch) return;
    // $828A changes only the PPUCTRL shadow. Neither request nor physical
    // mapper changes here; $FB is a logical bank for the next interrupt.
    bus.write(0xFF, static_cast<std::uint8_t>(bus.read(0xFF) & 0xFD));
    state_.indirect_handler = static_cast<std::uint16_t>(dispatch->handler);
    bus.write(0x6D, static_cast<std::uint8_t>(state_.indirect_handler));
    bus.write(0x6E, static_cast<std::uint8_t>(state_.indirect_handler >> 8));
    using Handler = MazeRedrawHandler;
    if (dispatch->handler == Handler::TurnAndReturn) {
        state_.frame_state = 1; bus.write(0x500, 1);
        state_.facing = static_cast<std::uint8_t>((state_.facing + 2) & 3);
        bus.write(0x51A, state_.facing);
    }
    if (dispatch->handler == Handler::ReturnToRoom ||
        dispatch->handler == Handler::TurnAndReturn ||
        dispatch->handler == Handler::ReturnAndResume) {
        bus.write(0xFB, 0); bus.write(0x14, 0);
    }
    if (dispatch->handler == Handler::Resume ||
        dispatch->handler == Handler::ReturnAndResume) {
        state_.frame_state = 2; bus.write(0x500, 2);
    }
    // RebuildView publishes its target here; SceneController owns the
    // following complete rebuild, PPU readback and two audio ticks.
}

} // namespace golgo13::decomp
