#pragma once

#include "boot.hpp"
#include "audio_playback.hpp"
#include "maze_redraw_dispatch.hpp"
#include "ppu_stream.hpp"
#include "maze_wall_history.hpp"
#include "maze_view.hpp"
#include "maze_scenario.hpp"
#include "maze_upload_stub.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace golgo13::decomp {

class GameplayVitalsManager;
class SpriteMotionManager;
class AudioSequenceManager;
class PhaseManager;
class OpeningEngineManager;
class MazeRoomManager;

struct MazeResumePlan {
    std::uint8_t selector=0;
    MazePose pose{};
};
struct MazeStoryContext {
    MazeResumePlan plan;
    MazePpuUploadStub graphics_uploader;
    std::uint8_t grenade_charges=3;
};
enum class MazeRoomEventHandler : std::uint8_t;

// High-level view dependency for object events. Validation supplies a
// graphics-only implementation; execution supplies the two mapped audio ticks.
class MazeViewServices {
public:
    virtual ~MazeViewServices() = default;
    virtual bool rebuild(BootBus& bus, MazeRoomManager& maze, AudioSequenceManager& audio) = 0;
};

enum class MazeEntryReset : std::uint8_t { NavigationOnly, RoomAndNavigation };

// CPU DMA-source record, separate from the PPU's latched OAM. All seven
// maze captures use 8x16 sprites, so tile bit zero selects the CHR table.
// Keep raw attributes; unused bits may be masked in hardware OAM captures.
struct MazeSpriteRecord {
    std::uint8_t y = 0;
    std::uint8_t tile = 0;
    std::uint8_t attributes = 0;
    std::uint8_t x = 0;
};


// One bank-four record at $0310 + 16*i. byte_06/07 and work bytes retain
// neutral names until their individual handler uses have been established.
struct MazeObjectRecord {
    // Preserve the full type byte: at (7,6,N), the ROM spawn candidate is
    // $43 in both wall captures, but the blasted live record has $C3.
    // A rebuild candidate is not the current object or a persistence flag.
    // The pair has identical 8 KiB WRAM but different live records and
    // PPU memory; serialize these owners separately (fceux_wall_state.md).
    std::uint8_t type = 0, y = 0, x = 0, oam_offset = 0;
    // Raw image count, not a visible-sprite census: captured intact walls
    // retain two here but type $43 / allocation zero skips $C355 rendering.
    // The blasted $C3 wall's count $14 explains all 80 saved OAM bytes.
    // See fceux_maze_graphics.md; renderer variants use index & $1F, while
    // $8F71 selection doubles the full byte with eight-bit wrapping.
    std::uint8_t sprite_count = 0, graphic_index = 0, byte_06 = 0, byte_07 = 0;
    std::uint8_t stage = 0, action_flags = 0, movement_block_flags = 0, timer = 0;
    // $C372 refreshes packed_extent only after rendering admission. The
    // intact-wall captures retain zero despite candidate image extent $07.
    // Family A's work_0e is remaining hits, retained when B/C/D represent
    // that opponent behind/to either side of the current camera direction.
    std::uint8_t work_0c = 0, work_0d = 0, work_0e = 0, packed_extent = 0;
    EnemyDamageState enemy_damage{}; // Native state, absent from encode()/decode().
    static MazeObjectRecord decode(const std::array<std::uint8_t, 16>& bytes) noexcept;
    std::array<std::uint8_t, 16> encode() const noexcept;
};

// Header bytes that the ROM reinterprets as object fields after slot-zero
// removal. They are retained scratch, not an additional active object.
struct MazePageHitState {
    std::uint8_t oam_offset = 0; // $0303
    std::uint8_t sprite_count = 0; // $0304
    std::uint8_t graphic_index = 0; // $0305
    std::uint8_t timer = 0; // $030B
    std::uint8_t recoil_step = 0; // $030D
    std::uint8_t remaining_hits = 0; // $030E
    // Retained header bytes also consumed by wrapped $C43D compaction.
    // Their meaning outside that byte-preserving operation is unclassified.
    std::uint8_t byte_06 = 0, byte_07 = 0, work_0c = 0, packed_extent = 0;
};

