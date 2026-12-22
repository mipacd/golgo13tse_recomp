#pragma once

#include "room_dispatch.hpp"
#include "room_record.hpp"
#include "room_parameters.hpp"

#include <cstdint>
#include <optional>

namespace golgo13::decomp {

struct BootBus;
struct SpriteRecord;
class RoomPaletteManager;
class SpriteMotionManager;

// Decoded room and scroll state. ROM addresses are confined to the bridge in
// room_manager.cpp; callers work with these named fields.
struct RoomState {
    std::uint8_t transition_active = 0; // $0028
    // $0029: route target. All maze saves retain $86 here with active $0B;
    // bank-five assassination saves retain $90 with active $09. Phase six
    // reuses this RAM byte as CinematicState::sequence_frame; interpret the
    // retained value with its route before treating it as a room target.
    std::uint8_t pending_room = 0;
    // $0017: banked modes may use indices outside the 79 bank-zero records.
    // Maze saves retain $0B while grid coordinates change in $0518/$0519.
    std::uint8_t active_room = 0;
    // $0016: four-way phase-two event-list selector, not the visible mode.
    // All 22 annotated saves retain zero, including pan/zoom rooms $50/$51/$67;
    // do not recompute this field from active_room while importing a capture.
    // See fceux_scene_events.md for retained keys versus ROM candidates.
    std::uint8_t event_class = 0;
    std::uint8_t packed_initial_scroll = 0;
    std::uint8_t spawn_coordinate = 0; // $002B for $F4B8 player setup
    std::uint8_t input_gate_mask = 0;   // $003E
    std::uint8_t sampled_ppu_tile = 0;  // $003F
    std::uint16_t sample_ppu_address = 0; // $0040/$0041
    std::uint8_t coarse_scroll = 0; // $0018: room scroll, not a PPU address.
    // $0019: full-byte room scroll, not PPU fine-X. Pause/title captures
    // differ from the horizontal PPU write input $FD; see fceux_scroll_state.md.
    std::uint8_t fine_scroll = 0;
    std::uint8_t vertical_scroll = 0; // $001A, used by the $C4C8 tile address.
    std::uint8_t transition_latch = 0; // $001B
    std::uint8_t palette_hold = 0;     // $0035
    // $002C/$002D: context-dependent descriptor pointer. Maze/assassination
    // captures retain an enclosing bank-zero record while CHR shadows differ;
    // pan/zoom replaces it with a bank-two descriptor. See
    // fceux_room_record_provenance.md before using it to identify a scene.
    std::uint16_t record_address = 0;
    // A decoded ROM record can be staged with the scene and saved before
    // hardware initialization. Imported legacy RAM has no such record.
    RoomRecord prepared_record{};
    RoomParameterBlock parameters{};
    bool has_prepared_record = false;
    // Record byte 2, high nibble; retained metadata, not a visible-mode enum.
    // Maze room $0B retains code 2, like underwater, while bank four runs it.
    RoomDispatchCode dispatch_code = RoomDispatchCode::Code0;
    std::uint8_t palette_option_high = 0; // Record byte 3 high nibble; $0111.
    std::uint8_t palette_option_low = 0;  // Record byte 3 low nibble; $0112.
    // Game-side MMC1 shadows at $00F9/$00FA. FCEUX's aerial pan/zoom save
    // has $FA=$03 while the saved CHR-bank-1 hardware register is $05;
    // a complete save/renderer must also preserve actual mapper state.
    std::uint8_t chr_bank_zero = 0;
    std::uint8_t chr_bank_one = 0;
};

class RoomManager {
public:
    const RoomState& state() const noexcept { return state_; }
    void restore(const RoomState& state) noexcept { state_ = state; }
    void import_legacy_state(BootBus& bus);
    void export_legacy_state(BootBus& bus) const;
    // Legacy callers can refresh only the three phase-two event keys.
    void synchronize_scene_event_position(BootBus& bus);
    void synchronize_transition_scroll(BootBus& bus);
    // Reconcile fields a nested palette routine may have changed in RAM.
    void synchronize_palette_scroll(BootBus& bus);
    void synchronize_fine_scroll(BootBus& bus);

