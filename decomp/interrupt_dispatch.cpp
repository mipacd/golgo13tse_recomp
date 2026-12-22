#include "scene_controller.hpp"

#include "banked_preview_bus.hpp"
#include "gameplay.hpp"
#include "retired_address_calls.hpp"
#include "input_preview.hpp"

namespace golgo13::decomp {
namespace {
// Inherited X is caller-owned context. Forward every bus operation without
// guessing a register from the active scene or a RAM scratch byte.
class InterruptContextBus final : public BootBus {
public:
    ExecutionContract execution_contract() const noexcept override {return bus_.execution_contract();}
    const MazeEventCatalog* maze_event_catalog() const noexcept override {return bus_.maze_event_catalog();}
    const MazeWorld* maze_world() const noexcept override {return bus_.maze_world();}
    const MazeTransitionCatalog* maze_transitions() const noexcept override {return bus_.maze_transitions();}
    const MazeScenario* maze_scenario() const noexcept override {return bus_.maze_scenario();}
    const SceneEffectAssets* scene_effect_assets() const noexcept override {return bus_.scene_effect_assets();}
    const RoomAssets* room_assets(std::uint8_t bank) const noexcept override {return bus_.room_assets(bank);}
    const RoomTileAssets* room_tile_assets(std::uint8_t bank) const noexcept override {return bus_.room_tile_assets(bank);}
    const PanoramaAssets* panorama_assets(std::uint8_t bank) const noexcept override {return bus_.panorama_assets(bank);}
    InterruptContextBus(BootBus& bus, std::uint8_t x) : bus_(bus), x_(x) {}
    GameplayRules gameplay_rules() const noexcept override {return bus_.gameplay_rules();}
    ActorViewport actor_viewport(std::uint8_t room,std::uint8_t phase,std::uint16_t camera) const noexcept override {return bus_.actor_viewport(room,phase,camera);}
    const ActorSpawnAssets* actor_spawn_assets() const noexcept override {return bus_.actor_spawn_assets();}
    const ActorHitboxAssets* actor_hitbox_assets() const noexcept override {return bus_.actor_hitbox_assets();}
    void gameplay_event(GameplayEvent event) noexcept override {bus_.gameplay_event(event);}
    void audio_command(AudioCommandEvent event) noexcept override {bus_.audio_command(event);}
    void audio_tick(const AudioSnapshot& state) noexcept override {bus_.audio_tick(state);}
    std::uint8_t read(std::uint16_t address) override { return bus_.read(address); }
    void write(std::uint16_t address, std::uint8_t value) override { bus_.write(address,value); }
    void wait_for_vblank() override { bus_.wait_for_vblank(); }
    void wait_for_sprite_zero_hit() override { bus_.wait_for_sprite_zero_hit(); }
    void elapse_cpu_cycles(std::uint16_t cycles) override { bus_.elapse_cpu_cycles(cycles); }
    void present_background_band(BackgroundBand band) override { bus_.present_background_band(band); }
    void set_interrupts_enabled(bool enabled) override { bus_.set_interrupts_enabled(enabled); }
    void set_stack_pointer(std::uint8_t value) override { bus_.set_stack_pointer(value); }
    std::optional<std::uint8_t> cpu_x() const override { return x_; }
    std::optional<std::uint8_t> peek_ppu_memory(std::uint16_t address) const override {
        return bus_.peek_ppu_memory(address);
    }
    std::optional<std::uint8_t> read_prg_bank(std::uint8_t bank, std::uint16_t address) const override {
        return bus_.read_prg_bank(bank,address);
    }
private:
    BootBus& bus_;
    std::uint8_t x_;
};
class DispatchProbe final : public GameplayCall {
public:
    unsigned calls=0;
    void call(BootBus&,std::uint16_t) override { ++calls; }
};
class DeferredPeripheral final : public PausePeripheralSource {
public:
    std::uint8_t sample_port_one() override { return 0; }
};
bool supported_interrupt_entry(BootBus& bus) {
    constexpr std::array<std::uint8_t,13> entry{{
        0x20,0x96,0xC5,0xA5,0xFB,0xD0,0x03,0x4C,0xE3,0xC0,0x4C,0x10,0x80}};
    for (unsigned i=0;i<entry.size();++i) if (bus.read(0xC081+i)!=entry[i]) return false;
    return bus.read(0xFB)<=6;
}
}

std::optional<NativeInterruptResult> SceneController::advance_dispatched_interrupt(
    BootBus& bus, GameplayCall& calls, std::uint8_t incoming_cpu_x, InputSource* input,
    PausePeripheralSource* peripheral) {
    stage_completed_=false;
    const auto bank=bus.read(0xFB);
    dispatch_interrupt(bus); // $C081 -> $C596, before either continuation.
    std::uint8_t cpu_x=incoming_cpu_x;
    switch (static_cast<InterruptRoute>(bank)) {
    case InterruptRoute::Room: {
        const auto result=try_advance_room_interrupt(bus,calls,incoming_cpu_x,input);
        if (!result) return std::nullopt;
        cpu_x=*result; break;
    }
    case InterruptRoute::Pause:
        if (!try_advance_bank_one_pause_interrupt(bus,calls,input,peripheral)) return std::nullopt;
        cpu_x=0x10; // Audio scan; pause's trailing loop changes only Y.
        break;
    case InterruptRoute::PanZoom:
        if (!try_advance_bank_two_interrupt(bus,calls,input) || !pan_zoom_.state().cpu_x_known)
            return std::nullopt;
        cpu_x=pan_zoom_.state().cpu_x_after_interrupt; break;
    case InterruptRoute::Encounter:
        if (!try_advance_bank_three_interrupt(bus,calls,input)) return std::nullopt;
        break; // $8010/$807B saves and restores incoming X.
    case InterruptRoute::Maze:
        if (!try_advance_bank_four_maze_interrupt(bus,calls,input,&cpu_x)) return std::nullopt;
        break;
    case InterruptRoute::Opening: {
        detail::RetiredAddressCalls opening_calls;
        if (!try_advance_bank_five_interrupt(bus,opening_calls,incoming_cpu_x,input,&cpu_x))
            return std::nullopt;
        break;
    }
    case InterruptRoute::Objects: {
        // A direct bank-six NMI has no outer copied-program JSR for the
        // mode-$60 RTS tail. Retain fallback for that context.
        if (bus.read(0x600)==0x60) return std::nullopt;
        import_legacy_state(bus);
        room_interrupt_entry_x_=incoming_cpu_x; room_interrupt_result_x_.reset();
        const bool handled=try_advance_native_bank_six(bus,calls,input);
        room_interrupt_entry_x_.reset();
        if (!handled || !room_interrupt_result_x_) return std::nullopt;
        cpu_x=*room_interrupt_result_x_; break;
    }
    default: return std::nullopt;
    }
    return NativeInterruptResult{static_cast<InterruptRoute>(bank),cpu_x,stage_completed_};
}

std::optional<NativeInterruptResult> SceneController::try_advance_interrupt(
    BootBus& bus, std::uint8_t incoming_cpu_x, InputSource* input,
    PausePeripheralSource* peripheral) {
    detail::RetiredAddressCalls retired;
    return try_advance_interrupt(bus,retired,incoming_cpu_x,input,peripheral);
}

std::optional<NativeInterruptResult> SceneController::advance_owned_interrupt(
    BootBus& bus, std::uint8_t incoming_cpu_x, InputSource* input,
    PausePeripheralSource* peripheral) {
    if (!supported_interrupt_entry(bus)) return std::nullopt;
    if (owned_execution_) return std::nullopt;
    struct OwnedScope {
        bool& active;
        explicit OwnedScope(bool& value):active(value) {active=true;}
        ~OwnedScope() {active=false;}
    } scope(owned_execution_);
    detail::RetiredAddressCalls retired;
    if(const auto context=bus.interrupt_context();context && context->cpu_x==incoming_cpu_x)
        return advance_dispatched_interrupt(bus,retired,incoming_cpu_x,input,peripheral);
    InterruptContextBus context(bus,incoming_cpu_x);
    return advance_dispatched_interrupt(context,retired,incoming_cpu_x,input,peripheral);
}

std::optional<NativeInterruptResult> SceneController::try_advance_interrupt(
    BootBus& bus, GameplayCall& calls, std::uint8_t incoming_cpu_x, InputSource* input,
    PausePeripheralSource* peripheral) {
    if (!supported_interrupt_entry(bus)) return std::nullopt;
    const auto bank=bus.read(0xFB);
    // Include the mapper refresh in admission: failed bank-specific entry
    // checks must not leave even its first serial write in production.
    detail::BankedPreviewBus preview_bus(bus,bank);
    InterruptContextBus preview_context(preview_bus,incoming_cpu_x);
    auto preview=*this;
    DispatchProbe probe;
    detail::PreviewInput deferred(preview_context,input,{bus.read(0x10B),bus.read(0x10C),bus.read(0x10D)});
    DeferredPeripheral deferred_peripheral;
    if (!preview.advance_dispatched_interrupt(preview_context,probe,incoming_cpu_x,
            &deferred,&deferred_peripheral) || !preview_bus.valid() || probe.calls!=0)
        return std::nullopt;
    InterruptContextBus production_context(bus,incoming_cpu_x);
    return advance_dispatched_interrupt(production_context,calls,incoming_cpu_x,input,peripheral);
}

} // namespace golgo13::decomp


