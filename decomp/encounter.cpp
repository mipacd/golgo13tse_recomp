#include "encounter.hpp"
#include "encounter_data_bus.hpp"
#include "encounter_manager.hpp"

#include "frame_flow.hpp"

namespace golgo13::decomp {

std::uint16_t encounter_program_list_address(BootBus& bus, std::uint8_t encounter_id) {
    // $88B5 doubles $0400 and indexes the little-endian table at $95C4.
    // Captured dialogue scenes corroborate lists $02/$06/$0E; this ID is
    // shared by narrative scripts and proximity-triggered encounters.
    // ASL wraps before indexing: high-bit IDs alias the first 128 words.
    // Only 49 words are intentional lists; later words are adjacent ROM
    // data. Returning their actual values does not prove a valid program.
    const auto offset = static_cast<std::uint8_t>(encounter_id << 1);
    const std::uint16_t table = static_cast<std::uint16_t>(0x95C4 + offset);
    return static_cast<std::uint16_t>(bus.read(table) | (bus.read(table + 1) << 8));
}

bool read_encounter_program_record(BootBus& bus, std::uint16_t& cursor,
                                   EncounterProgramRecord& record) {
    const std::uint8_t lo = bus.read(cursor);
    const std::uint8_t hi = bus.read(static_cast<std::uint16_t>(cursor + 1));
    if (lo == 0xFF && hi == 0xFF)
        return false;
    record.program_address = static_cast<std::uint16_t>(lo | (hi << 8));
    record.packed_glyph_style = static_cast<std::uint16_t>(
        bus.read(static_cast<std::uint16_t>(cursor + 2)) |
        (bus.read(static_cast<std::uint16_t>(cursor + 3)) << 8));
    record.parameter = bus.read(static_cast<std::uint16_t>(cursor + 4));
    cursor = static_cast<std::uint16_t>(cursor + 5);
    return true;
}

namespace {
std::uint16_t pointer_at(BootBus& bus, std::uint16_t low_address) {
    return static_cast<std::uint16_t>(bus.read(low_address) |
        (bus.read(static_cast<std::uint16_t>(low_address + 1)) << 8));
}
}

void load_bank_three_current_record(BootBus& bus) {
    EncounterManager manager; manager.import_legacy_state(bus);
    manager.load_current_encounter_record(bus);
}

void initialize_bank_three_active_encounter(BootBus& bus) {
    EncounterManager manager; manager.import_legacy_state(bus);
    manager.initialize_active_encounter(bus);
}

EncounterProgramStep advance_bank_three_program_bytes(BootBus& bus) {
    EncounterProgramReader reader;
    reader.import_legacy_state(bus);
    return reader.advance(bus);
}

bool EncounterProgramState::operator==(const EncounterProgramState& other) const noexcept {
    return program_address == other.program_address && offset == other.offset &&
        delay == other.delay && queued_tile_value == other.queued_tile_value &&
        queued_tile_request == other.queued_tile_request &&
        command_scratch == other.command_scratch && ppu_row == other.ppu_row;
}

void EncounterProgramReader::import_legacy_state(BootBus& bus) {
    state_.program_address = pointer_at(bus, 0x006E);
    state_.offset = bus.read(0x041B);
    state_.delay = bus.read(0x041D);
    state_.queued_tile_value = bus.read(0x0419);
    state_.queued_tile_request = bus.read(0x0412);
    state_.command_scratch = bus.read(0x0000);
    state_.ppu_row = bus.read(0x0072);
}

EncounterProgramReader::CommandStep EncounterProgramReader::advance_command(
    EncounterProgramState& state, BootBus& source, bool commit) {
    const detail::EncounterReadAddress data(static_cast<std::uint16_t>(state.program_address + state.offset));
    if (!data.readable()) return CommandStep::Unsupported;
    const auto address = data.storage_address();
    std::uint8_t command = 0;
    switch (address) {
    case 0x0000: command = state.command_scratch; break;
    case 0x0072: command = state.ppu_row; break;
    case 0x0412: command = state.queued_tile_request; break;
    case 0x0419: command = state.queued_tile_value; break;
    case 0x041B: command = state.offset; break;
    case 0x041D: command = state.delay; break;
    default: command = source.read(address); break;
    }
    const auto store = [&](std::uint16_t target, std::uint8_t& field, std::uint8_t value) {
        field = value;
        if (commit) source.write(target, value);
    };
    if ((command & 0x80) != 0) {
        store(0x0419, state.queued_tile_value, command);
        store(0x0412, state.queued_tile_request, 1);
        store(0x041B, state.offset, static_cast<std::uint8_t>(state.offset + 1));
        return CommandStep::TileQueued;
    }
    store(0x0000, state.command_scratch, command);
    if ((command & 0x40) == 0) {
        // $2E/$2F keep bit six clear; every other plain byte sets it.
        const auto encoded = static_cast<std::uint8_t>(
            command | ((command == 0x2E || command == 0x2F) ? 0x80 : 0xC0));
        store(0x0419, state.queued_tile_value, encoded);
        store(0x041B, state.offset, static_cast<std::uint8_t>(state.offset + 1));
        return CommandStep::Continue;
    }
    if (command != 0x40)
        return CommandStep::ControlCommand;
    store(0x041B, state.offset, static_cast<std::uint8_t>(state.offset + 1));
    store(0x0072, state.ppu_row, static_cast<std::uint8_t>((state.ppu_row & 0xF0) + 0x20));
    return CommandStep::Continue;
}

EncounterProgramStep EncounterProgramReader::advance(BootBus& bus) {
    // $88F9: delays zero and one return without fetching program bytes.
    if (state_.delay < 2) {
        state_.delay = static_cast<std::uint8_t>(state_.delay + 1);
        bus.write(0x041D, state_.delay);
        return EncounterProgramStep::Waiting;
    }
    auto slow = state_, fast = state_;
    slow.delay = fast.delay = 0;
    // Only the typed fields change inside this prefix. Other permitted
    // source bytes are read-only until commit. Floyd's two cursors compare
    // every field exactly, including self-modified scratch and row aliases.
    for (;;) {
        auto result = advance_command(fast, bus, false);
        if (result == CommandStep::Unsupported) return EncounterProgramStep::InvalidData;
        if (result != CommandStep::Continue) break;
        result = advance_command(fast, bus, false);
        if (result == CommandStep::Unsupported) return EncounterProgramStep::InvalidData;
        if (result != CommandStep::Continue) break;
        const auto slow_result = advance_command(slow, bus, false);
        if (slow_result != CommandStep::Continue) return EncounterProgramStep::InvalidData;
        if (slow == fast) return EncounterProgramStep::InvalidData;
    }
    state_.delay = 0;
    bus.write(0x041D, 0);
    for (;;) {
        const auto result = advance_command(state_, bus, true);
        if (result == CommandStep::TileQueued) return EncounterProgramStep::TileQueued;
        if (result == CommandStep::ControlCommand) return EncounterProgramStep::ControlCommand;
    }
}

void advance_bank_three_control_41(BootBus& bus) {
    EncounterManager manager; manager.import_legacy_state(bus);
    manager.advance_button_wait(bus,bus.read(0x010B));
}

void begin_bank_three_control_41(BootBus& bus) {
    EncounterManager manager; manager.import_legacy_state(bus);
    manager.begin_button_wait(bus,bus.read(0x010B));
}

void advance_bank_three_next_record_wait(BootBus& bus) {
    EncounterManager manager; manager.import_legacy_state(bus);
    manager.advance_record_wait(bus,bus.read(0x010B));
}

EncounterRecordAdvance begin_bank_three_next_record(BootBus& bus, bool has_tile_byte) {
    EncounterManager manager; manager.import_legacy_state(bus);
    return manager.begin_next_record(bus,has_tile_byte);
}

void leave_bank_three_encounter(BootBus& bus) {
    EncounterManager manager; manager.import_legacy_state(bus);
    manager.leave_current_encounter(bus);
}

} // namespace golgo13::decomp
