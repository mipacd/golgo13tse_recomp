#pragma once

#include "boot.hpp"
#include "sprite_motion.hpp"
#include "room_palette.hpp"

#include <array>
#include <cstdint>

namespace golgo13::decomp {

class RoomManager;
class GameplayVitalsManager;
class AudioSequenceManager;
class HudManager;
class OpeningEngineManager;
class PhaseManager;

// The caller selects the original $811B raster split or $815F return epilogue.
// RoomReturn includes its early audio tick and $818E handoff, not that epilogue.
enum class PanZoomExitRoute : std::uint8_t { RasterSplit, InterruptReturn, RoomReturn };
struct PanZoomExitResult {
    PanZoomExitRoute route = PanZoomExitRoute::RasterSplit;
    std::uint8_t cpu_x = 0;
};

// $8A1B expands ten-byte records, or three-byte $44/$45 records, into
// sixteen-byte live objects. Projection names follow bank-one $AA03;
// see fceux_pan_zoom_objects.md for capture corroboration and stale fields.
struct PanZoomObject {
    std::uint8_t type = 0;
    // Projection failure can retain these coordinates; type bit 7 is separate.
    // OAM offsets can repeat and are not stable object identities.
    std::uint8_t screen_y = 0, screen_x = 0, oam_offset = 0;
    std::uint8_t sprite_count_flags = 0, graphic_index = 0;
    std::uint8_t hits_remaining = 0, action_state = 0, animation_wait = 0;
    std::uint8_t world_x_page_flags = 0, world_x_offset = 0, world_y = 0;
    // Handler-owned aliases: type six packs return page/X in $0C and a
    // delay in $0D; type seven uses return X and delay/return Y. Other
    // types use marker counters or motion anchors; see the handler notes.
    std::array<std::uint8_t, 2> work_0c_0d{};
    std::uint8_t state_byte_0e = 0, packed_extent = 0;
    EnemyDamageState enemy_damage{}; // Native state, not a ROM record byte.
    std::uint8_t byte(unsigned offset) const noexcept;
    void set_byte(unsigned offset, std::uint8_t value) noexcept;
};

struct PanZoomState {
    // Raw shared $17; shipped rooms are $50-$69. Table indices wrap
    // independently, while room-specific branches retain this full byte.
    std::uint8_t room = 0;
    std::uint8_t phase = 0; // shared $14; setup $10, captured action $13
    std::uint16_t background_stream = 0; // $2C/$2D
    std::uint8_t palette_high = 0, palette_low = 0; // $0111/$0112
    std::uint8_t chr_bank_zero = 0, chr_bank_one = 0; // logical $F9/$FA
    std::array<SpriteRecord, 64> sprites{}; // CPU DMA source $0200-$02FF
    std::array<PanZoomObject, 15> objects{}; // $0310-$03FF
    // $0400-$040F: allocation indexing and $AFE3 hit stores can reach past
    // the last active slot. This is shared allocation/hit scratch.
    // This retained scratch is not a sixteenth active object. In other
    // bank contexts these bytes belong to encounter/scene control state.
    PanZoomObject overflow_record{};
    // $0410-$048F: retained scene work while the pan/zoom owner is active.
    // Wrapped $C43D compaction can copy/clear it. Other bank contexts give
    // these bytes encounter/PPU meanings; this is not another object array.
    std::array<std::uint8_t, 128> retained_scene_work{};
    std::uint8_t reserved_49f = 0; // $049F, between countdown and target fields
    // $04E0-$059F: retained banked work reached by raw $B0EF counter indices.
    // Indices below $40 share the existing control/HUD fields at $04A0-$04DF.
    std::array<std::uint8_t, 192> target_counter_spill{};
    std::uint8_t object_count = 0; // $0301
    std::uint8_t render_class = 0, object_dispatch_cursor = 0; // $0300/$0302
    std::uint16_t object_handler = 0; // $0304/$0305
    std::uint8_t object_list_work = 0; // $0303, reset by $89E2
    // $0306-$030F, retained object-page header scratch. Crowded $ABE0
    // splits address the header as a record through a low-byte pointer wrap.
    std::array<std::uint8_t, 10> object_header_work{};
    std::uint8_t impact_active = 0; // bank-one $35, one active $C1 impact marker
    std::array<std::uint8_t, 32> palette{}; // CPU palette buffer $0140-$015F
    std::uint8_t exit_stage = 0; // $0495, reset by $89E2
    std::uint8_t exit_frame = 0; // $0496, also seeded by the final variant
    std::uint8_t special_variant = 0; // $04AA, room-$69 branch gate
    std::uint8_t special_work_ab = 0, special_work_ac = 0;
    std::uint8_t countdown_frame = 0; // $049A, sixty ticks per countdown step
    std::array<std::uint8_t, 3> countdown_digits{}; // $049B-$049D, low to high
    std::uint8_t countdown_remaining = 0; // $049E
    std::uint8_t failure_status = 0, work_ad = 0; // $0497/$04AD
    std::uint8_t health_warning_latch = 0, target_hud_request = 0; // $04A9/$04A8
    std::uint8_t failure_frame = 0, failure_work_499 = 0; // $0498/$0499
    struct Shot {
        // Stage can remain four after state becomes zero (two supplied saves).
        std::uint8_t state = 0, stage = 0, duration = 0; // $0490-$0492
    } shot{};
    struct HitBox {
        std::uint8_t mask = 0, y = 0, x = 0, packed_extent = 0; // $0119-$011C
        // Shared $08/$09. $08 is also the horizontal window's final X in
        // normal entrant admission; retain the alias in snapshots.
        std::uint8_t end_y = 0, end_x = 0;
    } hit_box{};
    std::uint16_t saved_ammunition = 0; // $04AE/$04AF
    std::array<std::uint8_t, 8> target_codes{}; // $04A0-$04A7
    std::array<std::uint8_t, 48> hud_tiles{}; // $04B0-$04DF
    // Decoder scratch, retained for exact semantic continuation/export.
    std::uint16_t source = 0, destination = 0, literal = 0; // $00-$03/$06-$07
    std::uint8_t records_remaining = 0, packed_coordinate = 0; // $04/$05
    struct Camera {
        std::uint8_t pending_upload = 0; // $15
        std::uint8_t coarse = 0, fine = 0, vertical = 0; // $18-$1A
        std::uint8_t slow = 0; // $0101, zero moves two pixels, nonzero one
        // Shared $0493/$0494: camera work, then shot Y/X anchors in $B013.
        // Preserve aliasing: these are not independent persisted shot fields.
        std::uint8_t delta_y = 0, delta_x = 0;
        // $FC: committed vertical PPU scroll shadow, distinct from the
        // current $1A camera position. Type seven tests it before re-entry.
        std::uint8_t ppu_vertical_shadow = 0;
    } camera{};
    RoomPaletteState scroll_cache{};
    // Native interrupt continuation only, not a hardware CPU snapshot.
    bool cpu_x_known = false;
    std::uint8_t cpu_x_after_interrupt = 0;
};

class PanZoomManager {
public:
    void clear_enemy_damage() noexcept {
        for(auto& object:state_.objects)object.enemy_damage={};
        state_.overflow_record.enemy_damage={};
    }
    const PanZoomState& state() const noexcept { return state_; }
    void restore(const PanZoomState& state) noexcept { state_ = state; }
    void import_legacy_state(BootBus& bus);
    void export_legacy_state(BootBus& bus) const;
    // Preview the ordered setup prefix, including mutable CPU data streams.
    bool supports_setup(BootBus& bus) const;
    void begin_setup(BootBus& bus, std::uint16_t ammunition);
    // $827E: four-byte bank-two descriptor; this is not a bank-zero record.
    void select_room_descriptor(BootBus& bus);
    // $8211: blanking, descriptor, palette, CPU sprite template and PPU clear.
    bool initialize_scene(BootBus& bus, RoomManager& rooms);
    // $89E2: expand the selected object list. Return the surviving CPU X
    // for the caller's sound queue, including room $69's two RNG calls.
    std::optional<std::uint8_t> initialize_objects(BootBus& bus, SpriteMotionManager& sprites);
    // $8A0F: expand the count-prefixed CPU stream into the current $03xx
    // destination. Source index and destination low byte wrap independently.
    // Unsupported source reads decline atomically; success returns CPU X.
    std::optional<std::uint8_t> decode_object_stream(BootBus& bus,
        SpriteMotionManager& sprites, std::uint8_t incoming_cpu_x);
    // $8609: three HUD tile rows and eight target codes; room $69 returns.
    void initialize_targets(BootBus& bus);
    // $C5FF: camera/reticle movement, preserving byte wrapping and write order.
    void move_camera(BootBus& bus, std::uint8_t held);
    // $C85F: three scroll-position sprites; does not alter camera position.
    void update_scroll_indicators(BootBus& bus);
    // $90B0: consume one queued target-HUD change at $04A8.
    void advance_target_hud(BootBus& bus);
    // $837A / $C5AC: complete entry scroll frame, including deferred tiles.
    bool advance_entry_scroll(BootBus& bus, RoomPaletteManager& palette);
    // $C5AC: live camera/PPU work; $C85F always finishes with CPU X=$0C.
    bool advance_camera_rendering(BootBus& bus, RoomPaletteManager& palette,
                                  std::uint8_t held);
    // $811B-$8159: sprite-zero split, temporary physical CHR one = five.
    void finish_activation_raster(BootBus& bus);
    // Live bank-two helpers; the enclosing phase-$13 object engine remains
    // separate. CPU X is explicit because sound calls inherit it.
    std::uint8_t apply_object_damage(BootBus& bus, GameplayVitalsManager& vitals,
                                     std::uint8_t incoming_cpu_x);
    void advance_health_warning(BootBus& bus, const GameplayVitalsManager& vitals,
                                 AudioSequenceManager& audio, std::uint8_t incoming_cpu_x);
    std::uint8_t advance_special_countdown(BootBus& bus, std::uint8_t incoming_cpu_x);
    // $8488: room-$69 list replacement and final-variant descent/exit seed.
    std::optional<std::uint8_t> advance_special_variant(BootBus& bus,
        SpriteMotionManager& sprites, AudioSequenceManager& audio,
        std::uint8_t frame, std::uint8_t incoming_cpu_x);
    // $87AC/$886A: retain scratch and blink the last-target direction sprite.
    void update_last_target_direction(BootBus& bus, std::uint8_t frame);
    // $80CB-$8109 after the controller poll. RoomReturn requests the audio
    // tick and $818E handoff from the scene controller.
    PanZoomExitResult advance_exit_delay(BootBus& bus, AudioSequenceManager& audio,
        std::uint8_t incoming_cpu_x);
    // $810C-$8118: clear the failure latch and disable visible rendering.
    void finish_failure_return(BootBus& bus);
    // $818E: schedule the bank-zero return without changing physical PRG.
    void schedule_room_return(BootBus& bus, RoomManager& rooms, PhaseManager& phases,
        OpeningEngineManager& opening);
    std::uint8_t advance_failure(BootBus& bus, GameplayVitalsManager& vitals,
                                 SpriteMotionManager& sprites, HudManager& hud,
                                 AudioSequenceManager& audio, OpeningEngineManager& opening,
                                 std::uint8_t frame, std::uint8_t incoming_cpu_x);
    // Bank-one $8D00-$8D80: rotating OAM assignment before dispatch.
    // Every byte count is defined; physical record reads can reach $0400.
    std::uint8_t allocate_object_oam(BootBus& bus);
    // $AA03: screen projection and $C3FC image/header selection. The current
    // $00/$01 selects an aligned header/object/overflow record in $0300-$0400.
    // Graphics data can alias prior projection stores; rejection is atomic.
    std::optional<std::uint8_t> project_object(BootBus& bus);
    // $B013/$B09C: fire/start, duration stages, relative shot sprites.
    // Frame sources resolve CPU wrap/RAM mirrors and read after each write;
    // unsupported stack/peripheral sources reject through isolated preflight.
    std::optional<std::uint8_t> advance_shot_animation(BootBus& bus,
        SpriteMotionManager& sprites, AudioSequenceManager& audio,
        std::uint8_t pressed, std::uint8_t incoming_cpu_x);
    // Bank-one $AD82: byte-count traversal with low-byte pointer wrap onto
    // the page header. Zero visits 256 records; every count is defined.
    std::uint8_t mark_object_hits(BootBus& bus);
    // Shared $C43D in the pan/zoom context. An aligned $0300-$03F0 source
    // admits every byte count; copy/clear may reach named state at $04DF.
    // Other source pointers decline before writes.
    bool remove_selected_object(BootBus& bus);
    // Bank-one $B0EF: resolve the raw HUD request through $B139, update the
    // indexed byte and publish status. Every request/index byte is defined.
    std::uint8_t advance_target_hud_request(BootBus& bus);
    // $AF6E/$AB27: ordinary/special-room responses to marked object hits.
    // The count controls visits; physical page records wrap through the
    // header. Aligned compaction uses the complete typed transfer range;
    // unknown special-handler targets retain rejection.
    std::optional<std::uint8_t> resolve_object_hits(BootBus& bus,
        GameplayVitalsManager& vitals, SpriteMotionManager& sprites,
        std::uint8_t frame, std::uint8_t incoming_cpu_x);
    // Complete bank-one $AF00, including $B013, hit marking and responses.
    std::optional<std::uint8_t> advance_shot_frame(BootBus& bus,
        GameplayVitalsManager& vitals, SpriteMotionManager& sprites,
        AudioSequenceManager& audio, std::uint8_t pressed,
        std::uint8_t frame, std::uint8_t incoming_cpu_x);
    // Shared bank-one $A957/$9ABA script interpreter. The current $00/$01
    // selects the object; $02/$03 selects its count-prefixed CPU data source.
    std::optional<std::uint8_t> advance_object_script(BootBus& bus,
        std::uint8_t frame, std::uint8_t incoming_cpu_x, bool decrement_wait);
    // Table-selected handler for the current object. Native coverage is
    // documented in callback_inventory.md; unknown targets reject.
    std::optional<std::uint8_t> advance_object(BootBus& bus,
        AudioSequenceManager& audio, SpriteMotionManager& sprites, const RoomManager& rooms,
        std::uint8_t frame, std::uint8_t incoming_cpu_x);
    // Complete $8D00 allocation/dispatch pass for supported object handlers.
    std::optional<std::uint8_t> advance_objects(BootBus& bus,
        AudioSequenceManager& audio, SpriteMotionManager& sprites, const RoomManager& rooms,
        std::uint16_t ammunition,
        std::uint8_t frame);
    void remember_interrupt_cpu_x(std::uint8_t value) noexcept {
        state_.cpu_x_known = true; state_.cpu_x_after_interrupt = value;
    }
    void forget_interrupt_cpu_x() noexcept { state_.cpu_x_known = false; }

private:
    std::optional<std::uint8_t> decode_object_list_unchecked(BootBus& bus, SpriteMotionManager& sprites,
        std::uint8_t incoming_cpu_x);
    std::optional<std::uint8_t> initialize_objects_unchecked(BootBus& bus, SpriteMotionManager& sprites);
    bool initialize_scene_unchecked(BootBus& bus, RoomManager& rooms);
    std::optional<std::uint8_t> advance_special_variant_unchecked(BootBus& bus,
        SpriteMotionManager& sprites, AudioSequenceManager& audio,
        std::uint8_t frame, std::uint8_t incoming_cpu_x);
    std::optional<std::uint8_t> advance_object_script_unchecked(BootBus& bus,
        std::uint8_t frame, std::uint8_t incoming_cpu_x, bool decrement_wait);
    std::optional<std::uint8_t> script_byte(BootBus& bus, std::uint8_t offset) const;
    bool load_object_script_frame(BootBus& bus, unsigned slot);
    std::optional<bool> next_object_script_stage(BootBus& bus, unsigned slot);
    std::optional<std::uint8_t> advance_object_unchecked(BootBus& bus,
        AudioSequenceManager& audio, SpriteMotionManager& sprites, const RoomManager& rooms,
        std::uint8_t frame, std::uint8_t incoming_cpu_x, bool preflight);
    std::optional<std::uint8_t> advance_objects_unchecked(BootBus& bus,
        AudioSequenceManager& audio, SpriteMotionManager& sprites, const RoomManager& rooms,
        std::uint16_t ammunition, std::uint8_t frame, bool preflight);
    // One $8D8B-$8DB9 visit. False means the live cursor/count comparison
    // finished; nullopt means the selected handler is not supported.
    std::optional<bool> step_object_dispatch(BootBus& bus,
        AudioSequenceManager& audio, SpriteMotionManager& sprites, const RoomManager& rooms,
        std::uint8_t frame, std::uint8_t& cpu_x, bool preflight);
    bool can_finish_wrapped_dispatch(BootBus& bus,
        const AudioSequenceManager& audio, const SpriteMotionManager& sprites,
        const RoomManager& rooms, std::uint8_t frame, std::uint8_t cpu_x) const;
    std::optional<std::uint8_t> advance_special_object(BootBus& bus, std::uint16_t target,
        unsigned slot, AudioSequenceManager& audio, SpriteMotionManager& sprites,
        const RoomManager& rooms, std::uint8_t frame, std::uint8_t cpu_x, bool preflight);
    std::uint8_t spawn_object_burst(BootBus& bus, unsigned slot, AudioSequenceManager& audio,
        std::uint8_t& cpu_x);
    void change_repositioning_action(BootBus& bus, unsigned slot, SpriteMotionManager& sprites);
    std::optional<std::uint8_t> activate_impact_object(BootBus& bus, AudioSequenceManager& audio,
        const RoomManager& rooms, std::uint8_t cpu_x, bool preflight);
    std::optional<std::uint8_t> spawn_impact_object(BootBus& bus, AudioSequenceManager& audio,
        const RoomManager& rooms, std::uint8_t cpu_x, bool preflight);
    bool restore_impact_palette(BootBus& bus, const RoomManager& rooms, bool preflight);
    std::optional<std::uint8_t> advance_linked_palette_object(BootBus& bus, std::uint16_t target,
        unsigned slot, AudioSequenceManager& audio, SpriteMotionManager& sprites,
        const RoomManager& rooms, std::uint8_t frame, std::uint8_t cpu_x, bool preflight);
    std::optional<std::uint8_t> spawn_impact_at_object(BootBus& bus, unsigned slot,
        AudioSequenceManager& audio, const RoomManager& rooms, std::uint8_t cpu_x, bool preflight);
    void write_variant_palette(BootBus& bus, const std::array<std::uint8_t, 3>& colours);
    std::optional<std::uint8_t> advance_normal_entrant(BootBus& bus, std::uint16_t target,
        unsigned slot, AudioSequenceManager& audio, SpriteMotionManager& sprites,
        const RoomManager& rooms, std::uint8_t frame, std::uint8_t cpu_x, bool preflight);
    void set_camera_window_point(BootBus& bus);
    void reposition_normal_entrant(BootBus& bus, unsigned slot,
        SpriteMotionManager& sprites, std::uint8_t& cpu_x);
    bool admit_normal_entrant(BootBus& bus, unsigned slot, std::uint8_t left_offset,
        SpriteMotionManager& sprites, std::uint8_t& cpu_x);
    bool allocate_normal_projectile(BootBus& bus, unsigned slot, SpriteMotionManager& sprites,
        std::uint8_t& cpu_x);
    void spawn_normal_projectile(BootBus& bus, unsigned slot, SpriteMotionManager& sprites,
        std::uint8_t& cpu_x);
    bool spawn_projectile_from_deltas(BootBus& bus, unsigned slot, SpriteMotionManager& sprites,
        std::uint8_t& cpu_x);
    bool spawn_scatter_projectile(BootBus& bus, unsigned slot, SpriteMotionManager& sprites,
        std::uint8_t& cpu_x);
    std::optional<std::uint8_t> advance_scripted_actor(BootBus& bus, std::uint16_t target,
        unsigned slot, AudioSequenceManager& audio, SpriteMotionManager& sprites,
        const RoomManager& rooms, std::uint8_t frame, std::uint8_t cpu_x, bool preflight);
    std::optional<std::uint8_t> advance_returning_actor(BootBus& bus, std::uint16_t target,
        unsigned slot, AudioSequenceManager& audio, SpriteMotionManager& sprites,
        const RoomManager& rooms, std::uint8_t frame, std::uint8_t cpu_x, bool preflight);
    // Private callers validate slot <= 15. Following-hit operations and
    // crowded compaction may address slot fifteen beyond the active array.
    PanZoomObject& physical_object_record(unsigned slot);
    // Ordinary slots 0..14, retained scratch slot 15, and a named header
    // location. This header tag is never an index into the object array.
    static constexpr unsigned header_object_slot = 16;
    struct ObjectRecordView {
        const PanZoomManager& owner;
        unsigned slot;
        std::uint8_t byte(unsigned offset) const {
            return owner.page_record_byte(slot == header_object_slot ? 0 : slot + 1, offset);
        }
        std::uint8_t type() const { return byte(0); }
        std::uint8_t screen_y() const { return byte(1); }
        std::uint8_t screen_x() const { return byte(2); }
        std::uint8_t oam_offset() const { return byte(3); }
        std::uint8_t sprite_count_flags() const { return byte(4); }
        std::uint8_t graphic_index() const { return byte(5); }
        std::uint8_t hits_remaining() const { return byte(6); }
        std::uint8_t action_state() const { return byte(7); }
        std::uint8_t animation_wait() const { return byte(8); }
        std::uint8_t world_x_page_flags() const { return byte(9); }
        std::uint8_t world_x_offset() const { return byte(10); }
        std::uint8_t world_y() const { return byte(11); }
        std::uint8_t work_0c_0d(unsigned index) const { return byte(12 + index); }
        std::uint8_t state_byte_0e() const { return byte(14); }
        std::uint8_t packed_extent() const { return byte(15); }
    };
    ObjectRecordView object_record_view(unsigned slot) const { return {*this, slot}; }
    // Callers first validate an aligned pointer in the physical $0300 page.
    unsigned selected_object_slot() const noexcept {
        return state_.source == 0x300 ? header_object_slot : (state_.source - 0x310) / 16;
    }
    // Page record zero is the header; 1-15 are active storage and 16 is
    // retained $0400 scratch. Compaction also uses records 17-29 for retained
    // scene work and named control/HUD fields through $04DF.
    std::uint8_t page_record_byte(unsigned record, unsigned offset) const;
    void store_page_record_byte(BootBus& bus, unsigned record, unsigned offset,
        std::uint8_t value);
    std::uint8_t compaction_tail_byte(unsigned offset) const;
    void store_compaction_tail_byte(BootBus& bus, unsigned offset, std::uint8_t value);
    std::uint8_t target_counter_byte(std::uint8_t index) const;
    std::optional<std::uint8_t> project_object_unchecked(BootBus& bus);
    void store_target_counter_byte(BootBus& bus, std::uint8_t index, std::uint8_t value);
    void store_object_byte(BootBus& bus, unsigned slot, unsigned offset, std::uint8_t value);
    void store_work_byte(BootBus& bus, unsigned offset, std::uint8_t value);
    void make_page_hit_effect(BootBus& bus, unsigned record, std::uint8_t wait);
    void make_following_page_hit_effect(BootBus& bus, unsigned record);
    std::uint8_t reward_hit(BootBus& bus, GameplayVitalsManager& vitals,
        SpriteMotionManager& sprites, std::uint8_t type);
    std::optional<std::uint8_t> resolve_object_hits_unchecked(BootBus& bus,
        GameplayVitalsManager& vitals, SpriteMotionManager& sprites,
        std::uint8_t frame, std::uint8_t incoming_cpu_x);
    std::optional<std::uint8_t> resolve_special_hit(BootBus& bus, unsigned record,
        SpriteMotionManager& sprites, std::uint8_t frame, std::uint8_t cpu_x);
    bool spawn_split_objects(BootBus& bus, unsigned record);
    std::uint8_t spawn_variant_object(BootBus& bus, SpriteMotionManager& sprites,
        std::uint8_t frame);
    std::optional<std::uint8_t> advance_shot_frame_unchecked(BootBus& bus,
        GameplayVitalsManager& vitals, SpriteMotionManager& sprites,
        AudioSequenceManager& audio, std::uint8_t pressed,
        std::uint8_t frame, std::uint8_t incoming_cpu_x);
    std::optional<std::uint8_t> advance_shot_animation_unchecked(BootBus& bus,
        SpriteMotionManager& sprites, AudioSequenceManager& audio,
        std::uint8_t pressed, std::uint8_t incoming_cpu_x);
    std::optional<std::uint8_t> render_shot_frame(BootBus& bus);
    void write_sprite_byte(BootBus& bus, std::uint8_t offset, std::uint8_t value);
    void write_destination(BootBus& bus, std::uint8_t value);
    void advance_destination(BootBus& bus);
    PanZoomState state_{};
};

} // namespace golgo13::decomp
