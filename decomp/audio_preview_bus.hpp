#pragma once

#include "boot.hpp"
#include <array>

namespace golgo13::decomp::detail {

// Transactional CPU RAM view used by the sound driver. No I/O is sampled;
// writes stay private, and RAM mirrors resolve to their physical bytes.
class AudioPreviewBus final : public BootBus {
public:
    explicit AudioPreviewBus(BootBus& source) : source_(source) {
        for (unsigned address = 0; address < values_.size(); ++address)
            values_[address] = source.read(static_cast<std::uint16_t>(address));
    }
    bool valid() const noexcept { return valid_; }
    GameplayRules gameplay_rules() const noexcept override {return source_.gameplay_rules();}
    ActorViewport actor_viewport(std::uint8_t room,std::uint8_t phase,std::uint16_t camera) const noexcept override {return source_.actor_viewport(room,phase,camera);}
    const ActorSpawnAssets* actor_spawn_assets() const noexcept override {return source_.actor_spawn_assets();}
    const ActorHitboxAssets* actor_hitbox_assets() const noexcept override {return source_.actor_hitbox_assets();}
    bool same_ram(const AudioPreviewBus& other) const noexcept { return values_ == other.values_; }
    std::uint8_t read(std::uint16_t address) override {
        if (address >= 0x2000 && address < 0x6000) { valid_ = false; return 0; }
        if (address < 0x2000) return values_[address & 0x7FF];
        return source_.read(address);
    }
    void write(std::uint16_t address, std::uint8_t value) override {
        if (address >= 0x2000) { valid_ = false; return; }
        values_[address & 0x7FF] = value;
    }
    void wait_for_vblank() override {}
    void set_interrupts_enabled(bool) override {}
    void set_stack_pointer(std::uint8_t) override {}
private:
    BootBus& source_;
    bool valid_ = true;
    std::array<std::uint8_t, 0x800> values_{};
};

} // namespace golgo13::decomp::detail


