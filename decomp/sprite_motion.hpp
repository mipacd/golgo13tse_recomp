#pragma once

#include "boot.hpp"
#include "sidescroll_projectiles.hpp"
#include "flight_player.hpp"

#include <array>
#include <cstdint>
#include <optional>

namespace golgo13::decomp {

// The nineteen OAM records at $0238-$0283 used by character templates and
// the three auxiliary sprite movement routines.
// These are CPU DMA-source bytes, not the PPU's latched OAM. All 22 annotated
// FCEUX captures use 8x16 sprites: tile bit zero selects the pattern table.
// Preserve raw attributes here; mask unused bits only in hardware comparisons.
struct SpriteRecord {
    std::uint8_t y = 0;
    std::uint8_t tile = 0;
    std::uint8_t attributes = 0;
    std::uint8_t x = 0;
};

struct SpriteMotionState {
    std::array<SpriteRecord, 19> sprites{};
    std::uint8_t room_code = 0;       // $0013
    std::uint8_t scene_step = 0;      // $0030, also observed by EncounterManager
    std::uint8_t work_31 = 0;         // $0031
    std::uint8_t horizontal_side = 0; // $0032
    std::uint8_t scene_end_work_33 = 0; // $0033, cleared by $D379
    std::uint8_t scene_end_work_34 = 0; // $0034, cleared by $D379
    std::uint8_t scene_selector = 0; // $0036, pose and facing for room code zero
    std::uint8_t animation_state = 0; // $0037
    // Binary little endian: captured 90 01 is 400, not low-byte-only ammo
    // or BCD. Maze grenade charges at $051F are a separate inventory.
    std::uint8_t ammo_low = 0;        // $003A, shared with bank-four maze
    std::uint8_t ammo_high = 0;       // $003B, shared with bank-four maze
    std::uint8_t weapon_mode = 0;     // $003C, armed attack selector
    std::uint8_t random_index = 0;    // $0108
    SideScrollProjectileState projectiles{}; // V9/V10 footer, outside the frozen legacy prefix.
    FlightPlayerState flight{}; // V11 extension, outside the frozen prefix.
};

class AudioSequenceManager;

// Transient inputs at fixed $E939, after the room's palette/PPU work.
// Logical input is independent of serial controller polling. CPU X comes
// from the preceding helper or caller, never from a gameplay-mode constant.
struct GroundPlayerFrame {
    std::uint8_t palette_hold = 0;
    std::uint8_t held_buttons = 0;
    std::uint8_t pressed_buttons = 0;
    std::uint8_t sampled_tile = 0;
    std::uint8_t chr_bank_one = 0;
    std::uint8_t frame_counter = 0;
    std::optional<std::uint8_t> incoming_cpu_x;
};

enum class GroundPlayerFrameResult : std::uint8_t { Complete, MissingCpuX };

class SpriteMotionManager {
public:
    const SpriteMotionState& state() const noexcept { return state_; }
    SpriteMotionState snapshot() const noexcept { return state_; }
    void restore(const SpriteMotionState& state) noexcept { state_ = state; }
    // The fixed-bank scene initializer clears the shared step before room
    // loading, then establishes the initial player side and pose afterward.
    // SceneController calls the narrow mirror at the ROM's write point.
    void clear_scene_step() noexcept { state_.scene_step = 0; }
    void mirror_scene_step(BootBus& bus) const;
    void begin_scene() noexcept {
        state_.projectiles={};projectile_viewport_={};
        state_.flight={};flight_viewport_={};
        state_.horizontal_side = 0;
        state_.scene_selector = 1;
    }
    void import_legacy_state(BootBus& bus);
    void export_legacy_state(BootBus& bus) const;
    // Typed scene handoff after room scrolling and sprite import, before fire.
    void begin_projectile_frame(const SideScrollProjectileFrame& frame);
    void begin_flight_frame(const FlightPlayerFrame& frame);
    void retire_side_scroll_projectile(BootBus& bus,unsigned index);
    void seed_protected_ammunition(BootBus& bus);
    // Phase-zero setup selector two initializes the player's low ammo byte.
    // Keep the typed value and the legacy reader at $003A in sync.
    void set_initial_ammo(BootBus& bus, std::uint8_t amount);
    // Fixed $EEB7 with A=$FF: consume a round, preserving low/high borrow
    // and clamp store order. Callers own the nonzero-ammo firing gate.
    void spend_room_round(BootBus& bus);
    // Bank-two $892D: restore saved ammunition, low byte then high byte.
    void restore_pan_zoom_ammunition(BootBus& bus, std::uint16_t amount);
    // Full-word assignment for scene restoration and standalone entry.
    void set_ammunition(BootBus& bus,std::uint16_t amount);
    // $B048: shot animation spends a round if either byte is nonzero;
    // the special room can fire without ammunition and leaves zero intact.
    void spend_pan_zoom_round(BootBus& bus);
    // $AE59: low then high with carry; clamp low above $90 only when high
    // is nonzero. This differs from the maze's full-word ammo ceiling.
    void add_pan_zoom_ammo_reward(BootBus& bus, std::uint8_t amount);
    // Bank-four $8D5F/$8D69: maze input buys one low-byte round or clamps
    // an overlarge high-byte ammunition count.
    void add_maze_ammo_low(BootBus& bus);
    void clamp_maze_ammo(BootBus& bus);
    // $8DD6-$8DDC: borrow into high first, then decrement low; no clamp.
    void spend_maze_round(BootBus& bus);
    void add_maze_ammo_reward(BootBus& bus, std::uint8_t amount);
    // $B331-$B338: high byte, sound queue, then low byte in source order.
    void restore_maze_supply_ammo(BootBus& bus, AudioSequenceManager& audio,
                                  std::uint8_t incoming_cpu_x);
    // $90C5 needs the carry from $C2A3's CMP, including cursor wrap.
    std::uint8_t next_maze_random_value(BootBus& bus, bool& carry);
    void halve_ammo_for_retry(BootBus& bus, std::uint8_t pending_room);
    // Fixed-bank $C2A3: advance the shared 32-entry random cursor and
    // return its ROM table byte. Spawn handlers and projectile fire share it.
    std::uint8_t next_random_value(BootBus& bus);
    // The same $C2A3 draw, with its surviving CMP carry for ADC callers.
    std::uint8_t next_random_value(BootBus& bus, bool& carry);
    // Read the next ROM byte without advancing $0108. Used only by
    // read-only dispatch preflight when no earlier handler can consume RNG.
    std::uint8_t peek_next_random_value(BootBus& bus) const;
    std::uint8_t peek_random_value_after(BootBus& bus,
                                         unsigned draws) const;

