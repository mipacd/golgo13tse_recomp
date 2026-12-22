#pragma once

#include "boot.hpp"
#include "ppu_readback_preview.hpp"

#include <array>

namespace golgo13::decomp::detail {

// RAM transaction preview for the game's fixed-last-bank MMC1 layout.
// Physical PRG changes are local to this view; no hardware writes escape.
// Missing ROM data invalidates the whole preview instead of reading the
// currently mapped production bank under the wrong bank number.
// All four CPU RAM windows share one private 2 KiB image. Normalizing both
// reads and writes is required when previews are nested inside an NMI.
class BankedPreviewBus final : public BootBus {
public:
    explicit BankedPreviewBus(BootBus& source, std::uint8_t initial_bank,
                              std::uint8_t ppu_data_value = 0)
        : source_(source), mapped_bank_(initial_bank), ppu_data_value_(ppu_data_value),
          room_tiles_(source.room_tile_assets(initial_bank)), panoramas_(source.panorama_assets(initial_bank)) {}
    bool valid() const noexcept { return valid_; }
    GameplayRules gameplay_rules() const noexcept override {return source_.gameplay_rules();}
    ActorViewport actor_viewport(std::uint8_t room,std::uint8_t phase,std::uint16_t camera) const noexcept override {return source_.actor_viewport(room,phase,camera);}
    const ActorSpawnAssets* actor_spawn_assets() const noexcept override {return source_.actor_spawn_assets();}
    const ActorHitboxAssets* actor_hitbox_assets() const noexcept override {return source_.actor_hitbox_assets();}
    const RoomTileAssets* room_tile_assets(std::uint8_t bank) const noexcept override {
        return mapped_bank_==bank ? room_tiles_ : nullptr;
    }
    const PanoramaAssets* panorama_assets(std::uint8_t bank) const noexcept override {
        return mapped_bank_==bank ? panoramas_ : nullptr;
    }
    std::uint8_t read(std::uint16_t address) override {
        if (address < 0x2000) address = static_cast<std::uint16_t>(address & 0x07FF);
        if (address < values_.size() && touched_[address]) return values_[address];
        if (address >= 0x8000 && address < 0xC000) {
            if (const auto value = source_.read_prg_bank(mapped_bank_, address)) return *value;
            valid_ = false; return 0;
        }
        if (address >= 0x2000 && address < 0x4000)
            return ppu_.read(source_, static_cast<std::uint16_t>(0x2000 + (address & 7)), ppu_data_value_);
        if (address >= 0x2000 && address < 0x6000) return 0;
        return source_.read(address);
    }
    void write(std::uint16_t address, std::uint8_t value) override {
        if (address < 0x2000) address = static_cast<std::uint16_t>(address & 0x07FF);
        ppu_.write(address, value);
        if (address < values_.size()) {
            values_[address] = value; touched_[address] = true;
        } else if (address == 0xFFFF) {
            if ((value & 0x80) != 0) { serial_ = bits_ = 0; return; }
            serial_ |= static_cast<std::uint8_t>((value & 1) << bits_);
            if (++bits_ == 5) { mapped_bank_ = serial_ & 15; serial_ = bits_ = 0; }
        }
    }
    std::optional<std::uint8_t> read_prg_bank(std::uint8_t bank,
                                            std::uint16_t address) const override {
        return source_.read_prg_bank(bank, address);
    }
    std::optional<std::uint8_t> peek_ppu_memory(std::uint16_t address) const override {
        return ppu_.peek(source_, address);
    }
    void wait_for_vblank() override {}
    void wait_for_sprite_zero_hit() override {}
    void set_interrupts_enabled(bool) override {}
    void set_stack_pointer(std::uint8_t) override {}
private:
    BootBus& source_;
    PpuReadbackPreview ppu_;
    std::uint8_t mapped_bank_, serial_ = 0, bits_ = 0;
    std::uint8_t ppu_data_value_ = 0;
    bool valid_ = true;
    const RoomTileAssets* room_tiles_ = nullptr;
    const PanoramaAssets* panoramas_ = nullptr;
    std::array<std::uint8_t,0x800> values_{};
    std::array<bool,0x800> touched_{};
};

} // namespace golgo13::decomp::detail


