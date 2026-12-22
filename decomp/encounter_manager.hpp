#pragma once

#include "boot.hpp"
#include "encounter_palette.hpp"
#include "encounter_transition_buffer.hpp"
#include "encounter_drawing.hpp"
#include "encounter_object.hpp"
#include "sprite_motion.hpp"

#include <array>
#include <cstdint>

namespace golgo13::decomp {

struct InputSource;
struct RoomState;
class RoomManager;
class PhaseManager;
class AudioSequenceManager;
enum class EncounterProgramStep;
enum class EncounterRecordAdvance;

enum class BankThreeRoute : std::uint8_t {
    // Encounter is the shared script route, including dialogue: the annotated
    // station/hotel/cutscene saves have $FB=3, $0402=2 (see save-state evidence).
    None = 0, NametableTransition = 1, Encounter = 2
};

struct EncounterEntryResult {
    bool started = false;
    std::uint8_t cpu_x = 0;
};

// Entry, routing, and selected bank-three script state. PPU buffers and the
// remaining script working memory still live behind the legacy RAM bridge.
struct EncounterState {
    std::uint8_t active_object_count = 0;
    std::uint8_t encounter_id = 0; // $0400: script-list ID, also used by cutscenes
    BankThreeRoute route = BankThreeRoute::None;
    std::uint8_t return_prg_bank = 0;
    std::uint8_t prg_bank_shadow = 0;
    std::uint8_t frame_stage = 0;
    std::uint8_t ppu_transition_state = 0;
    std::uint8_t transition_event = 0xFF;
    std::uint8_t character_setup_state = 0;
    std::uint8_t encounter_pending = 0;
    std::uint8_t scene_step = 0;
    std::uint8_t scene_selector = 0;
    std::array<SpriteRecord, 8> scene_visual_sprites{}; // $02C0-$02DF
    std::uint8_t room_dispatch_output = 0;
    std::uint16_t object_address = 0;
    EncounterObjectState object;
    std::uint16_t program_list_base = 0;    // $006A/$006B
    // $006C/$006D: selected record, which can precede visual installation.
    // Cutscene.fcs selects $9634 while retaining the prior glyph style.
    std::uint16_t current_record = 0;
    std::uint16_t program_pointer = 0;      // $006E/$006F
    std::uint16_t stream_pointer_a = 0;     // $0056/$0057, shared bank-three scratch
    std::uint16_t stream_pointer_b = 0;     // $0058/$0059
    // $0070/$0071: cached installed descriptor, not necessarily the current
    // record's selector. Preserve independently across record-wait saves.
    std::uint16_t visual_block_pointer = 0;
    std::uint8_t first_scroll_shadow = 0;
    std::uint8_t stage_countdown = 0;       // $0411
    std::uint8_t queued_tile = 0;           // $0412
    std::uint8_t capture_column = 0;        // $0413
    std::uint8_t saved_scroll = 0;          // $0414
    std::uint8_t capture_half_step = 0;     // $0415
    std::uint8_t draw_count_a = 0;          // $0416: leading border steps remaining.
    std::uint8_t draw_count_b = 0;          // $0417: trailing border steps remaining.
    EncounterDrawingState drawing;
    std::uint8_t script_state = 0;          // $0418
    std::uint8_t queued_tile_value = 0;     // $0419
    std::uint8_t text_tile_offset = 0;      // $0072: offset from PPU $28CB.
    std::uint8_t program_offset = 0;        // $041B
    std::uint8_t clearing_step = 0;         // $041C
    std::uint8_t program_delay = 0;         // $041D
    std::uint8_t marker_delay = 0;          // $041E
    std::uint8_t end_of_list_accepts = 0;   // $040C
    std::uint8_t animation_timer_a = 0;     // $0408
    std::uint8_t animation_index_a = 0;     // $0409
    std::uint8_t animation_timer_b = 0;     // $040A
    std::uint8_t animation_index_b = 0;     // $040B
    // $0440-$045F holds the palette copy while script state six fades it.
    // Raw cursor bytes can reach past it; the separate spill retains only
    // actual writes. See encounter_palette.md for the two index rules.
    std::array<std::uint8_t, 32> palette_fade_colors{};
    EncounterPaletteSpill palette_fade_spill;
    std::uint8_t transition_text_delay = 0; // $041F
    // $0422: capture save cursor, strip/text offset, then restore-pattern offset.
    std::uint8_t transition_text_offset = 0;
    std::uint8_t transition_text_tile = 0;  // $0423
    std::uint8_t ppu_cursor = 0;             // $0425
    std::uint8_t ppu_cursor_high = 0;        // $0426
    std::uint8_t transition_text_ready = 0; // $0427
    std::uint8_t ppu_cursor_base = 0;        // $042D
    std::uint8_t ppu_attribute_index = 0;   // $042E: raw first restore index.
    // $8081's normal cache and $9362 restore cursor. Capture's full byte
    // cursor can reach the attribute array and spill; see encounter_transition_buffer.md.
    std::array<std::uint8_t, 64> transition_tiles{}; // $0440-$047F
    std::array<std::uint8_t, 8> transition_attributes{}; // $0480-$0487
    EncounterCaptureSpill transition_capture_spill;
    std::uint8_t restore_tile_offset = 0;   // $0428
    std::uint8_t restore_saved_index = 0;   // $0429
    std::uint8_t restore_tile_step = 0;     // $042A
    std::uint8_t restore_saved_step = 0;    // $042B
    std::uint8_t restore_run_remaining = 0; // $042C
};

class EncounterManager {
public:
    const EncounterState& state() const noexcept { return state_; }
    void restore(const EncounterState& state) noexcept { state_ = state; }
    // Typed observers of the scene initializer's shared RAM writes.
    void clear_scene_work() noexcept {
        state_.scene_step = 0;
        state_.ppu_transition_state = 0;
    }
    void mirror_ppu_transition_state(BootBus& bus) const;
    void begin_scene() noexcept {
        state_.scene_selector = 1;
        state_.character_setup_state = 0;
        state_.active_object_count = 0;
    }
    void import_legacy_state(BootBus& bus);
    void export_legacy_state(BootBus& bus) const;
    // Refresh only the shared selector after a translated or legacy PPU step.
    void synchronize_scene_selector(BootBus& bus);

