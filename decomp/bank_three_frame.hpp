#pragma once

#include "gameplay.hpp"

namespace golgo13::decomp {

// $91B1-$91FE: prepare the 64-tile capture/draw buffers and derive their
// offsets from the first PPU scroll shadow $FD. Advances $0410 from stage
// zero to one after setting a 16-tick countdown at $0411.
void initialize_bank_three_capture(BootBus& bus);

// $91FF-$92B6: alternating capture and redraw steps. The first call reads
// two 32-tile PPU rows into $0060-$009F, rotated by $0413. Later calls draw
// that buffer to the destination nametable and advance the $0411 countdown.
void advance_bank_three_tile_capture(BootBus& bus);

// $9094-$91B0: rotate an 8x8 tile/attribute buffer in RAM, optionally
// repack attribute quadrant bits, then upload 64 bytes to $2BC0 on the next
// call. Restores scroll and advances $0410 to stage three.
void advance_bank_three_tile_transform(BootBus& bus);
// Compatibility adapter for EncounterManager::advance_encounter_draw.
void advance_bank_three_encounter_draw(BootBus& bus);
// Compatibility adapter for EncounterManager::advance_active_ppu ($87BA).
// Use the complete SceneController transaction for atomic admission.
void advance_bank_three_active_ppu(BootBus& bus);

// Diagnostic compatibility adapter for the native $8010 body. Chooses the
// PPU transition or encounter stage and conditional audio tail. No atomic
// admission is provided here, and CPU register saves are not modeled.
// Production callers use SceneController::advance_bank_three_frame, which
// returns an explicit result without an original-frame address callback.
void advance_bank_three_frame(BootBus& bus, GameplayCall& calls);

} // namespace golgo13::decomp
