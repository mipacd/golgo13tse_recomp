#pragma once

#include "sprite_motion.hpp"
#include <array>

namespace golgo13::decomp {

enum class EncounterSpriteField : std::uint8_t { Y, Tile, Attributes, X };

// A 48-byte object must fit in physical $0200-$07FF. CPU mirror bits are
// retained for observable writes and snapshots; reads use physical RAM.
class EncounterObjectAddress {
public:
    explicit constexpr EncounterObjectAddress(std::uint16_t cpu_address) noexcept
        : cpu_address_(cpu_address) {}
    constexpr std::uint16_t physical_address() const noexcept { return cpu_address_ & 0x07FF; }
    constexpr bool supported() const noexcept {
        return cpu_address_ < 0x2000 && physical_address() >= 0x200 && physical_address() <= 0x7D0;
    }
private:
    std::uint16_t cpu_address_;
};

// Three animated sprites, eight glyph sprites and one marker. The CPU
// address is retained separately from the live $5C pointer for snapshots.
// All three active dialogue captures place this block at $028C-$02BB;
// those 48 bytes also equal saved hardware OAM. That observed allocation
// is not a general address constraint. See fceux_encounter_objects.md.
struct EncounterObjectState {
    std::uint16_t address = 0;
    std::array<SpriteRecord,12> sprites{};
    bool retained = false;
    bool valid() const noexcept { return retained && EncounterObjectAddress(address).supported(); }
    bool bind(BootBus& bus, std::uint16_t cpu_address);
    void synchronize(BootBus& bus);
    void store(BootBus& bus, unsigned sprite, EncounterSpriteField field, std::uint8_t value);
    void export_legacy_state(BootBus& bus) const;
};

} // namespace golgo13::decomp