// Bank-four room setup state. These $05xx bytes are reused by bank five
// and bank-one pause (whose $0514-$0517 are saved scroll/mask/control);
// import and export this state only while the maze bank is active.
struct MazeRoomState {
    // Authored scenario continuation. Not projected into original RAM.
    std::optional<MazeScenarioPortalKey> scenario_portal;
    bool scenario_completed=false;
    // $0500 is a bank-four handler index, not a maze location or facing.
    // Two saves at (7,7,N) hold $08 and $10 while showing different
    // nametable pages; $10 is an input-wait handler in $826D-$8288.
    std::uint8_t frame_state = 0;
    std::uint8_t selector = 0; // $0501, pending room minus $78; $86 -> $0E in all seven maze saves
    std::uint8_t stage = 0; // $0502
    std::uint8_t setup_flag = 0; // $0503, cleared for invalid selectors
    std::uint8_t entry_work_04 = 0; // $0504, cleared by $8496; later role unclassified
    std::uint8_t grid_x = 0; // $0518
    std::uint8_t grid_y = 0; // $0519
    // $051A: N/E/S/W = 0/1/2/3. Supplied captures cover N/S/W;
    // east comes from ROM movement/turn operations, not a labeled capture.
    std::uint8_t facing = 0;
    // Map bytes use row-major y*width+x, unlike the packed event key below.
    std::uint16_t map_address = 0; // $0514/$0515, little endian
    std::uint8_t width = 0; // $0516, exclusive X bound
    std::uint8_t height = 0; // $0517, exclusive Y bound
    // $051F, bank-four only: the matched north-wall captures spend 3 -> 2
    // while live object type/stage changes $43/$03 -> $C3/$07. Charges
    // are player inventory, not the wall's destruction/persistence state.
    // Their captured 535-frame separation is not an action duration.
    std::uint8_t remaining_grenade_charges = 0;
    std::uint8_t collected_ammo_pickups = 0; // $051B, five one-shot bits
    std::uint8_t collected_health_pickups = 0; // $051D, five one-shot bits
    std::uint8_t opponent_variant_a = 0; // $051C, palette/completion marker
    std::uint8_t opponent_variant_b = 0; // $051E, alternate completion marker
    std::uint8_t opponent_completion_a = 0; // $0509, copied from $051C on victory
    std::uint8_t opponent_completion_b = 0; // $050D, copied from $051E on victory
    MazeMapViewState map_view{};
    std::uint8_t draw_palette_index = 0; // $0087
    // $0526-$0549 includes a palette command independent of CPU $0140.
    // All seven maze captures retain the underwater CPU palette while
    // saved hardware colors differ. See fceux_palette_state.md.
    std::array<std::uint8_t, 0x24> draw_work{};
    // $054A-$058D is an eleven-byte icon command in one routine and a
    // 67-byte tile strip plus terminator during $9006. Preserve the full
    // shared RAM span so a snapshot can resume either use.
    std::array<std::uint8_t, 68> ppu_work_stream{};
    std::uint8_t tile_strip_countdown = 0; // $058E, sixteen strips in $9006
    std::uint8_t health_failure_countdown = 0; // $058F, $78 ticks before death-opening handoff
    std::uint8_t drawing_cpu_x = 0; // outgoing X from $9049, for enclosing callers
    std::uint8_t view_audio_cpu_x = 0; // inherited X at $82EB -> $C22C
    std::array<std::uint8_t, 8> attack_setup_oam{}; // $0204-$020B, $8D86 template
    MazeSpriteRecord split_marker_sprite{}; // $0200-$0203, $8481 sprite-zero marker
    MazeSpriteRecord auxiliary_sprite{}; // $020C-$020F, role not yet classified
    std::array<MazeSpriteRecord, 4> facing_marker_sprites{}; // $0210-$021F
    std::array<MazeSpriteRecord, 56> view_sprites{}; // $0220-$02FF
    std::uint8_t active_object_count = 0; // $0301, navigation gate/view spawn
    std::uint8_t object_page_header = 0; // $0300, hit by $8FAB count wrap
    // $0309: grenade target when count<<4 wraps to zero at $8D96.
    // Idle A admission at $8D33 instead reads first-record $0319.
    std::uint8_t object_page_action_flags = 0;
    std::uint8_t object_page_stage = 0; // $0308, post-removal $B012 alias
    std::uint8_t object_page_movement_flags = 0; // $030A, same alias
    MazePageHitState page_hit{};
    // Byte nine: $40 selects the higher-priority ammunition-gated attack
    // setup; $20 offers the grenade action; $80 marks its selected object
    // for the subsequent update. The south enemy save holds $40 with the
    // $8D86 OAM template. Grenade admission uses the first record, then
    // selects a fixed wrapped count offset; busy shots scan separately.
    // Byte $0A of each 16-byte object: $80 blocks forward, $40 blocks turns.
    // The intact trap-wall saves have $80 here; the blasted view has $00.
    std::array<MazeObjectRecord, 15> objects{}; // $0310-$03FF
    std::uint8_t object_update_record = 0; // $0302, reverse loop countdown
    std::uint16_t object_update_word = 0; // $0002/$0003: handler, then OAM cursor
    bool object_update_word_written = false;
    std::uint16_t object_remove_source = 0; // $0004/$0005 in $C43D
    bool object_remove_source_written = false;
    std::uint8_t object_block_flags = 0; // $0071, OR of active object flags
    std::uint8_t animation_busy = 0; // $006F; south enemy action save has 1
    std::uint8_t attack_object_offset = 0; // $006B, $8E13 record offset
    // $009B is the forward-path selector during $9603 navigation; the map
    // view reader also reuses it as its first packed two-bit field. Interpret
    // it only in the active bank-four routine's context.
    std::uint8_t forward_path_selector = 0;
    std::uint8_t movement_kind = 0; // $0072
    std::array<std::uint8_t, 9> movement_history{}; // $0073-$007B, newest first
    std::uint8_t redraw_requested = 0; // $007C
    std::uint8_t movement_animation = 0; // $0084
    std::uint8_t enemy_random_phase = 0; // $0085, nonzero phase for $90C5
    std::uint8_t spawn_saved_cpu_x = 0; // $0086, $90CF random wrapper
    std::uint8_t enemy_flash_step = 0; // $0088
    std::uint8_t enemy_shake_step = 0; // $0089
    std::uint8_t enemy_scroll_first = 0, enemy_scroll_second = 0; // $FD/$FC
    std::uint8_t facing_transition_remaining = 0; // $8A, $8509 marker-motion limit
    std::uint8_t health_alert_latch = 0; // $8B, $42 while low-health sound is latched
    std::uint8_t split_ppu_address_high = 0; // $0080, raster writes at $806F/$8082/$8092
    std::uint8_t interaction_flags = 0; // $0083, low two bits gate $96DF
    std::uint8_t interaction_kind = 0; // $0081
    std::uint8_t interaction_index = 0; // $0082, $9758 display lookup
    std::uint8_t route_gate_a = 0; // $0508, $85F4 room-handoff gate
    std::uint8_t view_overlay_gate_0a = 0; // $050A, $A01B overlay stream
    std::uint8_t route_gate_b = 0; // $050B, alternate $85F4 gate
    std::uint8_t route_gate_c = 0; // $050C, $860D gate / $861D result
    MazePpuUploadStub ppu_upload_stub{};
    std::array<std::uint8_t, 4> view_plan{}; // $0510-$0513
    std::uint16_t object_cursor = 0; // $0000/$0001, current object/stream pointer
    std::uint16_t ppu_inline_return_address = 0; // $0005/$0006 after $9074->$C100
    // $9F7C/$A15F copy eleven-byte bank-five call programs to $0000-$000A.
    // The PPU parser overwrites bytes 0/1 and 5/6 while it runs.
    std::array<std::uint8_t, 11> view_bank_program{};
    bool view_bank_program_written = false;
    std::uint16_t event_cell_list = 0; // $0060/$0061
    std::uint16_t event_facing_list = 0; // $0062/$0063
    std::uint16_t event_payload_list = 0; // $0064/$0065: action or object type
    // $006A: (grid_x << 4) | grid_y during event lookup, NOT a map offset;
    // at (7,6), this is $76 while the 8-wide map offset is $37.
    // Also the selected two-bit map field during $9A73 overlay drawing.
    // The routines reuse this scratch.
    std::uint8_t event_cell_key = 0;
    std::uint8_t view_overlay_cursor = 0; // $006C in $9A73, reused scratch
    std::uint8_t event_action = 0; // $007D, nonnegative action ID
    std::uint8_t view_offset_x = 0; // $007E
    std::uint8_t view_offset_y = 0; // $007F
    // $006D/$006E is shared dispatch scratch, not the persistent frame target.
    // Wall saves retain $A311/$A40E here while frame_state remains $08;
    // object-stage dispatch has overwritten the earlier frame handler word.
    std::uint16_t indirect_handler = 0;
    MazeWallHistory destroyed_walls{}; // Native progress; absent from legacy RAM.
    std::optional<MazeWallPose> painted_breach{}; // Current completed breach image.
};

