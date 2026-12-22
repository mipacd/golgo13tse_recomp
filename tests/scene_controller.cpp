#include "gameplay.hpp"
#include "room_record.hpp"
#include "scene_controller.hpp"

#include <array>
#include <cstdint>
#include <stdexcept>
#include <utility>
#include <vector>

using namespace golgo13::decomp;

namespace {

class MemoryBus final : public BootBus {
public:
    std::array<std::uint8_t, 65536> memory{};
    MemoryBus() {
        // Original bank-three $82C8 words, needed by actual-target dispatch.
        constexpr std::array<std::uint16_t,11> ppu_targets{{
            0x8094,0x809F,0x812B,0x819C,0x81E1,0x81FC,0x8201,0x8206,0x820B,0x821C,0x825D}};
        for (unsigned i=0;i<ppu_targets.size();++i) {
            memory[0x82C8+2*i]=static_cast<std::uint8_t>(ppu_targets[i]);
            memory[0x82C9+2*i]=static_cast<std::uint8_t>(ppu_targets[i]>>8);
        }
    }
    std::vector<std::pair<std::uint16_t, std::uint8_t>> writes;
    std::uint8_t read(std::uint16_t address) override { return memory[address]; }
    void write(std::uint16_t address, std::uint8_t value) override {
        memory[address] = value;
        writes.emplace_back(address, value);
    }
    void wait_for_vblank() override {}
    void set_interrupts_enabled(bool) override {}
    void set_stack_pointer(std::uint8_t) override {}
};

class NoCallbacks final : public GameplayCall {
public:
    void call(BootBus&, std::uint16_t) override {
        throw std::runtime_error("unexpected untranslated routine call");
    }
};

class LogicalInput final : public InputSource {
public:
    InputFrame sample() override { return {0x08, 0x40, 0x08}; }
};

class MemoryStateStore final : public SceneStateStore {
public:
    SceneSnapshot stored{};
    bool available = false;
    bool write(const SceneSnapshot& state) override {
        stored = state;
        available = true;
        return true;
    }
    bool read(SceneSnapshot& state) override {
        if (!available) return false;
        state = stored;
        return true;
    }
};

void expect(bool condition) {
    if (!condition)
        throw std::runtime_error("scene controller state differs from expected values");
}

} // namespace