    // Fixed bank $F634, $F664, $F698, respectively. Each method updates the
    // typed sprites and mirrors the changed bytes for legacy routines.
    void advance_room_code_0_sprites(BootBus& bus);
    // $EBE4: clear four auxiliary sprites and compose the selected ROM
    // layout relative to the player's current OAM Y/X coordinates.
    void compose_room_code_zero_animation(BootBus& bus);
    // $E971/$EA02/$EA2D/$EA61/$EAB6/$EAD9: helpers within native $E939
    // player action routine. advance_ground_player supplies a checked
    // register/input context; there is no enclosing $E939 callback.
    void try_begin_room_code_zero_jump(BootBus& bus,
        std::uint8_t pressed_buttons, std::uint8_t sampled_tile,
        std::uint8_t chr_bank_one);
    void advance_room_code_zero_jump(BootBus& bus,
        std::uint8_t held_buttons, std::uint8_t sampled_tile,
        std::uint8_t chr_bank_one);
    void advance_room_code_zero_attack_timer(BootBus& bus);
    void try_begin_room_code_zero_attack(BootBus& bus,
        std::uint8_t pressed_buttons, std::uint8_t weapon_mode,
        std::uint8_t inherited_cpu_x);
    void update_room_code_zero_facing(BootBus& bus,
        std::uint8_t held_buttons);
    void update_room_code_zero_movement_pose(BootBus& bus,
        std::uint8_t held_buttons);
    // $EB2F and its $EEC9/$EEB7 projectile path. This selects $37 before
    // $EBE4 composes the animation's OAM records.
    void select_room_code_zero_animation(BootBus& bus,
        std::uint8_t frame_counter, AudioSequenceManager& audio);
    // $EEC9-$EF18: first-free ground projectile, ordered OAM stores,
    // ammunition and sound. Preserve entry X when ammunition is zero;
    // return the selected OAM offset or $68 when all four slots are busy.
    std::uint8_t fire_ground_projectile(BootBus& bus, AudioSequenceManager& audio,
        std::uint8_t incoming_cpu_x);
    // $E939: compose the translated helpers in original call order. The
    // preceding palette path supplies its outgoing CPU X explicitly.
    void advance_room_code_zero_player(BootBus& bus,
        std::uint8_t palette_hold, std::uint8_t held_buttons,
        std::uint8_t pressed_buttons, std::uint8_t sampled_tile,
        std::uint8_t chr_bank_one, std::uint8_t frame_counter,
        std::uint8_t inherited_cpu_x, AudioSequenceManager& audio);
    // Checked $E939 composition. MissingCpuX leaves manager, audio and bus
    // untouched; X is required only when the armed attack actually uses it.
    GroundPlayerFrameResult advance_ground_player(BootBus& bus,
        const GroundPlayerFrame& frame, AudioSequenceManager& audio);
    void advance_room_code_2_sprites(BootBus& bus);
    // Bank seven $EF19: underwater player pose, six-sprite layout, $F23D shot.
    // scene_lock is $35; it gates both movement and firing.
    void advance_room_code_2_player(BootBus& bus, std::uint8_t scene_lock,
        std::uint8_t held_buttons, std::uint8_t pressed_buttons,
        std::uint8_t frame_counter, AudioSequenceManager& audio);
    // $F23D: two-slot projectile allocation. Pose selects the Y offset;
    // facing selects attributes and the X offset. Caller owns scene lock.
    void fire_underwater_projectile(BootBus& bus, std::uint8_t pressed_buttons,
                                     AudioSequenceManager& audio);
    void advance_room_code_1_sprites(BootBus& bus);
    // Fixed bank $D0AB: constrain the player's horizontal position during
    // the $CCE9 directional scroll route.
    void adjust_directional_transition_x(BootBus& bus,
                                         std::uint8_t held_buttons);
    void set_horizontal_side(BootBus& bus, std::uint8_t side);
    // Fixed bank $F394-$F4B7: player movement, companion OAM, and firing.
    void advance_room_code_1_action(BootBus& bus, std::uint8_t held_buttons,
                                    std::uint8_t pressed_buttons,
                                    std::uint8_t coarse_scroll,
                                    std::uint8_t frame_counter,
                                    AudioSequenceManager& audio);
    // Fixed bank $D3D3-$D3EE: copy one 76-byte character template selected
    // by $37, preserving 6502 carry and eight-bit X-index behavior.
    void load_character_template(BootBus& bus);
    // Fixed bank $D32D/$D3A4, phase-seven stage zero: advance the intro
    // timer and select/copy one of the four character templates.
    void advance_phase_seven_intro(BootBus& bus, std::uint8_t held_buttons);
    void reset_scene_timer(BootBus& bus);
    void set_scene_end_pose(BootBus& bus);
    // Fixed bank $F4B8-$F61D: all five room-code character setup paths.
    void initialize_character(BootBus& bus, std::uint16_t room_record,
                              std::uint8_t packed_scroll);

private:
    void project_side_scroll_projectile(BootBus& bus,unsigned index);
    void advance_owned_projectiles(BootBus& bus);
    ActorViewport projectile_viewport_{}; // Derived host geometry, not saved.
    ActorViewport flight_viewport_{};
    SpriteMotionState state_{};
};

} // namespace golgo13::decomp