    // Fixed bank $D255: phase-three marked-object proximity entry.
    bool try_start_phase_three(BootBus& bus, std::uint8_t phase);
    // Exact $D255 entry result, including preserved/wrapped scan X.
    EncounterEntryResult advance_phase_three_entry(BootBus& bus, std::uint8_t phase,
        std::uint8_t incoming_cpu_x);
    // Fixed bank $D5BD: phase-seven scripted entry. Caller establishes its
    // original condition; this method performs only the known entry routine.
    void begin_phase_seven_script(BootBus& bus);
    // Fixed bank $D4D3: select this room's phase-seven visual or route.
    void advance_phase_seven_selection(BootBus& bus, std::uint8_t active_room,
                                       std::uint8_t sound_variant,
                                       SpriteMotionManager& sprites,
                                       AudioSequenceManager& audio);
    // Fixed bank $D573: move and animate the eight stage-two visual sprites.
    void advance_phase_seven_visual(BootBus& bus, std::uint8_t frame_counter);
    // Fixed bank $D5E2: choose the post-encounter phase-seven route.
    void advance_phase_seven_return(BootBus& bus, SpriteMotionManager& sprites,
                                    AudioSequenceManager& audio);
    // Fixed bank $D607/$D6A4: timed reveal and tile animation.
    void advance_phase_seven_reveal(BootBus& bus, SpriteMotionManager& sprites);
    void advance_phase_seven_tiles(BootBus& bus, SpriteMotionManager& sprites);
    // Fixed bank $D710: select sounds and enter the final scripted encounter.
    void advance_phase_seven_final_entry(BootBus& bus, AudioSequenceManager& audio);
    // $D379: finish the current scene and optionally select its next room.
    // True only when the descriptor advances progression, not a same-act scene.
    bool finish_phase_seven(BootBus& bus, RoomManager& rooms,
                            PhaseManager& phases, SpriteMotionManager& sprites);
    // Fixed bank $DB07-$DB80: sorted room/scroll event records.
    std::uint8_t lookup_transition_event(BootBus& bus, const RoomState& room,
                                         std::uint8_t phase);
    // Fixed bank $CB4A: $DB07 has produced a non-$FF event at $0404.
    bool try_begin_nametable_transition(BootBus& bus, std::uint8_t fine_scroll);

