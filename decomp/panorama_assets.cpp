#include "panorama_assets.hpp"

namespace golgo13::decomp {
PanoramaAssets::PanoramaAssets(const std::vector<std::uint8_t>& program) {
    if (program.size() != 8 * 16384) return;
    const auto byte = [&](unsigned address) {
        return program[address >= 0xC000 ? 7 * 16384 + address - 0xC000 :
                       2 * 16384 + address - 0x8000];
    };
    const auto word = [&](unsigned address) {
        return static_cast<std::uint16_t>(byte(address) | (byte(address + 1) << 8));
    };
    for (unsigned i = 0; i < descriptors_.size(); ++i) {
        auto& entry = descriptors_[i];
        entry.background_stream = word(0x9150 + 4 * i);
        entry.palette = byte(0x9152 + 4 * i); entry.banks = byte(0x9153 + 4 * i);
        const unsigned base = entry.background_stream;
        entry.immutable_stream = base >= 0x8000 && base + entry.columns.size() <= 0x10000;
        if (entry.immutable_stream)
            for (unsigned j = 0; j < entry.columns.size(); ++j) entry.columns[j] = byte(base + j);
    }
    for (unsigned i = 0; i < strips_.size(); ++i) {
        auto& strip = strips_[i]; strip.compatibility_base = word(0xC75B + 2 * i);
        const unsigned base = strip.compatibility_base;
        if (base >= 0x8000 && base + 2048 <= 0x10000) {
            strip.references.reserve(2048);
            for (unsigned j = 0; j < 2048; ++j) strip.references.push_back({byte(base + j)});
        }
    }
    // This is a separate table from the side-scrolling graphics table, even
    // when the original image happens to give them identical contents.
    for (unsigned i = 0; i < tiles_.size(); ++i) {
        auto& set = tiles_[i]; set.compatibility_base = word(0xC7DC + 2 * i);
        const unsigned base = set.compatibility_base;
        if (base >= 0x8000 && base + 256 <= 0x10000) {
            set.graphics.resize(64);
            for (unsigned j = 0; j < 64; ++j)
                for (unsigned k = 0; k < 4; ++k) set.graphics[j].tiles[k] = byte(base + 4 * j + k);
        }
    }
    valid_ = true;
}
const PanoramaAssets::Descriptor* PanoramaAssets::descriptor(std::uint8_t raw_room) const noexcept {
    // The original byte-sized four-byte stride aliases every 64 room values.
    const unsigned index = static_cast<std::uint8_t>(raw_room - 0x50) & 63;
    return valid_ && index < descriptors_.size() ? &descriptors_[index] : nullptr;
}
std::optional<std::uint8_t> PanoramaAssets::stream_byte(std::uint16_t stream, std::uint8_t offset) const noexcept {
    if (valid_ && offset < 128)
        for (const auto& entry : descriptors_)
            if (entry.immutable_stream && entry.background_stream == stream) return entry.columns[offset];
    return std::nullopt;
}
const RoomTileAssets::StripFamily* PanoramaAssets::strips(std::uint8_t family) const noexcept {
    const unsigned index = family & 127;
    return valid_ && index < strips_.size() ? &strips_[index] : nullptr;
}
const RoomTileAssets::TileSet* PanoramaAssets::tiles(std::uint8_t family) const noexcept {
    const unsigned index = family & 127;
    return valid_ && index < tiles_.size() ? &tiles_[index] : nullptr;
}
std::optional<RoomTileAssets::Reference> PanoramaAssets::reference(std::uint16_t base, std::uint8_t offset) const noexcept {
    const unsigned address = unsigned(base) + offset;
    if (!valid_ || address > 0xFFFF) return std::nullopt;
    for (const auto& strip : strips_)
        if (address >= strip.compatibility_base && address - strip.compatibility_base < strip.references.size())
            return strip.references[address - strip.compatibility_base];
    return std::nullopt;
}
std::optional<RoomTileAssets::Column> PanoramaAssets::column(std::uint16_t stream,
    std::uint8_t layout_family, std::uint8_t tile_family, unsigned index) const noexcept {
    const auto* layout = strips(layout_family); const auto* set = tiles(tile_family);
    if (!layout || layout->references.empty() || !set || set->graphics.empty()) return std::nullopt;
    RoomTileAssets::Column result;
    const unsigned offset = ((index / 16) & 3) * 32 + (index % 16) * 2;
    for (unsigned strip = 0; strip < 2; ++strip) {
        const auto packed = stream_byte(stream, static_cast<std::uint8_t>(offset + strip));
        if (!packed) return std::nullopt;
        const unsigned first = strip ? 7 : 0, count = strip ? 8 : 7;
        for (unsigned i = 0; i < count; ++i) result.references[first + i] = layout->references[8 * *packed + i];
    }
    for (unsigned i = 0; i < result.references.size(); ++i) {
        const auto& quad = set->graphics[result.references[i].graphic()].tiles;
        result.left[2 * i] = quad[0]; result.right[2 * i] = quad[1];
        result.left[2 * i + 1] = quad[2]; result.right[2 * i + 1] = quad[3];
    }
    return result;
}
}
