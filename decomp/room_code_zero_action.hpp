#pragma once

#include "boot.hpp"
#include "actor_spawn_assets.hpp"

#include <array>
#include <cstdint>
#include <optional>

namespace golgo13::decomp {

class AudioSequenceManager;
class SpriteMotionManager;

struct ActionHitbox {
    std::uint8_t contact_bit = 0;
    std::uint8_t y = 0;
    std::uint8_t x = 0;
    std::uint8_t packed_extent = 0;
};

struct BankSixSpawnDispatch {
    std::uint8_t object_slot = 0;
    // Raw list selector, not the type written by the selected initializer.
    // $813D leaves X equal to uint8_t(type_code << 1).
    std::uint8_t type_code = 0;
    std::uint16_t handler_address = 0;
    std::uint16_t list_address = 0;
    std::uint8_t entry_offset = 0;
    bool from_right = false;
    struct Data {std::uint8_t auxiliary=0,marker=0;};
    std::optional<Data> data;
};

struct BankSixObjectDispatch {
    std::uint8_t object_slot = 0;
    std::uint8_t type_index = 0;
    std::uint16_t handler_address = 0;
};

// Inputs to the bank-six $8010 frame body. They belong to other typed scene
// managers and are sampled once at the bank handoff.
struct BankSixFrameContext {
    std::uint8_t room_dispatch_output = 0; // $0300
    std::uint8_t active_room = 0;
    std::uint8_t coarse_scroll = 0;
    std::uint8_t fine_scroll = 0;
    std::uint8_t player_x = 0;
    std::uint8_t gameplay_phase = 3;
    std::uint8_t frame_counter = 0;
    std::uint8_t held_buttons = 0;
    ActorViewport viewport{};
};

enum class BankSixBodyResult : std::uint8_t {
    // NeedsCpuX is retained for source compatibility; native object dispatch
    // now establishes X for every translated handler and does not return it.
    Complete, NeedsCpuX, UnsupportedObject, UnsupportedSpawn
};

enum class BankSixScriptTable : std::uint8_t {
    Base,       // $89B2 reads the pointer table at $8B14.
    TypeTwoFour, // $8B8E reads the pointer table at $8BF3.
    TypeThree,   // $8C69 reads the pointer table at $8C77.
    TypeFive,    // $8CFD reads the pointer table at $8D0B.
    TypeSix,     // $8DD9 reads the pointer table at $8E11.
    TypeSeven,   // $9192 reads the pointer table at $91B8.
    TypeNine,    // $91E5 reads the pointer table at $91F3.
    TypeTen,     // $9317 reads the pointer table at $9325.
    TypeEleven,  // $9489 reads the pointer table at $94BE.
    TypeTwelve,  // $96D4 reads the pointer table at $96E2.
    TypeThirteen, // $982B reads the pointer table at $9839.
    TypeFourteen, // $988F reads the pointer table at $989D.
    TypeFifteen,  // $9996 reads the pointer table at $99A4.
    TypeSixteen,  // $9A38 reads the pointer table at $9A46.
    TypeSeventeen, // $9AD5 reads the pointer table at $9B19.
    TypeTwentyFour, // $9D37 reads the pointer table at $9D45.
    TypeTwentyFive, // $9E2B reads the pointer table at $9E39.
    TypeTwentySix, // $9F3A reads the pointer table at $9F48.
    TypeTwentySeven, // $9F6F reads the pointer table at $9F7D.
    TypeTwentyEight, // $A0A6 reads the pointer table at $A0B4.
    TypeTwentyNine, // $A0E8 reads the pointer table at $A0F6.
    TypeThirty, // $A204 reads the pointer table at $A212.
    TypeThirtyOne, // $A278 reads the pointer table at $A286.
    TypeThirtyTwo, // $A3B0 reads the pointer table at $A3BE.
    TypeThirtyFive, // $A48D reads the pointer table at $A49B.
    TypeThirtySix, // $A5BD reads the pointer table at $A5CB.
};

// Working collision state shared by the room-code-zero, one, and two
// action routes. Flags are byte four of 16-byte object records at $0310.
struct RoomCodeZeroActionState {
    WideSpawnProgress wide_spawns{};
    std::array<EnemyDamageState,16> enemy_damage{};
    // Semantic result of the last successful dispatched-object call. There
    // is no RAM address for CPU X; snapshot encoding must preserve this field.
    std::optional<std::uint8_t> cpu_x_after_object;
    std::uint8_t active_object_count = 0; // $0301
    std::uint8_t spawn_left_cursor = 0; // $0102, last entry before left edge
    std::uint8_t spawn_right_cursor = 0; // $0103, last entry through right edge
    std::uint8_t oam_allocation_cursor = 0; // $0303, rotating allocation start for $81E3
    std::uint8_t object_dispatch_cursor = 0; // $0302, aliases record 15 byte two
    std::uint8_t object_dispatch_pointer_low = 0x10; // $00 during $8264
    // $81E3 clears byte three in fifteen records before each allocation pass.
    // The sixteenth low-byte pointer slot aliases $0303 itself.
    // Allocation offsets, independently of script waits or damage counters.
    // $C383 masks with $FC to address $0200; the Area 2 ground capture
    // retains $0313=$60 for its five-sprite object. See fceux_side_scroll_objects.md.
    std::array<std::uint8_t, 15> object_oam_offsets{}; // $0313..$03F3
    std::array<std::uint8_t, 16> object_contact_flags{}; // $0314..$03F4, then $0304
    // $FBE0's indexed address reaches $0404 for record 15; $FA47's
    // low-byte pointer wrap instead reaches $0304 for that record.
    std::uint8_t indexed_overflow_contact_flag = 0; // $0404
    // $81E3's indexed base is $0310, unlike the dispatcher's wrapped low
    // pointer. Its final raw slot reaches retained $0400-$040F storage.
    // Keep $0404 in the existing named flag rather than duplicating it.
    std::array<std::uint8_t, 4> allocation_overflow_prefix{}; // $0400-$0403
    std::array<std::uint8_t, 11> allocation_overflow_suffix{}; // $0405-$040F
    // Indexed compaction/clear can carry into the rest of page four. These
    // bytes retain bank-context work; they are not additional live actors.
    std::array<std::uint8_t, 240> retained_bank_six_work{}; // $0410-$04FF
    // Object record byte six; $FA47 decrements it on a marked hit.
    std::array<std::uint8_t, 16> object_damage_bytes{}; // $0316..$03F6, then $0306
    std::array<std::uint8_t, 16> object_template_indices{}; // record byte five
    std::array<std::uint8_t, 16> object_byte_07{}; // bank-six $8703 clears bit seven
    std::array<std::uint8_t, 16> object_byte_08{}; // bank-six terminal state
    std::array<std::uint8_t, 16> object_byte_09{}; // low nibble retained by $8703
    std::array<std::uint8_t, 16> object_byte_0a{}; // spawn scroll low byte
    std::array<std::uint8_t, 16> object_byte_0c{}; // record byte twelve, copied by $8475
    std::array<std::uint8_t, 16> object_byte_0d{}; // record byte thirteen, copied by $8475
    std::array<std::uint8_t, 16> object_byte_0e{}; // bank-six script frame cursor
    std::array<std::uint8_t, 16> object_type_codes{}; // record byte zero
    std::array<std::uint8_t, 16> object_y{}; // record byte one
    std::array<std::uint8_t, 16> object_x{}; // record byte two
    std::array<std::uint8_t, 16> object_packed_extent{}; // record byte fifteen
    std::array<std::uint8_t, 16> object_byte_0b{}; // special-hit byte eleven
    std::array<ActionHitbox, 3> player_hitboxes{}; // $0119, $011E, $0123
    std::uint8_t first_hitbox_oam_offset = 0; // $0122
    std::uint8_t second_hitbox_oam_offset = 0; // $0127
    std::uint8_t hit_flash_timer = 0; // $0114
    std::uint8_t attack_cooldown = 0; // $0115
    std::uint8_t base_palette_color = 0; // $0116
    std::uint8_t current_palette_color = 0; // $0153
    std::uint8_t player_health_counter = 0; // $0038
    std::uint8_t scene_selector = 0; // $0036
    std::uint8_t scene_end_work_34 = 0; // $0034
    std::uint8_t special_hit_marker = 0; // $0138
};

class RoomCodeZeroActionManager {
public:
    // Added-area admission after the actor/render pass, before native cursors.
    // The enclosing checked/owned interrupt supplies the failure contract.
    bool advance_wide_spawns(BootBus&,SpriteMotionManager&,AudioSequenceManager&,const BankSixFrameContext&);
    const RoomCodeZeroActionState& state() const noexcept { return state_; }
    void restore(const RoomCodeZeroActionState& state) noexcept { state_ = state; }
    void clear_enemy_damage() noexcept {state_.enemy_damage={};}
    void clear_scene_hit_flash() noexcept { state_.hit_flash_timer = 0; }
    void mirror_scene_hit_flash(BootBus& bus) const;
    // Phase two copies the live palette byte into the gameplay base color.
    // This manager owns both bytes once the room-action phase starts.
    void capture_base_palette(BootBus& bus);
    void begin_scene() noexcept {
        state_.wide_spawns={};
        state_.enemy_damage={};
        state_.scene_selector = 1;
        state_.special_hit_marker = 0;
        state_.active_object_count = 0;
    }
    void import_legacy_state(BootBus& bus);
    void export_legacy_state(BootBus& bus) const;

