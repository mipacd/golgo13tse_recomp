#include "scene_input.hpp"

#include "boot.hpp"

namespace golgo13::decomp {
namespace {
constexpr std::uint16_t player_one_held = 0x010B;
constexpr std::uint16_t player_two_held = 0x010C;
constexpr std::uint16_t player_one_pressed = 0x010D;
}

void SceneInputManager::import_legacy_state(BootBus& bus) {
    state_ = {bus.read(player_one_held), bus.read(player_two_held),
              bus.read(player_one_pressed)};
}

void SceneInputManager::synchronize_player_one_held(BootBus& bus) {
    state_.player_one_held = bus.read(player_one_held);
}

void SceneInputManager::synchronize_player_one_pressed(BootBus& bus) {
    state_.player_one_pressed = bus.read(player_one_pressed);
}

void SceneInputManager::export_legacy_state(BootBus& bus) const {
    bus.write(player_one_held, state_.player_one_held);
    bus.write(player_two_held, state_.player_two_held);
    bus.write(player_one_pressed, state_.player_one_pressed);
}

void SceneInputManager::poll(BootBus& bus, InputSource* source) {
    if (source == nullptr) {
        poll_controllers(bus);
        import_legacy_state(bus);
        return;
    }
    state_ = source->sample();
    export_legacy_state(bus);
}

void SceneInputManager::set_player_one_held(BootBus& bus, std::uint8_t held) {
    state_.player_one_held = held;
    bus.write(player_one_held, held);
}

void SceneInputManager::set_player_one_pressed(BootBus& bus, std::uint8_t pressed) {
    state_.player_one_pressed = pressed;
    bus.write(player_one_pressed, pressed);
}

void SceneInputManager::mask_player_one_held(BootBus& bus, std::uint8_t mask) {
    set_player_one_held(bus,
        static_cast<std::uint8_t>(state_.player_one_held & ~mask));
}

} // namespace golgo13::decomp