inline bool valid_maze_wall_progress(const MazeRoomState& state) noexcept {
    return !state.painted_breach || state.destroyed_walls.contains(*state.painted_breach);
}

class MazeRoomManager {
public:
    void configure_remember_maze_walls(bool enabled) noexcept {
        if(remember_maze_walls_!=enabled)state_.painted_breach.reset();
        remember_maze_walls_=enabled;
    }
    bool refresh_remembered_breach(BootBus& bus);
    void clear_enemy_damage() noexcept {for(auto& object:state_.objects)object.enemy_damage={};}
    const MazeRoomState& state() const noexcept { return state_; }
    AudioSceneActivity audio_activity() const noexcept {
        switch(state_.frame_state) {
        case 6:case 7:case 9:case 10:case 11:return AudioSceneActivity::MazeViewRefresh;
        default:return AudioSceneActivity::Ordinary;
        }
    }
    void restore(const MazeRoomState& state) noexcept { state_ = state; }
    void import_legacy_state(BootBus& bus);
    void export_legacy_state(BootBus& bus) const;
    // The original $86B4 exit prepares this plan before its story rooms.
    // Act selection can establish the same prerequisite without bypassing
    // the later room/maze initialization or resume-frame validation.
    static constexpr MazeResumePlan story_resume_plan() noexcept {return {11,{7,0,MazeFacing::South}};}
    bool prepare_story_resume(BootBus& bus,const MazeWorld& world,const MazeStoryContext& context);

