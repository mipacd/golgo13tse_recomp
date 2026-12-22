#include "scene_clock.hpp"

#include "boot.hpp"

namespace golgo13::decomp {
namespace {
constexpr std::uint16_t frame_address = 0x0010;
constexpr std::uint16_t second_address = 0x0011;
constexpr std::uint16_t minute_address = 0x0012;
} // namespace

void GameplayClock::advance() noexcept {
    state_.frame = static_cast<std::uint8_t>(state_.frame + 1);
    state_.second = static_cast<std::uint8_t>(state_.second + 1);
    if (state_.second > 0x3B) {
        state_.second = 0;
        state_.minute = static_cast<std::uint8_t>(state_.minute + 1);
    }
}

void GameplayClock::import_legacy_state(BootBus& bus) {
    state_.frame = bus.read(frame_address);
    state_.second = bus.read(second_address);
    state_.minute = bus.read(minute_address);
}

void GameplayClock::export_legacy_state(BootBus& bus) const {
    bus.write(frame_address, state_.frame);
    bus.write(second_address, state_.second);
    bus.write(minute_address, state_.minute);
}

void GameplayClock::synchronize_frame(BootBus& bus) {
    state_.frame = bus.read(frame_address);
}

void GameplayClock::advance(BootBus& bus) {
    const std::uint8_t previous_second = state_.second;
    const std::uint8_t incremented_second =
        static_cast<std::uint8_t>(previous_second + 1);
    advance();
    bus.write(frame_address, state_.frame);
    // The ROM writes the incremented second before checking for rollover.
    bus.write(second_address, incremented_second);
    if (incremented_second > 0x3B) {
        bus.write(second_address, state_.second);
        bus.write(minute_address, state_.minute);
    }
}

void GameplayClock::align_even_frame(BootBus& bus) {
    align_even_frame();
    bus.write(frame_address, state_.frame);
}

void GameplayClock::advance_frame_only(BootBus& bus) {
    state_.frame = static_cast<std::uint8_t>(state_.frame + 1);
    bus.write(frame_address, state_.frame);
}

} // namespace golgo13::decomp
