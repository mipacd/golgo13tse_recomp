#include "scene_controller.hpp"

namespace golgo13::decomp {

bool SceneController::try_advance_native_bank_six(BootBus& bus,
    GameplayCall& calls, InputSource* input) {
    // Original $8010 composes resources, OAM allocation/object dispatch,
    // rendering and spawning before $C0E0 returns to the fixed scene tail.
    // Checked callers preview that sequence before committing it. An exclusive
    // native interrupt executes it once and stops on any partial rejection.
    rooms_.synchronize_fine_scroll(bus);
    const BankSixFrameContext frame{
        encounters_.state().room_dispatch_output,
        rooms_.state().active_room,
        rooms_.state().coarse_scroll,
        rooms_.state().fine_scroll,
        sprites_.state().sprites[0].x,
        static_cast<std::uint8_t>(phases_.state().phase),
        clock_.state().frame,
        input_.state().player_one_held,
        bus.actor_viewport(rooms_.state().active_room,static_cast<std::uint8_t>(phases_.state().phase),
            static_cast<std::uint16_t>(rooms_.state().coarse_scroll*256+rooms_.state().fine_scroll))
    };
    if (!room_code_zero_action_.try_advance_bank_six_body(bus, sprites_, audio_, frame))
        return false;
    return advance_bank_six_return(bus,calls,input);
}

bool SceneController::advance_bank_six_return(BootBus& bus, GameplayCall& calls,
    InputSource* input) {
    // $CB2C-$CB39: resource changes precede health/HUD and the shared tail.
    // That tail owns the copied-program return or ordinary late input/audio.
    encounters_.select_fixed_bank(bus);
    vitals_.import_legacy_state(bus);
    audio_.import_legacy_state(bus);
    vitals_.advance(bus, clock_.state().second, clock_.state().minute,
                    rooms_.state().active_room, audio_, opening_);
    hud_.import_legacy_state(bus);
    sprites_.import_legacy_state(bus);
    hud_.advance(bus, static_cast<std::uint8_t>(phases_.state().phase),
                 clock_.state().frame,
                 static_cast<std::uint16_t>(sprites_.state().ammo_low |
                     (sprites_.state().ammo_high << 8)));
    return advance_fixed_shared_tail(bus,calls,input);
}

} // namespace golgo13::decomp
