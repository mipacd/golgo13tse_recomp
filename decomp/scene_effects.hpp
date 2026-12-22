#pragma once

#include <cstdint>

namespace golgo13::decomp {

struct BootBus;
struct RoomState;

// Retained effect work, not a visible-mode identifier. Four annotated saves
// keep a nonzero effect ID outside phase two; see fceux_scene_events.md.
struct SceneEffectState {
    std::uint8_t effect_id = 0;       // $0405
    std::uint8_t stage = 0;           // $0438: high bit selects primary family
    std::uint8_t schedule_offset = 0; // $0439: four original DEC stores per group
    std::uint8_t delay = 0;           // $043A: wrapping byte, secondary uses even frames
};

enum class SceneEffectResult : std::uint8_t { Continue, CompleteScene, Unsupported };

// Fixed $D7B2 lookup and $D8CB effect animation. Completion is a typed
// request; the enclosing scene owns character/palette/phase/sound work.
class SceneEffectManager {
public:
    const SceneEffectState& state() const noexcept { return state_; }
    SceneEffectState snapshot() const noexcept { return state_; }
    void restore(const SceneEffectState& state) noexcept { state_ = state; }
    void import_legacy_state(BootBus& bus);
    void export_legacy_state(BootBus& bus) const;
    SceneEffectResult lookup_event(BootBus& bus, const RoomState& room);
    SceneEffectResult advance(BootBus& bus, std::uint8_t frame_counter);

    // These are low-level bodies: failure can leave scratch/PPU prefix
    // writes. SceneController's complete checked entries preflight the body
    // and reject unsupported work before production memory/hardware effects.
private:
    SceneEffectState state_{};
    void set_effect_id(BootBus& bus, std::uint8_t value);
    void set_stage(BootBus& bus, std::uint8_t value);
    void set_schedule_offset(BootBus& bus, std::uint8_t value);
    void set_delay(BootBus& bus, std::uint8_t value);
};

} // namespace golgo13::decomp
