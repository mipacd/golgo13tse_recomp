#pragma once

#include "scene_controller.hpp"

#include <cstdint>

namespace golgo13::decomp {

// Compatibility entry points for the existing RAM-based semantic tests.
// New callers can keep a SceneController alive across frames instead of
// reconstructing its state from BootBus for each operation.

// Fixed bank $C23C. The gameplay interrupt calls this before inspecting its
// phase at zero-page $14. These are wrapping eight-bit counters.
void advance_gameplay_clock(BootBus& bus);

// Fixed bank $CBA3-$CC9A. Initialize the selected gameplay scene from the
// room index at $29. The caller must already have its PRG data bank mapped at
// $8000, as the ROM's phase-zero path does.
void initialize_gameplay_scene(BootBus& bus);

// Legacy source compatibility only. No native routine invokes address calls.
// SceneController's native interrupt overload needs no callback object;
// unsupported nested work propagates through explicit results.
struct GameplayCall {
    virtual ~GameplayCall() = default;
    virtual void call(BootBus& bus, std::uint16_t cpu_address) = 0;
};

// Fixed bank $CA1F-$CA59. Typed selector, setup-menu and room-load routes.
// This ends before the shared interrupt tail at $CB8E.
PhaseZeroResult advance_gameplay_phase_zero(BootBus& bus, GameplayCall& calls);

// Fixed bank $D0FB-$D139, reached from phase $01 of the interrupt body.
// Composes native $CCE9 palette work between DMA and scroll restoration.
// This diagnostic adapter does not provide whole-interrupt admission.
void advance_gameplay_phase_one(BootBus& bus, GameplayCall& calls);

// Fixed bank $D7B2-$D882, called during gameplay phase $02. The typed
// overload uses the scene's room state; the bus-only entry imports legacy
// room RAM for callers that do not keep a SceneController alive.
// Captured $0405 can remain nonzero outside phase two (flying, underwater,
// aerial pan/zoom and a cutscene). It identifies retained effect work, not
// the current visible mode or proof that this routine is presently running.
// The annotated corpus contains no phase-two snapshot; see fceux_scene_events.md.
// Compatibility adapters apply CompleteScene immediately; Unsupported may
// leave low-level scratch stores. Complete checked scene entries are atomic.
SceneEffectResult update_phase_two_scene_event(BootBus& bus, GameplayCall& calls,
                                  const RoomState& room);
SceneEffectResult update_phase_two_scene_event(BootBus& bus, GameplayCall& calls);

// Fixed bank $D8CB-$DA07. Advance the selected scene effect after the
// phase-2 event lookup.
SceneEffectResult advance_phase_two_scene_effect(BootBus& bus, GameplayCall& calls);

// $C4EB-$C553: choose two 16-color blocks from PRG bank two using room $17.
void load_room_palette(BootBus& bus);

// $D13A-$D1B6: restore the room palette and sprites, select the next phase,
// and queue its sound. $F4B8 and its room-code-four $D3D3 template copier
// are translated into SpriteMotionManager.
void complete_phase_two_scene(BootBus& bus, GameplayCall& calls);

// $D255-$D326: in phase three, scan active 16-byte object records for the
// first encounter marker ($0317 + 16*i >= $80). If Golgo is close enough,
// prepare OAM and switch the PRG bank shadow to bank three. Returns true only
// when the encounter begins; the caller later performs the actual bank write.
bool try_start_phase_three_encounter(BootBus& bus);

// Fixed-bank phase 3-7 dispatch and shared tail. A rejected bank-six body
// returns Unsupported after the phase prefix, without an address callback.
// Use SceneController's checked complete entries for atomic rejection.
RoomPhaseResult advance_gameplay_room_phase(BootBus& bus, GameplayCall& calls);
void advance_gameplay_shared_tail(BootBus& bus, GameplayCall& calls);

// $D5BD: scripted phase-seven entry into the bank-three encounter engine.
void begin_phase_seven_encounter(BootBus& bus);

// $DA0A-$DA44, including the PPU fill at $DA77. Prepare the PPU, copy the
// eight-byte RAM drawing stub, and map PRG bank three for effect pointers.
void prepare_scene_effect_drawing(BootBus& bus);

// The temporary $0005 stub is JSR $C100, a two-byte inline effect stream
// pointer at $0008/$0009, then RTS. Its operand is filled after copying.
// Returns parser failure; this low-level operation may leave a prefix.
bool execute_scene_effect_drawing(BootBus& bus);

// $DA4B-$DA76: initialize the effect's palette colors and OAM template.
void initialize_scene_effect_sprites(BootBus& bus);

} // namespace golgo13::decomp
