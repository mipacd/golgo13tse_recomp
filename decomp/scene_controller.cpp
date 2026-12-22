#include "scene_controller.hpp"
#include "pan_zoom_room_tables.hpp"

#include "audio.hpp"
#include "frame_flow.hpp"
#include "gameplay.hpp"
#include "retired_address_calls.hpp"
#include "maze_preview_bus.hpp"
#include "banked_preview_bus.hpp"

#include <cassert>
#include <utility>

namespace golgo13::decomp {
void SceneController::seed_protected_resources(BootBus& bus) {
    const auto rules=bus.gameplay_rules();
    if(!rules.protects_health() && !rules.protects_ammunition())return;
    // Cinematic phases reuse the health bytes as positions/timers. Keep this
    // legacy import boundary separate from typed player-resource operations.
    const auto route=static_cast<InterruptRoute>(bus.read(0xFB));
    const auto phase=bus.read(0x14);
    const bool active=((route==InterruptRoute::Room || route==InterruptRoute::Objects) && phase>=3 && phase<=5) ||
        (route==InterruptRoute::PanZoom && phase>=0x10 && phase<=0x13) ||
        (route==InterruptRoute::Maze && phase==0x20) || (route==InterruptRoute::Opening && phase==4);
    if(!active)return;
    vitals_.import_legacy_state(bus);vitals_.seed_protected_health(bus);
    sprites_.import_legacy_state(bus);sprites_.seed_protected_ammunition(bus);
}
namespace {

// Scene-owned legacy RAM fields. Room-owned addresses are in room_manager.cpp.
namespace ram {
constexpr std::uint16_t overlay_scene_flag = 0x0117;
constexpr std::uint16_t overlay_countdown = 0x013A;
constexpr std::uint16_t overlay_saved_y = 0x013B;
constexpr std::uint16_t overlay_saved_x = 0x013C;
}

std::uint16_t read_word(BootBus& bus, std::uint16_t low_address) {
    return static_cast<std::uint16_t>(bus.read(low_address) |
        (bus.read(static_cast<std::uint16_t>(low_address + 1)) << 8));
}

// The fixed opening adapter must validate a retry before touching production
// hardware. Project the $C9F9 clock/PPUCTRL prelude with the existing typed
// clock, so RAM-backed lists still observe the values the ROM will read.
class RetryPreludeView final : public BootBus {
public:
    GameplayRules gameplay_rules() const noexcept override {return source_.gameplay_rules();}
    ActorViewport actor_viewport(std::uint8_t room,std::uint8_t phase,std::uint16_t camera) const noexcept override {return source_.actor_viewport(room,phase,camera);}
    const ActorSpawnAssets* actor_spawn_assets() const noexcept override {return source_.actor_spawn_assets();}
    const ActorHitboxAssets* actor_hitbox_assets() const noexcept override {return source_.actor_hitbox_assets();}
    explicit RetryPreludeView(BootBus& source) : source_(source) {
        clock_.import_legacy_state(source);
        clock_.advance();
        control_ = static_cast<std::uint8_t>(source.read(0xFF) & 0x7F);
    }
    std::uint8_t read(std::uint16_t address) override {
        if (address == 0x10) return clock_.state().frame;
        if (address == 0x11) return clock_.state().second;
        if (address == 0x12) return clock_.state().minute;
        if (address == 0xFF) return control_;
        return source_.read(address);
    }
    void write(std::uint16_t, std::uint8_t) override { valid_ = false; }
    void wait_for_vblank() override { valid_ = false; }
    void set_interrupts_enabled(bool) override { valid_ = false; }
    void set_stack_pointer(std::uint8_t) override { valid_ = false; }
    bool valid() const noexcept { return valid_; }
private:
    BootBus& source_;
    GameplayClock clock_;
    std::uint8_t control_ = 0;
    bool valid_ = true;
};

void write_word(BootBus& bus, std::uint16_t low_address, std::uint16_t value) {
    bus.write(low_address, static_cast<std::uint8_t>(value));
    bus.write(static_cast<std::uint16_t>(low_address + 1),
              static_cast<std::uint8_t>(value >> 8));
}

void queue_room_transition_sound(BootBus& bus, AudioSequenceManager& audio,
                                 std::uint8_t room, std::uint8_t sound_variant) {
    const std::uint8_t room_index = static_cast<std::uint8_t>(room << 1);
    const std::uint8_t first = bus.read(static_cast<std::uint16_t>(0xD1B7 + room_index));
    const std::uint8_t second = bus.read(static_cast<std::uint16_t>(0xD1B8 + room_index));
    if ((first & 0x80) != 0) {
        const std::uint8_t variant = static_cast<std::uint8_t>(sound_variant << 1);
        const std::uint16_t list = read_word(bus, static_cast<std::uint16_t>(0xF6EC + variant));
        write_word(bus, 0x0000, list);
        bool matched = false;
        for (unsigned pair = 0; pair < 128; ++pair) {
            const std::uint8_t candidate = bus.read(static_cast<std::uint16_t>(list + pair * 2));
            if (candidate == room) {
                matched = true;
                break;
            }
            if (candidate == 0xFF)
                break;
        }
        if (!matched)
            return;
    }
    audio.queue_command(bus, static_cast<std::uint8_t>(first & 0x3F), room_index);
    if (second != 0)
        audio.queue_command(bus, second, room_index);
}

class SetupGameplayProbe final : public GameplayCall {
public:
    unsigned count = 0;
    void call(BootBus&, std::uint16_t) override { ++count; }
};


// Graphics-only operation is used on private validation overlays.
// Object-event graphics are identical there, without mapped audio side effects.
class SceneMazeViewServices final : public MazeViewServices {
public:
    explicit SceneMazeViewServices(bool tick_audio = false) : tick_audio_(tick_audio) {}
    bool rebuild(BootBus& bus, MazeRoomManager& maze, AudioSequenceManager& audio) override {
        if (!maze.rebuild_view_graphics(bus)) return false;
        if (tick_audio_) {
            audio.import_legacy_state(bus);
            if (audio.advance_mapped_tick(bus,4,maze.audio_activity())!=AudioTickResult::Complete) return false;
            if (audio.advance_mapped_tick(bus,4,maze.audio_activity())!=AudioTickResult::Complete) return false;
        }
        return true;
    }
private:
    bool tick_audio_;
};

class OpeningFrameServices final : public detail::RetiredAddressCalls, public SceneProgramExecutor {
public:
    OpeningFrameServices(SceneController& scene, InputSource* input,
                          std::optional<std::uint8_t> incoming_cpu_x = std::nullopt)
        : scene_(scene), input_(input), incoming_cpu_x_(incoming_cpu_x) {}
    std::optional<SceneProgramResult> execute(BootBus& bus) override {
        const auto incoming_x = incoming_cpu_x_ ? incoming_cpu_x_ : bus.cpu_x();
        if (!incoming_x) return std::nullopt;
        return scene_.try_advance_scene_ram_program(bus, *this, *incoming_x, input_);
    }
private:
    SceneController& scene_;
    InputSource* input_;
    std::optional<std::uint8_t> incoming_cpu_x_;
};

} // namespace

SceneSnapshot SceneController::snapshot() const noexcept {
    return {phases_.state(), clock_.state().frame,
            clock_.state().second, clock_.state().minute, rooms_.state(), input_.state(), encounters_.state(),
            opening_.snapshot(), audio_.snapshot(), sprites_.snapshot(),
            hud_.snapshot(), cinematic_.state(), overlay_, special_transition_.state(),
            setup_menu_.state(), room_palette_.state(),
            room_code_zero_action_.state(), vitals_.state(), maze_.state(), pan_zoom_.state(), pause_.state(),
            effects_.state()};
}

void SceneController::restore(const SceneSnapshot& state) noexcept {
    stage_completed_=false;
    phases_.restore(state.phase_state);
    clock_.restore({state.frame_counter, state.second_counter, state.minute_counter});
    rooms_.restore(state.room);
    input_.restore(state.input);
    encounters_.restore(state.encounter);
    opening_.restore(state.opening);
    audio_.restore(state.audio);
    sprites_.restore(state.sprites);
    hud_.restore(state.hud);
    cinematic_.restore(state.cinematic);
    overlay_ = state.overlay;
    special_transition_.restore(state.special_transition);
    setup_menu_.restore(state.setup_menu);
    room_palette_.restore(state.room_palette);
    room_code_zero_action_.restore(state.room_code_zero_action);
    vitals_.restore(state.vitals);
    maze_.restore(state.maze);
    pan_zoom_.restore(state.pan_zoom);
    pause_.restore(state.pause);
    effects_.restore(state.effects);
}

void SceneController::import_legacy_state(BootBus& bus) {
    phases_.import_legacy_state(bus);
    clock_.import_legacy_state(bus);
    rooms_.import_legacy_state(bus);
    input_.import_legacy_state(bus);
    encounters_.import_legacy_state(bus);
    effects_.import_legacy_state(bus);
    opening_.import_legacy_state(bus);
    if (bus.read(0x00FB) == 4)
        maze_.import_legacy_state(bus);
    if (bus.read(0x00FB) == 1 && bus.read(0x14) != 0x13)
        pause_.import_legacy_state(bus);
    pan_zoom_.forget_interrupt_cpu_x();
    if (bus.read(0x00FB) == 2 || (bus.read(0x00FB) == 1 && bus.read(0x14) == 0x13))
        pan_zoom_.import_legacy_state(bus);
    audio_.import_legacy_state(bus);
    sprites_.import_legacy_state(bus);
    hud_.import_legacy_state(bus);
    if (phases_.uses_cinematic_state())
        cinematic_.import_legacy_state(bus);
    overlay_.countdown = bus.read(ram::overlay_countdown);
    overlay_.saved_y = bus.read(ram::overlay_saved_y);
    overlay_.saved_x = bus.read(ram::overlay_saved_x);
    overlay_.scene_flag = bus.read(ram::overlay_scene_flag);
    if (rooms_.state().transition_active == 1 &&
        rooms_.state().pending_room >= 0x50 &&
        rooms_.state().pending_room < 0x78)
        special_transition_.import_legacy_state(bus);
    if (phases_.setup_menu_active())
        setup_menu_.import_legacy_state(bus);
    if (phases_.uses_room_palette())
        room_palette_.import_legacy_state(bus);
    if (phases_.uses_room_action_state())
        room_code_zero_action_.import_legacy_state(bus);
    if (phases_.uses_room_action_state() || opening_.state().prg_bank_shadow == 4 ||
        opening_.state().prg_bank_shadow == 2 ||
        (opening_.state().prg_bank_shadow == 1 && static_cast<std::uint8_t>(phases_.state().phase) == 0x13))
        vitals_.import_legacy_state(bus);
}

void SceneController::export_legacy_state(BootBus& bus) const {
    // Opening handoff fields overlap later scene RAM. The active scene state
    // wins if this controller has advanced since the title transition.
    audio_.export_legacy_state(bus);
    sprites_.export_legacy_state(bus);
    hud_.export_legacy_state(bus);
    bus.write(ram::overlay_countdown, overlay_.countdown);
    bus.write(ram::overlay_saved_y, overlay_.saved_y);
    bus.write(ram::overlay_saved_x, overlay_.saved_x);
    bus.write(ram::overlay_scene_flag, overlay_.scene_flag);
    opening_.export_legacy_state(bus);
    phases_.export_legacy_state(bus);
    clock_.export_legacy_state(bus);
    rooms_.export_legacy_state(bus);
    input_.export_legacy_state(bus);
    encounters_.export_legacy_state(bus);
    // Retain effect work outside phase two, but let later active-bank views
    // win shared addresses (notably the room allocator's $0405 suffix).
    effects_.export_legacy_state(bus);
    // $29 and $38 are reused by this phase. Its state wins over the room
    // pending byte and the opening handoff timer in a mid-scene snapshot.
    if (phases_.uses_cinematic_state())
        cinematic_.export_legacy_state(bus);
    if (phases_.setup_menu_active())
        setup_menu_.export_legacy_state(bus);
    if (rooms_.state().transition_active == 1 &&
        rooms_.state().pending_room >= 0x50 && rooms_.state().pending_room < 0x78)
        special_transition_.export_legacy_state(bus);
    if (phases_.uses_room_palette())
        room_palette_.export_legacy_state(bus);
    if (phases_.uses_room_action_state())
        room_code_zero_action_.export_legacy_state(bus);
    if (phases_.uses_room_action_state() || opening_.state().prg_bank_shadow == 4 ||
        opening_.state().prg_bank_shadow == 2 ||
        (opening_.state().prg_bank_shadow == 1 && static_cast<std::uint8_t>(phases_.state().phase) == 0x13))
        vitals_.export_legacy_state(bus);
    // Bank four reuses encounter and scene scratch bytes for maze events.
    // Write the active bank's view last when producing a legacy snapshot.
    if (opening_.state().prg_bank_shadow == 4)
        maze_.export_legacy_state(bus);
    if (opening_.state().prg_bank_shadow == 2 ||
        (opening_.state().prg_bank_shadow == 1 && static_cast<std::uint8_t>(phases_.state().phase) == 0x13))
        pan_zoom_.export_legacy_state(bus);
    if (opening_.state().prg_bank_shadow == 1 && static_cast<std::uint8_t>(phases_.state().phase) != 0x13)
        pause_.export_legacy_state(bus);
}

bool SceneController::try_advance_bank_two_interrupt(BootBus& bus, GameplayCall& calls, InputSource* input) {
    const auto phase = bus.read(0x14);
    if (phase == 0x13) {
        const bool handled = try_advance_bank_two_live_interrupt(bus, calls, input);
        if (!handled) pan_zoom_.forget_interrupt_cpu_x();
        return handled;
    }
    if (bus.read(0xFB) != 2 || phase < 0x10 || phase > 0x12 ||
        bus.read(0x8010) != 0xA5 || bus.read(0x8011) != 0xFF) {
        pan_zoom_.forget_interrupt_cpu_x();
        return false;
    }
    constexpr std::array<std::pair<std::uint16_t,std::uint16_t>, 8> targets{{
        {0x8014,0xC1FD},{0x802A,0xC554},{0x806A,0x8211},{0x806D,0x89E2},
        {0x8070,0x8609},{0x8075,0xC22C},{0x815C,0xC0E6},{0x8163,0xC1FD}
    }};
    for (const auto& target : targets)
        if (bus.read(target.first) != 0x20 || read_word(bus, target.first+1) != target.second) {
            pan_zoom_.forget_interrupt_cpu_x();
            return false;
        }
    auto incoming_x = bus.cpu_x();
    if (!incoming_x && pan_zoom_.state().cpu_x_known)
        incoming_x = pan_zoom_.state().cpu_x_after_interrupt;
    import_legacy_state(bus);
    if (phase == 0x10) {
        if (owned_execution_) return advance_bank_two_setup_unchecked(bus,calls);
        detail::BankedPreviewBus memory(bus, 2);
        auto preview = *this;
        SetupGameplayProbe probe;
        if (!preview.advance_bank_two_setup_unchecked(memory, probe) || !memory.valid() || probe.count != 0)
            return false;
        return advance_bank_two_setup_unchecked(bus, calls);
    }
    if (phase == 0x12 && !incoming_x) return false;
    if (phase == 0x11) {
        if (bus.read(0x8081) != 0x20 || read_word(bus, 0x8082) != 0x837A) return false;
    }
    if (owned_execution_) return advance_bank_two_entry_body(bus,calls,phase,incoming_x.value_or(0));
    // Validate the complete entry, including the raw room's sound command
    // and nested audio tick, before publishing phase, PPU or queue changes.
    detail::BankedPreviewBus memory(bus, 2);
    auto preview = *this;
    SetupGameplayProbe probe;
    if (!preview.advance_bank_two_entry_body(memory, probe, phase, incoming_x.value_or(0)) ||
        !memory.valid() || probe.count != 0) return false;
    return advance_bank_two_entry_body(bus, calls, phase, incoming_x.value_or(0));
}

bool SceneController::advance_bank_two_entry_body(BootBus& bus, GameplayCall& calls,
    std::uint8_t phase, std::uint8_t incoming_cpu_x) {
    set_ppu_control(bus, static_cast<std::uint8_t>(bus.read(0xFF) & 0x7F));
    if (phase == 0x11) {
        if (!pan_zoom_.advance_entry_scroll(bus, room_palette_)) return false;
    } else {
        set_ppu_mask(bus, 0x18);
        bus.write(0x14, 0x13);
        audio_.import_legacy_state(bus);
        const PanZoomRoomTables tables(pan_zoom_.state().room);
        audio_.queue_command(bus, bus.read(tables.activation_sound_address()), incoming_cpu_x);
        pan_zoom_.finish_activation_raster(bus);
        clock_.advance(bus);
    }
    audio_.import_legacy_state(bus);

    if (audio_.advance_mapped_tick(bus,2)!=AudioTickResult::Complete) return false;
    set_ppu_control(bus, static_cast<std::uint8_t>(bus.read(0xFF) | 0x80));
    import_legacy_state(bus);
    // Bank-five $A3C7-$A401 ends with X=$10 for every channel-control
    // branch; the fixed mapper/control return primitives preserve X.
    pan_zoom_.remember_interrupt_cpu_x(0x10);
    return true;
}

bool SceneController::advance_bank_two_setup_unchecked(BootBus& bus, GameplayCall& calls) {
    set_ppu_control(bus, static_cast<std::uint8_t>(bus.read(0xFF) & 0x7F));
    const auto ammunition = static_cast<std::uint16_t>(sprites_.state().ammo_low |
        (sprites_.state().ammo_high << 8));
    pan_zoom_.begin_setup(bus, ammunition);
    if (!pan_zoom_.initialize_scene(bus, rooms_)) return false;
    const auto cpu_x = pan_zoom_.initialize_objects(bus, sprites_);
    if (!cpu_x) return false;
    pan_zoom_.initialize_targets(bus);
    audio_.import_legacy_state(bus);
    audio_.queue_command(bus, 0, pan_zoom_.state().room == 0x69 ? *cpu_x : 0x30);
    bus.write(0x14, 0x11);
    audio_.import_legacy_state(bus);

    if (audio_.advance_mapped_tick(bus,2)!=AudioTickResult::Complete) return false;
    set_ppu_control(bus, static_cast<std::uint8_t>(bus.read(0xFF) | 0x80));
    import_legacy_state(bus);
    pan_zoom_.remember_interrupt_cpu_x(0x10);
    return true;
}

std::optional<std::uint8_t> SceneController::advance_bank_two_object_damage(
    BootBus& bus, std::uint8_t incoming_cpu_x) {
    if (bus.read(0xFB) != 2) return std::nullopt;
    import_legacy_state(bus);
    const auto cpu_x = pan_zoom_.apply_object_damage(bus, vitals_, incoming_cpu_x);
    hud_.import_legacy_state(bus);
    return cpu_x;
}

std::optional<std::uint8_t> SceneController::advance_bank_two_special_countdown(
    BootBus& bus, std::uint8_t incoming_cpu_x) {
    if (bus.read(0xFB) != 2) return std::nullopt;
    import_legacy_state(bus);
    const auto cpu_x = pan_zoom_.advance_special_countdown(bus, incoming_cpu_x);
    hud_.import_legacy_state(bus);
    return cpu_x;
}

bool SceneController::return_from_bank_two_room(BootBus& bus) {
    if (bus.read(0xFB) != 2)
        return false;
    import_legacy_state(bus);
    pan_zoom_.schedule_room_return(bus, rooms_, phases_, opening_);
    import_legacy_state(bus);
    return true;
}

std::optional<PanZoomExitResult> SceneController::advance_bank_two_exit_tail(
    BootBus& bus, AudioCall& audio_calls, std::uint8_t incoming_cpu_x, InputSource* input) {
    const auto bank = bus.read(0xFB);
    // $88AA can already have selected the bank-five death opening while
    // physical bank two still runs this tail. Verify its mapped entry bytes.
    if ((bank != 2 && !(bank == 5 && (bus.read(0x497) & 0x80) != 0)) ||
        bus.read(0x14) != 0x13 ||
        bus.read(0x80BE) != 0xAD || read_word(bus, 0x80BF) != 0x497)
        return std::nullopt;
    import_legacy_state(bus);
    pan_zoom_.import_legacy_state(bus);
    if ((pan_zoom_.state().failure_status & 0x80) != 0) {
        pan_zoom_.finish_failure_return(bus);
        import_legacy_state(bus);
        return PanZoomExitResult{PanZoomExitRoute::InterruptReturn, incoming_cpu_x};
    }
    poll_input(bus, input); // $C2D9 returns X one, including logical input hooks.
    auto result = pan_zoom_.advance_exit_delay(bus, audio_, 1);
    if (result.route == PanZoomExitRoute::RoomReturn) {
        audio_.import_legacy_state(bus);
        if (audio_.advance_mapped_tick(bus,2)!=AudioTickResult::Complete) return std::nullopt;
        // The mapped driver exit establishes X=$10; its own tests execute
        // the original bank-five $A3C7 instructions for this property.
        result.cpu_x = 0x10;
        pan_zoom_.import_legacy_state(bus); rooms_.import_legacy_state(bus);
        phases_.import_legacy_state(bus); opening_.import_legacy_state(bus);
        pan_zoom_.schedule_room_return(bus, rooms_, phases_, opening_);
    }
    import_legacy_state(bus);
    // Serial input's $00 scratch is now retained by the typed pan/zoom view
    // on raster returns. The bank-zero room handoff deliberately changes owner.
    return result;
}

std::optional<std::uint8_t> SceneController::advance_bank_two_special_variant(
    BootBus& bus, std::uint8_t incoming_cpu_x) {
    if (bus.read(0xFB) != 2 || bus.read(0x17) != 0x69)
        return std::nullopt;
    import_legacy_state(bus);
    return pan_zoom_.advance_special_variant(bus, sprites_, audio_, clock_.state().frame, incoming_cpu_x);
}

std::optional<std::uint8_t> SceneController::advance_bank_two_target_direction(
    BootBus& bus, std::uint8_t incoming_cpu_x) {
    if (bus.read(0xFB) != 2) return std::nullopt;
    import_legacy_state(bus);
    pan_zoom_.update_last_target_direction(bus, clock_.state().frame);
    return incoming_cpu_x;
}

std::optional<std::uint8_t> SceneController::advance_bank_two_health_tail(
    BootBus& bus, std::uint8_t incoming_cpu_x) {
    if (bus.read(0xFB) != 2) return std::nullopt;
    import_legacy_state(bus);
    pan_zoom_.advance_health_warning(bus, vitals_, audio_, incoming_cpu_x);
    const auto cpu_x = pan_zoom_.advance_failure(bus, vitals_, sprites_, hud_,
        audio_, opening_, clock_.state().frame, incoming_cpu_x);
    hud_.import_legacy_state(bus);
    return cpu_x;
}

std::optional<std::uint8_t> SceneController::allocate_pan_zoom_object_oam(BootBus& bus) {
    if (bus.read(0xFB) != 1 || bus.read(0x14) != 0x13)
        return std::nullopt;
    import_legacy_state(bus);
    return pan_zoom_.allocate_object_oam(bus);
}

std::optional<std::uint8_t> SceneController::project_pan_zoom_object(BootBus& bus) {
    if (bus.read(0xFB) != 1 || bus.read(0x14) != 0x13) return std::nullopt;
    import_legacy_state(bus);
    return pan_zoom_.project_object(bus);
}

std::optional<std::uint8_t> SceneController::mark_pan_zoom_object_hits(BootBus& bus) {
    if (bus.read(0xFB) != 1 || bus.read(0x14) != 0x13)
        return std::nullopt;
    import_legacy_state(bus);
    return pan_zoom_.mark_object_hits(bus);
}

std::optional<std::uint8_t> SceneController::advance_pan_zoom_shot_animation(
    BootBus& bus, std::uint8_t incoming_cpu_x) {
    if (bus.read(0xFB) != 1 || bus.read(0x14) != 0x13) return std::nullopt;
    import_legacy_state(bus);
    const auto result = pan_zoom_.advance_shot_animation(bus, sprites_, audio_,
        input_.state().player_one_pressed, incoming_cpu_x);
    sprites_.import_legacy_state(bus);
    return result;
}

std::optional<std::uint8_t> SceneController::resolve_pan_zoom_object_hits(
    BootBus& bus, std::uint8_t incoming_cpu_x) {
    if (bus.read(0xFB) != 1 || bus.read(0x14) != 0x13)
        return std::nullopt;
    import_legacy_state(bus);
    return pan_zoom_.resolve_object_hits(bus, vitals_, sprites_, clock_.state().frame, incoming_cpu_x);
}

std::optional<std::uint8_t> SceneController::advance_pan_zoom_shot_frame(
    BootBus& bus, std::uint8_t incoming_cpu_x) {
    if (bus.read(0xFB) != 1 || bus.read(0x14) != 0x13)
        return std::nullopt;
    import_legacy_state(bus);
    const auto result = pan_zoom_.advance_shot_frame(bus, vitals_, sprites_, audio_,
        input_.state().player_one_pressed, clock_.state().frame, incoming_cpu_x);
    sprites_.import_legacy_state(bus);
    return result;
}

void SceneController::advance_clock(BootBus& bus) {
    clock_.advance(bus);
}

std::optional<std::uint8_t> SceneController::advance_pan_zoom_object_script(
    BootBus& bus, std::uint8_t incoming_cpu_x, bool decrement_wait) {
    if (bus.read(0xFB) != 1 || bus.read(0x14) != 0x13) return std::nullopt;
    import_legacy_state(bus);
    return pan_zoom_.advance_object_script(bus, clock_.state().frame, incoming_cpu_x, decrement_wait);
}

std::optional<std::uint8_t> SceneController::advance_pan_zoom_object(
    BootBus& bus, std::uint8_t incoming_cpu_x) {
    if (bus.read(0xFB) != 1 || bus.read(0x14) != 0x13)
        return std::nullopt;
    import_legacy_state(bus);
    const auto result = pan_zoom_.advance_object(bus, audio_, sprites_, rooms_, clock_.state().frame, incoming_cpu_x);
    rooms_.import_legacy_state(bus);
    return result;
}

std::optional<std::uint8_t> SceneController::advance_pan_zoom_objects(BootBus& bus) {
    if (bus.read(0xFB) != 1 || bus.read(0x14) != 0x13)
        return std::nullopt;
    import_legacy_state(bus);
    const auto ammunition = static_cast<std::uint16_t>(sprites_.state().ammo_low | (sprites_.state().ammo_high << 8));
    const auto result = pan_zoom_.advance_objects(bus, audio_, sprites_, rooms_, ammunition, clock_.state().frame);
    rooms_.import_legacy_state(bus);
    return result;
}

void SceneController::select_pending_scene(BootBus& bus, std::uint8_t room,
                                           std::uint8_t packed_scroll) {
    rooms_.select_pending_scene(bus, room, packed_scroll);
}

void SceneController::select_pending_scene(std::uint8_t room,
                                           std::uint8_t packed_scroll) noexcept {
    rooms_.select_pending_scene(room, packed_scroll);
}

void SceneController::prepare_scene_state() noexcept {
    // These managers own the scene fields after initialization. $30 has two
    // typed observers, which must agree before the phase-one countdown.
    sprites_.clear_scene_step();
    encounters_.clear_scene_work();
    cinematic_.clear_scene_palette_step();
    vitals_.begin_scene();
    room_code_zero_action_.clear_scene_hit_flash();
    overlay_.scene_flag = 0;
    phases_.prepare_scene();
    rooms_.prepare_initial_state();
}

void SceneController::prepare_scene_state(SceneStartRequest request) noexcept {
    rooms_.select_pending_scene(request.room, request.packed_scroll);
    prepare_scene_state();
}

void SceneController::prepare_scene_state(SceneStartRequest request,
                                          const RoomRecord& record) noexcept {
    prepare_scene_state(request);
    rooms_.select_room_record(record);
}

void SceneController::reset_scene_runtime_state(BootBus& bus) {
    // $CBA3 clears these shared flags in the original order for later routines.
    sprites_.mirror_scene_step(bus);
    cinematic_.mirror_scene_palette_step(bus);
    room_code_zero_action_.mirror_scene_hit_flash(bus);
    bus.write(ram::overlay_scene_flag, overlay_.scene_flag);
    encounters_.mirror_ppu_transition_state(bus);
}

void SceneController::initialize_scene(BootBus& bus) {
    prepare_scene_state();
    apply_prepared_scene(bus);
}

void SceneController::start_prepared_scene(BootBus& bus) {
    apply_prepared_scene(bus);
    phases_.enter_prepared_scroll_transition(bus);
    queue_sound_command(bus, 0, 0xF0);
}

void SceneController::commit_staged_scene(BootBus& bus) {
    const RoomState& room = rooms_.state();
    rooms_.select_pending_scene(bus, room.pending_room,
                                room.packed_initial_scroll);
    start_prepared_scene(bus);
}

void SceneController::start_scene(BootBus& bus, SceneStartRequest request) {
    prepare_scene_state(request);
    commit_staged_scene(bus);
}

void SceneController::start_scene(BootBus& bus, SceneStartRequest request,
                                  const RoomRecord& record) {
    prepare_scene_state(request, record);
    commit_staged_scene(bus);
}

void SceneController::apply_prepared_scene(BootBus& bus) {
    reset_scene_runtime_state(bus);
    phases_.mirror_transition_countdown(bus);
    rooms_.apply_initial_state(bus);
    vitals_.import_legacy_state(bus);

    // Room initialization has now written the shared character and object
    // fields. Keep their typed observers in step with those RAM effects.
    sprites_.begin_scene();
    encounters_.begin_scene();
    room_code_zero_action_.begin_scene();
}

void SceneController::advance_setup_selector_zero(BootBus& bus, InputSource* input) {
    rooms_.select_chr_bank_zero(bus, 0x1F);
    const bool special_combination = opening_.state().opening_section == 3 &&
        (input_.state().player_one_held & 0xFB) == 0x1B && input_.state().player_two_held == 0x53;
    phases_.resolve_opening_choice(special_combination);
    phases_.mirror_setup_choice(bus);
    phases_.mirror_setup_selector(bus);
    if (special_combination) {
        rooms_.select_chr_bank_zero(bus, 0x0F);
    }
    poll_input(bus, input); // $FE68 selector tail.
}

void SceneController::advance_setup_selector_one(BootBus& bus, InputSource* input) {
    // $FD61/$FDAA: this selector always maps CHR bank $1F before drawing.
    rooms_.select_chr_bank_zero(bus, 0x1F);
    const SetupMenuResult result = setup_menu_.advance(bus,
        phases_.state().setup_choice, input_.state().player_one_held,
        input_.state().player_one_pressed, clock_.state().frame);
    // The menu publishes $0107 only on a successful pair-list move.
    phases_.select_setup_choice(result.choice);
    if (result.confirmed) {
        phases_.select_setup(bus, SetupStage::ApplyChoice);
        rooms_.select_chr_bank_zero(bus, 0);
    }
    poll_input(bus, input); // $FE68 selector tail.
}

void SceneController::advance_setup_selector_two(BootBus& bus, InputSource* input) {
    // $FD61 maps CHR bank $1F before branching to $FE38 for selector two.
    rooms_.select_chr_bank_zero(bus, 0x1F);

    const std::uint8_t choice = phases_.state().setup_choice;
    rooms_.select_pending_room(bus, choice);

    sprites_.set_initial_ammo(bus, choice == 0 ? 0 : 0x32);

    if (const auto variant = setup_menu_.sound_variant_for_choice(bus, choice))
        phases_.select_sound_variant(bus, *variant);
    rooms_.set_spawn_coordinate(bus, 0x77);
    phases_.advance_setup(bus);
    poll_input(bus, input); // Shared $FE68 tail.
}

void SceneController::prepare_act_choice(BootBus& bus,std::uint8_t room) {
    phases_.restore({GameplayPhase::Setup,SetupStage::ApplyChoice,0,room,0});
    phases_.mirror_phase(bus);phases_.mirror_setup_selector(bus);phases_.mirror_setup_choice(bus);
    encounters_.select_fixed_bank(bus);
}
bool SceneController::prepare_maze_entry(BootBus& bus,std::uint8_t selector) {
    if(selector>=18)return false;
    rooms_.select_pending_room(bus,static_cast<std::uint8_t>(0x78+selector));
    phases_.enter_bank_four_handoff(bus);
    opening_.enter_banked_room(bus,rooms_.state().pending_room,0);
    maze_.import_legacy_state(bus);
    // The campaign supplies this in scrolling-scene setup, bypassed here.
    sprites_.set_ammunition(bus,400);
    return true;
}
bool SceneController::finish_act_choice(BootBus& bus,ActStartRequest request,const MazeWorld* world) {
    if(phases_.state().phase!=GameplayPhase::Setup || phases_.state().setup_selector!=SetupStage::Ready ||
       rooms_.state().pending_room!=request.room)return false;
    if(request.maze_resume && (!world || !maze_.prepare_story_resume(bus,*world,*request.maze_resume)))return false;
    // True act entries differ from the original hidden checkpoint pairs.
    // Supply these inputs after ApplyChoice, before the ordinary room loader.
    rooms_.select_pending_scene(bus,request.room,request.packed_scroll);
    rooms_.set_spawn_coordinate(bus,request.spawn);
    phases_.select_sound_variant(bus,request.sound_variant);
    return true;
}

void SceneController::poll_input(BootBus& bus, InputSource* input) {
    input_.poll(bus, input);
}

void SceneController::synchronize_phase_one_state(BootBus& bus) {
    input_.import_legacy_state(bus);
    rooms_.synchronize_transition_scroll(bus);
    synchronize_frame_counter(bus);
    phases_.synchronize_scroll_transition(bus);
}

void SceneController::synchronize_frame_counter(BootBus& bus) {
    clock_.synchronize_frame(bus);
}

PhaseZeroResult SceneController::advance_phase_zero(BootBus& bus, GameplayCall&,
                                                     InputSource* input) {
    encounters_.set_room_dispatch_output(bus, 0);
    bus.write(0x00F8, 0x1F);
    write_mmc1_control(bus, 0x1F);
    encounters_.select_fixed_bank(bus);
    if (!phases_.setup_ready()) {
        transfer_sprites_to_oam(bus);
        transfer_sprites_to_oam(bus); // The ROM intentionally performs two DMAs.
        bus.read(0x2002);
        switch (phases_.setup_route()) {
        case SetupRoute::OpeningChoice:
            advance_setup_selector_zero(bus, input);
            break;
        case SetupRoute::ApplyChoice:
            advance_setup_selector_two(bus, input);
            break;
        case SetupRoute::Menu:
            advance_setup_selector_one(bus, input);
            break;
        }
        bus.read(0x2002);
        return PhaseZeroResult::Waiting;
    }

    prepare_scene_state();
    start_prepared_scene(bus);
    return PhaseZeroResult::Initialized;
}

bool SceneController::advance_phase_one(BootBus& bus, GameplayCall& calls) {
    (void)calls;
    set_ppu_mask(bus, 0);
    rooms_.advance_transition_scroll(bus);
    input_.set_player_one_held(bus, 0x80);
    rooms_.mirror_transition_scroll_offset(bus);
    transfer_sprites_to_oam(bus);
    if (!advance_room_palette(bus)) return false;
    synchronize_phase_one_state(bus);
    restore_ppu_scroll(bus);
    clock_.align_even_frame(bus);
    if (!phases_.advance_scroll_transition()) {
        phases_.mirror_transition_countdown(bus);
        return true;
    }
    input_.set_player_one_held(bus, 0);
    rooms_.align_transition_scroll(bus);
    phases_.mirror_phase(bus);
    return true;
}

bool SceneController::advance_phase_two(BootBus& bus, GameplayCall& calls) {
    // $CA6A-$CA76. The event lookup may complete the scene before the
    // current interrupt's DMA and effect pass; preserve that call order.
    const auto lookup = effects_.lookup_event(bus, rooms_.state());
    if (lookup == SceneEffectResult::Unsupported) return false;
    if (lookup == SceneEffectResult::CompleteScene) complete_phase_two(bus, calls);
    transfer_sprites_to_oam(bus);
    const auto effect = effects_.advance(bus, clock_.state().frame);
    if (effect == SceneEffectResult::Unsupported) return false;
    if (effect == SceneEffectResult::CompleteScene) complete_phase_two(bus, calls);
    bus.read(0x2002);
    import_legacy_state(bus);
    return true;
}

void SceneController::complete_phase_two(BootBus& bus, GameplayCall&) {
    rooms_.load_palette(bus);
    upload_palette(bus);
    room_code_zero_action_.capture_base_palette(bus);
    const RoomState room = rooms_.state();
    bus.write(0x00FD, room.fine_scroll);
    restore_ppu_scroll(bus);
    sprites_.import_legacy_state(bus);
    sprites_.initialize_character(bus, room.record_address,
                                  room.spawn_coordinate);
    import_legacy_state(bus);
    rooms_.finish_scene_transition(bus);
    encounters_.clear_character_setup(bus); // Consumed by $F4B8.
    write_mmc1_chr_bank_zero(bus, rooms_.state().chr_bank_zero);
    write_mmc1_chr_bank_one(bus, rooms_.state().chr_bank_one);
    const RoomDispatchCode room_code = rooms_.dispatch_code_for_completion(bus);
    const RoomState current_room = rooms_.state();
    phases_.enter_room_code(bus, room_code);
    set_ppu_mask(bus, 0x18);
    queue_room_transition_sound(bus, audio_, current_room.active_room,
                                phases_.state().sound_variant);
}

bool SceneController::try_start_phase_three_encounter(BootBus& bus) {
    return encounters_.try_start_phase_three(bus,
        static_cast<std::uint8_t>(phases_.state().phase));
}

void SceneController::begin_phase_seven_encounter(BootBus& bus) {
    encounters_.begin_phase_seven_script(bus);
}

EncounterFrameResult SceneController::advance_bank_three_frame(BootBus& bus,
    GameplayCall& calls, InputSource* input) {
    return try_advance_bank_three_interrupt(bus,calls,input)
        ? EncounterFrameResult::Complete : EncounterFrameResult::Unsupported;
}

bool SceneController::advance_bank_three_frame_unchecked(BootBus& bus,
    GameplayCall& calls, InputSource* input) {
    return advance_bank_three_frame_body(bus,calls,input);
}

bool SceneController::advance_bank_three_frame_body(BootBus& bus, GameplayCall& calls,
                                                   InputSource* input) {
    advance_bank_three_scene_stage(bus, input);
    if (!encounters_.native_frame_supported()) return false;
    return advance_bank_three_audio_tail(bus,calls);
}

void SceneController::advance_bank_three_scene_stage(BootBus& bus, InputSource* input) {
    encounters_.advance_bank_three_frame(bus, input);
    import_legacy_state(bus);
}

bool SceneController::advance_bank_three_audio_tail(BootBus& bus, GameplayCall& calls) {
    if (encounters_.state().prg_bank_shadow != 0) {

        if (audio_.advance_mapped_tick(bus,encounters_.state().prg_bank_shadow)!=AudioTickResult::Complete)
            return false;
        import_legacy_state(bus);
    }
    return true;
}

bool SceneController::initialize_bank_four_maze_room(BootBus& bus) {
    maze_.import_legacy_state(bus);
    const bool accepted = maze_.initialize_room(bus);
    opening_.import_legacy_state(bus);
    phases_.import_legacy_state(bus);
    encounters_.import_legacy_state(bus);
    return accepted;
}

bool SceneController::sample_bank_four_maze_view(BootBus& bus) {
    maze_.import_legacy_state(bus);
    if (!maze_.sample_map_view(bus)) return false;
    opening_.import_legacy_state(bus); // keep bank-four snapshot export active
    return true;
}

bool SceneController::spawn_bank_four_maze_view_object(BootBus& bus) {
    maze_.import_legacy_state(bus);
    const bool handled = maze_.spawn_object_for_view(bus);
    opening_.import_legacy_state(bus);
    encounters_.import_legacy_state(bus);
    return handled;
}

void SceneController::prepare_bank_four_maze_grenade_slot(BootBus& bus) {
    maze_.import_legacy_state(bus);
    maze_.prepare_grenade_display_slot(bus);
    opening_.import_legacy_state(bus);
}

bool SceneController::draw_bank_four_maze_grenade_icons(BootBus& bus) {
    maze_.import_legacy_state(bus);
    if (!maze_.draw_grenade_charge_icons(bus)) return false;
    opening_.import_legacy_state(bus);
    return true;
}

bool SceneController::try_advance_bank_four_maze_grenade_input(
    BootBus& bus, std::uint8_t newly_pressed) {
    maze_.import_legacy_state(bus);
    const bool handled = maze_.try_advance_grenade_input(bus, newly_pressed);
    if (handled)
        opening_.import_legacy_state(bus);
    return handled;
}

bool SceneController::try_advance_bank_four_maze_idle_input(
    BootBus& bus, std::uint8_t newly_pressed) {
    maze_.import_legacy_state(bus);
    sprites_.import_legacy_state(bus);
    vitals_.import_legacy_state(bus);
    const bool handled = maze_.try_advance_idle_input(
        bus, newly_pressed, sprites_, vitals_);
    if (handled) {
        opening_.import_legacy_state(bus); // retain bank-four snapshot export
        hud_.import_legacy_state(bus); // shared health and OAM observers
    }
    return handled;
}

bool SceneController::try_advance_bank_four_maze_input(
    BootBus& bus, std::uint8_t newly_pressed, std::uint8_t inherited_cpu_x) {
    maze_.import_legacy_state(bus);
    sprites_.import_legacy_state(bus);
    vitals_.import_legacy_state(bus);
    audio_.import_legacy_state(bus);
    const bool handled = maze_.try_advance_input(
        bus, newly_pressed, sprites_, vitals_, audio_, inherited_cpu_x);
    if (handled) {
        opening_.import_legacy_state(bus);
        hud_.import_legacy_state(bus);
    }
    return handled;
}

bool SceneController::advance_bank_four_maze_objects(BootBus& bus) {
    return advance_bank_four_maze_objects_with_views(bus, nullptr);
}

bool SceneController::advance_bank_four_maze_objects(BootBus& bus, GameplayCall& calls) {
    SceneMazeViewServices views(true);
    return advance_bank_four_maze_objects_with_views(bus, &views);
}

bool SceneController::advance_bank_four_maze_objects_with_views(BootBus& bus, MazeViewServices* views) {
    maze_.import_legacy_state(bus);
    audio_.import_legacy_state(bus);
    sprites_.import_legacy_state(bus);
    vitals_.import_legacy_state(bus);
    input_.import_legacy_state(bus);
    rooms_.synchronize_chr_shadows(bus);
    if (!maze_.advance_objects(bus, audio_, sprites_, vitals_,
            input_.state().player_one_pressed, rooms_.state().chr_bank_one, views))
        return false;
    opening_.import_legacy_state(bus);
    encounters_.import_legacy_state(bus);
    hud_.import_legacy_state(bus);
    return true;
}

bool SceneController::advance_bank_four_maze_drawing_request(BootBus& bus) {
    maze_.import_legacy_state(bus);
    if (!maze_.advance_drawing_request(bus, PpuStreamSourcePolicy::RejectStackRam))
        return false;
    opening_.import_legacy_state(bus);
    return true;
}

bool SceneController::render_bank_four_maze_objects(BootBus& bus) {
    const auto phase = static_cast<std::uint8_t>(phases_.state().phase);
    room_code_zero_action_.import_legacy_state(bus);
    if (!room_code_zero_action_.render_bank_six_objects(
            bus, room_code_zero_action_.state().object_type_codes[15], phase)) return false;
    maze_.import_legacy_state(bus);
    encounters_.import_legacy_state(bus);
    return true;
}

bool SceneController::advance_bank_four_maze_object_frame_unchecked(BootBus& bus, MazeViewServices* views) {
    maze_.select_frame_handler(bus);
    maze_.begin_object_update_frame(bus);
    // $8168/$816B both execute the entire reverse object update. A new
    // visual can initialize in the first pass and tick in the second.
    if (!advance_bank_four_maze_objects_with_views(bus, views) ||
        !advance_bank_four_maze_objects_with_views(bus, views))
        return false;

    if (!render_bank_four_maze_objects(bus))
        return false;
    // The drawing wrapper captures both the rendered records and full
    // OAM records, then clears and processes the pending $0502 request.
    if (!advance_bank_four_maze_drawing_request(bus))
        return false;
    restore_ppu_scroll(bus); // $8174 tail-jumps to fixed-bank $C196.
    sprites_.import_legacy_state(bus);
    hud_.import_legacy_state(bus);
    encounters_.import_legacy_state(bus);
    return true;
}

bool SceneController::advance_bank_four_maze_object_frame(BootBus& bus) {
    return advance_bank_four_maze_object_frame_with_views(bus, nullptr);
}

bool SceneController::advance_bank_four_maze_object_frame_with_views(BootBus& bus, MazeViewServices* views) {
    import_legacy_state(bus);
    if (bus.read(0x00FB) != 4 || maze_.state().frame_state != 6 ||
        read_word(bus, 0x80D1) != 0x8165 ||
        bus.read(0x8165) != 0xEE || read_word(bus, 0x8166) != 0x0500)
        return false;
    constexpr std::array<std::uint16_t, 5> targets{0xB474,0xB474,0xC309,0x9049,0xC196};
    for (unsigned i = 0; i < targets.size(); ++i) {
        const auto call = static_cast<std::uint16_t>(0x8168 + 3 * i);
        if (bus.read(call) != (i == 4 ? 0x4C : 0x20) ||
            read_word(bus, static_cast<std::uint16_t>(call + 1)) != targets[i])
            return false;
    }
    if (owned_execution_) return advance_bank_four_maze_object_frame_unchecked(bus,views);
    detail::MazePreviewBus preview_bus(bus);
    auto preview = *this;
    SceneMazeViewServices preview_views;
    if (!preview.advance_bank_four_maze_object_frame_unchecked(preview_bus, views ? &preview_views : nullptr))
        return false;
    return advance_bank_four_maze_object_frame_unchecked(bus, views);
}

bool SceneController::advance_bank_four_maze_interrupt_prefix(BootBus& bus) {
    bus.read(0x2002);
    set_ppu_control(bus, static_cast<std::uint8_t>(bus.read(0x00FF) & 0x7B));
    bus.write(0x2001, 0); // Temporary hardware blanking leaves $FE intact.
    bus.read(0x2002);
    transfer_sprites_to_oam(bus);
    bus.read(0x2002);
    if (!advance_bank_four_maze_drawing_request(bus))
        return false;
    bus.write(0x2001, bus.read(0x00FE));
    restore_ppu_scroll(bus);
    return true;
}

void SceneController::advance_bank_four_maze_health_alert(BootBus& bus) {
    maze_.import_legacy_state(bus);
    vitals_.import_legacy_state(bus);
    audio_.import_legacy_state(bus);
    maze_.advance_health_alert(bus, static_cast<std::uint8_t>(vitals_.state().health), audio_);
    opening_.import_legacy_state(bus);
}

void SceneController::hide_bank_four_maze_blank_hud_digits(BootBus& bus) {
    hud_.import_legacy_state(bus);
    hud_.hide_blank_maze_digits(bus);
    maze_.import_legacy_state(bus); // OAM $02E0-$02FF has two typed observers.
    opening_.import_legacy_state(bus);
}

bool SceneController::advance_bank_four_maze_standard_body(
    BootBus& bus, std::uint8_t newly_pressed, MazeViewServices* views) {
    if(bus.maze_scenario()) {
        sprites_.import_legacy_state(bus);
        if(!maze_.state().remaining_grenade_charges && !(sprites_.state().ammo_low|sprites_.state().ammo_high))
            sprites_.set_ammunition(bus,1);
        if(!maze_.spawn_object_for_view(bus))return false;
    }
    // $C2D9 leaves X=1, inherited by the $8D25 shot sound.
    if (!try_advance_bank_four_maze_input(bus, newly_pressed, 1) ||
        !advance_bank_four_maze_objects_with_views(bus, views) || !render_bank_four_maze_objects(bus) ||
        !advance_bank_four_maze_navigation(bus, newly_pressed))
        return false;
    maze_.finish_standard_frame(bus, vitals_);
    opening_.import_legacy_state(bus);
    rooms_.import_legacy_state(bus);
    encounters_.import_legacy_state(bus);
    sprites_.import_legacy_state(bus);
    hud_.import_legacy_state(bus);
    return true;
}

bool SceneController::advance_bank_four_maze_standard_frame(
    BootBus& bus, InputSource* input) {
    return advance_bank_four_maze_standard_frame_with_views(bus, input, nullptr);
}

bool SceneController::advance_bank_four_maze_standard_frame_with_views(
    BootBus& bus, InputSource* input, MazeViewServices* views) {
    import_legacy_state(bus);
    if (bus.read(0x00FB) != 4 || maze_.state().frame_state != 8 ||
        read_word(bus, 0x80D5) != 0x8188 ||
        bus.read(0x8188) != 0xAD || read_word(bus, 0x8189) != 0x2002)
        return false;
    constexpr std::array<std::uint16_t, 5> targets{0xC2D9,0x8D25,0xB474,0xC309,0x9603};
    for (unsigned i = 0; i < targets.size(); ++i) {
        const auto call = static_cast<std::uint16_t>(0x818B + 3 * i);
        if (bus.read(call) != 0x20 ||
            read_word(bus, static_cast<std::uint16_t>(call + 1)) != targets[i])
            return false;
    }
    // Unknown sources can consume hardware state, so they retain the complete
    // all-input proof. The native host freezes buttons for this update: its
    // immutable preview permits proving just the actual edge without polling.
    const auto known=input ? input->preview(bus.read(0x10B)) : std::nullopt;
    const unsigned begin=known ? known->player_one_pressed : 0;
    const unsigned end=known ? begin+1 : 256;
    if (!owned_execution_) for (unsigned pressed = begin; pressed < end; ++pressed) {
        detail::MazePreviewBus preview_bus(bus);
        auto preview = *this;
        SceneMazeViewServices preview_views;
        preview.maze_.select_frame_handler(preview_bus);
        if(known) {
            preview.input_.restore(*known);
            preview.input_.export_legacy_state(preview_bus);
        } else preview.input_.set_player_one_pressed(preview_bus, static_cast<std::uint8_t>(pressed));
        if (!preview.advance_bank_four_maze_standard_body(
                preview_bus, static_cast<std::uint8_t>(pressed), views ? &preview_views : nullptr))
            return false;
    }
    maze_.select_frame_handler(bus);
    bus.read(0x2002);
    poll_input(bus, input);
    return advance_bank_four_maze_standard_body(bus, input_.state().player_one_pressed, views);
}

bool SceneController::upload_bank_four_maze_view_overlays(BootBus& bus) {
    maze_.import_legacy_state(bus);
    const bool handled = maze_.upload_view_overlays(bus);
    opening_.import_legacy_state(bus);
    return handled;
}

bool SceneController::show_bank_four_maze_interaction_graphic(
    BootBus& bus, bool alternate) {
    maze_.import_legacy_state(bus);
    if (!maze_.show_interaction_graphic(bus, alternate)) return false;
    opening_.import_legacy_state(bus);
    encounters_.import_legacy_state(bus);
    return true;
}

bool SceneController::update_bank_four_maze_view_interaction(BootBus& bus) {
    maze_.import_legacy_state(bus);
    const bool handled = maze_.update_view_interaction(bus);
    if (handled) {
        rooms_.import_legacy_state(bus); // $96EA may select a room handoff.
        encounters_.import_legacy_state(bus); // Event or art may append an object.
        opening_.import_legacy_state(bus); // PPU upload stub shares $05xx RAM.
    }
    return handled;
}

bool SceneController::copy_bank_four_maze_nametable_strips(BootBus& bus) {
    maze_.import_legacy_state(bus);
    return maze_.copy_view_nametable_strips(bus);
}

void SceneController::queue_bank_four_maze_view_sound(BootBus& bus) {
    audio_.import_legacy_state(bus);
    audio_.queue_command(bus, 0x1C, maze_.state().view_audio_cpu_x);
}

bool SceneController::advance_bank_four_maze_view_frame(
    BootBus& bus, GameplayCall& calls) {
    maze_.import_legacy_state(bus);
    if (!maze_.supports_native_view_frame(bus))
        return false;
    maze_.select_frame_handler(bus); // $80B3, before $828A's branch.
    // $828A clears bit 1 in the PPUCTRL shadow; $82B4 then runs the
    // complete view-body call sequence in ROM order.
    maze_.advance_frame_state_12_branch(bus); // Also publishes $82B4 at $6D/$6E.
    maze_.begin_view_frame(bus);
    if (!maze_.sample_map_view(bus)) return false;
    if (!build_bank_four_maze_view(bus, calls))
        return false;
    if (!maze_.draw_grenade_charge_icons(bus)) return false;
    if (!maze_.upload_view_overlays(bus) ||
        !maze_.update_view_interaction(bus) ||
        !maze_.copy_view_nametable_strips(bus) ||
        !maze_.spawn_object_for_view(bus))
        return false;
    queue_bank_four_maze_view_sound(bus);
    opening_.import_legacy_state(bus);
    rooms_.import_legacy_state(bus);
    encounters_.import_legacy_state(bus);
    return true;
}

bool SceneController::advance_bank_four_maze_turn_view_frame(
    BootBus& bus, GameplayCall& calls) {
    if (bus.read(0x00FB) != 4)
        return false;
    import_legacy_state(bus);
    if (!maze_.supports_native_turn_view_frame(bus))
        return false;
    maze_.select_frame_handler(bus);
    maze_.begin_turn_view_frame(bus);
    if (!maze_.sample_map_view(bus)) return false;
    if (!build_bank_four_maze_view(bus, calls))
        return false;
    if (!maze_.draw_grenade_charge_icons(bus)) return false;
    if (!maze_.upload_view_overlays(bus) ||
        !maze_.update_view_interaction(bus) ||
        !maze_.copy_view_nametable_strips(bus))
        return false;
    restore_ppu_scroll(bus); // $822D precedes the final $8AD3 spawn.
    if (!maze_.spawn_object_for_view(bus))
        return false;
    opening_.import_legacy_state(bus);
    rooms_.import_legacy_state(bus);
    encounters_.import_legacy_state(bus);
    sprites_.import_legacy_state(bus);
    hud_.import_legacy_state(bus);
    return true;
}

bool SceneController::advance_bank_four_maze_initial_view_frame(
    BootBus& bus, GameplayCall& calls) {
    if (bus.read(0x00FB) != 4)
        return false;
    import_legacy_state(bus);
    if (!maze_.supports_native_initial_view_frame(bus))
        return false;
    maze_.select_frame_handler(bus);
    maze_.begin_initial_view_frame(bus);
    if(maze_.state().facing>=4)return false;
    if (!maze_.sample_map_view(bus)) return false;
    if (!build_bank_four_maze_view(bus, calls))
        return false;
    if (!maze_.draw_grenade_charge_icons(bus)) return false;
    if (!maze_.upload_view_overlays(bus) || !maze_.update_view_interaction(bus) ||
        !maze_.copy_view_nametable_strips(bus))
        return false;
    restore_ppu_scroll(bus); // $8162 tail; no $8AD3 spawn or $1C cue here.
    import_legacy_state(bus);
    return true;
}

bool SceneController::advance_bank_four_maze_frame_0d(BootBus& bus) {
    if (bus.read(0x00FB) != 4 || !maze_.supports_native_frame_0d(bus))
        return false;
    maze_.select_frame_handler(bus);
    if (!maze_.begin_frame_state_0d(bus)) return false;
    restore_ppu_scroll(bus);
    maze_.finish_frame_state_0d(bus);
    // $86D1 has cleared the count, so $C309's record loop is empty.
    encounters_.import_legacy_state(bus);
    if (!render_bank_four_maze_objects(bus))
        return false;
    import_legacy_state(bus);
    return true;
}

bool SceneController::advance_bank_four_maze_destination_view_frame(BootBus& bus, GameplayCall& calls) {
    if (bus.read(0x00FB) != 4) return false;
    import_legacy_state(bus);
    if (!maze_.supports_native_frame_18(bus)) return false;
    const auto* scenario_portal=maze_.scenario_destination(bus);
    const bool scenario_door=scenario_portal && scenario_portal->door();
    maze_.select_frame_handler(bus);
    maze_.begin_frame_state_18(bus);
    if(maze_.state().selector>=18 || maze_.state().facing>=4)return false;
    if (!maze_.sample_map_view(bus)) return false;
    if (!build_bank_four_maze_view(bus, calls)) return false;
    if (!maze_.draw_grenade_charge_icons(bus)) return false;
    if (!maze_.upload_view_overlays(bus) || !maze_.update_view_interaction(bus) ||
        !maze_.copy_view_nametable_strips(bus)) return false;
    if(bus.maze_scenario() && !maze_.spawn_object_for_view(bus))return false;
    if(scenario_door)queue_bank_four_maze_view_sound(bus);
    restore_ppu_scroll(bus);
    import_legacy_state(bus);
    return true;
}

bool SceneController::advance_bank_four_maze_resume_view_frame(BootBus& bus, GameplayCall& calls) {
    if (bus.read(0x00FB) != 4) return false;
    import_legacy_state(bus);
    if (!maze_.supports_native_resume_view_frame(bus)) return false;
    maze_.select_frame_handler(bus);
    maze_.begin_resume_view_frame(bus);
    if(maze_.state().selector>=18 || maze_.state().facing>=4)return false;
    if (!maze_.sample_map_view(bus)) return false;
    if (!build_bank_four_maze_view(bus, calls)) return false;
    if (!maze_.draw_grenade_charge_icons(bus)) return false;
    if (!maze_.upload_view_overlays(bus) || !maze_.update_view_interaction(bus) ||
        !maze_.copy_view_nametable_strips(bus)) return false;
    restore_ppu_scroll(bus);
    import_legacy_state(bus);
    return true;
}

bool SceneController::advance_bank_four_maze_interaction_frame(BootBus& bus) {
    if (bus.read(0x00FB) != 4 || !maze_.supports_native_frame_14(bus))
        return false;
    maze_.select_frame_handler(bus);
    if (!maze_.begin_frame_state_14(bus)) return false;
    restore_ppu_scroll(bus);
    maze_.clear_view_objects(bus); // $8323 tail-jumps to $86D1, without rendering.
    import_legacy_state(bus);
    return true;
}

bool SceneController::upload_bank_four_maze_background_template(BootBus& bus) {
    return maze_.upload_view_background_template(bus);
}

bool SceneController::upload_bank_four_maze_view_decoration(BootBus& bus) {
    maze_.import_legacy_state(bus);
    if (!maze_.upload_view_decoration_stream(bus)) return false;
    opening_.import_legacy_state(bus);
    return true;
}

bool SceneController::upload_bank_four_maze_map_field_graphics(BootBus& bus) {
    maze_.import_legacy_state(bus);
    const bool handled = maze_.upload_map_field_graphics(bus);
    if (handled)
        opening_.import_legacy_state(bus);
    return handled;
}

bool SceneController::upload_bank_four_maze_edge_details(BootBus& bus) {
    maze_.import_legacy_state(bus);
    if (!maze_.upload_view_edge_details(bus)) return false;
    opening_.import_legacy_state(bus);
    return true;
}

bool SceneController::build_bank_four_maze_view(BootBus& bus,
                                               GameplayCall& calls) {
    maze_.import_legacy_state(bus);
    if (!maze_.supports_native_view_builder(bus))
        return false;
    // $9963 calls these four routines in order. Each reached upload still
    // reports failure; complete interrupt callers supply isolated admission
    // for this lower-level builder's possible RAM/video prefix.
    if (!maze_.upload_view_background_template(bus))
        return false;
    if (!maze_.upload_view_decoration_stream(bus)) return false;
    if (!maze_.upload_map_field_graphics(bus))
        return false;
    if (!maze_.upload_view_edge_details(bus)) return false;
    opening_.import_legacy_state(bus);
    audio_.import_legacy_state(bus);

    // $996F JSR $C0E6; $9972 JMP $C0E6: both are full driver ticks.
    const auto activity=phases_.state().phase==GameplayPhase::BankFourHandoff ? maze_.audio_activity() : AudioSceneActivity::Ordinary;
    if (audio_.advance_mapped_tick(bus,4,activity)!=AudioTickResult::Complete) return false;
    if (audio_.advance_mapped_tick(bus,4,activity)!=AudioTickResult::Complete) return false;
    opening_.import_legacy_state(bus);
    return true;
}

bool SceneController::advance_bank_four_maze_navigation(
    BootBus& bus, std::uint8_t newly_pressed) {
    maze_.import_legacy_state(bus);
    const bool advanced = maze_.advance_standard_navigation(bus, newly_pressed);
    if (advanced) {
        // Reassigned event words can route/append from any raw action.
        // Reconcile actual RAM effects rather than classifying the slot.
        rooms_.import_legacy_state(bus); // $8BC9's room handoff, if taken.
        encounters_.import_legacy_state(bus); // $B402's object append.
    }
    return advanced;
}

bool SceneController::advance_bank_four_maze_frame_10(
    BootBus& bus, InputSource* input) {
    maze_.import_legacy_state(bus);
    if (maze_.state().frame_state != 0x10)
        return false;
    poll_input(bus, input); // $826D calls fixed-bank $C2D9 first.
    return maze_.advance_frame_state_10(bus,
        input_.state().player_one_pressed);
}

bool SceneController::advance_bank_four_maze_frame_16(
    BootBus& bus, InputSource* input) {
    maze_.import_legacy_state(bus);
    if (maze_.state().frame_state != 0x16)
        return false;
    poll_input(bus, input); // $833D calls fixed-bank $C2D9 first.
    return maze_.advance_frame_state_16(bus,
        input_.state().player_one_pressed);
}

bool SceneController::advance_bank_four_maze_input_frame(
    BootBus& bus, InputSource* input) {
    maze_.import_legacy_state(bus);
    if (maze_.state().frame_state != 0x10 &&
        maze_.state().frame_state != 0x16)
        return false;
    poll_input(bus, input);
    const std::uint8_t pressed = input_.state().player_one_pressed;
    return maze_.state().frame_state == 0x10 ?
        maze_.advance_frame_state_10(bus, pressed) :
        maze_.advance_frame_state_16(bus, pressed);
}

bool SceneController::advance_bank_four_maze_frame(
    BootBus& bus, InputSource* input) {
    maze_.import_legacy_state(bus);
    if (maze_.state().frame_state < 4) {
        if (bus.read(0x00FB) != 4 || !maze_.supports_native_entry_frame(bus))
            return false;
        phases_.import_legacy_state(bus);
        audio_.import_legacy_state(bus);
        maze_.select_frame_handler(bus);
        if (!maze_.advance_entry_frame(bus, phases_, audio_))
            return false;
        import_legacy_state(bus);
        return true;
    }
    if (maze_.state().frame_state == 6)
        return advance_bank_four_maze_object_frame(bus);
    if (maze_.state().frame_state == 8)
        return advance_bank_four_maze_standard_frame(bus, input);
    if (maze_.state().frame_state == 0x0D)
        return advance_bank_four_maze_frame_0d(bus);
    if (maze_.state().frame_state == 0x14)
        return advance_bank_four_maze_interaction_frame(bus);
    if (maze_.state().frame_state == 0x1B) {
        if (!maze_.supports_native_frame_1b(bus)) return false;
        maze_.select_frame_handler(bus);
        const bool handled = maze_.advance_frame_state_1b(bus);
        if (handled) import_legacy_state(bus);
        return handled;
    }
    if (maze_.state().frame_state == 0x12) {
        if (!maze_.supports_native_frame_12_branch(bus))
            return false;
        maze_.select_frame_handler(bus);
        maze_.advance_frame_state_12_branch(bus);
        phases_.import_legacy_state(bus);
        encounters_.import_legacy_state(bus);
        return true;
    }
    if (!maze_.supports_native_frame_handler(bus))
        return false;
    maze_.select_frame_handler(bus); // $80B3 writes $006D/$006E.
    if (maze_.state().frame_state == 0x1F) {
        audio_.import_legacy_state(bus);
        const bool handled = maze_.begin_health_failure(bus, audio_);
        if (handled) import_legacy_state(bus);
        return handled;
    }
    if (maze_.state().frame_state == 0x20) {
        opening_.import_legacy_state(bus);
        const bool handled = maze_.advance_health_failure(bus, opening_);
        if (handled) import_legacy_state(bus);
        return handled;
    }
    if (maze_.state().frame_state == 7) {
        const bool handled = maze_.advance_frame_state_07(bus);
        if (handled) opening_.import_legacy_state(bus);
        return handled;
    }
    if (maze_.state().frame_state == 9) {
        audio_.import_legacy_state(bus);
        const bool handled = maze_.advance_frame_state_09(bus, audio_);
        if (handled) opening_.import_legacy_state(bus);
        return handled;
    }
    if (maze_.state().frame_state == 0x0A) {
        const bool handled = maze_.advance_frame_state_0a(bus);
        if (handled) {
            opening_.import_legacy_state(bus);
            rooms_.import_legacy_state(bus);
            phases_.import_legacy_state(bus);
            encounters_.import_legacy_state(bus);
        }
        return handled;
    }
    if (maze_.state().frame_state == 0x0E)
        return maze_.advance_frame_state_0e(bus);
    if (maze_.state().frame_state == 0x1A) {
        phases_.import_legacy_state(bus);
        const bool handled = maze_.advance_frame_state_1a(bus, phases_);
        if (handled) import_legacy_state(bus);
        return handled;
    }
    if (maze_.state().frame_state == 0x15) {
        const bool handled = maze_.advance_frame_state_15(bus);
        if (handled) import_legacy_state(bus);
        return handled;
    }
    if (maze_.state().frame_state == 0x0F)
        return maze_.advance_frame_state_0f(bus);
    if (maze_.advance_frame_and_disable_rendering(bus))
        return true;
    poll_input(bus, input);
    const std::uint8_t pressed = input_.state().player_one_pressed;
    return maze_.state().frame_state == 0x10 ?
        maze_.advance_frame_state_10(bus, pressed) :
        maze_.advance_frame_state_16(bus, pressed);
}

bool SceneController::advance_bank_four_maze_frame(
    BootBus& bus, GameplayCall& calls, InputSource* input) {
    maze_.import_legacy_state(bus);
    maze_.prepare_scenario_door_confirmation(bus);
    if (maze_.state().frame_state == 5)
        return advance_bank_four_maze_initial_view_frame(bus, calls);
    if (maze_.state().frame_state == 0x18)
        return advance_bank_four_maze_destination_view_frame(bus, calls);
    if (maze_.state().frame_state == 0x1D || maze_.state().frame_state == 0x1E)
        return advance_bank_four_maze_resume_view_frame(bus, calls);
    if (maze_.state().frame_state == 0x0B)
        return advance_bank_four_maze_turn_view_frame(bus, calls);
    if (maze_.state().frame_state == 0x12 &&
        maze_.redraw_builds_view(bus))
        return advance_bank_four_maze_view_frame(bus, calls);
    SceneMazeViewServices views(true);
    return advance_bank_four_maze_frame_with_views(bus, input, &views);
}

bool SceneController::advance_bank_four_maze_frame_with_views(
    BootBus& bus, InputSource* input, MazeViewServices* views) {
    const auto frame = bus.read(0x0500);
    if (frame == 6) return advance_bank_four_maze_object_frame_with_views(bus, views);
    if (frame == 8) return advance_bank_four_maze_standard_frame_with_views(bus, input, views);
    return advance_bank_four_maze_frame(bus, input);
}

bool SceneController::advance_room_code_one_palette(BootBus& bus) {
    // $F61E-$F633: the palette routine sees synthetic held-right input on
    // odd frames. Restore the real logical input immediately afterward.
    const std::uint8_t held = input_.state().player_one_held;
    input_.set_player_one_held(bus, (clock_.state().frame & 1) != 0 ? 0x80 : 0);
    const bool result = advance_room_palette(bus);
    input_.set_player_one_held(bus, held);
    return result;
}

bool SceneController::advance_room_palette(BootBus& bus) {
    // $CCE9 and the directional PPU rebuild run through typed managers.
    // The optional bank-three $8081 transition uses EncounterManager.
    encounters_.synchronize_scene_selector(bus);
    const auto base = room_palette_.advance_base(bus, encounters_, rooms_.state().palette_hold,
            rooms_.state().fine_scroll, rooms_.state().vertical_scroll,
            input_.state().player_one_held, encounters_.state().scene_selector,
            sprites_.state().room_code,
            room_interrupt_entry_x_ ? room_interrupt_entry_x_ : bus.cpu_x());
    if (base != RoomPaletteBaseResult::Scroll)
        return base == RoomPaletteBaseResult::Complete;
    input_.synchronize_player_one_held(bus);
    sprites_.import_legacy_state(bus);
    rooms_.synchronize_palette_scroll(bus);
    rooms_.advance_directional_scroll(bus, room_palette_, sprites_,
                                      input_.state().player_one_held,sprites_.state().flight.active());
    sprites_.adjust_directional_transition_x(bus, input_.state().player_one_held);
    if (room_palette_.state().pending_tile_upload == 0)
        return true;
    room_palette_.select_scroll_band_addresses(bus, rooms_.state().fine_scroll);
    room_palette_.capture_scroll_band_attributes(bus);
    restore_ppu_scroll(bus);
    if (!room_palette_.try_prepare_tile_lookup(bus, rooms_.state().coarse_scroll,
            rooms_.state().fine_scroll, rooms_.state().palette_option_high) ||
        !room_palette_.try_decode_tile_rows(bus, rooms_.state().palette_option_low) ||
        !room_palette_.try_merge_scroll_band_attributes(bus, rooms_.state().fine_scroll))
        return false;
    restore_ppu_scroll(bus);
    room_palette_.import_legacy_state(bus);
    return true;
}

void SceneController::apply_room_input_gate(BootBus& bus) {
    // The room owns the PPU sample and its RAM mirror. The controller only
    // applies the resulting logical input rule for room code two.
    if (!rooms_.sample_input_gate_tile(bus))
        return;
    const RoomState& room = rooms_.state();
    if (sprites_.state().room_code == 2 && room.sampled_ppu_tile >= 0x60) {
        input_.mask_player_one_held(bus, room.input_gate_mask);
    }
}

void SceneController::enter_bank_two_special_room(BootBus& bus) {
    rooms_.activate_special_room(bus);
    phases_.enter_special_room_handoff(bus);
    bus.write(0x00FB, 2);
    encounters_.import_legacy_state(bus);
}

std::uint8_t SceneController::advance_room_transition_dispatch(BootBus& bus,
    GameplayCall&, std::uint8_t incoming_cpu_x) {
    // $DBD5: the no-transition case returns immediately. A regular pending
    // room becomes active and re-enters phase zero without clearing $28.
    if (rooms_.state().transition_active != 1)
        return incoming_cpu_x;
    if (rooms_.state().pending_room < 0x50) {
        rooms_.activate_pending_room(bus);
        phases_.enter_setup(bus);
        return incoming_cpu_x;
    }
    if (rooms_.state().pending_room == 0x69) {
        // $DC02 -> $DDD0: enter the bank-two interlude. The mapper shadow
        // changes here; the interrupt entry performs the actual bank write.
        enter_bank_two_special_room(bus);
        return incoming_cpu_x;
    }
    if (rooms_.state().pending_room >= 0x78) {
        opening_.enter_banked_room(bus, rooms_.state().pending_room,
                                   rooms_.state().packed_initial_scroll);
        encounters_.import_legacy_state(bus);
        return incoming_cpu_x;
    }
    // $DBD5's remaining special-room dispatch. $69 was handled above;
    // $77 has its own exit animation. Other rooms use the ROM flag byte at
    // $DBDE + pending room.
    if (rooms_.state().pending_room == 0x77) {
        const SpecialTransitionResult result = special_transition_.advance_exit(
            bus, rooms_.state().palette_hold, sprites_.state().sprites[0],
            clock_.state().frame, audio_);
        RoomState room = rooms_.state();
        room.palette_hold = result.timer;
        if (result.return_to_setup) {
            room.pending_room = 0x1F;
            room.transition_latch = 0;
            phases_.enter_setup();
        }
        rooms_.restore(room);
        return result.cpu_x_after;
    } else {
        const std::uint8_t flag = bus.read(static_cast<std::uint16_t>(
            0xDBDE + rooms_.state().pending_room));
        if (flag == 0) {
            const SpecialTransitionResult result = special_transition_.advance_fade(
                bus, rooms_.state().palette_hold, sprites_.state().sprites[0],
                clock_.state().frame, audio_);
            RoomState room = rooms_.state();
            room.palette_hold = result.timer;
            rooms_.restore(room);
            if (result.enter_bank_two)
                enter_bank_two_special_room(bus);
            return result.cpu_x_after;
        }
        const SpecialTransitionResult result = special_transition_.advance_formation(
            bus, rooms_.state().palette_hold, clock_.state().frame, audio_);
        RoomState room = rooms_.state();
        room.palette_hold = result.timer;
        rooms_.restore(room);
        if (result.enter_bank_two)
            enter_bank_two_special_room(bus);
        return result.cpu_x_after;
    }
}

std::optional<std::uint8_t> SceneController::advance_opening_interrupt(BootBus& bus, OpeningCall& calls,
                                                InputSource* input) {
    if (const auto incoming_x=bus.cpu_x()) {
        std::uint8_t outgoing_x=0;
        if (try_advance_bank_five_interrupt(bus,calls,*incoming_x,input,&outgoing_x)) return outgoing_x;
        return std::nullopt;
    }
    // A copied program requires its actual caller register and complete RAM
    // signature. Do not retry a looser fixed-tick adapter after rejection.
    if (bus.read(0x600)==0x60) return std::nullopt;
    return advance_opening_interrupt_body(bus,calls,input,std::nullopt);
}

std::optional<std::uint8_t> SceneController::advance_opening_interrupt_body(BootBus& bus, OpeningCall& calls,
    InputSource* input, std::optional<std::uint8_t> incoming_cpu_x) {
    OpeningFrameServices services(*this,input,incoming_cpu_x);
    const auto cpu_x=opening_.advance_interrupt(bus, services, audio_, input, &services);
    import_legacy_state(bus);
    return cpu_x;
}

void SceneController::synchronize_fixed_tick_gate(BootBus& bus) {
    phases_.synchronize_phase(bus);
    phases_.synchronize_sound_variant(bus);
    opening_.synchronize_gameplay_gate(bus);
    overlay_.countdown = bus.read(ram::overlay_countdown);
}

void SceneController::advance_pending_gameplay_handoff(
    BootBus& bus, const RetryRoom& retry) {
    // $E664-$E711: this route returns A=1 to $CA0E, so the fixed
    // interrupt takes $CB9B's RTI path after these state changes.
    opening_.clear_gameplay_handoff(bus);
    const std::uint8_t death_room = opening_.state().death_room;
    if (death_room >= 0x78) {
        opening_.prepare_retry_banked_scene(bus, death_room);
        opening_.select_retry_bank(bus, 4);
        phases_.enter_bank_four_handoff();
    } else if (death_room >= 0x50 && death_room != 0x69) {
        rooms_.set_active_room(bus, death_room);
        rooms_.clear_palette_hold(bus);
        opening_.select_retry_bank(bus, 2);
        phases_.enter_special_room_handoff();
    } else {
        if (death_room == 0x69)
            rooms_.set_active_room(bus, death_room);
        bus.write(0x0004, static_cast<std::uint8_t>(retry.list_cpu_address));
        bus.write(0x0005, static_cast<std::uint8_t>(retry.list_cpu_address >> 8));
        if (retry.found) {
            rooms_.select_pending_scene(bus, retry.pending_room,
                                        retry.packed_scroll);
            phases_.select_sound_variant(bus, retry.sound_variant);
            rooms_.set_spawn_coordinate(bus, retry.spawn_coordinate);
            rooms_.clear_transition_latch(bus);
        } else {
            rooms_.select_pending_scene(bus, 0, 0);
            rooms_.set_spawn_coordinate(bus, 0);
        }
        // $E6CC loads X=0 for the phase; it does not write $FB. The entry
        // has already selected bank zero, unlike the banked retry cases.
        phases_.enter_setup();
    }
    phases_.mirror_phase(bus);
    phases_.select_setup(bus, SetupStage::Ready);
    vitals_.prepare_retry(bus, sprites_, rooms_.state().pending_room);
}

bool SceneController::dispatch_fixed_gameplay_phase(BootBus& bus,
    GameplayCall& calls, InputSource* input) {
    switch (phases_.route()) {
    case PhaseRoute::Setup:
        advance_phase_zero(bus, calls, input);
        break;
    case PhaseRoute::ScrollTransition:
        return advance_phase_one(bus, calls);
    case PhaseRoute::SceneEffects:
        return advance_phase_two(bus, calls);
    case PhaseRoute::RoomAction:
    case PhaseRoute::RoomCodeFourFallback:
        return advance_room_phase(bus, calls, input) != RoomPhaseResult::Unsupported;
    case PhaseRoute::SpecialTransition:
    default:
        break;
    }
    return true;
}

bool SceneController::try_advance_fixed_opening_tick(BootBus& bus,
                                                      GameplayCall& calls,
                                                      bool* interrupt_terminated,
                                                      InputSource* input) {
    // $C9F9-$CA1F. The opening RAM program already mapped bank zero and
    // cleared controller bytes. $013A redirects to the audio/overlay tail;
    // $013E uses the typed retry route when its ROM list is bounded.
    synchronize_fixed_tick_gate(bus);
    room_interrupt_result_x_.reset();
    if (interrupt_terminated)
        *interrupt_terminated = false;
    if (!opening_.gameplay_ram_program_active())
        return false;
    const bool overlay_redirect = overlay_.countdown != 0;
    std::optional<RetryRoom> retry;
    if (!overlay_redirect) {
        if (opening_.gameplay_handoff_pending()) {
            RetryPreludeView future(bus);
            retry = opening_.retry_room(future, phases_.state().sound_variant,
                                       opening_.state().death_room);
            if (!retry || !future.valid())
                return false;
        }
    }
    import_legacy_state(bus);
    set_ppu_control(bus, static_cast<std::uint8_t>(bus.read(0x00FF) & 0x7F));
    advance_clock(bus);
    if (overlay_redirect) {

        if (audio_.advance_mapped_tick(bus,encounters_.state().prg_bank_shadow)!=AudioTickResult::Complete)
            return false;
        import_legacy_state(bus);
        const auto countdown = overlay_.countdown;
        const bool allowed = phases_.permits_overlay_transition();
        advance_overlay_transition(bus);
        room_interrupt_result_x_ = !allowed ? 0x10 : countdown == 2 ? 4 :
            static_cast<std::uint8_t>(rooms_.state().active_room << 1);
        set_ppu_control(bus, static_cast<std::uint8_t>(bus.read(0x00FF) | 0x80));
        if (interrupt_terminated)
            *interrupt_terminated = true;
        return true;
    }
    if (retry) {
        const auto death_room = opening_.state().death_room;
        advance_pending_gameplay_handoff(bus, *retry);
        room_interrupt_result_x_ = death_room >= 0x78 ? 0x20 :
            death_room >= 0x50 && death_room != 0x69 ? 0x10 : 0;
        set_ppu_control(bus, static_cast<std::uint8_t>(bus.read(0x00FF) | 0x80));
        if (interrupt_terminated)
            *interrupt_terminated = true;
        return true;
    }
    if (phases_.route() == PhaseRoute::SpecialTransition) {
        room_interrupt_result_x_ = advance_room_transition_dispatch(bus, calls,
            room_interrupt_entry_x_.value_or(bus.cpu_x().value_or(0)));
        set_ppu_control(bus, static_cast<std::uint8_t>(bus.read(0x00FF) | 0x80));
        if (interrupt_terminated)
            *interrupt_terminated = true;
        return true;
    }
    const bool result = dispatch_fixed_gameplay_phase(bus, calls, input);
    // $CB8E sees mode $60 and returns from the RAM program's JSR. Its
    // regular audio/overlay/NMI tail is not run on this path.
    return result;
}

void SceneController::advance_overlay_transition(BootBus& bus) {
    // $E5FD: this handler is active only for room phases 3 through 6.
    if (!phases_.permits_overlay_transition())
        return;

    if (overlay_.countdown == 0) {
        if ((input_.state().player_one_pressed & 0x08) == 0)
            return;
        overlay_.saved_y = sprites_.state().sprites[0].y;
        overlay_.saved_x = sprites_.state().sprites[0].x;
        overlay_.countdown = 2;
        overlay_.scene_flag = 0;
        bus.write(ram::overlay_saved_y, overlay_.saved_y);
        bus.write(ram::overlay_saved_x, overlay_.saved_x);
        pause_.enter(bus); // Bank shadow only; mapper write occurs later.
        bus.write(ram::overlay_countdown, overlay_.countdown);
        bus.write(ram::overlay_scene_flag, overlay_.scene_flag);
        opening_.import_legacy_state(bus);
        encounters_.import_legacy_state(bus);
        return;
    }

    --overlay_.countdown;
    bus.write(ram::overlay_countdown, overlay_.countdown);
    if (overlay_.countdown == 1) {
        for (std::uint16_t offset = 0; offset < 4; ++offset)
            bus.write(static_cast<std::uint16_t>(0x0200 + offset),
                      bus.read(static_cast<std::uint16_t>(0xCC9B + offset)));
        SpriteMotionState sprites = sprites_.snapshot();
        sprites.sprites[0].y = overlay_.saved_y;
        sprites.sprites[0].x = overlay_.saved_x;
        sprites_.restore(sprites);
        bus.write(0x0238, overlay_.saved_y);
        bus.write(0x023B, overlay_.saved_x);
        transfer_sprites_to_oam(bus);
        return;
    }
    queue_room_transition_sound(bus, audio_, rooms_.state().active_room,
                                phases_.state().sound_variant);
    set_ppu_mask(bus, 0x18);
}

RoomPhaseResult SceneController::advance_room_phase(BootBus& bus, GameplayCall& calls,
                                                    InputSource* input) {
    // $CA79-$CAE6. The remaining callbacks retain the ROM's order.
    // Bank six receives a handoff, not a return into this dispatcher.
    switch (phases_.room_phase_kind()) {
    case RoomPhaseKind::Code0: {
        transfer_sprites_to_oam(bus);
        apply_room_input_gate(bus);
        if (!advance_room_palette(bus)) return RoomPhaseResult::Unsupported;
        restore_ppu_scroll(bus);
        // $CCE9 can invoke the bank-three PPU handler, which shares input
        // and room RAM with the player routine that follows it.
        rooms_.import_legacy_state(bus);
        input_.import_legacy_state(bus);
        synchronize_frame_counter(bus);
        sprites_.import_legacy_state(bus);
        // Prefer X established by the palette helper; otherwise retain
        // the actual interrupt/caller register. The player manager decides
        // whether this path consumes it, without a legacy $E939 bridge.
        const std::optional<std::uint8_t> observed_cpu_x =
            room_interrupt_entry_x_ ? room_interrupt_entry_x_ : bus.cpu_x();
        const auto player_cpu_x = room_palette_.state().cpu_x_known
            ? std::optional<std::uint8_t>{room_palette_.state().cpu_x_after}
            : observed_cpu_x;
        const auto projectile_camera=static_cast<std::uint16_t>(rooms_.state().coarse_scroll*256u+rooms_.state().fine_scroll);
        sprites_.begin_projectile_frame({rooms_.state().active_room,bus.actor_viewport(rooms_.state().active_room,
            static_cast<std::uint8_t>(phases_.state().phase),projectile_camera)});
        audio_.import_legacy_state(bus);
        const GroundPlayerFrame player_frame{rooms_.state().palette_hold,
            input_.state().player_one_held, input_.state().player_one_pressed,
            rooms_.state().sampled_ppu_tile, rooms_.state().chr_bank_one,
            clock_.state().frame, player_cpu_x};
        if (sprites_.advance_ground_player(bus, player_frame, audio_) !=
            GroundPlayerFrameResult::Complete)
            return RoomPhaseResult::Unsupported;
        sprites_.import_legacy_state(bus);
        sprites_.advance_room_code_0_sprites(bus);
        room_code_zero_action_.import_legacy_state(bus);
        audio_.import_legacy_state(bus);
        room_code_zero_action_.advance_room_code_zero(bus, audio_, clock_.state().frame,&sprites_);
        encounters_.set_room_dispatch_output(bus, 0);
        encounters_.select_bank_six(bus);
        return try_advance_native_bank_six(bus, calls, input)
            ? RoomPhaseResult::FixedTail : RoomPhaseResult::Unsupported;
    }
    case RoomPhaseKind::Code1:
        transfer_sprites_to_oam(bus);
        sprites_.begin_flight_frame({rooms_.state().active_room,bus.actor_viewport(rooms_.state().active_room,4,
            static_cast<std::uint16_t>(rooms_.state().coarse_scroll*256u+rooms_.state().fine_scroll))});
        if (!advance_room_code_one_palette(bus)) return RoomPhaseResult::Unsupported;
        restore_ppu_scroll(bus);
        import_legacy_state(bus);
        sprites_.begin_flight_frame({rooms_.state().active_room,bus.actor_viewport(rooms_.state().active_room,4,
            static_cast<std::uint16_t>(rooms_.state().coarse_scroll*256u+rooms_.state().fine_scroll))});
        sprites_.begin_projectile_frame({rooms_.state().active_room,bus.actor_viewport(rooms_.state().active_room,
            static_cast<std::uint8_t>(phases_.state().phase),static_cast<std::uint16_t>(rooms_.state().coarse_scroll*256u+rooms_.state().fine_scroll)),ProjectileKind::Flying});
        sprites_.advance_room_code_1_action(bus, input_.state().player_one_held,
            input_.state().player_one_pressed, rooms_.state().coarse_scroll,
            clock_.state().frame, audio_);
        sprites_.advance_room_code_1_sprites(bus);
        room_code_zero_action_.import_legacy_state(bus);
        audio_.import_legacy_state(bus);
        room_code_zero_action_.advance_room_code_one(bus, audio_, clock_.state().frame,&sprites_);
        encounters_.set_room_dispatch_output(bus, 1);
        encounters_.select_bank_six(bus);
        return try_advance_native_bank_six(bus, calls, input)
            ? RoomPhaseResult::FixedTail : RoomPhaseResult::Unsupported;
    case RoomPhaseKind::Code2: {
        transfer_sprites_to_oam(bus);
        apply_room_input_gate(bus);
        if (!advance_room_palette(bus)) return RoomPhaseResult::Unsupported;
        restore_ppu_scroll(bus);
        sprites_.import_legacy_state(bus);
        audio_.import_legacy_state(bus);
        rooms_.synchronize_palette_hold(bus);
        synchronize_frame_counter(bus);
        input_.synchronize_player_one_held(bus);
        input_.synchronize_player_one_pressed(bus);
        rooms_.import_legacy_state(bus);
        sprites_.begin_projectile_frame({rooms_.state().active_room,bus.actor_viewport(rooms_.state().active_room,
            static_cast<std::uint8_t>(phases_.state().phase),static_cast<std::uint16_t>(rooms_.state().coarse_scroll*256u+rooms_.state().fine_scroll)),ProjectileKind::Underwater});
        sprites_.advance_room_code_2_player(bus, rooms_.state().palette_hold,
            input_.state().player_one_held, input_.state().player_one_pressed,
            clock_.state().frame,
            audio_);
        sprites_.import_legacy_state(bus);
        sprites_.advance_room_code_2_sprites(bus);
        room_code_zero_action_.import_legacy_state(bus);
        audio_.import_legacy_state(bus);
        room_code_zero_action_.advance_room_code_two(bus, audio_, clock_.state().frame,&sprites_);
        encounters_.set_room_dispatch_output(bus, 4);
        encounters_.select_bank_six(bus);
        return try_advance_native_bank_six(bus, calls, input)
            ? RoomPhaseResult::FixedTail : RoomPhaseResult::Unsupported;
    }
    case RoomPhaseKind::Code3:
        transfer_sprites_to_oam(bus);
        upload_palette(bus);
        restore_ppu_scroll(bus);
        cinematic_.advance_phase_six(bus, clock_.state().frame);
        import_legacy_state(bus);
        hud_.advance(bus, static_cast<std::uint8_t>(phases_.state().phase), clock_.state().frame,
            static_cast<std::uint16_t>(sprites_.state().ammo_low |
                (sprites_.state().ammo_high << 8)));
        return advance_fixed_shared_tail(bus,calls,input)
            ? RoomPhaseResult::FixedTail : RoomPhaseResult::Unsupported;
    case RoomPhaseKind::None:
        return RoomPhaseResult::NotRoomPhase;
    case RoomPhaseKind::Code4Fallback:
        transfer_sprites_to_oam(bus);
        if (encounters_.state().ppu_transition_state >= 4) {
            encounters_.map_bank_three_for_ppu(bus);
            if (!encounters_.advance_scene_ppu_transition(bus))
                return RoomPhaseResult::Unsupported;
            encounters_.restore_fixed_bank_after_ppu(bus);
            encounters_.import_legacy_state(bus);
        } else {
            const std::uint8_t step = encounters_.state().scene_step;
            if (step != 4 && step < 8)
                upload_palette(bus);
        }
        restore_ppu_scroll(bus);
        sprites_.import_legacy_state(bus);
        if (sprites_.state().scene_step == 0)
            sprites_.advance_phase_seven_intro(bus, input_.state().player_one_held);
        else if (sprites_.state().scene_step == 1)
            encounters_.advance_phase_seven_selection(bus, rooms_.state().active_room,
                phases_.state().sound_variant, sprites_, audio_);
        else if (sprites_.state().scene_step == 2)
            encounters_.advance_phase_seven_visual(bus, clock_.state().frame);
        else if (sprites_.state().scene_step == 3)
            encounters_.begin_phase_seven_script(bus);
        else if (sprites_.state().scene_step == 4)
            encounters_.advance_phase_seven_return(bus, sprites_, audio_);
        else if (sprites_.state().scene_step == 5)
            encounters_.advance_phase_seven_reveal(bus, sprites_);
        else if (sprites_.state().scene_step == 6)
            encounters_.advance_phase_seven_tiles(bus, sprites_);
        else if (sprites_.state().scene_step == 7)
            encounters_.advance_phase_seven_final_entry(bus, audio_);
        else
            stage_completed_ |= encounters_.finish_phase_seven(bus, rooms_, phases_, sprites_);
        encounters_.set_room_dispatch_output(bus, 6);
        return advance_fixed_shared_tail(bus,calls,input)
            ? RoomPhaseResult::FixedTail : RoomPhaseResult::Unsupported;
    }
    return RoomPhaseResult::NotRoomPhase;
}

bool SceneController::advance_fixed_shared_tail(BootBus& bus, GameplayCall& calls,
                                                InputSource* input) {
    // $CB39: bank-six routes can rejoin here after their own $8010 body.
    phases_.synchronize_phase(bus);
    encounters_.import_legacy_state(bus);
    try_start_phase_three_encounter(bus);
    if (encounters_.state().character_setup_state == 0) {
        encounters_.lookup_transition_event(bus, rooms_.state(),
            static_cast<std::uint8_t>(phases_.state().phase));
        rooms_.synchronize_fine_scroll(bus);
        encounters_.try_begin_nametable_transition(bus, rooms_.state().fine_scroll);
    }
    import_legacy_state(bus);
    rooms_.scan_transition_event(bus, static_cast<std::uint8_t>(phases_.state().phase),
                                 sprites_.state().room_code, sprites_.state().sprites[0],
                                 input_.state().player_one_held,sprites_.state().flight.active() ?
                                 std::optional<std::int32_t>{sprites_.state().flight.world_x} : std::nullopt);
    // Transition records can update the pending room and encounter flags.
    import_legacy_state(bus);
    if (bus.read(0x0600) == 0x60) {
        input_.set_player_one_held(bus, 0);
        advance_room_transition_dispatch(bus, calls);
        return true;
    }
    poll_input(bus, input);
    if (bus.read(0x0038) == 0 || bus.read(0x0035) != 0) {
        input_.set_player_one_held(bus, 0);
        input_.set_player_one_pressed(bus, 0);
    }
    rooms_.update_input_gate(bus, sprites_.state().room_code,
                             sprites_.state().sprites[0], input_.state().player_one_held);
    advance_room_transition_dispatch(bus, calls);
    if (bus.read(0x0600) != 0x60) {

        if (audio_.advance_mapped_tick(bus,encounters_.state().prg_bank_shadow)!=AudioTickResult::Complete)
            return false;
        import_legacy_state(bus); // Raw audio/script callbacks may alter phase or overlay RAM.
        const auto overlay_count = overlay_.countdown;
        const bool overlay_allowed = phases_.permits_overlay_transition();
        advance_overlay_transition(bus);
        set_ppu_control(bus, static_cast<std::uint8_t>(bus.read(0x00FF) | 0x80));
        // Audio's voice scan exits with X=$10. Overlay start preserves it;
        // its restore loop exits at four, and its sound path uses room*2.
        room_interrupt_result_x_ = !overlay_allowed || overlay_count == 0 ? 0x10 :
            overlay_count == 2 ? 4 : static_cast<std::uint8_t>(rooms_.state().active_room << 1);
    }
    import_legacy_state(bus);
    return true;
}

} // namespace golgo13::decomp


