#include "pan_zoom.hpp"

namespace golgo13::decomp {

std::uint8_t PanZoomManager::target_counter_byte(std::uint8_t index) const {
    if (index < 0x40) return compaction_tail_byte(0x90 + index);
    return state_.target_counter_spill[index - 0x40];
}

void PanZoomManager::store_target_counter_byte(BootBus& bus, std::uint8_t index,
                                               std::uint8_t value) {
    if (index < 0x40) {
        store_compaction_tail_byte(bus, 0x90 + index, value);
        return;
    }
    state_.target_counter_spill[index - 0x40] = value;
    bus.write(static_cast<std::uint16_t>(0x4A0 + index), value);
}

std::uint8_t PanZoomManager::advance_target_hud_request(BootBus& bus) {
    // $B0F2 loads X before the table lookup. A table sentinel returns that
    // original request; a counter sentinel instead returns the selected index.
    const auto request = state_.target_hud_request;
    const auto index = bus.read(static_cast<std::uint16_t>(0xB139 + request));
    if (index == 0xFF) {
        state_.target_hud_request = 0; bus.write(0x4A8, 0);
        return request;
    }
    const auto counter = target_counter_byte(index);
    if (counter == 0xFF) {
        state_.target_hud_request = 0; bus.write(0x4A8, 0);
        return index;
    }
    const auto remaining = static_cast<std::uint8_t>(counter - 1);
    // Index eight aliases the request itself. Keep DEC and status stores
    // separate, and decide the zero branch from DEC's result, not the request.
    store_target_counter_byte(bus, index, remaining);
    state_.target_hud_request = static_cast<std::uint8_t>(index | (remaining == 0 ? 0x20 : 0x10));
    bus.write(0x4A8, state_.target_hud_request);
    return index;
}

} // namespace golgo13::decomp
