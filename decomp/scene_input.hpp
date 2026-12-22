#pragma once

#include <cstdint>
#include <optional>

namespace golgo13::decomp {

struct BootBus;

// Logical NES buttons, after any host remapping or autofire policy.
// A/B/Select/Start/Up/Down/Left/Right occupy bits 0..7. These are retained
// poll results, not emulator input chunks. All 22 annotated saves have zero
// held/pressed bytes; they cannot establish an autofire or repeat policy.
struct InputFrame {
    std::uint8_t player_one_held = 0;
    std::uint8_t player_two_held = 0;
    std::uint8_t player_one_pressed = 0; // newly held & ~previously held
};

struct InputSource {
    virtual ~InputSource() = default;
    virtual InputFrame sample() = 0;
    // Optional immutable input contract for one semantic update. A source
    // returning a value promises that its next sample will use these buttons
    // and derive pressed edges from the supplied previous held byte. This
    // observation must not poll a device, consume input or mutate game state.
    // Sources without that guarantee retain exhaustive preflight admission.
    virtual std::optional<InputFrame> preview(std::uint8_t previously_held) const {
        (void)previously_held;return std::nullopt;
    }
};

// Owns the scene's logical input. RAM mirroring belongs to this compatibility
// boundary so phase and room rules need only refer to named button fields.
class SceneInputManager {
public:
    const InputFrame& state() const noexcept { return state_; }
    void restore(const InputFrame& state) noexcept { state_ = state; }
    void import_legacy_state(BootBus& bus);
    void synchronize_player_one_held(BootBus& bus);
    void synchronize_player_one_pressed(BootBus& bus);
    void export_legacy_state(BootBus& bus) const;
    void poll(BootBus& bus, InputSource* source);
    void set_player_one_held(BootBus& bus, std::uint8_t held);
    void set_player_one_pressed(BootBus& bus, std::uint8_t pressed);
    void mask_player_one_held(BootBus& bus, std::uint8_t mask);

private:
    InputFrame state_{};
};

} // namespace golgo13::decomp