    // Bank four $915B-$9192, including its tail jump to $9589-$95C7.
    // Bank four must occupy $8000-$BFFF. A false result means the ROM's
    // selector rejection ran, clearing bank/phase/$0503.
    bool initialize_room(BootBus& bus);

    // $80B3-$80C4 resolves one of 33 bank-four frame handlers. The
    // selected handler's body is a separate translation boundary.
    bool select_frame_handler(BootBus& bus);
    // Entry frames $00-$03 and their $84F5/$84FF/$8496 shared setup.
    bool supports_native_entry_frame(BootBus& bus) const;
    bool advance_entry_frame(BootBus& bus, PhaseManager& phases, AudioSequenceManager& audio);
    void clear_entry_work(BootBus& bus, MazeEntryReset reset);
    void hide_all_sprites(BootBus& bus);
    void install_split_marker(BootBus& bus);

    // Preflight the mapped bank-four dispatch word for native handlers.
    bool supports_native_frame_handler(BootBus& bus) const;

    // Bank four $8260-$8263: state $0E increments the frame index to $0F.
    bool advance_frame_state_0e(BootBus& bus);
    bool advance_frame_state_07(BootBus& bus);
    bool advance_frame_state_09(BootBus& bus, AudioSequenceManager& audio);
    bool advance_frame_state_0a(BootBus& bus);
    // $841D/$8441, frame indices $1F/$20: failure palette, sound, and
    // wrapping countdown before selecting bank five's retry/death opening.
    bool begin_health_failure(BootBus& bus, AudioSequenceManager& audio);
    bool advance_health_failure(BootBus& bus, OpeningEngineManager& opening);
    // $8BFB health warning uses the low byte and its own bank-four latch.
    void advance_health_alert(BootBus& bus, std::uint8_t health_low,
                               AudioSequenceManager& audio);
    // $8051-$80A2: optional sprite-zero split and final NMI enable.
    std::uint8_t finish_interrupt_raster(BootBus& bus);
    // $8165: the object-composition frame advances before its two updates.
    void begin_object_update_frame(BootBus& bus);

    // $8264->$95C2->$90B7: state $0F enters $10, enables stage five,
    // and turns on background/sprite rendering in the PPUMASK shadow.
    bool advance_frame_state_0f(BootBus& bus);

    // Seven bank-four frame entries share INC $0500; JMP $90BE.
    // They advance one state and clear PPUMASK's rendering bits.
    bool advance_frame_and_disable_rendering(BootBus& bus);

    // Bank four $846E-$8480 and $8546-$85A0: clear view sprites, then
    // place the four facing-marker sprites from the ROM coordinate table.
    bool clear_view_sprites(BootBus& bus);
    bool draw_facing_marker(BootBus& bus);

    // Bank four $9868-$9962: sample three four-cell lanes and unpack
    // directional fields for the view builder. No drawing occurs here.
    bool sample_map_view(BootBus& bus);
    // Atomic $9868 entry. Unsafe map reads reject without state/stores.
    std::optional<std::uint8_t> try_sample_map_view(BootBus& bus);

