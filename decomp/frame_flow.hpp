#pragma once

#include "boot.hpp"

#include <cstdint>

namespace golgo13::decomp {

// Bank 5:$804F. The caller must have PRG bank 5 mapped at $8000.
// The ROM stores the fetched handler address in zero-page $00/$01 and jumps.
std::uint16_t dispatch_frame_state(BootBus& bus);

// Bank 5:$838E. Start skips the opening state sequence when $0500 is in
// $05-$24, $61, or $64. It changes the state to $25 and clears $0600.
void apply_opening_start_shortcut(BootBus& bus);

// Fixed bank helpers called by the bank-5 interrupt body.
void transfer_sprites_to_oam(BootBus& bus); // $C1E4: DMA CPU page $02
void restore_ppu_scroll(BootBus& bus);      // $C196: $FD then $FC
void upload_palette(BootBus& bus);          // $C25E: 32 colors from $0140
void clear_palette(BootBus& bus);           // $C24E: 32 writes of color $0F

// $C100-$C16F with $C170's inline-word convention. `inline_pointer` is the
// address of the two stream-pointer bytes immediately after JSR $C100.
// Packets write PPU data with an optional repeat and 32-byte increment.
void upload_ppu_command_stream(BootBus& bus, std::uint16_t inline_pointer,
                               std::uint8_t* final_cpu_x = nullptr);

} // namespace golgo13::decomp
