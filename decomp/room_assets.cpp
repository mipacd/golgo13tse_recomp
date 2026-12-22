#include "room_assets.hpp"

namespace golgo13::decomp {
RoomAssets::RoomAssets(const std::vector<std::uint8_t>& program) {
    if (program.size() != 8 * 16384) return;
    const auto byte = [&](unsigned bank, unsigned address) {
        return program[address >= 0xC000 ? 7 * 16384 + address - 0xC000 :
                       bank * 16384 + address - 0x8000];
    };
    for (unsigned index = 0; index < room_count; ++index) {
        auto& definition = rooms_[index]; auto& record = definition.record;
        const unsigned address = 0x8009 + 6 * index;
        const auto layout = byte(0, address + 2), options = byte(0, address + 3);
        record.parameter_address = static_cast<std::uint16_t>(byte(0, address) | (byte(0, address + 1) << 8));
        record.dispatch_code = room_dispatch_code(layout >> 4);
        record.parameter_words = (layout & 15) + 1;
        record.option_high = options >> 4; record.option_low = options & 15;
        record.chr_bank_zero = byte(0, address + 4) & 31;
        record.chr_bank_one = byte(0, address + 5) & 31;
        const unsigned source = record.parameter_address, size = 2 * record.parameter_words;
        if (source >= 0x8000 && source + size <= 0x10000) {
            definition.parameters.emplace();
            for (unsigned i = 0; i < size; ++i) (*definition.parameters)[i] = byte(0, source + i);
        }
    }
    for (unsigned index = 0; index < palettes_.size(); ++index) {
        auto& palette = palettes_[index];
        palette.background_id = byte(2, 0xBA6C + 2 * index);
        palette.sprite_id = byte(2, 0xBA6D + 2 * index);
        for (unsigned i = 0; i < 16; ++i) {
            palette.background[i] = byte(2, 0xBB42 + 16 * palette.background_id + i);
            palette.sprites[i] = byte(2, 0xBDA2 + 16 * palette.sprite_id + i);
        }
    }
    for (unsigned i = 0; i < sprites_.size(); ++i) {
        const unsigned address = 0xCC9B + 4 * i;
        sprites_[i] = {byte(0, address), byte(0, address + 1), byte(0, address + 2), byte(0, address + 3)};
    }
    valid_ = true;
}
const RoomAssets::Definition* RoomAssets::room(unsigned index) const noexcept {
    return valid_ && index < room_count ? &rooms_[index] : nullptr;
}
const RoomAssets::Definition* RoomAssets::at_record_address(std::uint16_t address) const noexcept {
    if (address < 0x8009 || (address - 0x8009) % 6) return nullptr;
    return room((address - 0x8009) / 6);
}
const std::array<std::uint8_t, 32>* RoomAssets::parameters(const RoomRecord& record) const noexcept {
    if (!valid_) return nullptr;
    for (const auto& definition : rooms_)
        if (definition.parameters && definition.record.parameter_address == record.parameter_address &&
            definition.record.parameter_words == record.parameter_words) return &*definition.parameters;
    return nullptr;
}
const RoomAssets::Palette* RoomAssets::palette(std::uint8_t room) const noexcept {
    return valid_ ? &palettes_[room & 127] : nullptr;
}
const std::array<SpriteRecord, 14>* RoomAssets::initial_sprites() const noexcept {
    return valid_ ? &sprites_ : nullptr;
}
}
