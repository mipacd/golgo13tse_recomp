#pragma once

#include "boot.hpp"
#include "audio_sequence.hpp"
#include "encounter_manager.hpp"
#include "opening_engine.hpp"
#include "sprite_motion.hpp"
#include "hud_manager.hpp"
#include "gameplay_vitals.hpp"
#include "cinematic_manager.hpp"
#include "scene_phase.hpp"
#include "scene_clock.hpp"
#include "scene_input.hpp"
#include "scene_effects.hpp"
#include "special_transition.hpp"
#include "setup_menu.hpp"
#include "room_palette.hpp"
#include "room_manager.hpp"
#include "room_code_zero_action.hpp"
#include "maze_room.hpp"
#include "pan_zoom.hpp"
#include "pause_overlay.hpp"
#include "interrupt_dispatch.hpp"
#include "scene_program.hpp"

#include <cstdint>

namespace golgo13::decomp {

struct GameplayCall;
enum class PhaseZeroResult : std::uint8_t { Waiting, Initialized };
enum class RoomPhaseResult : std::uint8_t {
    NotRoomPhase, FixedTail, Unsupported
};
enum class EncounterFrameResult : std::uint8_t { Complete, Unsupported };

// The two inputs consumed by the original scene loader. Spawn position is a
// separate room-transition field and is intentionally left untouched.
struct SceneStartRequest {
    std::uint8_t room = 0;
    std::uint8_t packed_scroll = 0;
};
struct ActStartRequest {
    std::uint8_t room=0,packed_scroll=0,sound_variant=0,spawn=0x77;
    std::optional<MazeStoryContext> maze_resume;
};

struct OverlayTransitionState {
    std::uint8_t countdown = 0;   // $013A
    std::uint8_t saved_y = 0;     // $013B
    std::uint8_t saved_x = 0;     // $013C
    std::uint8_t scene_flag = 0;  // $0117
};

// A value snapshot for this controller's fields. The supplied FCEUX files
// contain 111 named members plus a raw payload; see fceux_snapshot_schema.md.
// The compact evidence inventory is not a complete import schema.
// A complete emulator save also needs CPU, mapper, PPU, APU and other game
// RAM state. FCEUX captures
// show $00FA can differ from the saved MMC1 CHR-bank register, so RAM mapper
// shadows must not stand in for the hardware registers. Serialize fields
// in a versioned format; the raw object layout is not a portable disk format.
// CPU X/Y survive the idle loop: captures retain $10/$00 outside maze and
// $40/$A0 in maze. Neither pair can be reconstructed from this RAM snapshot.
// Sprite fields capture CPU DMA-source RAM, not separately latched PPU OAM;
// five supplied saves still differ after masking unused OAM attribute bits.
struct SceneSnapshot {
    PhaseState phase_state{};
    std::uint8_t frame_counter = 0;
    std::uint8_t second_counter = 0;
    std::uint8_t minute_counter = 0;
    RoomState room{};
    InputFrame input{};
    EncounterState encounter{};
    OpeningState opening{};
    AudioSnapshot audio{};
    SpriteMotionState sprites{};
    HudState hud{};
    CinematicState cinematic{};
    OverlayTransitionState overlay{};
    SpecialTransitionState special_transition{};
    SetupMenuState setup_menu{};
    RoomPaletteState room_palette{};
    RoomCodeZeroActionState room_code_zero_action{};
    GameplayVitalsState vitals{};
    MazeRoomState maze{};
    PanZoomState pan_zoom{};
    PauseOverlayState pause{};
    SceneEffectState effects{};
};

// Native additions are not part of the legacy RAM projection. Visit them
// explicitly for portable saves and validation, including retained overflow.
template<class S,class F> void visit_enemy_damage(S& scene,F visitor) {
    for(auto& damage:scene.room_code_zero_action.enemy_damage)visitor(damage);
    for(auto& object:scene.pan_zoom.objects)visitor(object.enemy_damage);
    visitor(scene.pan_zoom.overflow_record.enemy_damage);
    for(auto& object:scene.maze.objects)visitor(object.enemy_damage);
}
inline bool valid_enemy_damage(const SceneSnapshot& scene) noexcept {
    bool valid=true;visit_enemy_damage(scene,[&](const EnemyDamageState& value){valid&=value.valid();});return valid;
}

// Persistence hook for the semantic scene. Implementations own versioned,
// field-wise encoding and storage; never write sizeof(SceneSnapshot) bytes.
// A full game save must also include CPU/mapper/PPU/APU and unmapped RAM.
struct SceneStateStore {
    virtual ~SceneStateStore() = default;
    virtual bool write(const SceneSnapshot& state) = 0;
    virtual bool read(SceneSnapshot& state) = 0;
};

class SceneController {
public:
    const RoomManager& rooms() const noexcept { return rooms_; }
    const EncounterManager& encounters() const noexcept { return encounters_; }
    const OpeningEngineManager& opening() const noexcept { return opening_; }
    const AudioSequenceManager& audio() const noexcept { return audio_; }
    void configure_maze_turn_audio(bool enabled) noexcept {audio_.configure_maze_turn_audio(enabled);}
    void configure_remember_maze_walls(bool enabled) noexcept {maze_.configure_remember_maze_walls(enabled);}
    const SceneEffectManager& effects() const noexcept { return effects_; }
    const SpriteMotionManager& sprites() const noexcept { return sprites_; }
    const HudManager& hud() const noexcept { return hud_; }
    const GameplayVitalsManager& vitals() const noexcept { return vitals_; }
    void seed_protected_resources(BootBus& bus);
    void clear_enemy_damage() noexcept {
        room_code_zero_action_.clear_enemy_damage();pan_zoom_.clear_enemy_damage();maze_.clear_enemy_damage();
    }
    const CinematicManager& cinematic() const noexcept { return cinematic_; }
    const OverlayTransitionState& overlay() const noexcept { return overlay_; }
    const SpecialTransitionManager& special_transition() const noexcept {
        return special_transition_;
    }
    const SetupMenuManager& setup_menu() const noexcept { return setup_menu_; }
    const RoomPaletteManager& room_palette() const noexcept { return room_palette_; }
    const RoomCodeZeroActionManager& room_code_zero_action() const noexcept {
        return room_code_zero_action_;
    }
    const MazeRoomManager& maze() const noexcept { return maze_; }
    const PauseOverlayManager& pause() const noexcept { return pause_; }
    GameplayPhase phase() const noexcept { return phases_.state().phase; }
    const PhaseManager& phases() const noexcept { return phases_; }
    const GameplayClock& clock() const noexcept { return clock_; }
    SceneSnapshot snapshot() const noexcept;
    // Standalone host entry. Executes once without the outer transaction
    // rehearsal. Rejection can follow writes: the owning session must stop,
    // never retry this partial frame or hand it to an instruction backend.
    // Entry/data checks still apply; frame rehearsals are omitted. The checked entry below
    // retains its atomic rejection contract for reference integrations.
    std::optional<NativeInterruptResult> advance_owned_interrupt(BootBus& bus,
        std::uint8_t incoming_cpu_x, InputSource* input = nullptr,
        PausePeripheralSource* peripheral = nullptr);
    // Native entry; no original-address callback dependency is required.
    std::optional<NativeInterruptResult> try_advance_interrupt(BootBus& bus,
        std::uint8_t incoming_cpu_x, InputSource* input = nullptr,
        PausePeripheralSource* peripheral = nullptr);
    // Source-compatible entry; callbacks are not invoked by native execution.
    // Shared NMI/IRQ $C081: mapper refresh and complete native engine body.
    // Rejection leaves production mapper, RAM, hardware and input untouched.
    std::optional<NativeInterruptResult> try_advance_interrupt(BootBus& bus, GameplayCall& calls,
        std::uint8_t incoming_cpu_x, InputSource* input = nullptr,
        PausePeripheralSource* peripheral = nullptr);
    // Bank-one $8010 pause engine. Complete preflight before hardware/input;
    // raw peripheral bit edges remain separate from logical button input.
    bool try_advance_bank_one_pause_interrupt(BootBus& bus, GameplayCall& calls,
        InputSource* buttons = nullptr, PausePeripheralSource* peripheral = nullptr);
    // Bank-five $8010-$804E: opening, scripted scenes and assassination.
    // Explicit inherited X supports the nested $0568 gameplay program.
    // Requires bank five mapped and physical PRG access. Preflight rejects
    // unsupported dispatch/nested work before hardware, writes or input.
    bool try_advance_bank_five_interrupt(BootBus& bus, OpeningCall& calls,
        std::uint8_t incoming_cpu_x, InputSource* input = nullptr, std::uint8_t* outgoing_cpu_x = nullptr);
    // Copied $0568 program, initially in bank five with mode $60.
    // Rejection leaves production writes, mapper and input untouched.
    std::optional<SceneProgramResult> try_advance_scene_ram_program(BootBus& bus,
        GameplayCall& calls, std::uint8_t incoming_cpu_x, InputSource* input = nullptr);
    // Fixed $C9F9 setup/room/special interrupt, including the ROM's default
    // phase-seven body for other phase bytes and the early retry handoff.
    // CPU X is an explicit
    // caller-owned register, not a RAM-derived guess. Success returns X at
    // RTI; rejection leaves production hardware/input untouched. Requires
    // physical PRG access with bank zero already mapped. Preview covers
    // each sampled-tile branch class;
    // the production PPU and logical input are read only during commit.
    std::optional<std::uint8_t> try_advance_room_interrupt(BootBus& bus,
        GameplayCall& calls, std::uint8_t incoming_cpu_x, InputSource* input = nullptr);
    // Bank-two $8010 setup/scroll/activation/live phases $10-$13. Activation
    // uses observed CPU X or the preceding native interrupt's proven exit.
    bool try_advance_bank_two_interrupt(BootBus& bus, GameplayCall& calls,
                                        InputSource* input = nullptr);
    // Independent live-loop stages, in their original order around bank-one
    // object execution. An unsupported bank/count returns without writes.
    std::optional<std::uint8_t> advance_bank_two_object_damage(BootBus& bus,
                                                              std::uint8_t incoming_cpu_x);
    std::optional<std::uint8_t> advance_bank_two_health_tail(BootBus& bus,
                                                            std::uint8_t incoming_cpu_x);
    std::optional<std::uint8_t> advance_bank_two_special_countdown(BootBus& bus,
                                                                  std::uint8_t incoming_cpu_x);
    const PanZoomManager& pan_zoom() const noexcept { return pan_zoom_; }
    // $C0C0: actual bank switch, shot/object execution, render, switch back.
    // Cross-bank ROM access is required for complete preflight before writes.
    std::optional<std::uint8_t> advance_bank_two_object_pass(BootBus& bus,
                                                           std::uint8_t incoming_cpu_x);
    // $80BE-$8118: poll unless failure-complete, then delay/fade/room handoff.
    // Leaves the selected raster/return epilogue to the enclosing interrupt.
    std::optional<PanZoomExitResult> advance_bank_two_exit_tail(BootBus& bus,
        AudioCall& audio_calls, std::uint8_t incoming_cpu_x, InputSource* input = nullptr);
    // Independent $818E entry, while bank two still owns its return table.
    bool return_from_bank_two_room(BootBus& bus);
    std::optional<std::uint8_t> advance_bank_two_special_variant(BootBus& bus,
                                                               std::uint8_t incoming_cpu_x);
    std::optional<std::uint8_t> advance_bank_two_target_direction(BootBus& bus,
                                                                std::uint8_t incoming_cpu_x);
    // Bank-one stages reached by the pan/zoom $C0C0 object pass. Bank-one
    // pause frames have a different phase and are not classified as pan/zoom.
    std::optional<std::uint8_t> allocate_pan_zoom_object_oam(BootBus& bus);
    std::optional<std::uint8_t> project_pan_zoom_object(BootBus& bus);
    std::optional<std::uint8_t> mark_pan_zoom_object_hits(BootBus& bus);
    std::optional<std::uint8_t> resolve_pan_zoom_object_hits(BootBus& bus,
                                                           std::uint8_t incoming_cpu_x);
    std::optional<std::uint8_t> advance_pan_zoom_shot_frame(BootBus& bus,
                                                         std::uint8_t incoming_cpu_x);
    std::optional<std::uint8_t> advance_pan_zoom_object_script(BootBus& bus,
        std::uint8_t incoming_cpu_x, bool decrement_wait);
    std::optional<std::uint8_t> advance_pan_zoom_object(BootBus& bus,
                                                      std::uint8_t incoming_cpu_x);
    std::optional<std::uint8_t> advance_pan_zoom_objects(BootBus& bus);
    std::optional<std::uint8_t> advance_pan_zoom_shot_animation(BootBus& bus,
                                                               std::uint8_t incoming_cpu_x);
    void restore(const SceneSnapshot& snapshot) noexcept;
    bool save(SceneStateStore& store) const { return store.write(snapshot()); }
    bool load(SceneStateStore& store) {
        SceneSnapshot state;
        if (!store.read(state)) return false;
        restore(state);
        return true;
    }