    void set_room_dispatch_output(BootBus& bus, std::uint8_t value);
    // Phase-two character setup consumes and clears the legacy latch.
    void clear_character_setup(BootBus& bus);
    void select_bank_six(BootBus& bus);
    void select_fixed_bank(BootBus& bus);
    void map_bank_three_for_ppu(BootBus& bus);
    void restore_fixed_bank_after_ppu(BootBus& bus);
    void advance_bank_three_frame(BootBus& bus, InputSource* input = nullptr);
    // Transient admission result, not serialized RAM state. Program, text
    // and animation cycles or unsafe data reads decline without claiming
    // a complete native frame.
    bool native_frame_supported() const noexcept { return native_frame_supported_; }
    // Bank-three scene entry: typed capture, redraw and attribute rotation.
    void initialize_capture(BootBus& bus);
    void advance_tile_capture(BootBus& bus);
    void advance_attribute_transform(BootBus& bus);
    std::uint16_t ppu_state_target(BootBus& bus) const;
    void initialize_ppu_cursor(BootBus& bus, std::uint8_t fine_scroll);
    // Bank-three $8081: execute the selected known nametable handler.
    // Unknown targets return false before any RAM or PPU effects.
    bool advance_scene_ppu_transition(BootBus& bus);
    // Bank-three $92B7: feed one glyph/cursor command every five frames.
    // Exact (local offset, PPU cursor) repetition reports unsupported work.
    void advance_transition_text(BootBus& bus);
    // Bank-three $89BA: handle the encounter program-list terminator.
    void advance_end_of_list(BootBus& bus, std::uint8_t pressed_buttons);
    // Bank-three $893D -> $8D0C: initialize two encounter animation streams.
    void begin_scripted_animation(BootBus& bus);
    // Bank-three $8BB9: update the two object tile animations on even frames.
    // Zero-duration cycles report unsupported work through the status above.
    void advance_object_animation(BootBus& bus, std::uint8_t frame_counter);
    // Bank-three $8866: active script dispatch, including the two-stream
    // animation and palette completion states.
    void advance_active_script(BootBus& bus, std::uint8_t frame_counter);
    // Bank-three $8DF3: fade/clear four bytes, upload a palette half and
    // wait for the timed exit. Accepts the ROM's complete byte cursor.
    void advance_palette_completion(BootBus& bus, std::uint8_t second_counter);
    // $87BA/$87FF: pending glyph or an admitted clear-dispatch entry.
    // False means unsupported dispatch or stream. Stream failure can follow
    // writes; the enclosing interrupt transaction provides atomic admission.
    bool advance_active_ppu(BootBus& bus);
    // $8EE9-$905F: expanding strips and border columns. A false stream
    // result is handled by the enclosing atomic interrupt transaction.
    bool advance_encounter_draw(BootBus& bus);
    // $88B5/$88D4/$8A69: object setup and ordered record/visual loading.
    // Actual source failures propagate to the enclosing frame transaction.
    bool initialize_active_encounter(BootBus& bus);
    // $8CA1: typed object hide and ordered scroll/return-bank handoff.
    bool leave_current_encounter(BootBus& bus);
    bool load_current_encounter_record(BootBus& bus);
    bool load_encounter_visual(BootBus& bus);
    void advance_record_wait(BootBus& bus, std::uint8_t held_buttons);
    void begin_button_wait(BootBus& bus, std::uint8_t held_buttons);
    void advance_button_wait(BootBus& bus, std::uint8_t held_buttons);
    EncounterRecordAdvance begin_next_record(BootBus& bus, bool has_tile_byte);

private:
    bool hide_encounter_marker(BootBus& bus);
    std::uint8_t read_transition_buffer(BootBus& bus, std::uint16_t offset) const;
    void write_transition_capture(BootBus& bus, std::uint8_t offset, std::uint8_t value);
    void advance_active_script_data(BootBus& data_bus, BootBus& hardware_bus,
                                    std::uint8_t frame_counter);
    EncounterProgramStep advance_program_bytes(BootBus& bus);
    void start_phase_seven_encounter(BootBus& bus);
    void queue_scene_sound_transition(BootBus& bus, SpriteMotionManager& sprites,
                                      AudioSequenceManager& audio);
    void advance_wait_marker(BootBus& bus);
    void advance_restart_prompt(BootBus& bus, std::uint8_t pressed_buttons);
    void advance_timed_completion(BootBus& bus, std::uint8_t held_buttons);
    void advance_paired_streams(BootBus& bus);
    EncounterState state_{};
    bool native_frame_supported_ = true;
};

} // namespace golgo13::decomp