    // $FBE0: discard collision/contact bits from each active object while
    // retaining the lower five object-state bits.
    // Eight-bit Y wraps over the fifteen ordinary flags and physical $0404;
    // this differs from the following routines' low-byte header traversal.
    void clear_object_contact_flags(BootBus& bus);
    // $F804: compare three player hitboxes against active object records
    // and OR their contact bits into the object status flags.
    // Header Y/X read the named count/cursor owners, not their array caches.
    void scan_object_collisions(BootBus& bus);
    // $FA47: consume object hit markers, update their damage bytes and
    // queue sound $0D. A nonzero cooldown takes the short decrement path.
    void resolve_object_hits(BootBus& bus, AudioSequenceManager& audio);
    // $FA8E: age object damage bytes, consume contact markers, and hide
    // the selected OAM hitbox when a new contact starts.
    void advance_object_hit_reactions(BootBus& bus);
    // $F984: consume the first player-hit marker, apply ROM damage, or
    // enter the object-$27 special scene. Flash time gates the whole scan.
    void resolve_player_damage(BootBus& bus, AudioSequenceManager& audio);
    // $FB00: room-code-zero collision/action route. This calls the native
    // nested routines in the original order and replaces its callback.
    void advance_room_code_zero(BootBus& bus, AudioSequenceManager& audio,
                                std::uint8_t frame_counter,SpriteMotionManager* projectiles=nullptr);
    // $FC1A/$FD18: phase-specific hitboxes followed by the shared collision,
    // player-damage, object-reaction, and palette routines.
    void advance_room_code_one(BootBus& bus, AudioSequenceManager& audio,
                               std::uint8_t frame_counter,SpriteMotionManager* projectiles=nullptr);
    void advance_room_code_two(BootBus& bus, AudioSequenceManager& audio,
                               std::uint8_t frame_counter,SpriteMotionManager* projectiles=nullptr);
    // $FBFE: choose the color written into the $0153 palette staging byte.
    void select_palette_color(BootBus& bus, std::uint8_t frame_counter,
                              std::uint8_t primary_count_low);
    // Bank six $831C: apply the object-type resource tables to player
    // health and ammunition. Caller supplies the active typed player state.
    void apply_bank_six_resource_delta(BootBus& bus, SpriteMotionManager& sprites,
                                       std::uint8_t object_type);
    // Bank six $82F5/$8703: visit active object records, apply the resource
    // tables when byte six reaches a 16-tick boundary, and retire the object.
    void advance_bank_six_resource_records(BootBus& bus,
        SpriteMotionManager& sprites, AudioSequenceManager& audio);
    // $8010-$801C: resource, OAM allocation/dispatch, render, then spawn. This is a
    // semantic composition for ROM-backed tests. Do not call the legacy
    // callback after a non-Complete result: earlier passes have run already.
    BankSixBodyResult advance_bank_six_body(BootBus& bus,
        SpriteMotionManager& sprites, AudioSequenceManager& audio,
        const BankSixFrameContext& frame);
    // Execute the complete typed body on isolated RAM first. Dynamic
    // compaction/spawning is checked at its actual dispatch position.
    bool try_advance_bank_six_body(BootBus& bus, SpriteMotionManager& sprites,
        AudioSequenceManager& audio, const BankSixFrameContext& frame);
    // $8154/$81AA: after a spawn initializer returns, seed byte six from
    // the final record type and $81B9. Clone/cancel paths still run this tail.
    void finish_bank_six_spawn(BootBus& bus);
    // Read-only $82F5/$826E preflight. Accepts translated handlers that
    // cannot append another object. A frame context also admits later
    // reverse type-twenty-four objects whose script cannot reach $86CB.
    // The optional sprite state proves a crowded type-$16 allocation draw
    // fails before the object loop can append a child.
    bool supports_native_bank_six_objects(BootBus& bus,
                                           std::uint8_t frame_counter,
                                           const BankSixFrameContext* frame = nullptr,
                                           const SpriteMotionManager* sprites = nullptr) const;
    // Read-only preflight for $801F/$8117. It accepts a missing spawn or a
    // translated initializer when earlier records preserve count and markers.
    bool supports_aligned_bank_six_spawn(BootBus& bus,
                                         const BankSixFrameContext& frame,
                                         const SpriteMotionManager* sprites = nullptr) const;
    // Bank six $81E3-$8263: clear OAM allocations, rotate the starting
    // record, then reserve sprite-buffer space from $C347's initial offset.
    // Raw index bit four selects byte five instead of byte four through
    // ASL/ADC carry. Its nibble $F reaches $0400 rather than the page header.
    // High-bit types consume space, with the original byte/carry arithmetic.
    // Handler selection at $8264 and its native bodies are exposed below.
    // Returns CPU X at $8264. The first object handler inherits this value.
    std::uint8_t allocate_bank_six_object_oam(BootBus& bus,
                                             std::uint8_t room_dispatch_output);
    // $8264-$82A2: begin at record zero, skip inactive type indices, and
    // resolve the first bank-six object handler. Resume after that native
    // handler returns; advance_bank_six_body composes the enclosing pass.
    std::optional<BankSixObjectDispatch> begin_bank_six_object_dispatch(BootBus& bus);
    std::optional<BankSixObjectDispatch> resume_bank_six_object_dispatch(BootBus& bus);
    // Execute a ROM-selected $82A3 handler through its typed translation.
    // Atomic: false means an unknown handler or a metadata source requiring
    // stack/peripheral context. Typed owners and the bus remain unchanged.
    // Success also publishes cpu_x_after_object for the next dispatch.
    bool advance_bank_six_dispatched_object(BootBus& bus,
        SpriteMotionManager& sprites, AudioSequenceManager& audio,
        const BankSixObjectDispatch& dispatch, std::uint8_t coarse_scroll,
        std::uint8_t fine_scroll, std::uint8_t gameplay_phase,
        std::uint8_t frame_counter, std::uint8_t inherited_cpu_x);
    // Fixed-bank $C43D: compact the 16-byte object records after the
    // current $00 pointer, clear the trailing slot, and decrement $0301.
    void remove_bank_six_object(BootBus& bus);
    // Bank-six $8B08: remove the current record when its type's active bit
    // is clear; otherwise leave the dispatcher pointer in place.
    void finish_bank_six_object_update(BootBus& bus);
    // Bank-six $8A76 with fixed-bank $C3FC: project the current object's
    // scroll-relative position and refresh its ROM-template contact count.
    void advance_bank_six_object_projection(BootBus& bus,
        std::uint8_t coarse_scroll, std::uint8_t fine_scroll,
        std::uint8_t gameplay_phase);
    // $89A7 and the per-type table loaders through $8DD9: choose a script
    // from the object's direction bits and mirror the $02/$03 pointer.
    std::uint16_t select_bank_six_object_script(BootBus& bus,
        BankSixScriptTable table);
    // $89C0: read frame fields from the selected script into record bytes
    // eight and five. $8A66 saves the script length in $04, increments
    // byte 14, and returns that incremented cursor.
    void decode_bank_six_object_script_frame(BootBus& bus,
        std::uint16_t script_pointer);
    std::uint8_t advance_bank_six_object_script_cursor(BootBus& bus,
        std::uint16_t script_pointer);
    // $8BE6: keep an object's Y coordinate above the ground boundary.
    void clamp_bank_six_object_y(BootBus& bus);
    // $8B9C with shared $8A0A-$8A65 tail: choose the next movement bits
    // from the shared random sequence, screen bounds, and player Y.
    void choose_bank_six_object_direction(BootBus& bus,
        SpriteMotionManager& sprites);
    // $89DE/$8AF4: type-zero direction selection from room bounds,
    // scroll-packed world X, screen X, and the shared random sequence.
    void choose_bank_six_base_direction(BootBus& bus,
        SpriteMotionManager& sprites);
    // $8DE7: type-six direction bits from player X and one random byte.
    void choose_bank_six_type_six_direction(BootBus& bus,
        SpriteMotionManager& sprites);
    // $91A0: type-seven direction uses one random bit and resets cursor.
    void choose_bank_six_type_seven_direction(BootBus& bus,
        SpriteMotionManager& sprites);
    // $8932/$8AD9: apply one four-byte script frame to world X/Y and its
    // animation timer, honoring the ROM's per-slot frame gate.
    void advance_bank_six_script_motion(BootBus& bus,
        std::uint16_t script_pointer, std::uint8_t frame_counter);
    // $890F/$8B68/$8C43/$8CD7/$916F and the direct handlers at $981E,
    // $9989, $9F2D, $9F56, $A099, $A1F7, $A397, $A44C, $A5B0, and $A643:
    // compose the selected
    // handler's script, movement, projection, and inactive-object removal.
    // Direct handlers use the shared motion path without a Y clamp. Types
    // twenty-seven and thirty-two advance their cursor on timer expiry.
    // Returns false for other dispatcher targets.
    bool advance_bank_six_scripted_object(BootBus& bus,
        SpriteMotionManager& sprites, std::uint16_t handler_address,
        std::uint8_t coarse_scroll, std::uint8_t fine_scroll,
        std::uint8_t gameplay_phase, std::uint8_t frame_counter);
    // $90FF/$9674/$9687: conditional type-six projectile spawn. Returns
    // whether a record was created; this helper is called after $8B08.
    bool spawn_bank_six_type_six_projectile(BootBus& bus,
        AudioSequenceManager& audio);
    // $8DB3: type-six script update and optional projectile emission.
    void advance_bank_six_type_six_object(BootBus& bus,
        SpriteMotionManager& sprites, AudioSequenceManager& audio,
        std::uint8_t coarse_scroll, std::uint8_t fine_scroll,
        std::uint8_t gameplay_phase, std::uint8_t frame_counter);
    // $91C6/$92D3: type-nine update with frame-derived template variant.
    void advance_bank_six_type_nine_object(BootBus& bus,
        std::uint8_t coarse_scroll, std::uint8_t fine_scroll,
        std::uint8_t gameplay_phase, std::uint8_t frame_counter);
    // $939B: type-ten variant from frame bits and the direction byte.
    void update_bank_six_type_ten_variant(BootBus& bus,
        std::uint8_t frame_counter);
    // $93C1: conditional type-ten projectile emission after $8B08.
    bool spawn_bank_six_type_ten_projectile(BootBus& bus,
        SpriteMotionManager& sprites, AudioSequenceManager& audio);
    // $92EB: type-ten script update, projection, and projectile tail.
    void advance_bank_six_type_ten_object(BootBus& bus,
        SpriteMotionManager& sprites, AudioSequenceManager& audio,
        std::uint8_t coarse_scroll, std::uint8_t fine_scroll,
        std::uint8_t gameplay_phase, std::uint8_t frame_counter);
    // $9497/$95EE: type-eleven facing gates around script frame changes.
    void constrain_bank_six_type_eleven_facing(BootBus& bus);
    void reroll_bank_six_type_eleven_facing(BootBus& bus,
        SpriteMotionManager& sprites);
    // $9621: spawn a projectile for the type-eleven script milestones.
    bool spawn_bank_six_type_eleven_projectile(BootBus& bus,
        AudioSequenceManager& audio);
    // $945A: type-eleven script, motion, projection, and projectile tail.
    void advance_bank_six_type_eleven_object(BootBus& bus,
        SpriteMotionManager& sprites, AudioSequenceManager& audio,
        std::uint8_t coarse_scroll, std::uint8_t fine_scroll,
        std::uint8_t gameplay_phase, std::uint8_t frame_counter);
    // $975A: conditional three-record emission from type twelve.
    bool spawn_bank_six_type_twelve_clones(BootBus& bus,
        SpriteMotionManager& sprites);
    // $96B8: type-twelve script update and three-record tail.
    void advance_bank_six_type_twelve_object(BootBus& bus,
        SpriteMotionManager& sprites, std::uint8_t coarse_scroll,
        std::uint8_t fine_scroll, std::uint8_t gameplay_phase,
        std::uint8_t frame_counter);
    // $98AB: type fourteen's conditional, player-aimed $CF projectile.
    bool spawn_bank_six_type_fourteen_projectile(BootBus& bus,
        SpriteMotionManager& sprites);
    // $987F: script motion, projection, removal, then the projectile tail.
    void advance_bank_six_type_fourteen_object(BootBus& bus,
        SpriteMotionManager& sprites, std::uint8_t coarse_scroll,
        std::uint8_t fine_scroll, std::uint8_t gameplay_phase,
        std::uint8_t frame_counter);
    // $9A14: type sixteen expires after its last script frame. Live records
    // use the shared motion, projection, and inactive-removal chain.
    void advance_bank_six_type_sixteen_object(BootBus& bus,
        std::uint8_t coarse_scroll, std::uint8_t fine_scroll,
        std::uint8_t gameplay_phase, std::uint8_t frame_counter);
    // $9AB8: on every fourth frame, adjust type seventeen's world Y one
    // pixel toward the player's Y (equality selects the -1 path).
    void track_bank_six_type_seventeen_player_y(BootBus& bus,
        const SpriteMotionManager& sprites, std::uint8_t frame_counter);
    // $9AE3: restart the type-seventeen script and choose its horizontal
    // direction from the object flag, age, and player screen X.
    void reset_bank_six_type_seventeen_direction(BootBus& bus,
        const SpriteMotionManager& sprites);
    // $9BD3: advance the low-nibble satellite counter and clear the
    // selected satellite's damage byte while preserving the high nibble.
    void retire_bank_six_type_seventeen_satellite(BootBus& bus);
    // $9BF6: when this source is left of the scroll position, compact it
    // away and clear bit six on four following satellite records.
    void cull_bank_six_type_seventeen_satellites(BootBus& bus,
        std::uint8_t coarse_scroll, std::uint8_t fine_scroll);
    // $9B27: place four satellites around the source using the ROM's
    // twelve-step offset table, including fine-X carry and borrow.
    void position_bank_six_type_seventeen_satellites(BootBus& bus);
    // $9A84: compose script motion, vertical tracking, projection, and
    // satellite maintenance for bank-six object type $11.
    void advance_bank_six_type_seventeen_object(BootBus& bus,
        SpriteMotionManager& sprites, std::uint8_t coarse_scroll,
        std::uint8_t fine_scroll, std::uint8_t gameplay_phase,
        std::uint8_t frame_counter);
    // $9C1E: type eighteen projects records with bit six set and removes
    // records without it. The handler has no script or shared removal tail.
    void advance_bank_six_type_eighteen_object(BootBus& bus,
        std::uint8_t coarse_scroll, std::uint8_t fine_scroll,
        std::uint8_t gameplay_phase);
    // $9C55: frame-gated type-$D7 projectile with two random X paths.
    bool spawn_bank_six_type_twenty_two_projectile(BootBus& bus,
        SpriteMotionManager& sprites, std::uint8_t frame_counter);
    // $9C2E: fixed script $9C50, motion/projection/removal, then spawn.
    void advance_bank_six_type_twenty_two_object(BootBus& bus,
        SpriteMotionManager& sprites, std::uint8_t coarse_scroll,
        std::uint8_t fine_scroll, std::uint8_t gameplay_phase,
        std::uint8_t frame_counter);
    // $9CD5: type twenty-three uses fixed script $9CFD and removes the
    // record when its projected screen Y reaches $F0.
    void advance_bank_six_type_twenty_three_object(BootBus& bus,
        std::uint8_t coarse_scroll, std::uint8_t fine_scroll,
        std::uint8_t gameplay_phase, std::uint8_t frame_counter);
    // $86CB: turn a type-$18 object into a type-$D0 projectile and queue
    // sound $10 with the X register inherited by the ROM call site.
    void transform_bank_six_type_twenty_four(BootBus& bus,
        AudioSequenceManager& audio, std::uint8_t inherited_cpu_x);
    // $9D81/$9DE5: direction/transform decision and frame variant.
    void update_bank_six_type_twenty_four_ai(BootBus& bus,
        SpriteMotionManager& sprites, AudioSequenceManager& audio,
        std::uint8_t inherited_cpu_x);
    void update_bank_six_type_twenty_four_variant(BootBus& bus,
        std::uint8_t frame_counter);
    // $9D24: script motion, AI, projection, variant, and removal tail.
    void advance_bank_six_type_twenty_four_object(BootBus& bus,
        SpriteMotionManager& sprites, AudioSequenceManager& audio,
        std::uint8_t coarse_scroll, std::uint8_t fine_scroll,
        std::uint8_t gameplay_phase, std::uint8_t frame_counter,
        std::uint8_t inherited_cpu_x);
    // $A316/$A2FC: reset facing at script expiry and align it on the
    // decoded frame, using the player's screen X.
    void reset_bank_six_type_thirty_one_direction(BootBus& bus,
        const SpriteMotionManager& sprites);
    void align_bank_six_type_thirty_one_direction(BootBus& bus,
        const SpriteMotionManager& sprites);
    // $A338: rare frame/random gated type-$E0 projectile.
    bool spawn_bank_six_type_thirty_one_projectile(BootBus& bus,
        SpriteMotionManager& sprites, std::uint8_t frame_counter);
    // $A24A: script, direction, projection, and projectile tail.
    void advance_bank_six_type_thirty_one_object(BootBus& bus,
        SpriteMotionManager& sprites, AudioSequenceManager& audio,
        std::uint8_t coarse_scroll, std::uint8_t fine_scroll,
        std::uint8_t gameplay_phase, std::uint8_t frame_counter,
        std::uint8_t inherited_cpu_x);
    // $A5F5: type thirty-seven loops fixed script $A621; $A636 resets
    // its cursor and timer at the script boundary.
    void advance_bank_six_type_thirty_seven_object(BootBus& bus,
        std::uint8_t coarse_scroll, std::uint8_t fine_scroll,
        std::uint8_t gameplay_phase, std::uint8_t frame_counter);
    // $9EB1: conditional $DA spawn from type twenty-five. The call to
    // $C22C queues sound $36 with the random-table index left in X.
    bool spawn_bank_six_type_twenty_five_projectile(BootBus& bus,
        SpriteMotionManager& sprites, AudioSequenceManager& audio);
    // $9E05: script expiry chooses a new direction before motion and spawn.
    void advance_bank_six_type_twenty_five_object(BootBus& bus,
        SpriteMotionManager& sprites, AudioSequenceManager& audio,
        std::uint8_t coarse_scroll, std::uint8_t fine_scroll,
        std::uint8_t gameplay_phase, std::uint8_t frame_counter);
    // $A15D: conditional $DE projectile with facing-dependent world X.
    bool spawn_bank_six_type_twenty_nine_projectile(BootBus& bus,
        SpriteMotionManager& sprites, AudioSequenceManager& audio);
    // $A0C2: script expiry rerolls direction before the shared update tail.
    void advance_bank_six_type_twenty_nine_object(BootBus& bus,
        SpriteMotionManager& sprites, AudioSequenceManager& audio,
        std::uint8_t coarse_scroll, std::uint8_t fine_scroll,
        std::uint8_t gameplay_phase, std::uint8_t frame_counter);
    // $A53E: conditional type-$E4 projectile using the source variant.
    bool spawn_bank_six_type_thirty_five_projectile(BootBus& bus,
        SpriteMotionManager& sprites, AudioSequenceManager& audio);
    // $A467: script expiry rerolls direction before motion and spawning.
    void advance_bank_six_type_thirty_five_object(BootBus& bus,
        SpriteMotionManager& sprites, AudioSequenceManager& audio,
        std::uint8_t coarse_scroll, std::uint8_t fine_scroll,
        std::uint8_t gameplay_phase, std::uint8_t frame_counter);
    // Fixed-bank $C309/$C355/$C3FC: clear the phase's object OAM range,
    // resolve ordered CPU metadata and draw clipped sprites. Object-page
    // spill updates typed records; unsupported sources reject atomically.
    // Success returns CPU X after clearing/drawing, used by banked callers.
    std::optional<std::uint8_t> render_bank_six_objects(BootBus& bus, std::uint8_t room_dispatch_output,
                                 std::uint8_t gameplay_phase);
    // Execute the same renderer on isolated state, including OAM clearing.
    bool supports_object_rendering(BootBus& bus, std::uint8_t gameplay_phase) const;
    // Bank six $80D8-$8116: scan the current room's four-byte spawn entries
    // and update the cursors used by the left/right entry checks at $8055.
    void refresh_bank_six_spawn_cursors(BootBus& bus, std::uint8_t active_room,
                                        std::uint8_t coarse_scroll,
                                        std::uint8_t fine_scroll);
    // Bank six $801F-$8153: choose a spawn entry, reject existing markers,
    // reserve one of nine object slots, and resolve its type handler.
    // The returned handler is translated by initialize_bank_six_spawn.
    std::optional<BankSixSpawnDispatch> prepare_bank_six_spawn(
        BootBus& bus, std::uint8_t active_room, std::uint8_t coarse_scroll,
        std::uint8_t fine_scroll, std::uint8_t player_x,
        std::uint8_t gameplay_phase, std::uint8_t held_buttons);
    // Twenty-two native $8158 targets, classified by BankSixSpawnHandler.
    // The selected code determines the resulting type; the raw list byte
    // still supplies entry X. Unknown targets, invalid reserved slots or
    // missing audio on a taken sound path reject before initializer stores.
    // The caller supplies input/frame state sampled outside this manager.
    bool initialize_bank_six_spawn(BootBus& bus, SpriteMotionManager& sprites,
                                   const BankSixSpawnDispatch& dispatch,
                                   std::uint8_t coarse_scroll,
                                   std::uint8_t fine_scroll,
                                   std::uint8_t held_buttons = 0,
                                   AudioSequenceManager* audio = nullptr,
                                   std::uint8_t frame_counter = 0);

private:
    bool has_world_target(std::uint16_t record) const noexcept {
        return actor_viewport_.view.extended && record>=0x0310 && record<=0x03f0 && !(record&15);
    }
    // Player minus actor X. Byte-sized projection is retained for the checked
    // native contract; extended frames compare owned world positions.
    int player_horizontal_offset(BootBus&,const SpriteMotionManager&,
        std::uint16_t record,std::uint8_t projected_x) const;
    void resolve_world_projectile_hits(BootBus&,SpriteMotionManager&,
        const std::array<std::uint8_t,16>& before_aging,std::uint8_t frame_counter);
    void scan_flight_contacts(BootBus&,const SpriteMotionManager&);
    bool advance_bank_six_dispatched_object_unchecked(BootBus& bus,
        SpriteMotionManager& sprites, AudioSequenceManager& audio,
        const BankSixObjectDispatch& dispatch, std::uint8_t coarse_scroll,
        std::uint8_t fine_scroll, std::uint8_t gameplay_phase,
        std::uint8_t frame_counter, std::uint8_t inherited_cpu_x);
    bool can_finish_bank_six_dispatch(BootBus& bus,
        const SpriteMotionManager& sprites, const AudioSequenceManager& audio,
        const BankSixObjectDispatch& dispatch, const BankSixFrameContext& frame,
        std::uint8_t cpu_x) const;
    std::uint8_t read_object_data(BootBus& bus, std::uint16_t base, std::uint8_t offset);
    bool append_bank_six_projectile(BootBus& bus,
        AudioSequenceManager& audio, std::uint16_t source,
        std::uint8_t y_offset, std::uint8_t right_delta,
        std::uint8_t left_direction_bit);
    void write_bank_six_direction(BootBus& bus, std::uint16_t record,
                                  std::uint8_t movement);
    std::uint8_t read_object_memory(BootBus& bus, std::uint16_t address) const;
    std::optional<std::uint8_t> render_objects_unchecked(BootBus& bus,
        std::uint8_t render_class, std::uint8_t gameplay_phase);
    void write_object_memory(BootBus& bus, std::uint16_t address,
                             std::uint8_t value);
    std::optional<BankSixObjectDispatch> select_bank_six_object_dispatch(BootBus& bus);
    std::array<std::uint8_t, 16> object_record(std::uint8_t slot) const noexcept;
    void write_object_record_byte(BootBus& bus, std::uint8_t slot,
                                  std::uint8_t field, std::uint8_t value);
    void clone_bank_six_spawn(BootBus& bus, SpriteMotionManager& sprites,
                              std::uint8_t slot);
    void prepare_primary_hitbox(BootBus& bus, std::uint8_t frame_counter,
                                std::uint8_t packed_extent);
    void prepare_auxiliary_hitboxes(BootBus& bus, std::uint8_t first_oam_offset);
    void advance_shared_collision_tail(BootBus& bus, AudioSequenceManager& audio,
                                       std::uint8_t frame_counter,SpriteMotionManager* projectiles=nullptr);
    BankSixBodyResult advance_bank_six_body_impl(BootBus& bus,
        SpriteMotionManager& sprites, AudioSequenceManager& audio,
        const BankSixFrameContext& frame, bool require_safe_rendering);
    std::uint8_t next_bank_six_random(BootBus& bus, SpriteMotionManager& sprites);
    // Transient register context, initialized at every object-dispatch entry.
    // Helpers update it where the ROM changes X. Public calls are atomic;
    // only the published return value above belongs to persistent snapshots.
    std::uint8_t dispatch_cpu_x_ = 0;
    bool object_sources_valid_ = true; // Transient admission result, never serialized.
    bool check_object_sources_ = false; // Scoped to checked dispatch/body composition.
    RoomCodeZeroActionState state_{};
    ActorViewport actor_viewport_{}; // Scoped per bank-six update, not persistent state.
    bool flight_target_=false; // Derived per frame; never serialized.
};

} // namespace golgo13::decomp
