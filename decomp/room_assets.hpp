#pragma once

#include "room_record.hpp"
#include "sprite_motion.hpp"
#include <array>
#include <optional>
#include <vector>

namespace golgo13::decomp {

// Immutable initialization data. The 79 identified descriptors are distinct
// from the raw byte-index lookup the compatibility engine also permits.
class RoomAssets {
public:
    static constexpr unsigned room_count = 79;
    struct Definition {
        RoomRecord record;
        // Only immutable PRG sources are captured. RAM aliases must still be
        // resolved after each preceding descending destination write.
        std::optional<std::array<std::uint8_t, 32>> parameters;
    };
    struct Palette {
        std::uint8_t background_id = 0, sprite_id = 0;
        std::array<std::uint8_t, 16> background{}, sprites{};
    };
    explicit RoomAssets(const std::vector<std::uint8_t>& program);
    const Definition* room(unsigned index) const noexcept;
    const Definition* at_record_address(std::uint16_t address) const noexcept;
    const std::array<std::uint8_t, 32>* parameters(const RoomRecord& record) const noexcept;
    // Palette selection uses byte-sized ASL, including bit-seven aliases.
    const Palette* palette(std::uint8_t room) const noexcept;
    const std::array<SpriteRecord, 14>* initial_sprites() const noexcept;
private:
    std::array<Definition, room_count> rooms_{};
    std::array<Palette, 128> palettes_{};
    std::array<SpriteRecord, 14> sprites_{};
    bool valid_ = false;
};
}