    // Bank four $9975-$99AD: expand the literal/repeat ROM template at
    // $99AE into the $2000 nametable and its attribute tail. The shipped
    // stream contains exactly 1,024 output bytes.
    bool upload_view_background_template(BootBus& bus);
    // Byte-wrapped $9975 command decoding. A cyclic template rejects before
    // PPU access. Empty streams preserve incoming X; other finite streams
    // return zero. The plan is transient and adds no serialized state.
    bool supports_view_background_template(BootBus& bus) const;
    std::optional<std::uint8_t> try_upload_view_background_template(
        BootBus& bus, std::uint8_t incoming_x);
    // Read-only preflight for the full $9963 builder before its first PPU
    // write. Unsupported ROM tables reject through the native result.
    bool supports_native_view_builder(BootBus& bus) const;
    // Read-only validation of the $12/$007C=2 route through $82B4.
    bool supports_native_view_frame(BootBus& bus) const;
    // $8139: initial room/view build, including $909E uploader installation.
    bool supports_native_initial_view_frame(BootBus& bus) const;
    void begin_initial_view_frame(BootBus& bus);
    void install_ppu_upload_stub(BootBus& bus);
    // $81F5: rebuild after a turn, retaining/removing old objects via $8B2D.
    bool supports_native_turn_view_frame(BootBus& bus) const;
    void begin_turn_view_frame(BootBus& bus);
    // $8B2D/$8B43: transform existing records using $8B69[type][movement].
    bool reorient_view_objects(BootBus& bus);
    // Fixed $C43D for the current aligned $00 cursor. Data pointers use
    // page three; the incoming $01 byte is preserved. False is atomic.
    bool compact_current_view_object(BootBus& bus);
    // Other $12 branches selected by $007C through the word table $82A1.
    bool supports_native_frame_12_branch(BootBus& bus) const;
    void advance_frame_state_12_branch(BootBus& bus);
    // $828A prefix and lightweight selected body. Unknown targets or the
    // full rebuild entry return no result without changing RAM/state.
    std::optional<std::uint8_t> try_advance_redraw_branch(BootBus& bus);
    bool redraw_builds_view(BootBus& bus) const;
    // $82B4-$82D3: enter frame six, clear palette/OAM, apply the signed
    // view offset, and draw the four facing-marker sprites.
    void begin_view_frame(BootBus& bus);
    // Bank four $9A2C-$9A31: upload its inline decorative tile stream.
    bool upload_view_decoration_stream(BootBus& bus);
    // Bank four $9A73-$9AEE: select directional view streams from the
    // twenty two-bit map fields sampled by $9868.
    bool upload_map_field_graphics(BootBus& bus);
    // $9A73: ordered live zero-page field lookup and shared PPU streams.
    // A rejected source/stub leaves production state and hardware untouched.
    bool supports_map_field_graphics(BootBus& bus) const;
    std::optional<std::uint8_t> try_upload_map_field_graphics(BootBus& bus);
    // Bank four $9F2F-$9F7B: conditional edge streams, ending at RTS.
    bool upload_view_edge_details(BootBus& bus);
    // Separate $9F7C RAM program: bank-five $BD80 common/facing graphics.
    bool supports_native_common_graphics(BootBus& bus) const;
    bool upload_view_common_graphics(BootBus& bus);
    // $86D1 clears the count and all fifteen physical records, not the header.
    void clear_view_objects(BootBus& bus);
    bool supports_native_frame_0d(BootBus& bus) const;
    bool begin_frame_state_0d(BootBus& bus);
    void finish_frame_state_0d(BootBus& bus);
    // $A15F -> bank-five $800D/$BDF9: interaction OAM and background.
    bool supports_native_interaction_graphics(BootBus& bus) const;
    bool upload_view_interaction_graphics(BootBus& bus);
    bool supports_native_frame_14(BootBus& bus) const;
    bool begin_frame_state_14(BootBus& bus);
    bool advance_frame_state_15(BootBus& bus);
    // $8C1E selects a destination action; $8C18 also reloads its descriptor.
    bool supports_native_interaction_destination(BootBus& bus) const;
    bool apply_interaction_destination(BootBus& bus);
    bool update_interaction_destination(BootBus& bus);
    // $917E preserves coordinates and reloads only descriptor/palette work.
    void reload_room_descriptor(BootBus& bus);
    // $A70F: selector-dependent visual-event destination and descriptor reload.
    bool apply_visual_event_destination(BootBus& bus);
    const MazeScenarioPortal* scenario_destination(BootBus&,bool fall=false) const noexcept;
    bool apply_scenario_arrival(BootBus&,bool fall=false);
    bool prepare_scenario_door_confirmation(BootBus&);
    bool advance_scenario_room_event(BootBus&);
    bool spawn_scenario_objects(BootBus&);
    bool supports_native_frame_18(BootBus& bus) const;
    // $83BC/$83DF: redraw the current view or restore the saved view plan.
    // The facing marker is drawn before restoring that plan in frame $1E.
    bool supports_native_resume_view_frame(BootBus& bus) const;
    void begin_resume_view_frame(BootBus& bus);
    void begin_frame_state_18(BootBus& bus);
    bool advance_frame_state_1a(BootBus& bus, PhaseManager& phases);
    bool supports_native_frame_1b(BootBus& bus) const;
    bool advance_frame_state_1b(BootBus& bus);

    // Bank four $9006 and $8FCD: buffered PPU read of sixteen 64-byte
    // strips in $2000-$23FF, then upload to $2800-$2BFF via $054A.
    // Requires the shipped $054A readback layout. Failure may retain a
    // low-level prefix; checked complete interrupt entries are atomic.
    bool copy_view_nametable_strips(BootBus& bus);
    // $9049 dispatches and consumes the queued $0502 drawing request.
    // Unsupported streams return false before hardware or RAM writes.
    // Standalone callers retain responsibility for supplied stack-page RAM.
    // Complete game interrupts explicitly use RejectStackRam.
    bool advance_drawing_request(BootBus& bus,
        PpuStreamSourcePolicy source_policy = PpuStreamSourcePolicy::AllowStackRam);

