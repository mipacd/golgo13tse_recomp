#include "scene_phase.hpp"
#include "boot.hpp"

namespace golgo13::decomp {
namespace {
namespace phase_ram {
constexpr std::uint16_t phase = 0x0014;
constexpr std::uint16_t setup_selector = 0x0106;
constexpr std::uint16_t transition_countdown = 0x000F;
constexpr std::uint16_t setup_choice = 0x0107;
constexpr std::uint16_t sound_variant = 0x0100;
}
} // namespace

void PhaseManager::import_legacy_state(BootBus& bus) {
    state_.phase = static_cast<GameplayPhase>(bus.read(phase_ram::phase));
    state_.setup_selector = static_cast<SetupStage>(bus.read(phase_ram::setup_selector));
    state_.transition_countdown = bus.read(phase_ram::transition_countdown);
    state_.setup_choice = bus.read(phase_ram::setup_choice);
    state_.sound_variant = bus.read(phase_ram::sound_variant);
}

void PhaseManager::export_legacy_state(BootBus& bus) const {
    mirror_phase(bus);
    mirror_setup_selector(bus);
    mirror_transition_countdown(bus);
    mirror_setup_choice(bus);
    mirror_sound_variant(bus);
}

void PhaseManager::mirror_phase(BootBus& bus) const {
    bus.write(phase_ram::phase, static_cast<std::uint8_t>(state_.phase));
}

void PhaseManager::mirror_setup_selector(BootBus& bus) const {
    bus.write(phase_ram::setup_selector, static_cast<std::uint8_t>(state_.setup_selector));
}

void PhaseManager::mirror_transition_countdown(BootBus& bus) const {
    bus.write(phase_ram::transition_countdown, state_.transition_countdown);
}

void PhaseManager::mirror_setup_choice(BootBus& bus) const {
    bus.write(phase_ram::setup_choice, state_.setup_choice);
}

void PhaseManager::mirror_sound_variant(BootBus& bus) const {
    bus.write(phase_ram::sound_variant, state_.sound_variant);
}

void PhaseManager::synchronize_phase(BootBus& bus) {
    state_.phase = static_cast<GameplayPhase>(bus.read(phase_ram::phase));
}

void PhaseManager::synchronize_sound_variant(BootBus& bus) {
    state_.sound_variant = bus.read(phase_ram::sound_variant);
}

void PhaseManager::synchronize_scroll_transition(BootBus& bus) {
    synchronize_phase(bus);
    state_.transition_countdown = bus.read(phase_ram::transition_countdown);
}

bool PhaseManager::setup_ready() const noexcept {
    return static_cast<std::uint8_t>(state_.setup_selector) >=
           static_cast<std::uint8_t>(SetupStage::Ready);
}

bool PhaseManager::setup_menu_active() const noexcept {
    return state_.phase == GameplayPhase::Setup && !setup_ready();
}

SetupRoute PhaseManager::setup_route() const noexcept {
    if (state_.setup_selector == SetupStage::OpeningChoice)
        return SetupRoute::OpeningChoice;
    if (state_.setup_selector == SetupStage::ApplyChoice)
        return SetupRoute::ApplyChoice;
    return SetupRoute::Menu;
}

PhaseRoute PhaseManager::route() const noexcept {
    switch (state_.phase) {
    case GameplayPhase::Setup: return PhaseRoute::Setup;
    case GameplayPhase::ScrollTransition: return PhaseRoute::ScrollTransition;
    case GameplayPhase::SceneEffects: return PhaseRoute::SceneEffects;
    case GameplayPhase::RoomCode0:
    case GameplayPhase::RoomCode1:
    case GameplayPhase::RoomCode2:
    case GameplayPhase::RoomCode3: return PhaseRoute::RoomAction;
    case GameplayPhase::Special: return PhaseRoute::SpecialTransition;
    default: return PhaseRoute::RoomCodeFourFallback;
    }
}

RoomPhaseKind PhaseManager::room_phase_kind() const noexcept {
    switch (state_.phase) {
    case GameplayPhase::RoomCode0: return RoomPhaseKind::Code0;
    case GameplayPhase::RoomCode1: return RoomPhaseKind::Code1;
    case GameplayPhase::RoomCode2: return RoomPhaseKind::Code2;
    case GameplayPhase::RoomCode3: return RoomPhaseKind::Code3;
    default:
        return route() == PhaseRoute::RoomCodeFourFallback
            ? RoomPhaseKind::Code4Fallback : RoomPhaseKind::None;
    }
}

bool PhaseManager::permits_overlay_transition() const noexcept {
    return route() == PhaseRoute::RoomAction;
}

bool PhaseManager::uses_room_palette() const noexcept {
    return state_.phase == GameplayPhase::ScrollTransition ||
           uses_room_action_state();
}

bool PhaseManager::uses_room_action_state() const noexcept {
    return state_.phase == GameplayPhase::RoomCode0 ||
           state_.phase == GameplayPhase::RoomCode1 ||
           state_.phase == GameplayPhase::RoomCode2;
}

bool PhaseManager::uses_cinematic_state() const noexcept {
    return room_phase_kind() == RoomPhaseKind::Code3;
}

bool PhaseManager::uses_room_code_four_fallback() const noexcept {
    return room_phase_kind() == RoomPhaseKind::Code4Fallback;
}

void PhaseManager::enter_setup() noexcept {
    state_.phase = GameplayPhase::Setup;
}

void PhaseManager::enter_setup(BootBus& bus) {
    enter_setup();
    mirror_phase(bus);
}

void PhaseManager::enter_special_room_handoff() noexcept {
    state_.phase = GameplayPhase::SpecialRoomHandoff;
}

void PhaseManager::enter_special_room_handoff(BootBus& bus) {
    enter_special_room_handoff();
    mirror_phase(bus);
}

void PhaseManager::enter_bank_four_handoff() noexcept {
    state_.phase = GameplayPhase::BankFourHandoff;
}

void PhaseManager::enter_bank_four_handoff(BootBus& bus) {
    enter_bank_four_handoff();
    mirror_phase(bus);
}

void PhaseManager::select_setup(SetupStage selector) noexcept {
    state_.setup_selector = selector;
}

void PhaseManager::select_setup(BootBus& bus, SetupStage selector) {
    select_setup(selector);
    mirror_setup_selector(bus);
}

void PhaseManager::resolve_opening_choice(bool open_menu) noexcept {
    state_.setup_choice = 0;
    state_.setup_selector = open_menu ? SetupStage::Menu : SetupStage::Ready;
}

void PhaseManager::advance_setup() noexcept {
    state_.setup_selector = static_cast<SetupStage>(
        static_cast<std::uint8_t>(state_.setup_selector) + 1);
}

void PhaseManager::advance_setup(BootBus& bus) {
    advance_setup();
    mirror_setup_selector(bus);
}

void PhaseManager::select_setup_choice(std::uint8_t choice) noexcept {
    state_.setup_choice = choice;
}

void PhaseManager::select_setup_choice(BootBus& bus, std::uint8_t choice) {
    select_setup_choice(choice);
    mirror_setup_choice(bus);
}

void PhaseManager::select_sound_variant(std::uint8_t variant) noexcept {
    state_.sound_variant = variant;
}

void PhaseManager::select_sound_variant(BootBus& bus, std::uint8_t variant) {
    select_sound_variant(variant);
    mirror_sound_variant(bus);
}

void PhaseManager::advance_sound_variant() noexcept {
    state_.sound_variant = static_cast<std::uint8_t>(state_.sound_variant + 1);
}

void PhaseManager::prepare_scene(std::uint8_t countdown) noexcept {
    state_.transition_countdown = countdown;
}

void PhaseManager::prepare_scene(BootBus& bus, std::uint8_t countdown) {
    prepare_scene(countdown);
    mirror_transition_countdown(bus);
}

void PhaseManager::start_scroll_transition(std::uint8_t countdown) noexcept {
    prepare_scene(countdown);
    enter_prepared_scroll_transition();
}

void PhaseManager::enter_prepared_scroll_transition() noexcept {
    state_.phase = GameplayPhase::ScrollTransition;
}

void PhaseManager::enter_prepared_scroll_transition(BootBus& bus) {
    enter_prepared_scroll_transition();
    mirror_phase(bus);
}

bool PhaseManager::advance_scroll_transition() noexcept {
    if (state_.transition_countdown != 0) {
        --state_.transition_countdown;
        return false;
    }
    state_.phase = GameplayPhase::SceneEffects;
    return true;
}

void PhaseManager::enter_room_code(RoomDispatchCode room_code) noexcept {
    // The ROM stores 3 + the high nibble of room record byte 2.
    state_.phase = static_cast<GameplayPhase>(room_dispatch_value(room_code) + 3);
}

void PhaseManager::enter_room_code(BootBus& bus, RoomDispatchCode room_code) {
    enter_room_code(room_code);
    mirror_phase(bus);
}

} // namespace golgo13::decomp