int main() {
    GameplayClock clock;
    clock.restore({0xFF, 0x3B, 0x24});
    MemoryBus clock_bus;
    clock.advance(clock_bus);
    expect(clock.state().frame == 0 && clock.state().second == 0 &&
           clock.state().minute == 0x25);
    expect(clock_bus.writes ==
        std::vector<std::pair<std::uint16_t, std::uint8_t>>({
            {0x0010, 0}, {0x0011, 0x3C}, {0x0011, 0}, {0x0012, 0x25}}));
    clock.restore({0xFF, 0xFF, 0x24});
    MemoryBus wrapped_clock_bus;
    clock.advance(wrapped_clock_bus);
    expect(clock.state().frame == 0 && clock.state().second == 0 &&
           clock.state().minute == 0x24);
    expect(wrapped_clock_bus.writes.size() == 2);
    clock.restore({3, 7, 9});
    clock.align_even_frame(clock_bus);
    expect(clock.state().frame == 2 && clock_bus.memory[0x0010] == 2);
    MemoryBus saved_clock_bus;
    clock.export_legacy_state(saved_clock_bus);
    GameplayClock restored_clock;
    restored_clock.import_legacy_state(saved_clock_bus);
    expect(restored_clock.state().frame == 2 &&
           restored_clock.state().second == 7 &&
           restored_clock.state().minute == 9);

    PhaseManager phase_rules;
    expect(phase_rules.setup_menu_active() && !phase_rules.setup_ready());
    expect(phase_rules.setup_route() == SetupRoute::OpeningChoice);
    phase_rules.resolve_opening_choice(true);
    expect(phase_rules.setup_route() == SetupRoute::Menu &&
           phase_rules.state().setup_choice == 0 && !phase_rules.setup_ready());
    phase_rules.select_setup_choice(0x29);
    phase_rules.resolve_opening_choice(false);
    expect(phase_rules.setup_ready() && phase_rules.state().setup_choice == 0);
    phase_rules.select_setup(SetupStage::ApplyChoice);
    expect(phase_rules.setup_route() == SetupRoute::ApplyChoice);
    phase_rules.select_setup(static_cast<SetupStage>(0xFE));
    expect(phase_rules.setup_route() == SetupRoute::Menu);
    phase_rules.select_setup(SetupStage::OpeningChoice);
    // $C9F9 has exact cases 0-6, a special $0C branch, and a default
    // phase-seven path for every other byte, including malformed values.
    for (unsigned value = 0; value < 256; ++value) {
        phase_rules.set_phase(static_cast<GameplayPhase>(value));
        const PhaseRoute expected = value == 0 ? PhaseRoute::Setup :
            value == 1 ? PhaseRoute::ScrollTransition :
            value == 2 ? PhaseRoute::SceneEffects :
            value >= 3 && value <= 6 ? PhaseRoute::RoomAction :
            value == 0x0C ? PhaseRoute::SpecialTransition :
            PhaseRoute::RoomCodeFourFallback;
        expect(phase_rules.route() == expected);
        expect(phase_rules.permits_overlay_transition() ==
               (expected == PhaseRoute::RoomAction));
        const RoomPhaseKind expected_room = value == 3 ? RoomPhaseKind::Code0 :
            value == 4 ? RoomPhaseKind::Code1 :
            value == 5 ? RoomPhaseKind::Code2 :
            value == 6 ? RoomPhaseKind::Code3 :
            expected == PhaseRoute::RoomCodeFourFallback
                ? RoomPhaseKind::Code4Fallback : RoomPhaseKind::None;
        expect(phase_rules.room_phase_kind() == expected_room);
        expect(phase_rules.uses_cinematic_state() ==
               (expected_room == RoomPhaseKind::Code3));
    }
    phase_rules.set_phase(GameplayPhase::Setup);
    phase_rules.select_setup(SetupStage::ApplyChoice);
    MemoryBus setup_bus;
    phase_rules.advance_setup(setup_bus);
    expect(phase_rules.setup_ready() && !phase_rules.setup_menu_active());
    expect(phase_rules.state().setup_selector == SetupStage::Ready &&
           setup_bus.memory[0x0106] == 3);
    phase_rules.start_scroll_transition(1);
    expect(phase_rules.state().phase == GameplayPhase::ScrollTransition);
    phase_rules.prepare_scene(7);
    phase_rules.enter_prepared_scroll_transition();
    expect(phase_rules.state().transition_countdown == 7);
    MemoryBus prepared_phase_bus;
    phase_rules.enter_prepared_scroll_transition(prepared_phase_bus);
    expect(prepared_phase_bus.writes ==
           std::vector<std::pair<std::uint16_t, std::uint8_t>>({{0x0014, 1}}));
    phase_rules.prepare_scene(1);
    expect(phase_rules.uses_room_palette() && !phase_rules.uses_room_action_state());
    expect(!phase_rules.advance_scroll_transition());
    expect(phase_rules.state().transition_countdown == 0);
    expect(phase_rules.advance_scroll_transition());
    expect(phase_rules.state().phase == GameplayPhase::SceneEffects);
    phase_rules.enter_room_code(RoomDispatchCode::Code4);
    expect(phase_rules.uses_room_code_four_fallback());
    phase_rules.set_phase(GameplayPhase::Special);
    expect(!phase_rules.uses_room_code_four_fallback());
    phase_rules.set_phase(static_cast<GameplayPhase>(8));
    expect(phase_rules.uses_room_code_four_fallback());
    phase_rules.set_phase(GameplayPhase::RoomCode4);
    expect(phase_rules.state().phase == GameplayPhase::RoomCode4);
    expect(!phase_rules.uses_room_palette() && !phase_rules.uses_room_action_state());
    phase_rules.enter_room_code(RoomDispatchCode::Code0);
    expect(phase_rules.uses_room_palette() && phase_rules.uses_room_action_state());
    // Preserve every record nibble, including values absent from the known
    // room table: the ROM adds three without checking a range.
    for (std::uint8_t code = 0; code < 16; ++code) {
        phase_rules.enter_room_code(room_dispatch_code(code));
        expect(static_cast<std::uint8_t>(phase_rules.state().phase) == code + 3);
    }
    phase_rules.enter_room_code(RoomDispatchCode::Code4);
    // Named phase edges update typed state without RAM; their bus overloads
    // mirror only the phase byte for a legacy continuation.
    MemoryBus edge_bus;
    phase_rules.enter_setup();
    expect(phase_rules.state().phase == GameplayPhase::Setup &&
           edge_bus.writes.empty());
    phase_rules.enter_special_room_handoff(edge_bus);
    expect(phase_rules.state().phase == GameplayPhase::SpecialRoomHandoff &&
           edge_bus.writes.back() ==
               std::make_pair<std::uint16_t, std::uint8_t>(0x0014, 0x10));
    phase_rules.enter_bank_four_handoff(edge_bus);
    expect(phase_rules.state().phase == GameplayPhase::BankFourHandoff &&
           edge_bus.writes.back() ==
               std::make_pair<std::uint16_t, std::uint8_t>(0x0014, 0x20));
    phase_rules.enter_setup(edge_bus);
    expect(phase_rules.state().phase == GameplayPhase::Setup &&
           edge_bus.writes.back() ==
               std::make_pair<std::uint16_t, std::uint8_t>(0x0014, 0));
    phase_rules.enter_room_code(RoomDispatchCode::Code4);

    MemoryBus phase_bus;
    phase_rules.export_legacy_state(phase_bus);
    PhaseManager reloaded_phase;
    reloaded_phase.import_legacy_state(phase_bus);
    expect(reloaded_phase.state().phase == GameplayPhase::RoomCode4);
    expect(reloaded_phase.state().setup_selector == SetupStage::Ready);
    expect(reloaded_phase.state().transition_countdown == 0);
    phase_bus.memory[0x0014] = 0;
    phase_bus.memory[0x0106] = 0xFE;
    reloaded_phase.import_legacy_state(phase_bus);
    expect(reloaded_phase.setup_ready() &&
           static_cast<std::uint8_t>(reloaded_phase.state().setup_selector) == 0xFE);
    reloaded_phase.export_legacy_state(phase_bus);
    expect(phase_bus.memory[0x0106] == 0xFE);

    RoomManager scroll_rules;
    RoomState wrapping_scroll;
    wrapping_scroll.coarse_scroll = 4;
    wrapping_scroll.fine_scroll = 0xF8;
    scroll_rules.restore(wrapping_scroll);
    expect(scroll_rules.advance_transition_scroll() == 0x08);
    expect(scroll_rules.state().coarse_scroll == 5);
    expect(scroll_rules.state().fine_scroll == 0x08);
    scroll_rules.align_transition_scroll();
    expect(scroll_rules.state().fine_scroll == 0);

    RoomState pending;
    pending.pending_room = 0x12;
    pending.packed_initial_scroll = 0x20;
    scroll_rules.restore(pending);
    scroll_rules.prepare_initial_state();
    expect(scroll_rules.state().active_room == 0x12);
    expect(scroll_rules.state().event_class == 1);
    expect(scroll_rules.state().record_address == 0x8009 + 6 * 0x12);
    expect(scroll_rules.state().coarse_scroll == 0 &&
           scroll_rules.state().fine_scroll == 0xF8);
    RoomRecord decoded_record;
    decoded_record.dispatch_code = RoomDispatchCode::Code3;
    decoded_record.option_high = 0x0A;
    decoded_record.option_low = 0x0B;
    decoded_record.chr_bank_zero = 0x1F;
    decoded_record.chr_bank_one = 0x0D;
    scroll_rules.select_room_record(decoded_record);
    expect(scroll_rules.state().dispatch_code == RoomDispatchCode::Code3 &&
           scroll_rules.state().palette_option_high == 0x0A &&
           scroll_rules.state().palette_option_low == 0x0B &&
           scroll_rules.state().chr_bank_zero == 0x1F &&
           scroll_rules.state().chr_bank_one == 0x0D &&
           scroll_rules.state().record_address == 0x8009 + 6 * 0x12);
    MemoryBus dispatch_bus;
    dispatch_bus.memory[0x8009 + 6 * 0x12 + 2] = 0x10;
    expect(scroll_rules.dispatch_code_for_completion(dispatch_bus) ==
           RoomDispatchCode::Code3);
    scroll_rules.prepare_initial_state(); // A new scene drops its old record.
    expect(!scroll_rules.state().has_prepared_record &&
           scroll_rules.dispatch_code_for_completion(dispatch_bus) ==
               RoomDispatchCode::Code1);

    MemoryBus room_bus;
    scroll_rules.export_legacy_state(room_bus);
    RoomManager reloaded_room;
    reloaded_room.import_legacy_state(room_bus);
    expect(reloaded_room.state().record_address == 0x8009 + 6 * 0x12);
    expect(reloaded_room.state().active_room == 0x12);
    expect(reloaded_room.state().fine_scroll == 0xF8);
    RoomState pending_transition = reloaded_room.state();
    pending_transition.transition_active = 1;
    pending_transition.spawn_coordinate = 0x77;
    reloaded_room.restore(pending_transition);
    reloaded_room.finish_scene_transition();
    expect(reloaded_room.state().transition_active == 0);
    expect(reloaded_room.state().pending_room == 0);
    expect(reloaded_room.state().packed_initial_scroll == 0);
    expect(reloaded_room.state().spawn_coordinate == 0);
    expect(reloaded_room.state().active_room == 0x12);
    reloaded_room.restore(pending_transition);
    reloaded_room.export_legacy_state(room_bus);
    reloaded_room.finish_scene_transition(room_bus);
    expect(room_bus.memory[0x0028] == 0 && room_bus.memory[0x0029] == 0 &&
           room_bus.memory[0x002A] == 0 && room_bus.memory[0x002B] == 0);
    expect(room_bus.memory[0x0017] == 0x12 &&
           reloaded_room.state().active_room == 0x12);

    MemoryBus bus;
    NoCallbacks callbacks;
    LogicalInput input;
    // Phase-zero setup uses the opening manager's typed handoff state.
    // The RAM byte can lag behind a restored scene until it is mirrored.
    MemoryBus typed_handoff_bus;
    typed_handoff_bus.memory[0x010B] = 0x1B;
    typed_handoff_bus.memory[0x010C] = 0x53;
    SceneController typed_handoff;
    typed_handoff.import_legacy_state(typed_handoff_bus);
    SceneSnapshot handoff_state = typed_handoff.snapshot();
    handoff_state.opening.opening_section = 3;
    typed_handoff.restore(handoff_state);
    expect(typed_handoff.advance_phase_zero(typed_handoff_bus, callbacks) ==
           PhaseZeroResult::Waiting);
    expect(typed_handoff.snapshot().phase_state.setup_selector == SetupStage::Menu);
    expect(typed_handoff_bus.memory[0x012A] == 0);

    constexpr std::uint16_t record = 0x8009 + 6 * 0x12;
    bus.memory[record] = 0x00;
    bus.memory[record + 1] = 0x85;
    bus.memory[record + 2] = 0x00;
    bus.memory[record + 3] = 0xAB;
    bus.memory[record + 4] = 0x15;
    bus.memory[record + 5] = 0x01;

    SceneController controller;
    controller.import_legacy_state(bus);
    controller.select_pending_scene(0x12, 0x20);
    expect(controller.rooms().state().pending_room == 0x12 &&
           controller.rooms().state().packed_initial_scroll == 0x20 &&
           bus.memory[0x0029] == 0 && bus.memory[0x002A] == 0);
    controller.select_pending_scene(bus, 0x12, 0x20);
    expect(controller.rooms().state().pending_room == 0x12 &&
           controller.rooms().state().packed_initial_scroll == 0x20 &&
           bus.memory[0x0029] == 0x12 && bus.memory[0x002A] == 0x20);
    expect(controller.advance_phase_zero(bus, callbacks, &input) == PhaseZeroResult::Waiting);
    expect(bus.memory[0x010B] == 0x08 && bus.memory[0x010C] == 0x40 &&
           bus.memory[0x010D] == 0x08);
    expect(controller.advance_phase_zero(bus, callbacks, &input) == PhaseZeroResult::Initialized);
    const SceneSnapshot saved = controller.snapshot();
    expect(saved.phase_state.phase == GameplayPhase::ScrollTransition);
    expect(saved.phase_state.setup_selector == SetupStage::Ready && saved.phase_state.transition_countdown == 0x10);
    expect(saved.room.active_room == 0x12 && saved.room.event_class == 1);
    expect(saved.room.dispatch_code == RoomDispatchCode::Code0);
    expect(saved.room.palette_option_high == 0x0A &&
           saved.room.palette_option_low == 0x0B);
    expect(saved.room.record_address == record && saved.room.fine_scroll == 0xF8);
    expect(saved.input.player_one_held == 0x08);

    SceneController restored;
    MemoryStateStore store;
    expect(controller.save(store) && restored.load(store));
    expect(restored.snapshot().room.active_room == saved.room.active_room);
    expect(restored.snapshot().room.palette_option_high == 0x0A &&
           restored.snapshot().room.palette_option_low == 0x0B);
    expect(restored.snapshot().phase_state.phase == saved.phase_state.phase);
    expect(restored.snapshot().phase_state.transition_countdown ==
           saved.phase_state.transition_countdown);
    store.available = false;
    expect(!restored.load(store));
    expect(restored.snapshot().room.active_room == saved.room.active_room);
    MemoryBus resumed_bus;
    restored.export_legacy_state(resumed_bus);
    expect(resumed_bus.memory[0x0014] == 1 && resumed_bus.memory[0x000F] == 0x10);
    expect(resumed_bus.memory[0x0017] == 0x12 && resumed_bus.memory[0x0016] == 1);
    expect(resumed_bus.memory[0x0111] == 0x0A && resumed_bus.memory[0x0112] == 0x0B);
    expect(resumed_bus.memory[0x002C] == static_cast<std::uint8_t>(record) &&
           resumed_bus.memory[0x002D] == static_cast<std::uint8_t>(record >> 8));
    expect(resumed_bus.memory[0x010B] == 0x08);
    restored.import_legacy_state(resumed_bus);
    expect(restored.snapshot().room.record_address == saved.room.record_address);

    SceneSnapshot short_transition = restored.snapshot();
    short_transition.phase_state.transition_countdown = 1;
    short_transition.room.fine_scroll = 0x20;
    restored.restore(short_transition);
    restored.export_legacy_state(resumed_bus);
    resumed_bus.writes.clear();
    restored.advance_phase_one(resumed_bus, callbacks);
    std::vector<std::pair<std::uint16_t, std::uint8_t>> scroll_and_input;
    for (const auto& write : resumed_bus.writes) {
        if (write.first == 0x0019 || write.first == 0x010B)
            scroll_and_input.push_back(write);
    }
    expect(scroll_and_input.size() >= 3);
    expect(scroll_and_input[0] == std::make_pair<std::uint16_t, std::uint8_t>(0x0019, 0x30));
    expect(scroll_and_input[1] == std::make_pair<std::uint16_t, std::uint8_t>(0x010B, 0x80));
    expect(scroll_and_input[2] == std::make_pair<std::uint16_t, std::uint8_t>(0x0019, 0x38));
    expect(restored.phase() == GameplayPhase::ScrollTransition);
    expect(restored.snapshot().phase_state.transition_countdown == 0);
    restored.advance_phase_one(resumed_bus, callbacks);
    expect(restored.phase() == GameplayPhase::SceneEffects);
    expect(resumed_bus.memory[0x0014] == 2 && resumed_bus.memory[0x010B] == 0);

    SceneController transition_scene;
    SceneSnapshot transition_state = saved;
    transition_state.phase_state.transition_countdown = 9;
    transition_state.sprites.room_code = 1;
    transition_state.encounter.ppu_transition_state = 4;
    transition_scene.restore(transition_state);
    transition_scene.export_legacy_state(resumed_bus);
    transition_scene.advance_phase_one(resumed_bus, callbacks);
    expect(transition_scene.phase() == GameplayPhase::ScrollTransition);
    expect(transition_scene.snapshot().phase_state.transition_countdown == 8);
    expect(transition_scene.encounters().state().transition_text_delay == 1);

    // A new scene clears both RAM and the typed owners of $30/$13D/$114,
    // the overlay flag, and the pending nametable transition state.
    SceneSnapshot stale_scene = saved;
    stale_scene.sprites.scene_step = 7;
    stale_scene.encounter.scene_step = 7;
    stale_scene.encounter.ppu_transition_state = 5;
    stale_scene.encounter.scene_selector = 4;
    stale_scene.encounter.character_setup_state = 6;
    stale_scene.encounter.active_object_count = 3;
    stale_scene.cinematic.palette_step = 3;
    stale_scene.room_code_zero_action.hit_flash_timer = 9;
    stale_scene.room_code_zero_action.scene_selector = 4;
    stale_scene.room_code_zero_action.special_hit_marker = 1;
    stale_scene.room_code_zero_action.active_object_count = 3;
    stale_scene.sprites.horizontal_side = 2;
    stale_scene.sprites.scene_selector = 4;
    stale_scene.overlay.scene_flag = 1;
    stale_scene.phase_state.transition_countdown = 7;
    stale_scene.room.pending_room = 0x12;
    stale_scene.room.packed_initial_scroll = 0x20;
    SceneController prepared_scene;
    prepared_scene.restore(stale_scene);
    prepared_scene.prepare_scene_state();
    const SceneSnapshot prepared = prepared_scene.snapshot();
    expect(prepared.phase_state.transition_countdown == 0x10);
    expect(prepared.room.active_room == 0x12 && prepared.room.event_class == 1 &&
           prepared.room.record_address == 0x8009 + 6 * 0x12);
    expect(prepared.room.coarse_scroll == 0 && prepared.room.fine_scroll == 0xF8);
    expect(prepared.sprites.scene_step == 0 &&
           prepared.encounter.ppu_transition_state == 0 &&
           prepared.overlay.scene_flag == 0);
    MemoryBus prepared_bus = bus;
    prepared_scene.apply_prepared_scene(prepared_bus);
    SceneController reset_scene;
    reset_scene.restore(stale_scene);
    reset_scene.initialize_scene(bus);
    expect(prepared_scene.snapshot().phase_state.transition_countdown ==
           reset_scene.snapshot().phase_state.transition_countdown);
    expect(prepared_scene.snapshot().room.active_room ==
           reset_scene.snapshot().room.active_room);
    expect(prepared_bus.memory == bus.memory && prepared_bus.writes == bus.writes);
    const SceneSnapshot fresh_scene = reset_scene.snapshot();
    expect(fresh_scene.sprites.scene_step == 0 &&
           fresh_scene.encounter.scene_step == 0 &&
           fresh_scene.encounter.ppu_transition_state == 0);
    expect(fresh_scene.cinematic.palette_step == 0 &&
           fresh_scene.room_code_zero_action.hit_flash_timer == 0 &&
           fresh_scene.overlay.scene_flag == 0);
    expect(fresh_scene.sprites.horizontal_side == 0 &&
           fresh_scene.sprites.scene_selector == 1 &&
           fresh_scene.encounter.scene_selector == 1 &&
           fresh_scene.encounter.character_setup_state == 0 &&
           fresh_scene.encounter.active_object_count == 0);
    expect(fresh_scene.room_code_zero_action.scene_selector == 1 &&
           fresh_scene.room_code_zero_action.special_hit_marker == 0 &&
           fresh_scene.room_code_zero_action.active_object_count == 0);
    expect(bus.memory[0x0030] == 0 && bus.memory[0x013D] == 0 &&
           bus.memory[0x0114] == 0 && bus.memory[0x0117] == 0 &&
           bus.memory[0x0421] == 0);

    // A scene request can be staged without a bus, saved, then committed.
    // The direct start API mirrors its pending room and scroll before any
    // scene loader writes, preserving the legacy consumer's view.
    SceneController staged_scene;
    staged_scene.restore(stale_scene);
    staged_scene.prepare_scene_state({0x12, 0x20});
    expect(staged_scene.rooms().state().active_room == 0x12 &&
           staged_scene.phases().state().transition_countdown == 0x10);
    MemoryBus requested_bus = bus;
    requested_bus.writes.clear();
    SceneController requested_scene;
    requested_scene.restore(stale_scene);
    requested_scene.start_scene(requested_bus, {0x12, 0x20});
    expect(requested_scene.phase() == GameplayPhase::ScrollTransition &&
           requested_scene.rooms().state().active_room == 0x12 &&
           requested_bus.memory[0x0029] == 0x12 &&
           requested_bus.memory[0x002A] == 0x20 &&
           requested_bus.memory[0x0014] == 1);
    MemoryBus staged_bus = bus;
    staged_bus.writes.clear();
    staged_scene.commit_staged_scene(staged_bus);
    expect(staged_scene.snapshot().phase_state.phase ==
           requested_scene.snapshot().phase_state.phase);
    expect(staged_scene.rooms().state().active_room ==
           requested_scene.rooms().state().active_room);
    expect(staged_bus.memory == requested_bus.memory &&
           staged_bus.writes == requested_bus.writes);
    const auto write_position = [&requested_bus](std::uint16_t address) {
        for (std::size_t i = 0; i < requested_bus.writes.size(); ++i)
            if (requested_bus.writes[i].first == address) return i;
        throw std::runtime_error("missing scene initialization write");
    };
    expect(write_position(0x0029) < write_position(0x0017) &&
           write_position(0x002A) < write_position(0x000F) &&
           write_position(0x000F) < write_position(0x0014));

    // A decoded record can travel with the typed scene snapshot. Restoring
    // and committing it reproduces the legacy scene loader's RAM writes.
    const RoomRecord staged_record = read_room_record(
        bus, static_cast<std::uint16_t>(0x8009 + 6 * 0x12));
    SceneController typed_scene;
    typed_scene.restore(stale_scene);
    typed_scene.prepare_scene_state({0x12, 0x20}, staged_record);
    const SceneSnapshot typed_snapshot = typed_scene.snapshot();
    expect(typed_snapshot.room.has_prepared_record &&
           typed_snapshot.room.prepared_record.parameter_address ==
               staged_record.parameter_address);
    SceneController restored_typed_scene;
    restored_typed_scene.restore(typed_snapshot);
    MemoryBus typed_bus = bus;
    typed_bus.writes.clear();
    restored_typed_scene.commit_staged_scene(typed_bus);
    expect(typed_bus.memory == requested_bus.memory &&
           typed_bus.writes == requested_bus.writes);
    expect(restored_typed_scene.phase() == GameplayPhase::ScrollTransition);

    SceneController direct_typed_scene;
    direct_typed_scene.restore(stale_scene);
    MemoryBus direct_typed_bus = bus;
    direct_typed_bus.writes.clear();
    direct_typed_scene.start_scene(direct_typed_bus, {0x12, 0x20},
                                   staged_record);
    expect(direct_typed_bus.memory == typed_bus.memory &&
           direct_typed_bus.writes == typed_bus.writes);

    MemoryBus opening_tick_bus;
    opening_tick_bus.memory[0x0600] = 0x60;
    opening_tick_bus.memory[0x0014] = 1;
    opening_tick_bus.memory[0x000F] = 1;
    opening_tick_bus.memory[0x0019] = 0x20;
    opening_tick_bus.memory[0x0035] = 1;
    opening_tick_bus.memory[0x00FF] = 0xB0;
    opening_tick_bus.memory[0x00FE] = 0x18;
    opening_tick_bus.memory[0x0404] = 0xFF;
    SceneController opening_tick;
    expect(opening_tick.try_advance_fixed_opening_tick(opening_tick_bus, callbacks));
    expect(opening_tick_bus.memory[0x0010] == 0 && // Phase one aligns even.
           opening_tick_bus.memory[0x000F] == 0 &&
           opening_tick_bus.memory[0x0014] == 1 &&
           (opening_tick_bus.memory[0x00FF] & 0x80) == 0);
    opening_tick_bus.memory[0x0014] = 2;
    opening_tick_bus.memory[0x0438] = 1;
    opening_tick_bus.memory[0x0405] = 0;
    opening_tick_bus.writes.clear();
    expect(opening_tick.try_advance_fixed_opening_tick(opening_tick_bus, callbacks));
    unsigned opening_phase_two_dmas = 0;
    for (const auto& write : opening_tick_bus.writes)
        if (write.first == 0x4014) ++opening_phase_two_dmas;
    expect(opening_phase_two_dmas == 1 && opening_tick_bus.memory[0x0010] == 1);
    opening_tick_bus.memory[0x0014] = 0x0C;
    opening_tick_bus.writes.clear();
    bool terminated = false;
    expect(opening_tick.try_advance_fixed_opening_tick(
        opening_tick_bus, callbacks, &terminated));
    expect(terminated && opening_tick.phase() == GameplayPhase::Special &&
           (opening_tick_bus.memory[0x00FF] & 0x80) != 0);
    opening_tick_bus.memory[0x0014] = 1;
    opening_tick_bus.memory[0x013E] = 1;
    // A zero pointer now legitimately selects an empty RAM list. Use an
    // actual unsafe source to retain this pre-commit rejection assertion.
    opening_tick_bus.memory[0xE712] = 0;
    opening_tick_bus.memory[0xE713] = 0x20;
    opening_tick_bus.writes.clear();
    expect(!opening_tick.try_advance_fixed_opening_tick(opening_tick_bus, callbacks));
    expect(opening_tick_bus.writes.empty() &&
           opening_tick.opening().gameplay_handoff_pending());
    opening_tick_bus.memory[0x013E] = 0;
    opening_tick_bus.memory[0x013A] = 2;
    expect(opening_tick.try_advance_fixed_opening_tick(
        opening_tick_bus, callbacks, &terminated));
    expect(terminated && opening_tick.overlay().countdown == 2 &&
           opening_tick_bus.memory[0x00FB] == 0);
    opening_tick_bus.memory[0x013A] = 0;
    opening_tick_bus.memory[0x0600] = 0;
    opening_tick_bus.writes.clear();
    expect(!opening_tick.try_advance_fixed_opening_tick(opening_tick_bus, callbacks));
    expect(opening_tick_bus.writes.empty() &&
           !opening_tick.opening().gameplay_ram_program_active());

    MemoryBus extended_phase_bus;
    extended_phase_bus.memory[0x0600] = 0x60;
    extended_phase_bus.memory[0x0014] = 8; // $CAE6 treats this like phase seven.
    extended_phase_bus.memory[0x0038] = 1;
    extended_phase_bus.memory[0x0035] = 1;
    extended_phase_bus.memory[0x0404] = 0xFF;
    extended_phase_bus.memory[0x00FF] = 0xB0;
    SceneController extended_phase;
    expect(extended_phase.try_advance_fixed_opening_tick(
        extended_phase_bus, callbacks));
    expect(extended_phase_bus.memory[0x0010] == 1 &&
           extended_phase_bus.memory[0x0014] == 8 &&
           (extended_phase_bus.memory[0x00FF] & 0x80) == 0);

    MemoryBus opening_setup_bus;
    opening_setup_bus.memory[0x0600] = 0x60;
    opening_setup_bus.memory[0x0106] = 3;
    opening_setup_bus.memory[0x0029] = 0x12;
    opening_setup_bus.memory[0x002A] = 0x20;
    opening_setup_bus.memory[0x00FF] = 0xB0;
    opening_setup_bus.memory[0x00FE] = 0x18;
    opening_setup_bus.memory[record] = 0;
    opening_setup_bus.memory[record + 1] = 0x85;
    opening_setup_bus.memory[record + 2] = 0;
    opening_setup_bus.memory[record + 3] = 0xAB;
    opening_setup_bus.memory[record + 4] = 0x15;
    opening_setup_bus.memory[record + 5] = 1;
    SceneController opening_setup;
    expect(opening_setup.try_advance_fixed_opening_tick(opening_setup_bus, callbacks));
    expect(opening_setup.phase() == GameplayPhase::ScrollTransition &&
           opening_setup.rooms().state().active_room == 0x12 &&
           opening_setup_bus.memory[0x0010] == 1 &&
           opening_setup_bus.memory[0x000F] == 0x10 &&
           (opening_setup_bus.memory[0x00FF] & 0x80) == 0);
}
