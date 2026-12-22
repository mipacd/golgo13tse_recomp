#include "scene_controller.hpp"

#include "banked_preview_bus.hpp"
#include "gameplay.hpp"
#include "retired_address_calls.hpp"

#include <utility>

namespace golgo13::decomp {
namespace {
class PauseProbe final : public AudioCall {
public:
    unsigned calls=0;
    void call(BootBus&,std::uint16_t) override { ++calls; }
};
class PreviewButtons final : public InputSource {
public:
    InputFrame sample() override { return {}; }
};
class PreviewPeripheral final : public PausePeripheralSource {
public:
    explicit PreviewPeripheral(std::uint8_t value) : value_(value) {}
    std::uint8_t sample_port_one() override { return value_; }
private:
    std::uint8_t value_;
};
}

bool SceneController::try_advance_bank_one_pause_interrupt(BootBus& bus, GameplayCall& calls,
    InputSource* buttons, PausePeripheralSource* peripheral) {
    if (bus.read(0xFB)!=1 || bus.read(0x8010)!=0xAD || bus.read(0x802E)!=0x40) return false;
    // Every entry invokes these two subroutines. They also distinguish bank
    // one's pause interrupt from bank one's pan/zoom object-pass functions.
    for (const auto& entry : {std::pair<std::uint16_t,std::uint16_t>{0x801B,0x802F},
                            std::pair<std::uint16_t,std::uint16_t>{0x801E,0x80DC}})
        if (bus.read(entry.first)!=0x20 ||
            (bus.read(entry.first+1) | (bus.read(entry.first+2) << 8))!=entry.second) return false;
    // Only raw bit $04 controls a branch after the deferred peripheral read.
    // Neither preflight samples a production device or logical input source.
    if (!owned_execution_) for (const std::uint8_t sample : {0,4}) {
        detail::BankedPreviewBus preview_bus(bus,1);
        auto preview_pause=pause_;
        preview_pause.import_legacy_state(preview_bus);
        SceneInputManager preview_input; preview_input.import_legacy_state(preview_bus);
        AudioSequenceManager preview_audio; PauseProbe probe;
        PreviewButtons preview_buttons; PreviewPeripheral preview_peripheral(sample);
        if (!preview_pause.advance_interrupt(preview_bus,preview_input,preview_audio,probe,
                &preview_buttons,&preview_peripheral) || !preview_bus.valid() || probe.calls!=0)
            return false;
    }
    pause_.import_legacy_state(bus);
    input_.import_legacy_state(bus);
    detail::RetiredAddressCalls audio_calls;
    if (!pause_.advance_interrupt(bus,input_,audio_,audio_calls,buttons,peripheral)) return false;
    // Preserve the pause owner even on resume, when $FB has become zero.
    import_legacy_state(bus);
    return true;
}

} // namespace golgo13::decomp