    // Bank four $8AD3-$8B2C: when the object list is empty, search this
    // room's sorted cell/facing lists and spawn its matching object type.
    // Unsafe actual source reads or a proved search cycle reject atomically.
    bool spawn_object_for_view(BootBus& bus);
    std::optional<std::uint8_t> try_spawn_object_for_view(BootBus& bus,std::uint8_t incoming_x);

    // $8F71-$8FAA: select the current record/header's graphic through live
    // CPU pointers. Returns outgoing X; unsafe sources or an unsupported
    // record pointer reject before production stores or state changes.
    // Import the maze owner before this standalone entry.
    std::optional<std::uint8_t> try_select_current_graphic(BootBus& bus, std::uint8_t graphic);

    // Bank four $9FBE-$9FD2 and $9FD3-$9FE8: build the selected grenade
    // display-slot PPU command from the ROM template, without uploading it.
    void prepare_grenade_display_slot(BootBus& bus);

    // Bank four $9F94-$9FBD: mask the count and upload every remaining
    // grenade icon through the fixed-bank $C100 PPU stream parser.
    bool draw_grenade_charge_icons(BootBus& bus);
    // New-A grenade arm of $8D25/$8D8E/$9FF7. Busy/higher-priority
    // actions and nonprogressing fixed-offset loops reject before writes.
    bool try_advance_grenade_input(BootBus& bus, std::uint8_t newly_pressed);
    // The entire idle half of $8D25: no-A ammo exchange/clamp, bit-$40
    // attack setup, and the existing bit-$20 grenade route. Busy $8DB5+
    // remains a separate branch.
    bool try_advance_idle_input(BootBus& bus, std::uint8_t newly_pressed,
                                SpriteMotionManager& sprites,
                                GameplayVitalsManager& vitals);
    // Full $8D25 including aimed attack movement/cancel/fire and the
    // six target-handler forms at $8E90-$8EC8. Busy shots scan the full
    // raw count with wrapped record/header offsets. Only reached unknown
    // targets reject, atomically across maze/sprite/audio owners.
    // Sound inherits CPU X.
    bool try_advance_input(BootBus& bus, std::uint8_t newly_pressed,
                           SpriteMotionManager& sprites,
                           GameplayVitalsManager& vitals,
                           AudioSequenceManager& audio,
                           std::uint8_t inherited_cpu_x);
    // $B474: reverse updates/OAM assignment for inert, trap-wall, enemy,
    // projectile, visual-event, and pickup handlers: all 45 normal type slots.
    // Unsupported dispatch/graphic/stream inputs reject before bus writes.
    // The room owner supplies $FA's saved CHR value; temporary text-screen
    // mapping must not overwrite that logical input to the close path. Rebuild
    // stages require explicit view services with mapped audio support.
    bool advance_objects(BootBus& bus, AudioSequenceManager& audio,
                          SpriteMotionManager& sprites,
                          GameplayVitalsManager& vitals,
                          std::uint8_t newly_pressed, std::uint8_t chr_bank_one_shadow,
                          MazeViewServices* views = nullptr);
    bool rebuild_view_graphics(BootBus& bus);

    // Bank four $A01B-$A047: upload enabled maze view overlays in
    // $050C/$050B/$050A/$0508 priority order through the RAM PPU stub.
    bool upload_view_overlays(BootBus& bus);

    // Bank four $A114/$A144: upload a fixed interaction stream, then
    // append a $D4/$D5 maze object through the shared $8FAB allocator.
    bool show_interaction_graphic(BootBus& bus, bool alternate);

    // Bank four $A0D9-$A0FD: when the forward cell has field value two,
    // resolve its room event and select the D4/D5 interaction art via the
    // 22-byte $A0FE table. False leaves state untouched for ROM fallback.
    // $96EA/$85A8: ordered event lookup and typed target dispatch.
    // Unsafe sources, unknown targets and search cycles reject atomically.
    std::optional<std::uint8_t> try_advance_room_event(BootBus& bus,std::uint8_t incoming_x);
    bool update_view_interaction(BootBus& bus);

    // Bank four $826D-$8283: frame $10 polls input, then A advances to
    // $11 or Down selects $1B. The caller supplies newly pressed buttons.
    bool advance_frame_state_10(BootBus& bus, std::uint8_t newly_pressed);

    // Bank four $833D-$835E: frame $16 uses redraw state $007C to choose
    // an A-press target from $835F/$8360; Down selects $1B.
    bool advance_frame_state_16(BootBus& bus, std::uint8_t newly_pressed);

