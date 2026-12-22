#pragma once

#include "room_dispatch.hpp"

#include <cstdint>

namespace golgo13::decomp {

struct BootBus;

// Values are the ROM's $14 bytes, not names for visible game modes. Annotated
// FCEUX saves show ground/flying/underwater at $03/$04/$05 with bank shadow
// $00, pan/zoom at $13 with bank $02, and maze at $20 with bank $04. The
// $13/$20 bytes are banked routes, not room-record dispatch nibbles. All 22
// supplied saves have PC in the fixed-bank $C078-$C07E idle loop, so the
// saved PC alone cannot select a visible mode either.
// Phase $04 also remains in the bank-five assassination captures. Select
// the interrupt route before interpreting this enum as a gameplay body.
enum class GameplayPhase : std::uint8_t {
    Setup = 0, ScrollTransition = 1, SceneEffects = 2,
    RoomCode0 = 3, RoomCode1 = 4, RoomCode2 = 5,
    RoomCode3 = 6, RoomCode4 = 7, Special = 0x0C,
    SpecialRoomHandoff = 0x10, // bank-two entry; captured pan/zoom uses $13
    BankFourHandoff = 0x20 // captured maze state uses this phase byte
};

// $0106 is the setup substate. Values above Ready are treated as ready by
// the original phase-zero gate, so preserve unknown bytes on import.
enum class SetupStage : std::uint8_t {
    OpeningChoice = 0, Menu = 1, ApplyChoice = 2, Ready = 3
};

// The ROM sends any nonzero selector other than two to the menu path.
enum class SetupRoute : std::uint8_t { OpeningChoice, Menu, ApplyChoice };

// The fixed-bank dispatcher compares phases 0-6, handles $0C separately,
// and sends every remaining value through the phase-seven room path. This
// classification applies only when that dispatcher actually runs; banked
// frames can retain another value in $14 while executing different code.
enum class PhaseRoute : std::uint8_t {
    Setup, ScrollTransition, SceneEffects, RoomAction,
    SpecialTransition, RoomCodeFourFallback
};

// Which room body the fixed dispatcher enters. Unknown phase bytes above six
// use the same body as room code four; setup/effect/special phases have none.
enum class RoomPhaseKind : std::uint8_t {
    None, Code0, Code1, Code2, Code3, Code4Fallback
};

struct PhaseState {
    GameplayPhase phase = GameplayPhase::Setup;
    SetupStage setup_selector = SetupStage::OpeningChoice;
    std::uint8_t transition_countdown = 0;
    std::uint8_t setup_choice = 0; // $0107, room selected by the setup screen
    std::uint8_t sound_variant = 0; // $0100, selected by the $FE8C pair table
};

// Pure phase rules. No bus, renderer, input library, or platform dependency.
class PhaseManager {
public:
    const PhaseState& state() const noexcept { return state_; }
    void restore(const PhaseState& state) noexcept { state_ = state; }
    bool setup_ready() const noexcept;
    bool setup_menu_active() const noexcept;
    SetupRoute setup_route() const noexcept;
    PhaseRoute route() const noexcept;
    RoomPhaseKind room_phase_kind() const noexcept;
    bool permits_overlay_transition() const noexcept;
    bool uses_room_palette() const noexcept;
    bool uses_room_action_state() const noexcept;
    bool uses_cinematic_state() const noexcept;
    // $CAE6 receives phase seven and every other non-$0C value above six.
    bool uses_room_code_four_fallback() const noexcept;
    // The only phase RAM compatibility boundary. Gameplay rules use state_.
    void import_legacy_state(BootBus& bus);
    void export_legacy_state(BootBus& bus) const;
    // Mirror one changed field at its original write point. Keeping these
    // narrow avoids extra bus writes while scene rules use typed state.
    void mirror_phase(BootBus& bus) const;
    void mirror_setup_selector(BootBus& bus) const;
    void mirror_transition_countdown(BootBus& bus) const;
    void mirror_setup_choice(BootBus& bus) const;
    void mirror_sound_variant(BootBus& bus) const;
    // Refresh only the phase after a legacy callback that may redirect flow.
    void synchronize_phase(BootBus& bus);
    void synchronize_sound_variant(BootBus& bus);
    // Reconcile fields a nested legacy phase-one routine can change.
    void synchronize_scroll_transition(BootBus& bus);
    // Explicit phase edges used by scene flow. The bus overloads mirror only
    // $0014, at the point where the original routine wrote it.
    void enter_setup() noexcept;
    void enter_setup(BootBus& bus);
    void enter_special_room_handoff() noexcept;
    void enter_special_room_handoff(BootBus& bus);
    void enter_bank_four_handoff() noexcept;
    void enter_bank_four_handoff(BootBus& bus);
    // Retained for imported/unknown ROM phase bytes and exhaustive route tests.
    void set_phase(GameplayPhase phase) noexcept { state_.phase = phase; }
    void select_setup(SetupStage selector) noexcept;
    void select_setup(BootBus& bus, SetupStage selector);
    // $FE38: the opening choice resets the selected room. Its hidden input
    // combination opens the menu; otherwise setup is ready for scene start.
    void resolve_opening_choice(bool open_menu) noexcept;
    // The setup menu confirmation and room choice advance only this substate.
    void advance_setup() noexcept;
    void advance_setup(BootBus& bus);
    void select_setup_choice(std::uint8_t choice) noexcept;
    void select_setup_choice(BootBus& bus, std::uint8_t choice);
    void select_sound_variant(std::uint8_t variant) noexcept;
    void select_sound_variant(BootBus& bus, std::uint8_t variant);
    void advance_sound_variant() noexcept;
    void prepare_scene(std::uint8_t countdown = 0x10) noexcept;
    void prepare_scene(BootBus& bus, std::uint8_t countdown = 0x10);
    void start_scroll_transition(std::uint8_t countdown = 0x10) noexcept;
    // A prepared scene already owns its countdown. Enter phase one without
    // replacing it, after the room loader has finished its RAM writes.
    void enter_prepared_scroll_transition() noexcept;
    void enter_prepared_scroll_transition(BootBus& bus);
    // Returns true on the call that enters phase 2, one call after zero.
    bool advance_scroll_transition() noexcept;
    void enter_room_code(RoomDispatchCode room_code) noexcept;
    void enter_room_code(BootBus& bus, RoomDispatchCode room_code);

private:
    PhaseState state_{};
};

} // namespace golgo13::decomp
