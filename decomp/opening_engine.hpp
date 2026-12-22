#pragma once

#include "boot.hpp"
#include "scene_input.hpp"
#include "opening_palette_dispatch.hpp"
#include "scene_program.hpp"

#include <array>
#include <cstdint>
#include <optional>

namespace golgo13::decomp {

enum class OpeningFrameHandler : std::uint16_t;
enum class OpeningFrameResult : std::uint8_t { Complete, UnsupportedFrame, UnsupportedPalette, UnsupportedStream };

struct InputSource;
class AudioSequenceManager;
class GameplayVitalsManager;

// Legacy source compatibility only; frame/program/audio results replace calls.
struct OpeningCall {
    virtual ~OpeningCall() = default;
    virtual void call(BootBus& bus, std::uint16_t cpu_address) = 0;
};

struct RetryRoom {
    std::uint16_t list_cpu_address = 0; // Preserve the CPU pointer, including mirror bits.
    std::uint8_t pending_room = 0;
    std::uint8_t packed_scroll = 0;
    std::uint8_t sound_variant = 0;
    std::uint8_t spawn_coordinate = 0;
    bool found = false;
};

struct OpeningMotionState {
    std::uint16_t horizontal_position = 0; // $0539 high, $053A low
    std::uint8_t horizontal_step = 0;       // $053B
    std::uint16_t vertical_position = 0;   // $053C high, $053D low
    std::uint8_t vertical_step = 0;         // $053E
};

// Borrowed $0005 work in the accidental $8589 transition entry. This byte
// has other meanings in PPU/audio routines, so acquire it at use rather
// than making a second persistent owner in OpeningState.
struct OpeningTransitionScratch {
    std::uint8_t value = 0;
    static OpeningTransitionScratch read(BootBus& bus);
    void rotate_left(bool carry_in) noexcept {
        value = static_cast<std::uint8_t>((value << 1) | (carry_in ? 1 : 0));
    }
    void write(BootBus& bus) const;
};

struct OpeningState {
    // $0500 is a bank-local dispatch index: bank five uses the $8061 table
    // (assassination help $2F, assassination view $39 in annotated saves),
    // while bank four reuses it for maze states $08/$10.
    std::uint8_t frame_index = 0;
    // $0501: bank-four room selector ($00-$11 index the $91CB maze
    // descriptors; the annotated $86 saves retain $0E). Bank five reuses
    // this byte as an OAM X origin, so it is not an active-room index.
    std::uint8_t bank_four_scene = 0;
    std::uint8_t bank_four_stage = 0;    // $0502: bank-four handoff stage ($00 in maze saves); bank-five OAM Y origin
    std::uint8_t cutscene_random_tick = 0; // $0503, nonzero entropy tick in $9438
    std::uint8_t scene_handoff_marker = 0; // $0507, state $3C handoff latch
    std::uint8_t cutscene_script_tick = 0; // $0505, $986D sprite-list timer
    std::uint8_t script_palette_tick = 0; // $0504, $976B palette animation
    std::uint8_t cutscene_pose = 0;       // $0510, $9681 sprite/palette cursor
    std::uint8_t cutscene_template_limit = 0; // $0511, $997B ROM template end
    std::uint8_t tableau_step = 0;        // $0512, later tableau substate
    std::uint8_t countdown = 0;          // $0526
    std::uint8_t work_low = 0;           // $0528
    std::uint8_t work_high = 0;          // $0529
    std::uint8_t work_flag = 0;          // $052A
    std::uint8_t scene_animation_frame = 0; // $052B, 89-tick $887E sprite cycle
    std::uint8_t transition_wait = 0;    // $052C
    std::uint8_t transition_kind = 0;    // $052D
    std::uint8_t scene_formation_stage = 0; // $052E, $8CC4 record index
    std::uint8_t scene_formation_delay = 0; // $052F, eight-tick stage timer
    std::uint8_t sprite_frame = 0;       // $053F, fourteen-step OAM frame cursor
    std::uint8_t ppu_stream_frame = 0;   // $0540, twelve-step PPU stream cursor
    std::uint8_t setup_variant = 0;      // $050F
    std::uint8_t mode = 0;               // $0600 (meaning still unclassified)
    std::uint8_t opening_section = 0;    // $012A
    std::uint8_t random_index = 0;       // $0108, shared fixed-bank RNG cursor
    std::uint8_t handoff_flag = 0;       // $013E
    std::uint8_t death_room = 0;        // $013F, room saved by $E883
    std::uint8_t setup_selector = 0;     // $0106
    std::uint8_t gameplay_phase = 0;     // $0014 during title handoff
    std::uint8_t prg_bank_shadow = 0;    // $00FB
    std::uint8_t mapper_control_shadow = 0; // $00F8 during opening
    std::uint8_t chr_bank_zero_shadow = 0;  // $00F9 during opening
    std::uint8_t chr_bank_one_shadow = 0;   // $00FA during opening
    std::uint8_t handoff_timer = 0;      // $0038
    std::uint8_t handoff_palette_hold = 0; // $0035, cleared by state $3C
    std::uint8_t scene_origin_x = 0;     // $0531, bank-five scene formation
    std::uint8_t scene_origin_y = 0;     // $0532, bank-five scene formation
    std::uint8_t scene_animation_tick = 0; // $0533, advances by $10
    std::uint8_t scene_scroll_previous = 0; // $0534
    std::uint8_t scene_scroll_current = 0; // $0535
    std::array<std::uint8_t, 2> scene_palette_cursor{}; // $0536/$0537
    OpeningMotionState scene_motion{}; // $0539-$053E, $874E trajectory
    std::uint16_t scene_timer = 0;     // $0541/$0542, unusual low-byte-first countdown
    std::uint8_t scene_stream_offset = 0; // $0543, bank-one $8600 stream cursor
    std::uint8_t scene_stream_page = 0; // $0544, page added to stream pointer high byte
    std::uint8_t scene_stream_selector = 0; // $0545, stream table selector
    std::uint8_t scene_upload_pending = 0; // $0546, next 32-byte PPU upload
    std::uint8_t scene_scroll_delay = 0; // $0547, bank-one scroll step timer
    std::uint16_t scene_upload_address = 0; // $0109/$010A, next PPU tile row
    // $0548-$0567 in the bank-five opening path. Bank-four maze code reuses
    // $054A/$054B as a PPU read address and $054C as its transfer control.
    std::array<std::uint8_t, 32> scene_upload_tiles{};
    std::uint8_t pending_scene[4]{};    // $0028-$002B
    std::array<std::uint8_t, 32> transition_palette{}; // $0140-$015F, kinds $04/$07
    std::array<std::uint8_t, 256> opening_oam{}; // $0200-$02FF during bank-five title
    std::array<std::uint8_t, 8> ppu_upload_stub{}; // $051E-$0525 copied by $8FCA
    std::array<std::uint8_t, 11> scene_scroll_stub{}; // $0513-$051D from $8F46
    std::array<std::uint8_t, 26> banked_ppu_stub{}; // $05B8-$05D1 copied by $8F51
    std::array<std::uint8_t, 75> scene_ram_program{}; // $0568-$05B2 from $8EEF
};

class OpeningEngineManager {
public:
    const OpeningState& state() const noexcept { return state_; }
    OpeningState snapshot() const noexcept { return state_; }
    void restore(const OpeningState& state) noexcept { state_ = state; }
    void import_legacy_state(BootBus& bus);
    // The RAM gameplay program can change these two gate bytes without
    // changing the rest of the opening state. Read only its dispatch gate.
    void synchronize_gameplay_gate(BootBus& bus);
    bool gameplay_ram_program_active() const noexcept { return state_.mode == 0x60; }
    bool gameplay_handoff_pending() const noexcept { return state_.handoff_flag != 0; }
    // Fixed-bank $E664 retry routing, including adjacent pointer words and
    // RAM-backed lists. Plans preserve source/destination aliases without
    // writing production memory. Unsafe sources and exact Y cycles decline.
    std::optional<RetryRoom> retry_room(BootBus& bus,
        std::uint8_t sound_variant, std::uint8_t death_room) const;
    void clear_gameplay_handoff(BootBus& bus);
    void select_retry_bank(BootBus& bus, std::uint8_t bank);
    // Change only the game-side PRG selector; the mapper commit is separate.
    void select_prg_bank_shadow(BootBus& bus, std::uint8_t bank);
    void prepare_retry_banked_scene(BootBus& bus, std::uint8_t death_room);
    void export_legacy_state(BootBus& bus) const;
    // Fixed bank $DC0A/$DC23: route a pending room into bank four or five.
    void enter_banked_room(BootBus& bus, std::uint8_t pending_room,
                           std::uint8_t packed_scroll);
    // $E8A5-$E8BD: select bank five and its death-opening state after the
    // final palette fade tick; the mapper serial write occurs in the tail.
    void begin_death_handoff(BootBus& bus, std::uint8_t active_room,
                             AudioSequenceManager& audio);
    // Shared $E8A5/$8446 writes: select the bank-five shadow, frame three,
    // and retry-room key. Physical PRG mapping occurs in the caller's tail.
    void select_death_opening(BootBus& bus, std::uint8_t retry_room);
    // Bank-two $8916 inserts fade reset before the retry-room store.
    void select_pan_zoom_death_opening(BootBus& bus, std::uint8_t retry_room,
                                       GameplayVitalsManager& vitals);

