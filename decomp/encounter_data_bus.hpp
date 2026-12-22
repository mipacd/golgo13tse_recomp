#pragma once

#include "boot.hpp"

namespace golgo13::decomp::detail {

// A CPU address used as script data. Resolve a RAM read after adding the
// original unsigned index to the full pointer; never normalize the pointer.
class EncounterReadAddress {
public:
    explicit constexpr EncounterReadAddress(std::uint16_t cpu_address) noexcept
        : cpu_address_(cpu_address) {}
    constexpr bool readable() const noexcept {
        return cpu_address_ < 0x2000 || cpu_address_ >= 0x6000;
    }
    constexpr std::uint16_t storage_address() const noexcept {
        return cpu_address_ < 0x2000 ?
            static_cast<std::uint16_t>(cpu_address_ & 0x07FF) : cpu_address_;
    }
private:
    std::uint16_t cpu_address_;
};

// Used only by script/animation/text routines, not their PPU stages or
// controller poll. Invalid data reads mark the owning frame unsupported
// without sampling a peripheral. Writes preserve their original addresses
// and remain subject to the enclosing transaction's existing write guards.
class EncounterDataBus final : public BootBus {
public:
    EncounterDataBus(BootBus& source, bool& supported) noexcept
        : source_(source), supported_(supported) {}
    GameplayRules gameplay_rules() const noexcept override {return source_.gameplay_rules();}
    ActorViewport actor_viewport(std::uint8_t room,std::uint8_t phase,std::uint16_t camera) const noexcept override {return source_.actor_viewport(room,phase,camera);}
    const ActorSpawnAssets* actor_spawn_assets() const noexcept override {return source_.actor_spawn_assets();}
    const ActorHitboxAssets* actor_hitbox_assets() const noexcept override {return source_.actor_hitbox_assets();}
    void gameplay_event(GameplayEvent event) noexcept override {source_.gameplay_event(event);}
    void audio_command(AudioCommandEvent event) noexcept override {source_.audio_command(event);}
    void audio_tick(const AudioSnapshot& state) noexcept override {source_.audio_tick(state);}
    std::uint8_t read(std::uint16_t address) override {
        const EncounterReadAddress data(address);
        if (!data.readable()) { supported_ = false; return 0xFF; }
        return source_.read(data.storage_address());
    }
    void write(std::uint16_t address, std::uint8_t value) override { source_.write(address,value); }
    std::uint8_t read_ppu_status() override { return source_.read_ppu_status(); }
    void wait_for_vblank() override { source_.wait_for_vblank(); }
    void wait_for_sprite_zero_hit() override { source_.wait_for_sprite_zero_hit(); }
    void elapse_cpu_cycles(std::uint16_t cycles) override { source_.elapse_cpu_cycles(cycles); }
    void set_interrupts_enabled(bool enabled) override { source_.set_interrupts_enabled(enabled); }
    void set_stack_pointer(std::uint8_t value) override { source_.set_stack_pointer(value); }
    std::optional<std::uint8_t> cpu_x() const override { return source_.cpu_x(); }
    std::optional<std::uint8_t> read_prg_bank(std::uint8_t bank, std::uint16_t address) const override {
        return source_.read_prg_bank(bank,address);
    }
private:
    BootBus& source_;
    bool& supported_;
};

} // namespace golgo13::decomp::detail


