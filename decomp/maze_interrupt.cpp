#include "scene_controller.hpp"

#include "banked_preview_bus.hpp"
#include "retired_address_calls.hpp"
#include "input_preview.hpp"

#include <array>
#include <utility>

namespace golgo13::decomp {
namespace {
std::uint16_t read_word(BootBus& bus, std::uint16_t address) {
    return static_cast<std::uint16_t>(bus.read(address) | (bus.read(address+1)<<8));
}
} // namespace

bool SceneController::try_advance_bank_four_maze_interrupt(
    BootBus& bus, GameplayCall& calls, InputSource* input, std::uint8_t* outgoing_cpu_x) {
    if (owned_execution_)
        return advance_bank_four_maze_interrupt_body(bus,calls,input,outgoing_cpu_x);
    // The older graphics-only forecast did not cover view rebuild audio,
    // health/HUD changes or the final mapped tick. Preview the actual whole
    // composition, keeping caller state and the outgoing register untouched.
    detail::BankedPreviewBus memory(bus,4);
    auto preview=*this;
    detail::RetiredAddressCalls retired;
    detail::PreviewInput deferred(memory,input,{bus.read(0x10B),bus.read(0x10C),bus.read(0x10D)});
    if (!preview.advance_bank_four_maze_interrupt_body(memory,retired,&deferred,nullptr) ||
        !memory.valid()) return false;
    return advance_bank_four_maze_interrupt_body(bus,calls,input,outgoing_cpu_x);
}

bool SceneController::advance_bank_four_maze_interrupt_body(
    BootBus& bus, GameplayCall& calls, InputSource* input, std::uint8_t* outgoing_cpu_x) {
    if (bus.read(0x00FB) != 4 || bus.read(0x8010) != 0xAD ||
        read_word(bus, 0x8011) != 0x2002 || bus.read(0x80A2) != 0x40)
        return false;
    constexpr std::array<std::pair<std::uint16_t, std::uint16_t>, 10> targets{{
        {0x8017,0xC1FD}, {0x8022,0xC1E4}, {0x8028,0x9049},
        {0x8030,0xC196}, {0x8033,0x80B3}, {0x8036,0x8BFB},
        {0x803B,0xC929}, {0x803E,0x90D9}, {0x8048,0xC0E6},
        {0x809F,0xC1FD}
    }};
    for (const auto& target : targets)
        if (bus.read(target.first) != 0x20 ||
            read_word(bus, static_cast<std::uint16_t>(target.first + 1)) != target.second)
            return false;
    import_legacy_state(bus);
    // The caller validates this complete sequence on a banked transaction.
    // Prefix writes can alter dispatch inputs; execute them before selecting
    // the actual frame rather than maintaining a separate graphics forecast.
    if (!advance_bank_four_maze_interrupt_prefix(bus) ||
        !advance_bank_four_maze_frame(bus, calls, input))
        return false;
    advance_bank_four_maze_health_alert(bus);
    clock_.synchronize_frame(bus);
    clock_.advance_frame_only(bus);
    phases_.import_legacy_state(bus);
    hud_.import_legacy_state(bus);
    sprites_.import_legacy_state(bus);
    hud_.advance(bus, static_cast<std::uint8_t>(phases_.state().phase),
        clock_.state().frame, static_cast<std::uint16_t>(
            sprites_.state().ammo_low | (sprites_.state().ammo_high << 8)));
    hide_bank_four_maze_blank_hud_digits(bus);
    // Even a frame that exits bank four runs the final sound tick in bank
    // five with return bank four, then restores its selected *shadow*.
    const auto return_shadow = bus.read(0x00FB);
    bus.write(0x00FB, 4);
    audio_.import_legacy_state(bus);

    const auto activity=phases_.state().phase==GameplayPhase::BankFourHandoff ? maze_.audio_activity() : AudioSceneActivity::Ordinary;
    if (audio_.advance_mapped_tick(bus,4,activity)!=AudioTickResult::Complete) return false;
    bus.read(0x2002);
    bus.write(0x00FB, return_shadow);
    maze_.import_legacy_state(bus);
    if(!maze_.refresh_remembered_breach(bus))return false;
    const auto cpu_x=maze_.finish_interrupt_raster(bus);
    import_legacy_state(bus);
    if (outgoing_cpu_x) *outgoing_cpu_x=cpu_x;
    return true;
}

} // namespace golgo13::decomp
