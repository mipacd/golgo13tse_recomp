#include "scene_controller.hpp"

#include "banked_preview_bus.hpp"
#include "frame_flow.hpp"
#include "gameplay.hpp"
#include "retired_address_calls.hpp"

namespace golgo13::decomp {
namespace {
class PreviewAudioCalls final : public AudioCall {
public:
    unsigned count = 0;
    void call(BootBus&, std::uint16_t) override { ++count; }
};
class PreviewInput final : public InputSource {
public:
    explicit PreviewInput(InputFrame value) : value_(value) {}
    InputFrame sample() override { return value_; }
private:
    InputFrame value_;
};
}

bool SceneController::advance_bank_two_live_body(BootBus& bus, AudioCall& audio_calls,
    InputSource* input) {
    // $8010-$801B and $8094: NMI disable, DMA, physical CHR restoration.
    set_ppu_control(bus, static_cast<std::uint8_t>(bus.read(0xFF) & 0x7F));
    transfer_sprites_to_oam(bus);
    write_mmc1_chr_bank_one(bus, pan_zoom_.state().chr_bank_one);
    if (!pan_zoom_.advance_camera_rendering(bus, room_palette_, input_.state().player_one_held))
        return false;
    restore_ppu_scroll(bus);
    hud_.import_legacy_state(bus);
    const auto ammunition = static_cast<std::uint16_t>(sprites_.state().ammo_low | (sprites_.state().ammo_high << 8));
    hud_.advance(bus, 0x13, clock_.state().frame, ammunition);
    // $C85F establishes X=$0C; $C929 then establishes zero or $10.
    auto cpu_x = static_cast<std::uint8_t>((clock_.state().frame & 1) != 0 ? 0x10 : 0);
    pan_zoom_.import_legacy_state(bus);
    cpu_x = pan_zoom_.apply_object_damage(bus, vitals_, cpu_x);

    // Refresh shared OAM/resources after camera, HUD and damage. Complete
    // frame preflight has already isolated this unchecked mapper composition.
    import_legacy_state(bus);
    const auto object_x = advance_bank_two_object_pass_unchecked(bus, cpu_x);
    if (!object_x) return false;
    cpu_x = *object_x;
    if (pan_zoom_.state().room == 0x69) {
        const auto variant_x = pan_zoom_.advance_special_variant(bus, sprites_, audio_, clock_.state().frame, cpu_x);
        if (!variant_x) return false;
        cpu_x = pan_zoom_.advance_special_countdown(bus, *variant_x);
    }
    pan_zoom_.update_last_target_direction(bus, clock_.state().frame);
    pan_zoom_.advance_health_warning(bus, vitals_, audio_, cpu_x);
    cpu_x = pan_zoom_.advance_failure(bus, vitals_, sprites_, hud_, audio_, opening_,
        clock_.state().frame, cpu_x);
    const auto exit = advance_bank_two_exit_tail(bus, audio_calls, cpu_x, input);
    if (!exit) return false;
    cpu_x = exit->cpu_x;
    if (exit->route == PanZoomExitRoute::RasterSplit) {
        pan_zoom_.finish_activation_raster(bus);
        clock_.advance(bus);
        audio_.import_legacy_state(bus);
        if (audio_.advance_mapped_tick(bus,2)!=AudioTickResult::Complete) return false;
        cpu_x = 0x10;
    }
    // RoomReturn already ticked audio; failure completion ticks neither
    // clock nor audio. Both join the original $815F epilogue here.
    set_ppu_control(bus, static_cast<std::uint8_t>(bus.read(0xFF) | 0x80));
    import_legacy_state(bus);
    pan_zoom_.remember_interrupt_cpu_x(cpu_x);
    return true;
}

bool SceneController::try_advance_bank_two_live_interrupt(BootBus& bus,
    GameplayCall& calls, InputSource* input) {
    if (bus.read(0xFB) != 2 || bus.read(0x14) != 0x13 ||
        bus.read(0x8010) != 0xA5 || bus.read(0x8011) != 0xFF || bus.read(0x801A) != 0x13)
        return false;
    constexpr std::array<std::pair<std::uint16_t,std::uint16_t>,20> targets{{
        {0x8014,0xC1FD},{0x8094,0xC1E4},{0x8097,0xC580},{0x809A,0xC5AC},
        {0x809D,0xC196},{0x80A0,0xC929},{0x80A3,0x83C7},{0x80A6,0xC0C0},
        {0x80AF,0x8488},{0x80B2,0x8938},{0x80B5,0x87AC},{0x80B8,0x8882},
        {0x80BB,0x88AA},{0x80C3,0xC2D9},{0x8103,0xC0E6},{0x8106,0x818E},
        {0x811E,0xC294},{0x8159,0xC23C},{0x815C,0xC0E6},{0x8163,0xC1FD}
    }};
    for (const auto& target : targets)
        if (bus.read(target.first) != 0x20 ||
            (bus.read(target.first + 1) | (bus.read(target.first + 2) << 8)) != target.second)
            return false;
    if (!bus.read_prg_bank(1, 0x8000) || !bus.read_prg_bank(2, 0x8000) || !bus.read_prg_bank(5, 0x8000))
        return false;
    if (!supports_bank_two_object_pass(bus)) return false;
    import_legacy_state(bus);
    if (owned_execution_) {
        detail::RetiredAddressCalls audio_calls;
        return advance_bank_two_live_body(bus,audio_calls,input);
    }
    detail::BankedPreviewBus preview_bus(bus, 2);
    auto preview = *this;
    PreviewAudioCalls preview_audio;
    PreviewInput preview_input(input_.state());
    // The real source is sampled only in the committed exit stage. Serial
    // hardware reads are inert on this overlay; tile attributes/input values
    // do not control native ROM-pointer validation in the preceding stages.
    if (!preview.advance_bank_two_live_body(preview_bus, preview_audio, input != nullptr ? &preview_input : nullptr) ||
        !preview_bus.valid() || preview_audio.count != 0)
        return false;
    detail::RetiredAddressCalls audio_calls;
    return advance_bank_two_live_body(bus, audio_calls, input);
}

} // namespace golgo13::decomp
