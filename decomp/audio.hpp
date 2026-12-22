#pragma once

#include "boot.hpp"

#include <cstdint>

namespace golgo13::decomp {

// Fixed bank:$C22C. Append one command for the bank-5 sound driver at $A000.
// The original saves X in $0118 while it indexes the queue, then restores it.
void queue_sound_command(BootBus& bus, std::uint8_t command, std::uint8_t cpu_x);

// PRG 4 KiB bank $16:$A3C7. Copy four shadowed channel register groups to
// the NES APU. The driver uses bit 5 in each shadow control byte as a pending
// update marker and clears it before writing $4000/$4004/$4008/$400C.
void flush_apu_channel_registers(BootBus& bus);

// $A140-$A169: a nonnegative stream byte selects one of sixteen base timer
// words with its low nibble. Its high nibble shifts that word right. The
// driver sets bit 3 in the high byte before putting it in voice state.
struct NoteTimer {
    std::uint8_t low;
    std::uint8_t high;
};
NoteTimer decode_note_timer(BootBus& bus, std::uint8_t note);

// $A1A3-$A1BD: the high three bits of a control byte select a handler.
// Two pairs of groups share code, so the 8-entry table has six behaviors.
enum class StreamControl : std::uint8_t {
    Duration,
    Envelope,
    DirectTimer,
    Pitch,
    Attenuation,
    Flow,
};
StreamControl classify_stream_control(std::uint8_t command);

// $A1BE and $A1CE: the first two control groups update one 24-byte voice
// state block at $0700 + 24*voice. Selecting an envelope immediately loads
// its first pair, as the original $A1CE handler does.
void load_voice_duration(BootBus& bus, std::uint8_t voice, std::uint8_t command);
void load_voice_envelope_pointer(BootBus& bus, std::uint8_t voice, std::uint8_t command);

// $A357-$A3C6: tick the selected voice's envelope. A nonzero countdown is
// decremented; otherwise the next (control, countdown) pair is loaded. Voices
// 4-7 take priority over voices 0-3 on their corresponding APU channels.
void advance_voice_envelope(BootBus& bus, std::uint8_t voice);

} // namespace golgo13::decomp