    // Bank four $9603-$9757. The $9B>=3 room-event branch is native for
    // stored high-bit event IDs and all fourteen nonnegative action
    // handlers (zero through thirteen).
    bool advance_standard_navigation(BootBus& bus,
                                     std::uint8_t newly_pressed);
    // $9603-$961A: byte-wrapped descending fold, including the header
    // for nonzero multiples of sixteen. Returns the original routine's X.
    std::uint8_t prepare_navigation_blockers(BootBus& bus,
                                           std::uint8_t incoming_cpu_x);
    // $819A-$81B7: select the next frame from redraw kind, then apply
    // the shared-health rejection in its original store order.
    void finish_standard_frame(BootBus& bus, GameplayVitalsManager& vitals);

private:
    bool remember_maze_walls_=false; // Native host opts in; reference stays exact.
    bool wall_memory_enabled(const BootBus& bus) const noexcept {return remember_maze_walls_ || bus.gameplay_rules().challenge;}
    std::optional<MazeWallPose> current_wall_pose(BootBus& bus) const;
    bool ensure_remembered_wall_object(BootBus& bus);
    bool paint_remembered_breach(BootBus& bus);
    // Checked $C100 upload. Low-level failure can retain an ordered prefix;
    // complete drawing/object/interrupt callers provide isolated admission.
    bool upload_view_stream(BootBus& bus, std::uint16_t inline_pointer,
                            std::uint8_t* outgoing_cpu_x = nullptr,
                            PpuStreamSourcePolicy source_policy = PpuStreamSourcePolicy::RejectStackRam);
    void compact_object_record(BootBus& bus, std::uint8_t record_offset);
    // A transient view of either an object or the shared page header.
    // In the header, Y aliases count and X aliases update countdown.
    struct AttackRecordView {
        std::uint8_t type, y, x, graphic_index;
        std::uint8_t& action_flags;
    };
    AttackRecordView attack_record(std::uint8_t record_number);
    bool advance_attack_input_unchecked(BootBus& bus, std::uint8_t newly_pressed,
                                       SpriteMotionManager& sprites,
                                       AudioSequenceManager& audio,
                                       std::uint8_t inherited_cpu_x);
    // A temporary view into owned state. Never persisted: snapshots contain
    // the values, and restoring a snapshot cannot retain stale references.
    struct HitTarget {
        std::uint16_t address;
        std::uint8_t &type, &oam_offset, &sprite_count, &graphic_index;
        std::uint8_t &stage, &action_flags, &movement_block_flags;
        std::uint8_t &timer, &work_0d, &work_0e;
    };
    HitTarget object_hit_target(std::size_t slot);
    std::optional<HitTarget> current_hit_target();
    std::optional<std::uint8_t> upload_map_field_graphics_unchecked(BootBus& bus);
    std::optional<std::uint8_t> sample_map_view_unchecked(BootBus& bus);
    bool supports_decorated_map_field_graphics(BootBus& bus) const;
    std::optional<std::uint8_t> spawn_object_for_view_unchecked(BootBus& bus,std::uint8_t incoming_x);
    bool select_target_graphic(BootBus& bus, HitTarget target,
                               std::uint8_t graphic, std::uint8_t& cpu_x);
    void begin_target_recoil(BootBus& bus, HitTarget target);
    void begin_frame_state_1b(BootBus& bus);
    void begin_view_resource_program(BootBus& bus, std::uint16_t source);
    void finish_view_resource_program(BootBus& bus);
    void initialize_view_palette(BootBus& bus);
    void reset_view_palette_work(BootBus& bus);
    void update_facing_marker_visibility(BootBus& bus);
    bool advance_enemy_object(BootBus& bus, std::size_t slot,
                               AudioSequenceManager& audio,
                               SpriteMotionManager& sprites,
                               GameplayVitalsManager& vitals);
    bool advance_enemy_projectile(BootBus& bus, std::size_t slot,
                                   GameplayVitalsManager& vitals);
    bool advance_throwing_enemy(BootBus& bus, std::size_t slot,
                                SpriteMotionManager& sprites, GameplayVitalsManager& vitals);
    bool advance_multi_stage_opponent(BootBus& bus, std::size_t slot, std::uint16_t entry,
                                      AudioSequenceManager& audio, SpriteMotionManager& sprites,
                                      GameplayVitalsManager& vitals);
    bool apply_opponent_hit(BootBus& bus);
    bool advance_diving_enemy(BootBus& bus, std::size_t slot, AudioSequenceManager& audio,
                               SpriteMotionManager& sprites, GameplayVitalsManager& vitals);
    bool apply_diving_enemy_hit(BootBus& bus, SpriteMotionManager& sprites,
                                 GameplayVitalsManager& vitals);
    void advance_enemy_shake(BootBus& bus, std::uint8_t& cpu_x);
    void position_enemy_randomly(BootBus& bus, std::size_t slot, SpriteMotionManager& sprites);
    std::uint8_t next_scene_random(BootBus& bus, SpriteMotionManager& sprites, bool& carry);
    bool advance_spawn_controller(BootBus& bus, std::size_t slot,
                                  AudioSequenceManager& audio, SpriteMotionManager& sprites);
    bool advance_timed_effect(BootBus& bus, std::size_t slot, AudioSequenceManager& audio);
    bool advance_effect_child(BootBus& bus, std::size_t slot);
    bool advance_recurring_damage(BootBus& bus, std::size_t slot, GameplayVitalsManager& vitals);
    bool advance_supply_activation(BootBus& bus, std::size_t slot, AudioSequenceManager& audio,
                                    SpriteMotionManager& sprites, GameplayVitalsManager& vitals,
                                    std::uint8_t newly_pressed);
    bool advance_blinking_indicator(BootBus& bus, std::size_t slot, std::uint16_t entry);
    bool advance_periodic_hazard(BootBus& bus, std::size_t slot, std::uint16_t entry,
                                  GameplayVitalsManager& vitals);
    bool advance_route_gate_interaction(BootBus& bus, std::size_t slot, std::uint16_t entry,
                                         std::uint8_t newly_pressed);
    void advance_grenade_reward(BootBus& bus, std::size_t slot);
    void queue_indicator_stream(BootBus& bus, std::uint16_t stream);
    void begin_enemy_recoil(BootBus& bus, std::size_t slot);
    bool advance_defeated_object(BootBus& bus, std::size_t slot, bool incoming_carry);
    // Behavior-based names: no annotated save identifies these visuals yet.
    bool advance_descending_hazard(BootBus& bus, std::size_t slot,
                                    AudioSequenceManager& audio,
                                    GameplayVitalsManager& vitals);
    bool advance_hazard_impact(BootBus& bus, std::size_t slot,
                               GameplayVitalsManager& vitals);
    void prepare_view_palette_restore(BootBus& bus, std::uint8_t& cpu_x);
    void advance_enemy_flash(BootBus& bus, std::uint8_t& cpu_x);
    void apply_enemy_hit_latch(BootBus& bus);
    bool advance_drawing_request_unchecked(BootBus& bus, PpuStreamSourcePolicy source_policy);
    bool upload_object_resource(BootBus& bus, std::uint16_t inline_pointer);
    bool advance_text_interaction(BootBus& bus, std::size_t slot,
                                   std::uint8_t newly_pressed, std::uint8_t chr_bank_one_shadow);
    bool advance_visual_event(BootBus& bus, std::size_t slot, std::uint16_t entry,
                               AudioSequenceManager& audio, MazeViewServices* views);
    void read_drawing_tiles(BootBus& bus);
    bool advance_objects_unchecked(BootBus& bus, AudioSequenceManager& audio,
                                    SpriteMotionManager& sprites,
                                    GameplayVitalsManager& vitals,
                                    std::uint8_t newly_pressed, std::uint8_t chr_bank_one_shadow,
                                    MazeViewServices* views);
    void prepare_object_palette(BootBus& bus, std::uint8_t palette);
    void load_object_action_flags(BootBus& bus, std::size_t slot);
    bool initialize_object_visual(BootBus& bus, std::size_t slot);
    void remove_object(BootBus& bus, std::size_t slot);
    bool advance_pickup(BootBus& bus, std::size_t slot, std::uint16_t entry,
                         SpriteMotionManager& sprites,
                         GameplayVitalsManager& vitals,
                         std::uint8_t newly_pressed);
    bool advance_trap_wall(BootBus& bus, std::size_t slot,
                            AudioSequenceManager& audio);
    bool select_object_graphic(BootBus& bus, std::size_t slot,
                                std::uint8_t graphic, std::uint8_t& cpu_x);
    std::optional<std::uint8_t> advance_room_event_unchecked(BootBus& bus,std::uint8_t incoming_x);
    std::uint8_t apply_room_event_handler(BootBus& bus,MazeRoomEventHandler handler,std::uint8_t cpu_x);
    bool advance_standard_navigation_unchecked(BootBus& bus,std::uint8_t newly_pressed);
    void append_view_object(BootBus& bus, std::uint8_t type);
    void build_grenade_stream(BootBus& bus, std::uint8_t address_low);
    void append_room_event_object(BootBus& bus, std::uint8_t type);
    void queue_room_event_route(BootBus& bus, std::uint8_t setup,
                                std::uint8_t table_index,
                                std::uint8_t redraw);
    void write_view_plan(BootBus& bus,
                         const std::array<std::uint8_t, 4>& plan);
    MazeRoomState state_{};
};

} // namespace golgo13::decomp
