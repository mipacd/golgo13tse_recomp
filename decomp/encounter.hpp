#pragma once

#include "boot.hpp"

#include <cstdint>

namespace golgo13::decomp {

// Bank three, $95C4-$9625: 49 pointers selected by encounter ID $0400.
// The bank-three PRG page must occupy $8000-$BFFF when these are called.
std::uint16_t encounter_program_list_address(BootBus& bus, std::uint8_t encounter_id);

struct EncounterProgramRecord {
    std::uint16_t program_address; // $88D4 reads this into $6E/$6F.
    // Record bytes 2/3 are a tile byte and an OAM attribute byte, packed
    // here for inspection; they are not a ROM pointer. $8A69 installs eight
    // glyphs with tile += 2 (byte wrap), preserving the attribute byte.
    std::uint16_t packed_glyph_style;
    std::uint8_t parameter;        // $9A2A + uint8_t(12 * parameter).
};

// Read a five-byte record at the current cursor and advance it. Return false
// at the $FFFF terminator, leaving the cursor at that terminator.
bool read_encounter_program_record(BootBus& bus, std::uint16_t& cursor,
                                   EncounterProgramRecord& record);

// $88B5, reached on the first active bank-three encounter frame. The caller
// has already selected PRG bank three and initialized the object pointer $5C.
// Compatibility adapters below delegate to EncounterManager. Native scene
// flow uses its retained typed object directly; see encounter_object.md.
void initialize_bank_three_active_encounter(BootBus& bus);
// $88D4: load the record selected by $6C/$6D after a clearing transition.
void load_bank_three_current_record(BootBus& bus);

enum class EncounterProgramStep {
    Waiting,
    TileQueued,
    ControlCommand, // Command byte is preserved in scratch $00.
    InvalidData,
};

// The mutable state of $88F9-$8960. Program fetches may alias any of these
// fields, so admission must evolve them together rather than scan ROM bytes.
struct EncounterProgramState {
    std::uint16_t program_address = 0;
    std::uint8_t offset = 0;
    std::uint8_t delay = 0;
    std::uint8_t queued_tile_value = 0;
    std::uint8_t queued_tile_request = 0;
    std::uint8_t command_scratch = 0;
    std::uint8_t ppu_row = 0;
    bool operator==(const EncounterProgramState& other) const noexcept;
};

// Finite tile/row prefixes execute without an arbitrary command budget.
// Exact repeated state or an unsafe source declines before any writes.
class EncounterProgramReader {
public:
    const EncounterProgramState& state() const noexcept { return state_; }
    void restore(const EncounterProgramState& state) noexcept { state_ = state; }
    void import_legacy_state(BootBus& bus);
    EncounterProgramStep advance(BootBus& bus);
private:
    enum class CommandStep { Continue, TileQueued, ControlCommand, Unsupported };
    static CommandStep advance_command(EncounterProgramState& state,
                                        BootBus& source, bool commit);
    EncounterProgramState state_{};
};

// $88F9-$8960: consume the common tile and row-move program bytes at
// pointer $6E/$6F. Other control commands remain with the caller.
EncounterProgramStep advance_bank_three_program_bytes(BootBus& bus);

// $8961-$8984 and $8B77-$8BB8: command $41 enters a wait state. Each
// subsequent call either advances its object blink or accepts button bit 0.
void begin_bank_three_control_41(BootBus& bus);
void advance_bank_three_control_41(BootBus& bus);

// $8CA1-$8CCC: clear the current object and restore the previous PRG-bank
// route after an encounter exit input.
void leave_bank_three_encounter(BootBus& bus);

enum class EncounterRecordAdvance {
    Waiting,
    Ready,
    EndOfList,
};

// $8985-$89B9: controls $42/$43 advance to the next five-byte record.
// $42 also consumes one following program byte into object slots 1 and 5.
EncounterRecordAdvance begin_bank_three_next_record(BootBus& bus, bool has_tile_byte);
// $8A21-$8A39: wait for held button bit 0, then load the selected record.
void advance_bank_three_next_record_wait(BootBus& bus);

} // namespace golgo13::decomp