    // Decode the pending room and packed scroll into gameplay state.
    void prepare_initial_state() noexcept;
    // Adopt decoded bank-zero room data without accessing RAM or hardware.
    // The record remains available to the later hardware commit and snapshot.
    void select_room_record(const RoomRecord& record) noexcept;
    // Select the one-shot room/scroll pair consumed by scene initialization.
    // This is the public alternative to writing $0029/$002A directly.
    void select_pending_scene(std::uint8_t room,
                              std::uint8_t packed_scroll) noexcept;
    void select_pending_scene(BootBus& bus, std::uint8_t room,
                              std::uint8_t packed_scroll);
    void select_pending_room(BootBus& bus, std::uint8_t room);
    void mark_transition_pending(BootBus& bus);
    void set_spawn_coordinate(BootBus& bus, std::uint8_t coordinate);
    void activate_pending_room() noexcept;
    void activate_pending_room(BootBus& bus);
    void set_active_room(BootBus& bus, std::uint8_t room);
    void clear_palette_hold(BootBus& bus);
    void clear_transition_latch(BootBus& bus);
    void activate_special_room() noexcept;
    void activate_special_room(BootBus& bus);
    void finish_scene_transition() noexcept;
    void finish_scene_transition(BootBus& bus);
    bool schedule_phase_seven_followup(std::uint8_t selector) noexcept;
    void initialize(BootBus& bus);
    // Apply the already prepared room state to the legacy RAM/PPU/mapper.
    // The caller must have selected PRG bank zero for the room record.
    void apply_initial_state(BootBus& bus);
    // $CC6F-$CC8B. The input record has already been decoded. All thirty-two
    // buffer bytes remain snapshot-owned, including the uncopied tail.
    void load_parameters(BootBus& bus, const RoomRecord& record);
    // Address-only admission for phase-zero's actual bank-zero descriptor.
    // No parameter data or production peripheral is sampled here.
    static bool supports_initial_parameters(BootBus& bus, std::uint8_t room);
    void select_chr_bank_zero(BootBus& bus, std::uint8_t bank);
    // Snapshot the logical mapper inputs without applying hardware writes.
    void synchronize_chr_shadows(BootBus& bus);
    std::uint8_t advance_transition_scroll() noexcept;
    void advance_transition_scroll(BootBus& bus);
    void mirror_transition_scroll_offset(BootBus& bus) const;
    void align_transition_scroll() noexcept;
    void align_transition_scroll(BootBus& bus);
    void synchronize_palette_hold(BootBus& bus);
    void load_palette(BootBus& bus) const;
    RoomDispatchCode read_dispatch_code(BootBus& bus);
    // Use the staged record when available; imported legacy scenes resolve
    // the code from ROM at their original completion boundary.
    RoomDispatchCode dispatch_code_for_completion(BootBus& bus);
    // $F29D after controller polling (its retained Y is zero). Fully
    // aligned underwater single-axis probes preserve that register value.
    void update_input_gate(BootBus& bus, std::uint8_t room_code,
                           const SpriteRecord& player, std::uint8_t held_buttons);
    // Sample the room tile through the NES PPU's buffered read path and keep
    // the decoded result in RoomState. Returns false when no sample is due.
    bool sample_input_gate_tile(BootBus& bus);
    void scan_transition_event(BootBus& bus, std::uint8_t phase,
                               std::uint8_t room_code, const SpriteRecord& player,
                               std::uint8_t held_buttons,std::optional<std::int32_t> world_x=std::nullopt);
    void advance_directional_scroll(BootBus& bus, RoomPaletteManager& palette,
                                    SpriteMotionManager& sprites,
                                    std::uint8_t held_buttons,bool auto_scroll=false);

private:
    RoomState state_{};
};

} // namespace golgo13::decomp
