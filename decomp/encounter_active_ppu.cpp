#include "encounter_manager.hpp"
#include "ppu_stream.hpp"

namespace golgo13::decomp {

bool EncounterManager::advance_active_ppu(BootBus& bus) {
    // $87BA: a pending glyph bypasses clearing entirely, regardless of
    // the raw clear step. Its byte offset is relative to PPU $28CB.
    if (state_.queued_tile != 0) {
        bus.write(0,0xCB); bus.write(1,0x28);
        const auto destination = static_cast<std::uint16_t>(0x28CB + state_.text_tile_offset);
        bus.write(0,static_cast<std::uint8_t>(destination));
        bus.write(1,static_cast<std::uint8_t>(destination >> 8));
        bus.read(0x2002);
        bus.write(0x2006,static_cast<std::uint8_t>(destination >> 8));
        bus.write(0x2006,static_cast<std::uint8_t>(destination));
        bus.write(0x2007,state_.queued_tile_value);
        state_.queued_tile = 0; bus.write(0x0412,0);
        state_.queued_tile_value = 0xFF; bus.write(0x0419,0xFF);
        ++state_.text_tile_offset; bus.write(0x72,state_.text_tile_offset);
        return true;
    }
    if (state_.clearing_step == 0) return true;

    // $87FF: DEC, three ASLs, then INC restores the raw step. The byte
    // dispatch offset aliases every 32 steps; only three entries are known.
    const auto branch_offset = static_cast<std::uint8_t>((state_.clearing_step - 1) << 3);
    if (branch_offset > 16) return false;
    --state_.clearing_step; bus.write(0x041C,state_.clearing_step);
    bus.write(0,branch_offset);
    ++state_.clearing_step; bus.write(0x041C,state_.clearing_step);
    const auto branch = static_cast<std::uint16_t>(0x881D + branch_offset);
    bus.write(0,static_cast<std::uint8_t>(branch));
    bus.write(1,static_cast<std::uint8_t>(branch >> 8));

    PpuCommandStreamParser stream;
    if (!stream.upload_unchecked(bus,static_cast<std::uint16_t>(branch + 3))) return false;
    // $8832 writes through the live object pointer. It can alias the clear
    // counter itself; INC $041C must observe the resulting byte, not a copy
    // of the entry step. Import also reconciles the other named RAM owners.
    bus.write(static_cast<std::uint16_t>(state_.object_address + 0x2D),0xFF);
    import_legacy_state(bus);
    ++state_.clearing_step; bus.write(0x041C,state_.clearing_step);
    if (state_.clearing_step == 4) {
        state_.clearing_step = 0; bus.write(0x041C,0);
        state_.script_state = 0; bus.write(0x0418,0);
    }
    return true;
}

} // namespace golgo13::decomp