    // Compatibility boundary for the current cycle/semantic RAM layout.
    // Call before a legacy routine that may change these fields externally.
    void import_legacy_state(BootBus& bus);
    void export_legacy_state(BootBus& bus) const;

    void advance_clock(BootBus& bus);
    // Set the pending room and its packed initial scroll through typed state.
    void select_pending_scene(std::uint8_t room,
                              std::uint8_t packed_scroll) noexcept;
    void select_pending_scene(BootBus& bus, std::uint8_t room,
                              std::uint8_t packed_scroll);
    // Pure scene preparation for save/restore and platform-neutral consumers.
    // No ROM, RAM, PPU, mapper, or input access occurs here.
    void prepare_scene_state() noexcept;
    void prepare_scene_state(SceneStartRequest request) noexcept;
    // A resource loader may supply a decoded bank-zero record. This keeps
    // scene preparation independent of mapper state and BootBus.
    void prepare_scene_state(SceneStartRequest request,
                             const RoomRecord& record) noexcept;
    // Complete a prepared scene at the legacy RAM/hardware boundary.
    // Bank zero must already be mapped for its room record.
    void apply_prepared_scene(BootBus& bus);
    // Commit a prepared phase-zero scene in ROM order: load the room, enter
    // phase one, then queue its opening sound. A prepared scene assumes the
    // pending room bytes were already mirrored or imported from legacy RAM.
    // The request overload mirrors those two bytes before starting.
    void start_prepared_scene(BootBus& bus);
    // Commit a scene prepared with prepare_scene_state(request), including
    // its pending room/scroll mirror. This is the bus boundary for callers
    // that staged and optionally saved the typed scene first.
    void commit_staged_scene(BootBus& bus);
    void start_scene(BootBus& bus, SceneStartRequest request);
    void start_scene(BootBus& bus, SceneStartRequest request,
                     const RoomRecord& record);
    void initialize_scene(BootBus& bus);
    // Native lifecycle entry around the original ApplyChoice update. The
    // caller uses a fresh reset session and commits only completed updates.
    void prepare_act_choice(BootBus& bus,std::uint8_t room);
    bool prepare_maze_entry(BootBus& bus,std::uint8_t selector);
    bool finish_act_choice(BootBus& bus,ActStartRequest request,const MazeWorld* world=nullptr);
    PhaseZeroResult advance_phase_zero(BootBus& bus, GameplayCall& calls,
                                        InputSource* input = nullptr);
    bool advance_phase_one(BootBus& bus, GameplayCall& calls);
    // $CA6A-$CA76: phase-two event/effect work inside one fixed interrupt.
    bool advance_phase_two(BootBus& bus, GameplayCall& calls);
    void complete_phase_two(BootBus& bus, GameplayCall& calls);
    // Phase body: Unsupported can follow preceding palette/player/bank work.
    // No bank-six $8010 address callback is used. Complete interrupt callers
    // use try_advance_room_interrupt's atomic preflight.
    RoomPhaseResult advance_room_phase(BootBus& bus, GameplayCall& calls,
                                       InputSource* input = nullptr);
    // Fixed-bank $CB2C after bank-six $8010 returns: restore bank zero,
    // advance vitals and HUD, then enter the shared gameplay tail.
    bool advance_bank_six_return(BootBus& bus, GameplayCall& calls,
                                 InputSource* input = nullptr);
    bool advance_fixed_shared_tail(BootBus& bus, GameplayCall& calls,
                                   InputSource* input = nullptr);
    bool try_start_phase_three_encounter(BootBus& bus);
    void begin_phase_seven_encounter(BootBus& bus);
    // Complete checked encounter/nametable frame. Unsupported work returns
    // before RAM, mapper, hardware, input or manager effects; no $8010 call.
    EncounterFrameResult advance_bank_three_frame(BootBus& bus, GameplayCall& calls,
                                                  InputSource* input = nullptr);
    // Isolated subroutine diagnostics only: no admission/rollback guarantee.
    // Production callers use advance_bank_three_frame or try_advance_interrupt.
    bool advance_bank_three_frame_unchecked(BootBus& bus, GameplayCall& calls,
                                             InputSource* input = nullptr);
    // Atomic bank-three encounter/nametable interrupt. Requires mapped bank
    // three and physical PRG access; no production writes/input on rejection.
    bool try_advance_bank_three_interrupt(BootBus& bus, GameplayCall& calls,
                                          InputSource* input = nullptr);
    // Bank-four $915B room descriptor and drawing-work initializer. The
    // caller maps PRG bank four before entering this ROM subroutine.
    bool initialize_bank_four_maze_room(BootBus& bus);
    // Bank-four $9868 packed map sampler for the ordinary view route.
    bool sample_bank_four_maze_view(BootBus& bus);
    // Bank-four $8AD3 cell/facing object selection after drawing setup.
    bool spawn_bank_four_maze_view_object(BootBus& bus);
    // Prepare one bank-four grenade display PPU command ($9FBE).
    void prepare_bank_four_maze_grenade_slot(BootBus& bus);
    // Draw all remaining grenade icons through bank-four $9F94.
    bool draw_bank_four_maze_grenade_icons(BootBus& bus);
    // Bounded normal-frame A press through $8D25/$8D8E/$9FF7.
    bool try_advance_bank_four_maze_grenade_input(BootBus& bus,
                                                 std::uint8_t newly_pressed);
    // Complete idle half of bank-four $8D25, including shared ammo/health
    // handling and the bit-$40 object attack setup.
    bool try_advance_bank_four_maze_idle_input(BootBus& bus,
                                              std::uint8_t newly_pressed);
    // Complete $8D25 input routine. C2D9 callers pass inherited CPU X=1.
    bool try_advance_bank_four_maze_input(BootBus& bus,
                                         std::uint8_t newly_pressed,
                                         std::uint8_t inherited_cpu_x);
    bool advance_bank_four_maze_objects(BootBus& bus);
    bool advance_bank_four_maze_objects(BootBus& bus, GameplayCall& calls);
    bool advance_bank_four_maze_drawing_request(BootBus& bus);
    // Complete $8165 frame: two object updates, rendering, drawing, scroll.
    bool advance_bank_four_maze_object_frame(BootBus& bus);
    // Complete $8188 ordinary maze frame, including one controller poll.
    bool advance_bank_four_maze_standard_frame(BootBus& bus,
                                              InputSource* input = nullptr);
    void advance_bank_four_maze_health_alert(BootBus& bus);
    void hide_bank_four_maze_blank_hud_digits(BootBus& bus);
    // $8010-$80A2: full maze interrupt, including nested/final audio.
    // Rejects unsupported work before hardware writes/input or owner changes.
    bool try_advance_bank_four_maze_interrupt(BootBus& bus, GameplayCall& calls,
                                             InputSource* input = nullptr, std::uint8_t* outgoing_cpu_x = nullptr);
    // Upload the bank-four $A01B conditional view streams.
    bool upload_bank_four_maze_view_overlays(BootBus& bus);
    // Bank-four $A114/$A144 interaction stream and object append.
    bool show_bank_four_maze_interaction_graphic(BootBus& bus,
                                                 bool alternate);
    bool update_bank_four_maze_view_interaction(BootBus& bus);
    // Bank-four $9006: copy sixteen buffered PPU strips through $054A.
    bool copy_bank_four_maze_nametable_strips(BootBus& bus);
    // Bank-four $82E9 tail: queue sound $1C with the X inherited from
    // $9006/$8AD3, as fixed-bank $C22C does.
    void queue_bank_four_maze_view_sound(BootBus& bus);
    // Complete bank-four frame $12 with $007C=2, including both audio
    // ticks in $9963 and the $1C cue at the $82B4 tail.
    bool advance_bank_four_maze_view_frame(BootBus& bus, GameplayCall& calls);
    bool upload_bank_four_maze_background_template(BootBus& bus);
    bool upload_bank_four_maze_view_decoration(BootBus& bus);
    bool upload_bank_four_maze_map_field_graphics(BootBus& bus);
    bool upload_bank_four_maze_edge_details(BootBus& bus);
    // Bank-four $9963-$9974: compose the four view uploads and both
    // fixed-bank $C0E6 sound-driver ticks. False means ROM preflight failed.
    bool build_bank_four_maze_view(BootBus& bus, GameplayCall& calls);
    // Bank-four turn/step, $9B=2 interaction and $9B>=3 typed room events.
    // False reports unsupported actual data/target/loop work before commit.
    bool advance_bank_four_maze_navigation(BootBus& bus,
                                           std::uint8_t newly_pressed);
    // Bank-four frame $10, including its $C2D9 controller poll.
    bool advance_bank_four_maze_frame_10(BootBus& bus,
                                        InputSource* input = nullptr);
    // Bank-four frame $16, including its $C2D9 controller poll.
    bool advance_bank_four_maze_frame_16(BootBus& bus,
                                        InputSource* input = nullptr);
    // Dispatch translated bank-four input states $10 and $16.
    bool advance_bank_four_maze_input_frame(BootBus& bus,
                                           InputSource* input = nullptr);
    // Dispatch complete native bank-four input and rendering-toggle handlers.
    bool advance_bank_four_maze_frame(BootBus& bus,
                                     InputSource* input = nullptr);
    // Audio-capable dispatch also handles complete view redraws and the
    // visual-event rebuild stages reached inside object frames six/eight.
    bool advance_bank_four_maze_frame(BootBus& bus, GameplayCall& calls,
                                     InputSource* input = nullptr);
    // Missing copied-program context returns nullopt before production effects.
    // A failed checked entry is not retried through an address bridge.
    std::optional<std::uint8_t> advance_opening_interrupt(BootBus& bus, OpeningCall& calls,
                                   InputSource* input = nullptr);
    // The bank-five RAM program invokes fixed-bank $C0E3 while mode $60 is
    // active. This lower-level tick does not execute the copied program's
    // prefix/postlude; complete program callers use SceneProgramExecutor.
    bool try_advance_fixed_opening_tick(BootBus& bus, GameplayCall& calls,
                                       bool* interrupt_terminated = nullptr,
                                       InputSource* input = nullptr);
    // Fixed bank $E5FD-$E663, called after the shared gameplay audio tick.
    void advance_overlay_transition(BootBus& bus);

private:
    bool advance_bank_four_maze_interrupt_body(BootBus& bus, GameplayCall& calls,
        InputSource* input, std::uint8_t* outgoing_cpu_x);
    bool advance_bank_two_setup_unchecked(BootBus& bus, GameplayCall& calls);
    bool advance_bank_two_entry_body(BootBus& bus, GameplayCall& calls,
        std::uint8_t phase, std::uint8_t incoming_cpu_x);
    std::optional<NativeInterruptResult> advance_dispatched_interrupt(BootBus& bus, GameplayCall& calls,
        std::uint8_t incoming_cpu_x, InputSource* input, PausePeripheralSource* peripheral);
    bool advance_bank_three_frame_body(BootBus& bus, GameplayCall& calls, InputSource* input);
    void advance_bank_three_scene_stage(BootBus& bus, InputSource* input);
    bool advance_bank_three_audio_tail(BootBus& bus, GameplayCall& calls);
    std::optional<std::uint8_t> advance_opening_interrupt_body(BootBus& bus, OpeningCall& calls,
        InputSource* input, std::optional<std::uint8_t> incoming_cpu_x);
    bool supports_bank_two_object_pass(BootBus& bus) const;
    bool try_advance_bank_two_live_interrupt(BootBus& bus, GameplayCall& calls, InputSource* input);
    bool advance_bank_two_live_body(BootBus& bus, AudioCall& audio_calls, InputSource* input);
    std::optional<std::uint8_t> advance_bank_two_object_pass_unchecked(BootBus& bus,
                                                                     std::uint8_t incoming_cpu_x);
    bool advance_bank_four_maze_objects_with_views(BootBus& bus, MazeViewServices* views);
    bool advance_bank_four_maze_frame_with_views(BootBus& bus, InputSource* input,
                                                MazeViewServices* views);
    bool advance_bank_four_maze_object_frame_with_views(BootBus& bus, MazeViewServices* views);
    bool advance_bank_four_maze_standard_frame_with_views(BootBus& bus, InputSource* input,
                                                         MazeViewServices* views);
    bool advance_bank_four_maze_destination_view_frame(BootBus& bus, GameplayCall& calls);
    bool advance_bank_four_maze_resume_view_frame(BootBus& bus, GameplayCall& calls);
    bool advance_bank_four_maze_interaction_frame(BootBus& bus);
    bool advance_bank_four_maze_initial_view_frame(BootBus& bus, GameplayCall& calls);
    bool advance_bank_four_maze_frame_0d(BootBus& bus);
    bool advance_bank_four_maze_interrupt_prefix(BootBus& bus);
    bool advance_bank_four_maze_turn_view_frame(BootBus& bus, GameplayCall& calls);
    bool advance_bank_four_maze_object_frame_unchecked(BootBus& bus, MazeViewServices* views);
    bool render_bank_four_maze_objects(BootBus& bus);
    bool advance_bank_four_maze_standard_body(BootBus& bus,
                                              std::uint8_t newly_pressed, MazeViewServices* views);
    // Mirror the prepared transient state at $CBA3, in the ROM's write order.
    void reset_scene_runtime_state(BootBus& bus);
    // Reconcile the phase-one continuation with RAM shared by nested
    // room and transition routines before countdown and scroll alignment.
    void synchronize_phase_one_state(BootBus& bus);
    void synchronize_frame_counter(BootBus& bus);
    // Pull only fields the RAM program may change before the fixed dispatcher.
    void synchronize_fixed_tick_gate(BootBus& bus);
    bool dispatch_fixed_gameplay_phase(BootBus& bus, GameplayCall& calls,
                                       InputSource* input = nullptr);
    std::optional<SceneProgramResult> advance_scene_ram_program_body(BootBus& bus,
        GameplayCall& calls, std::uint8_t incoming_cpu_x, InputSource* input);
    void advance_pending_gameplay_handoff(BootBus& bus,
                                          const RetryRoom& retry);
    void advance_setup_selector_zero(BootBus& bus, InputSource* input);
    void advance_setup_selector_one(BootBus& bus, InputSource* input);
    void advance_setup_selector_two(BootBus& bus, InputSource* input);
    void poll_input(BootBus& bus, InputSource* input);
    bool advance_room_code_one_palette(BootBus& bus);
    bool advance_room_palette(BootBus& bus);
    std::optional<std::uint8_t> advance_room_interrupt_body(BootBus& bus,
        GameplayCall& calls, std::uint8_t incoming_cpu_x, InputSource* input);
    // Atomic native interrupt context. These do not represent RAM bytes
    // or a resumable boundary inside a helper; the caller owns returned X.
    std::optional<std::uint8_t> room_interrupt_entry_x_;
    std::optional<std::uint8_t> room_interrupt_result_x_;
    // Call-stack policy, never game/save state. Set only by the exclusive
    // native entry and cleared even if a device or retired callback throws.
    bool owned_execution_ = false;
    bool stage_completed_ = false; // Transient output, never game/save state.
    void apply_room_input_gate(BootBus& bus);
    std::uint8_t advance_room_transition_dispatch(BootBus& bus, GameplayCall& calls,
                                                  std::uint8_t incoming_cpu_x = 0);
    bool try_advance_native_bank_six(BootBus& bus, GameplayCall& calls,
                                     InputSource* input);
    void enter_bank_two_special_room(BootBus& bus);
    RoomManager rooms_{};
    EncounterManager encounters_{};
    OpeningEngineManager opening_{};
    AudioSequenceManager audio_{};
    SpriteMotionManager sprites_{};
    HudManager hud_{};
    GameplayVitalsManager vitals_{};
    CinematicManager cinematic_{};
    OverlayTransitionState overlay_{};
    SpecialTransitionManager special_transition_{};
    SetupMenuManager setup_menu_{};
    RoomPaletteManager room_palette_{};
    RoomCodeZeroActionManager room_code_zero_action_{};
    MazeRoomManager maze_{};
    PanZoomManager pan_zoom_{};
    PauseOverlayManager pause_{};
    PhaseManager phases_{};
    GameplayClock clock_{};
    SceneInputManager input_{};
    SceneEffectManager effects_{};
};

} // namespace golgo13::decomp
