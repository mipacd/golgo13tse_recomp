#include "room_tile_assets.hpp"

namespace golgo13::decomp {
RoomTileAssets::RoomTileAssets(const std::vector<std::uint8_t>& program) {
    if (program.size() != 8 * 16384) return;
    const auto byte = [&](unsigned bank, unsigned address) {
        return program[address >= 0xC000 ? 7 * 16384 + address - 0xC000 :
                       bank * 16384 + address - 0x8000];
    };
    const auto word = [&](unsigned bank, unsigned address) {
        return static_cast<std::uint16_t>(byte(bank, address) | (byte(bank, address + 1) << 8));
    };
    for (unsigned page = 0; page < descriptors_.size(); ++page)
        for (unsigned band = 0; band < 16; ++band)
            descriptors_[page][band] = byte(0, 0x84B5 + 16 * page + band);
    for (unsigned family = 0; family < strips_.size(); ++family) {
        auto& strip = strips_[family]; strip.compatibility_base = word(0, 0xCF74 + 2 * family);
        const unsigned base = strip.compatibility_base;
        if (base >= 0x8000 && base + 2048 <= 0x10000) {
            strip.references.reserve(2048);
            for (unsigned i = 0; i < 2048; ++i) strip.references.push_back({byte(0, base + i)});
        }
    }
    for (unsigned family = 0; family < tiles_.size(); ++family) {
        auto& set = tiles_[family]; set.compatibility_base = word(2, 0xD028 + 2 * family);
        const unsigned base = set.compatibility_base;
        if (base >= 0x8000 && base + 256 <= 0x10000) {
            set.graphics.resize(64);
            for (unsigned graphic = 0; graphic < 64; ++graphic)
                for (unsigned component = 0; component < 4; ++component)
                    set.graphics[graphic].tiles[component] = byte(2, base + 4 * graphic + component);
        }
    }
    for (unsigned band = 0; band < bands_.size(); ++band)
        bands_[band] = {word(0, 0xCE9A + 4 * band), word(0, 0xCE9C + 4 * band)};
    valid_ = true;
}
std::optional<std::uint8_t> RoomTileAssets::descriptor(std::uint8_t page, std::uint8_t fine) const noexcept {
    return valid_ ? std::optional<std::uint8_t>(descriptors_[page][fine >> 4]) : std::nullopt;
}
const RoomTileAssets::StripFamily* RoomTileAssets::strips(std::uint8_t family) const noexcept {
    const unsigned index = family & 127;
    return valid_ && index < strips_.size() ? &strips_[index] : nullptr;
}
const RoomTileAssets::TileSet* RoomTileAssets::tiles(std::uint8_t family) const noexcept {
    const unsigned index = family & 127;
    return valid_ && index < tiles_.size() ? &tiles_[index] : nullptr;
}
const RoomTileAssets::ScrollBand* RoomTileAssets::scroll_band(std::uint8_t fine) const noexcept {
    return valid_ ? &bands_[fine >> 4] : nullptr;
}
std::optional<RoomTileAssets::Reference> RoomTileAssets::reference(std::uint16_t base, std::uint8_t offset) const noexcept {
    const unsigned address = unsigned(base) + offset;
    if (!valid_ || address > 0xFFFF) return std::nullopt;
    for (const auto& strip : strips_)
        if (address >= strip.compatibility_base && address - strip.compatibility_base < strip.references.size())
            return strip.references[address - strip.compatibility_base];
    return std::nullopt;
}
std::optional<RoomTileAssets::Column> RoomTileAssets::column(const RoomParameterBlock& parameters,
    unsigned words, std::uint8_t layout_family, std::uint8_t tile_family, unsigned index) const noexcept {
    if (!words || words > 16 || index >= words * 16) return std::nullopt;
    const auto* layout = strips(layout_family); const auto* set = tiles(tile_family);
    if (!layout || layout->references.empty() || !set || set->graphics.empty()) return std::nullopt;
    Column result;
    const unsigned page = index / 16, band = index % 16;
    for (unsigned strip = 0; strip < 2; ++strip) {
        const auto descriptor = descriptors_[parameters.bytes[2 * page + strip]][band];
        const unsigned first = strip ? 7 : 0, count = strip ? 8 : 7;
        for (unsigned i = 0; i < count; ++i) result.references[first + i] = layout->references[8 * descriptor + i];
    }
    for (unsigned i = 0; i < result.references.size(); ++i) {
        const auto& quad = set->graphics[result.references[i].graphic()].tiles;
        result.left[2 * i] = quad[0]; result.right[2 * i] = quad[1];
        result.left[2 * i + 1] = quad[2]; result.right[2 * i + 1] = quad[3];
    }
    return result;
}
}
