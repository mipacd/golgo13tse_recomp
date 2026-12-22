#include "encounter_transition_buffer.hpp"
#include "encounter_manager.hpp"

#include <cassert>

namespace golgo13::decomp {

std::uint8_t EncounterCaptureSpill::read(BootBus& bus, std::uint16_t offset) const {
    assert(offset >= 72 && offset <= 319);
    if (offset < 256 && written_.contains(offset - 72)) return values_[offset - 72];
    return bus.read(static_cast<std::uint16_t>(0x0440 + offset));
}

void EncounterCaptureSpill::write(BootBus& bus, std::uint8_t offset, std::uint8_t value) {
    assert(offset >= 72);
    const unsigned index = offset - 72;
    values_[index] = value;
    written_.insert(index);
    bus.write(static_cast<std::uint16_t>(0x0440 + offset),value);
}

void EncounterCaptureSpill::synchronize(BootBus& bus) {
    written_.for_each([&](unsigned i){values_[i]=bus.read(static_cast<std::uint16_t>(0x0488+i));});
}

void EncounterCaptureSpill::export_legacy_state(BootBus& bus) const {
    for_each_byte([&](std::uint16_t address, std::uint8_t value) { bus.write(address,value); });
}

std::uint8_t EncounterManager::read_transition_buffer(BootBus& bus, std::uint16_t offset) const {
    if (offset < 64) return state_.transition_tiles[offset];
    if (offset < 72) return state_.transition_attributes[offset - 64];
    return state_.transition_capture_spill.read(bus,offset);
}

void EncounterManager::write_transition_capture(BootBus& bus, std::uint8_t offset,
                                               std::uint8_t value) {
    if (offset < 64) state_.transition_tiles[offset] = value;
    else if (offset < 72) state_.transition_attributes[offset - 64] = value;
    else { state_.transition_capture_spill.write(bus,offset,value); return; }
    bus.write(static_cast<std::uint16_t>(0x0440 + offset),value);
}

} // namespace golgo13::decomp
