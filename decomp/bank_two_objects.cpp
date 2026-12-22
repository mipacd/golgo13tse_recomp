#include "scene_controller.hpp"

#include "banked_preview_bus.hpp"

namespace golgo13::decomp {

std::optional<std::uint8_t> SceneController::advance_bank_two_object_pass_unchecked(
    BootBus& bus, std::uint8_t incoming_cpu_x) {
    opening_.select_prg_bank_shadow(bus, 1);
    write_mmc1_prg_bank(bus, 1);
    const auto shot_x = pan_zoom_.advance_shot_frame(bus, vitals_, sprites_, audio_,
        input_.state().player_one_pressed, clock_.state().frame, incoming_cpu_x);
    if (!shot_x) return std::nullopt;
    const auto ammunition = static_cast<std::uint16_t>(sprites_.state().ammo_low | (sprites_.state().ammo_high << 8));
    rooms_.synchronize_palette_hold(bus);
    if (!pan_zoom_.advance_objects(bus, audio_, sprites_, rooms_, ammunition, clock_.state().frame))
        return std::nullopt;
    room_code_zero_action_.import_legacy_state(bus);
    const auto cpu_x = room_code_zero_action_.render_bank_six_objects(bus,
        pan_zoom_.state().render_class, pan_zoom_.state().phase);
    if (!cpu_x) return std::nullopt;
    opening_.select_prg_bank_shadow(bus, 2);
    write_mmc1_prg_bank(bus, 2);
    import_legacy_state(bus); // renderer scratch, extents, OAM and palette owners
    return cpu_x;
}

bool SceneController::supports_bank_two_object_pass(BootBus& bus) const {
    if (bus.read(0xFB) != 2 || bus.read(0x14) != 0x13) return false;
    constexpr std::array<std::uint8_t,20> entry{{
        0xC6,0xFB,0x20,0x96,0xC5,0x20,0x00,0xAF,0x20,0x00,
        0x8D,0x20,0x09,0xC3,0xE6,0xFB,0x20,0x96,0xC5,0x60
    }};
    for (unsigned i = 0; i < entry.size(); ++i)
        if (bus.read(static_cast<std::uint16_t>(0xC0C0 + i)) != entry[i]) return false;
    // A missing bank-one view cannot be replaced with the currently mapped
    // bank-two bytes. Check the capability before invoking any native stage.
    return bus.read_prg_bank(1, 0xAF00).has_value();
}

std::optional<std::uint8_t> SceneController::advance_bank_two_object_pass(
    BootBus& bus, std::uint8_t incoming_cpu_x) {
    if (!supports_bank_two_object_pass(bus)) return std::nullopt;
    import_legacy_state(bus);
    detail::BankedPreviewBus preview_bus(bus, 2);
    auto preview = *this;
    const auto result = preview.advance_bank_two_object_pass_unchecked(preview_bus, incoming_cpu_x);
    if (!result || !preview_bus.valid()) return std::nullopt;
    return advance_bank_two_object_pass_unchecked(bus, incoming_cpu_x);
}

} // namespace golgo13::decomp
