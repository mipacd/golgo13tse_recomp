#include "scene_controller.hpp"

#include "banked_preview_bus.hpp"
#include "gameplay.hpp"
#include "scene_ppu_dispatch.hpp"

namespace golgo13::decomp {
namespace {
struct UnsupportedPreviewAccess {};

// This view is used only around isolated execution. Each variable-length
// scene/audio routine now proves termination locally. Preserve strict
// address guards without imposing a scene-wide operation budget.
class EncounterPreviewBus final : public BootBus {
public:
    explicit EncounterPreviewBus(BootBus& source) : bus_(source,3) {}
    bool valid() const noexcept { return bus_.valid(); }
    GameplayRules gameplay_rules() const noexcept override {return bus_.gameplay_rules();}
    ActorViewport actor_viewport(std::uint8_t room,std::uint8_t phase,std::uint16_t camera) const noexcept override {return bus_.actor_viewport(room,phase,camera);}
    const ActorSpawnAssets* actor_spawn_assets() const noexcept override {return bus_.actor_spawn_assets();}
    const ActorHitboxAssets* actor_hitbox_assets() const noexcept override {return bus_.actor_hitbox_assets();}
    std::uint8_t read(std::uint16_t address) override {
        return bus_.read(address);
    }
    void write(std::uint16_t address, std::uint8_t value) override {
        if (address>=0x6000 && address<0x8000)
            throw UnsupportedPreviewAccess{};
        bus_.write(address,value);
    }
    std::optional<std::uint8_t> read_prg_bank(std::uint8_t bank, std::uint16_t address) const override {
        return bus_.read_prg_bank(bank,address);
    }
    void wait_for_vblank() override {}
    void wait_for_sprite_zero_hit() override {}
    void set_interrupts_enabled(bool) override {}
    void set_stack_pointer(std::uint8_t) override {}
private:
    detail::BankedPreviewBus bus_;
};
class EncounterProbe final : public GameplayCall {
public:
    unsigned calls=0;
    void call(BootBus&,std::uint16_t) override { ++calls; }
};
class DeferredInput final : public InputSource {
public:
    DeferredInput(std::uint8_t held, std::uint8_t pressed) : value_{held,0,pressed} {}
    InputFrame sample() override { return value_; }
private:
    InputFrame value_;
};
std::uint16_t word(BootBus& bus, std::uint16_t address) {
    return static_cast<std::uint16_t>(bus.read(address) | (bus.read(address+1) << 8));
}
bool supports_encounter_entry(BootBus& bus) {
    if (bus.read(0xFB)!=3 || bus.read(0x8010)!=0x48 || bus.read(0x8080)!=0x40 ||
        bus.read(0x8015)!=0x20 || word(bus,0x8016)!=0xC23C) return false;
    if (bus.read(0x402)==1) {
        if (!ScenePpuDispatch::read(bus, bus.read(0x421))) return false;
        return true; // Capture/attribute cursors use their complete byte range.
    }
    const auto stage=bus.read(0x410);
    if (stage!=4) return true; // Other byte values follow the ROM's idle/DMA body.
    const auto object=word(bus,0x5C);
    // A queued glyph skips clear dispatch, and a nonzero countdown/clear
    // then returns before script/object work. That frame never uses $5C.
    const bool object_unused=bus.read(0x412)!=0 && bus.read(0x411)!=0 && bus.read(0x41C)!=0;
    if (!object_unused && !EncounterObjectAddress(object).supported()) return false;
    // Clearing, odd-frame animation and parser delays can bypass retained
    // state/pointers entirely. Typed dispatch and data readers validate the
    // selected path during isolated execution, before production effects.
    return true;
}
}

bool SceneController::try_advance_bank_three_interrupt(BootBus& bus, GameplayCall& calls,
    InputSource* input) {
    if (!supports_encounter_entry(bus)) return false;
    const bool polls_input=bus.read(0x402)!=1 && bus.read(0x410)==4;
    // Held A/B and pressed A/B affect flow after the late input poll.
    // $8969/$8A21 consume held A, including a conditional record read.
    // Cover all sixteen classes without sampling production input.
    if (!owned_execution_) for (unsigned sample=0;sample<(polls_input ? 16u : 1u);++sample) {
        try {
            EncounterPreviewBus preview_bus(bus);
            auto preview=*this; preview.import_legacy_state(preview_bus);
            EncounterProbe probe;
            DeferredInput deferred(static_cast<std::uint8_t>(sample >> 2),
                                   static_cast<std::uint8_t>(sample & 3));
            preview.advance_bank_three_scene_stage(preview_bus,&deferred);
            if (!preview_bus.valid() || !preview.encounters_.native_frame_supported()) return false;
            if (!preview.advance_bank_three_audio_tail(preview_bus,probe)) return false;
            if (!preview_bus.valid() || probe.calls!=0 || !preview.encounters_.native_frame_supported()) return false;
        } catch (const UnsupportedPreviewAccess&) { return false; }
    }
    import_legacy_state(bus);
    return advance_bank_three_frame_body(bus,calls,input);
}

} // namespace golgo13::decomp


