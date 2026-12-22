#include "encounter_manager.hpp"

#include <cassert>

namespace golgo13::decomp {

std::uint8_t EncounterPaletteSpill::read(BootBus& bus, std::uint16_t offset) const {
    assert(offset >= 32 && offset <= 258);
    const unsigned index = offset - 32;
    return written_.contains(index) ? values_[index] : bus.read(static_cast<std::uint16_t>(0x0440 + offset));
}

void EncounterPaletteSpill::write(BootBus& bus, std::uint16_t offset, std::uint8_t value) {
    assert(offset >= 32 && offset <= 258);
    const unsigned index = offset - 32;
    values_[index] = value;
    written_.insert(index);
    bus.write(static_cast<std::uint16_t>(0x0440 + offset),value);
}

void EncounterPaletteSpill::synchronize(BootBus& bus) {
    written_.for_each([&](unsigned i){values_[i]=bus.read(static_cast<std::uint16_t>(0x0460+i));});
}

void EncounterPaletteSpill::export_legacy_state(BootBus& bus) const {
    for_each_byte([&](std::uint16_t address, std::uint8_t value) { bus.write(address,value); });
}

void EncounterManager::advance_palette_completion(BootBus& bus,
                                                   std::uint8_t second_counter) {
    // $8DF3: fade four cached palette bytes per call and upload one 16-byte
    // half. $0409/$040B now serve as cursor/threshold rather than stream indices.
    set_ppu_control(bus, static_cast<std::uint8_t>(bus.read(0x00FF) & 0xFB));
    const auto read_color = [&](std::uint16_t offset) {
        return offset < state_.palette_fade_colors.size() ?
            state_.palette_fade_colors[offset] : state_.palette_fade_spill.read(bus,offset);
    };
    const auto write_color = [&](std::uint16_t offset, std::uint8_t value) {
        if (offset < state_.palette_fade_colors.size()) {
            state_.palette_fade_colors[offset] = value;
            bus.write(static_cast<std::uint16_t>(0x0440 + offset),value);
        } else state_.palette_fade_spill.write(bus,offset,value);
    };
    const std::uint8_t cursor = state_.animation_index_a;
    const std::uint8_t threshold = state_.animation_index_b;
    if (threshold != 0xF0) {
        if (threshold == 0) {
            for (std::uint8_t i = 0; i < 4; ++i) {
                // Four distinct absolute,X instructions carry into $05xx.
                write_color(static_cast<std::uint16_t>(cursor + i),0x0F);
            }
        } else {
            for (std::uint8_t i = 0; i < 4; ++i) {
                // This branch uses one absolute,X instruction and INX;
                // X wraps before the next read, unlike the clear branch.
                const auto offset = static_cast<std::uint8_t>(cursor + i);
                const std::uint8_t color = read_color(offset);
                if ((color & 0xF0) == threshold) {
                    write_color(offset,static_cast<std::uint8_t>(color - 0x10));
                }
            }
        }
        bus.read(0x2002);
        bus.write(0x2006, 0x3F);
        bus.write(0x2006, static_cast<std::uint8_t>(cursor & 0x10));
        const std::uint8_t half = static_cast<std::uint8_t>(cursor & 0x10);
        for (std::uint8_t i = 0; i < 0x10; ++i)
            bus.write(0x2007, state_.palette_fade_colors[half + i]);
        bus.write(0x2006, 0x3F);
        bus.write(0x2006, 0);
        bus.write(0x2006, 0);
        bus.write(0x2006, 0);
        state_.animation_index_a = static_cast<std::uint8_t>((cursor + 4) & 0x1F);
        bus.write(0x0409, state_.animation_index_a);
        if (state_.animation_index_a != 0)
            return;
        state_.animation_index_b = static_cast<std::uint8_t>(threshold - 0x10);
        bus.write(0x040B, state_.animation_index_b);
        if (state_.animation_index_b != 0xF0)
            return;
    }
    if (second_counter < 0x3B)
        return;
    state_.animation_index_a = static_cast<std::uint8_t>(state_.animation_index_a + 1);
    bus.write(0x0409, state_.animation_index_a);
    if (state_.animation_index_a >= 3) {
        leave_current_encounter(bus);
        import_legacy_state(bus);
    }
}

} // namespace golgo13::decomp