    // $804F: resolve the 108-word bank-five table; preserve $00/$01 scratch.
    std::uint16_t handler_address(BootBus& bus) const;
    // Check the mapped handler word before selecting its native state path.
    bool supports_frame_dispatch(BootBus& bus) const;
    // $838E: first Start edge skips opening states $05-$24, $61, or $64.
    bool apply_start_shortcut(BootBus& bus, std::uint8_t pressed_buttons);
    // Select actual native frame/palette targets before any frame effects.
    // UnsupportedFrame/UnsupportedPalette leave all frame state unchanged.
    // UnsupportedStream stops at the failed upload and retains its prefix;
    // checked complete interrupt entries provide atomic admission.
    OpeningFrameResult advance_state(BootBus& bus, AudioSequenceManager& audio);
    // Source-compatible adapter: this parameter cannot trigger an address
    // fallback. New callers use the typed two-argument entry above.
    OpeningFrameResult advance_state(BootBus& bus, OpeningCall&, AudioSequenceManager& audio) {
        return advance_state(bus,audio);
    }
    // Bank-five $9082: opening work countdown and mapped audio tick.
    bool advance_audio_tail(BootBus& bus, AudioSequenceManager& audio);
    bool advance_audio_tail(BootBus& bus, AudioSequenceManager& audio, OpeningCall&) {
        return advance_audio_tail(bus,audio);
    }
    // Bank-five $8467: sprite-zero hit plus the fixed title delay, then CHR1
    // when the title is still mapped and both render-enable bits are set.
    void advance_title_sprite_split(BootBus& bus);
    // $8AE1: validate the selected palette target and return its outgoing
    // CPU X. Unknown targets leave the bus and manager unchanged. This is
    // a palette prefix, not the enclosing interrupt's atomic admission.
    std::optional<std::uint8_t> try_advance_palette_transition(
        BootBus& bus, AudioSequenceManager& audio);
    // RAM $0568-$05B2: run one gameplay tick within the opening scene, then
    // restore opening input/bank state and advance its scene timer. The
    // executor returns explicit RTS/RTI control flow, with no address fallback.
    std::optional<SceneProgramResult> advance_scene_ram_program(BootBus& bus,
        SceneProgramExecutor& executor);
    InputFrame begin_scene_ram_program(BootBus& bus);
    void finish_scene_ram_program(BootBus& bus, const InputFrame& saved_input);
    // Bank-five $8010 body, with PPU/input adapters. Mode $60 needs a program
    // executor; use the scene controller for atomic whole-interrupt admission.
    std::optional<std::uint8_t> advance_interrupt(BootBus& bus, OpeningCall& calls,
                           AudioSequenceManager& audio,
                           InputSource* input = nullptr,
                           SceneProgramExecutor* program = nullptr);

private:
    void reset_opening_work_area(BootBus& bus);
    void initialize_apu(BootBus& bus);
    void advance_initial_state(BootBus& bus, AudioSequenceManager& audio);
    void advance_initial_state(BootBus& bus, AudioSequenceManager& audio, OpeningFrameHandler handler);
    void finish_initial_state(BootBus& bus, AudioSequenceManager& audio,
                              std::uint8_t next_frame);
    void hide_sprites_for_handoff(BootBus& bus);
    bool advance_state_04(BootBus& bus);
    void advance_state_05(BootBus& bus, AudioSequenceManager& audio, std::uint8_t entry_cpu_x = 0x0A);
    bool advance_state_06(BootBus& bus);
    void advance_state_0c(BootBus& bus, AudioSequenceManager& audio);
    void advance_state_0d(BootBus& bus, AudioSequenceManager& audio, std::uint8_t entry_cpu_x = 0x1A);
    void advance_state_0e(BootBus& bus, AudioSequenceManager& audio);
    bool advance_state_11(BootBus& bus, AudioSequenceManager& audio);
    void advance_scene_formation_records(BootBus& bus,
                                         AudioSequenceManager& audio);
    void advance_scene_formation(BootBus& bus);
    void advance_scene_palette(BootBus& bus);
    void advance_state_12(BootBus& bus);
    void advance_state_13(BootBus& bus);
    void advance_scene_motion(BootBus& bus);
    void advance_state_14(BootBus& bus,
                          AudioSequenceManager& audio);
    void advance_state_15(BootBus& bus);
    void advance_state_16(BootBus& bus,
                          AudioSequenceManager& audio);
    void advance_state_17(BootBus& bus);
    bool advance_state_19(BootBus& bus);
    void advance_state_1a(BootBus& bus);
    void advance_state_1b(BootBus& bus,
                          AudioSequenceManager& audio);
    void advance_state_1c(BootBus& bus);
    void advance_state_1d(BootBus& bus);
    void advance_scene_animation(BootBus& bus);
    void advance_state_1e(BootBus& bus,
                          AudioSequenceManager& audio);
    void advance_state_20(BootBus& bus);
    void initialize_bank_one_scroll_scene(BootBus& bus);
    void advance_state_21(BootBus& bus);
    void copy_scene_scroll_stub(BootBus& bus);
    void advance_state_22(BootBus& bus);
    void advance_scene_scroll_program(BootBus& bus);
    void advance_state_2a(BootBus& bus);
    void advance_state_2b(BootBus& bus);
    void advance_state_29(BootBus& bus,
                          AudioSequenceManager& audio);
    void advance_state_2e(BootBus& bus, AudioSequenceManager& audio, std::uint8_t entry_cpu_x = 0x5C);
    bool advance_state_2d(BootBus& bus, AudioSequenceManager& audio);
    void advance_state_2f(BootBus& bus);
    void draw_cutscene_pose(BootBus& bus);
    void advance_state_3a(BootBus& bus, AudioSequenceManager& audio, std::uint8_t entry_cpu_x = 0x74);
    void advance_state_3b(BootBus& bus, AudioSequenceManager& audio);
    std::uint8_t draw_script_sprites(BootBus& bus, std::uint8_t list,
                                     std::uint8_t oam_cursor);
    void advance_state_3c(BootBus& bus);
    // States $37 and $46 both enter the alternate scripted scene at $849F.
    bool initialize_alternate_scripted_scene(BootBus& bus);
    void advance_state_38(BootBus& bus, AudioSequenceManager& audio, std::uint8_t entry_cpu_x = 0x70);
    void advance_state_39(BootBus& bus);
    bool advance_state_46(BootBus& bus);
    void advance_state_47(BootBus& bus, AudioSequenceManager& audio, std::uint8_t entry_cpu_x = 0x8E);
    void advance_state_48(BootBus& bus, AudioSequenceManager& audio, std::uint8_t entry_cpu_x = 0x90);
    void advance_state_49(BootBus& bus, AudioSequenceManager& audio, std::uint8_t entry_cpu_x = 0x92);
    void advance_state_4a(BootBus& bus, AudioSequenceManager& audio);
    void advance_state_4b(BootBus& bus, AudioSequenceManager& audio, std::uint8_t entry_cpu_x = 0x96);
    void advance_state_4c(BootBus& bus, AudioSequenceManager& audio, std::uint8_t entry_cpu_x = 0x98);
    void advance_state_4d(BootBus& bus, AudioSequenceManager& audio, std::uint8_t entry_cpu_x = 0x9A);
    bool advance_state_4e(BootBus& bus, AudioSequenceManager& audio);
    void prepare_tableau_video(BootBus& bus, std::uint8_t chr_bank_zero);
    void advance_state_4f(BootBus& bus);
    void advance_state_50(BootBus& bus);
    void advance_state_51(BootBus& bus);
    bool advance_state_52(BootBus& bus);
    void advance_state_53(BootBus& bus);
    void advance_state_54(BootBus& bus);
    bool advance_state_55(BootBus& bus);
    void advance_state_56(BootBus& bus);
    void advance_state_57(BootBus& bus);
    void advance_state_58(BootBus& bus);
    void advance_state_59(BootBus& bus);
    void advance_state_5a(BootBus& bus);
    bool advance_state_5b(BootBus& bus);
    void advance_state_5c(BootBus& bus);
    void advance_state_5d(BootBus& bus,
                          AudioSequenceManager& audio);
    bool advance_state_5f(BootBus& bus, AudioSequenceManager& audio);
    // Short late-title handlers $86E9 and $86F5-$872A.
    void advance_late_title_state(BootBus& bus);
    void advance_late_title_state(BootBus& bus, OpeningFrameHandler handler);
    void restart_script_wait(BootBus& bus, AudioSequenceManager& audio,
                             std::uint8_t cpu_x);
    void advance_empty_state(BootBus& bus);
    void refresh_scene_chr_one(BootBus& bus);
    // Checked $C100 call. A false result may follow a low-level write prefix;
    // complete interrupt callers supply the isolated transaction boundary.
    bool upload_scene_stream(BootBus& bus, std::uint16_t inline_pointer,
                             std::uint8_t* outgoing_cpu_x = nullptr);
    bool initialize_scene_display(BootBus& bus);
    bool advance_state_25(BootBus& bus, AudioSequenceManager& audio);
    bool initialize_title_transition(BootBus& bus);
    void advance_state_26(BootBus& bus, AudioSequenceManager& audio);
    void advance_state_27(BootBus& bus,
                          AudioSequenceManager& audio);
    void advance_palette_wait_state(BootBus& bus,
                                    std::uint8_t countdown_on_finish,
                                    bool clear_visuals,
                                    AudioSequenceManager& audio);
    bool supports_transition_dispatch(BootBus& bus) const;
    std::uint8_t advance_transition_dispatch(BootBus& bus,
                                     AudioSequenceManager& audio);
    std::uint8_t advance_selected_palette_transition(BootBus& bus,
        AudioSequenceManager& audio, const OpeningPaletteDispatch& dispatch);
    void clear_transition_palette(BootBus& bus);
    // $8589 optionally rotates shared work; $858B then blanks the palette
    // and all OAM bytes. Both return with CPU X zero.
    void clear_transition_display(BootBus& bus, bool rotate_work);
    void finish_transition(BootBus& bus);
    void advance_countdown_state(BootBus& bus,
                                 std::uint8_t transition_kind_on_finish);
    void advance_state_28(BootBus& bus);
    // Bank-five $9004-$903C: shared scene-RAM handoff tail. The entry's
    // accumulator supplies $0106 (normally $03, but $8AE1 aliases pass $90).
    void finish_scene_ram_program_handoff(BootBus& bus,
        AudioSequenceManager& audio, std::uint8_t setup_selector);
    OpeningState state_{};
};

} // namespace golgo13::decomp
