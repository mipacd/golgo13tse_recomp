#pragma once

#include "boot.hpp"
#include "ppu_readback_preview.hpp"
#include <array>

namespace golgo13::decomp::detail {

// Bounded RAM overlay for maze preflight. PPU reads use known memory only;
// unknown reads are inert. Writes never reach production hardware.
// Bank-six body validation uses strict mode: reads of mirrored RAM/I/O
// and writes outside the 2 KiB overlay invalidate the transaction.
class MazePreviewBus final : public BootBus {
public:
    explicit MazePreviewBus(BootBus& source, bool require_ram_only_writes = false)
        : source_(source), strict_(require_ram_only_writes) {}
    bool valid() const noexcept { return valid_; }
    GameplayRules gameplay_rules() const noexcept override {return source_.gameplay_rules();}
    ActorViewport actor_viewport(std::uint8_t room,std::uint8_t phase,std::uint16_t camera) const noexcept override {return source_.actor_viewport(room,phase,camera);}
    const ActorSpawnAssets* actor_spawn_assets() const noexcept override {return source_.actor_spawn_assets();}
    const ActorHitboxAssets* actor_hitbox_assets() const noexcept override {return source_.actor_hitbox_assets();}
    const MazeEventCatalog* maze_event_catalog() const noexcept override {return source_.maze_event_catalog();}
    const MazeWorld* maze_world() const noexcept override {return source_.maze_world();}
    const MazeTransitionCatalog* maze_transitions() const noexcept override {return source_.maze_transitions();}
    const MazeScenario* maze_scenario() const noexcept override {return source_.maze_scenario();}
    const SceneEffectAssets* scene_effect_assets() const noexcept override {return source_.scene_effect_assets();}
    const RoomAssets* room_assets(std::uint8_t bank) const noexcept override {return source_.room_assets(bank);}
    const RoomTileAssets* room_tile_assets(std::uint8_t bank) const noexcept override {return source_.room_tile_assets(bank);}
    const PanoramaAssets* panorama_assets(std::uint8_t bank) const noexcept override {return source_.panorama_assets(bank);}
    std::uint8_t read(std::uint16_t address) override {
        if (strict_ && address >= 0x800 && address < 0x6000) {
            valid_ = false; return 0;
        }
        if (address < values_.size() && touched_[address])
            return values_[address];
        if (address >= 0x2000 && address < 0x4000)
            return ppu_.read(source_, static_cast<std::uint16_t>(0x2000 + (address & 7)));
        return source_.read(address);
    }
    void write(std::uint16_t address, std::uint8_t value) override {
        ppu_.write(address, value);
        if (address < values_.size()) {
            values_[address] = value;
            touched_[address] = true;
        } else if (strict_) valid_ = false;
    }
    std::optional<std::uint8_t> read_prg_bank(std::uint8_t bank,
                                            std::uint16_t address) const override {
        return source_.read_prg_bank(bank, address);
    }
    std::optional<std::uint8_t> peek_ppu_memory(std::uint16_t address) const override {
        return ppu_.peek(source_, address);
    }
    void wait_for_vblank() override {}
    void set_interrupts_enabled(bool) override {}
    void set_stack_pointer(std::uint8_t) override {}
private:
    BootBus& source_;
    PpuReadbackPreview ppu_;
    bool strict_ = false, valid_ = true;
    std::array<std::uint8_t, 0x800> values_{};
    std::array<bool, 0x800> touched_{};
};

} // namespace golgo13::decomp::detail


