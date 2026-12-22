#include "scene_effect_assets.hpp"
#include <utility>

namespace golgo13::decomp {
namespace {
unsigned family_index(SceneEffectFamily family) noexcept {
    return family == SceneEffectFamily::Primary ? 0 : 1;
}
}

SceneEffectAssets::SceneEffectAssets(const std::vector<std::uint8_t>& program) {
    if (program.size() != 8 * 16384) return;
    const auto byte = [&](unsigned bank, unsigned address) -> std::optional<std::uint8_t> {
        if (address >= 0xC000 && address <= 0xFFFF)
            return program[7 * 16384 + address - 0xC000];
        if (address >= 0x8000 && address < 0xC000)
            return program[bank * 16384 + address - 0x8000];
        return std::nullopt;
    };
    const auto word = [&](unsigned bank, unsigned address) -> std::optional<std::uint16_t> {
        const auto low = byte(bank, address), high = byte(bank, address + 1);
        if (!low || !high) return std::nullopt;
        return static_cast<std::uint16_t>(*low | (*high << 8));
    };
    for (unsigned family = 0; family < 2; ++family) {
        for (unsigned selection = 0; selection < 4; ++selection) {
            const auto source = word(0, (family == 0 ? 0xD883 : 0xD88B) + 2 * selection);
            if (!source || *source < 0xC000) continue;
            EventList list; list.compatibility_address = *source;
            for (unsigned offset = 0; offset < 256; offset += 2) {
                const auto room = byte(0, unsigned(*source) + offset);
                if (!room) break;
                if (*room == 0xFF) { events_[family][selection] = std::move(list); break; }
                const auto packed = byte(0, unsigned(*source) + offset + 1);
                if (!packed) break;
                list.entries.push_back({*room, *packed});
            }
        }
    }
    const auto decode_drawing = [&](std::uint16_t source) -> std::optional<Drawing> {
        Drawing result; result.compatibility_address = source;
        unsigned cursor = source;
        // Positive packet lengths plus immutable PRG bounds prove termination;
        // no instruction budget or RAM/IO reads are involved in this decoder.
        for (;;) {
            const auto high = byte(3, cursor);
            if (!high) return std::nullopt;
            if (*high & 0x80) return result;
            const auto low = byte(3, cursor + 1), control = byte(3, cursor + 2);
            if (!low || !control) return std::nullopt;
            Packet packet;
            packet.destination = static_cast<std::uint16_t>((*high << 8) | *low);
            packet.vertical = (*control & 0x80) != 0;
            packet.repeat = (*control & 0x40) != 0;
            packet.count = (*control & 63) ? (*control & 63) : 64;
            const unsigned values = packet.repeat ? 1 : packet.count;
            for (unsigned i = 0; i < values; ++i) {
                const auto value = byte(3, cursor + 3 + i);
                if (!value) return std::nullopt;
                packet.values.push_back(*value);
            }
            cursor += 3 + values;
            if (cursor > 0xFFFF) return std::nullopt;
            packet.compatibility_next = static_cast<std::uint16_t>(cursor);
            result.packets.push_back(std::move(packet));
        }
    };
    for (unsigned family = 0; family < 2; ++family)
        for (unsigned effect = 1; effect < 16; ++effect) {
            const auto source = word(3, (family == 0 ? 0x830E : 0x832A) + 2 * effect);
            if (source) drawings_[family][effect] = decode_drawing(*source);
        }
    const auto overlay_source = word(0, 0xD8FE);
    if (overlay_source) overlay_ = decode_drawing(*overlay_source);
    for (unsigned i = 0; i < stub_.size(); ++i) stub_[i] = *byte(0, 0xDA45 + i);
    drawing_setup_ = stub_[0] == 0x20 && stub_[1] == 0 && stub_[2] == 0xC1 && stub_[5] == 0x60 &&
        byte(0, 0xD8FB) == 0x20 && byte(0, 0xD8FC) == 0 && byte(0, 0xD8FD) == 0xC1;
    for (unsigned i = 0; i < fade_.size(); ++i) fade_[i] = *byte(0, 0xDAB6 + i);
    for (unsigned i = 0; i < sprites_.size(); ++i) {
        const unsigned address = 0xDAD7 + 4 * i;
        sprites_[i] = {*byte(0, address), *byte(0, address + 1), *byte(0, address + 2), *byte(0, address + 3)};
    }
}

const SceneEffectAssets::EventList* SceneEffectAssets::events(SceneEffectFamily family,
    std::uint8_t event_class) const noexcept {
    // ASL aliases raw classes 128..131 to 0..3 in the original pointer table.
    const unsigned selector = event_class & 0x7F;
    if (selector >= 4) return nullptr;
    const auto& result = events_[family_index(family)][selector];
    return result ? &*result : nullptr;
}
const SceneEffectAssets::Drawing* SceneEffectAssets::drawing(SceneEffectFamily family,
    std::uint8_t effect) const noexcept {
    // Effect selectors also use a byte-sized ASL before reading their table.
    const unsigned selector = effect & 0x7F;
    if (selector >= 16) return nullptr;
    const auto& result = drawings_[family_index(family)][selector];
    return result ? &*result : nullptr;
}

void upload_scene_effect_drawing(BootBus& bus, const SceneEffectAssets::Drawing& drawing,
                                 std::uint16_t compatibility_inline_pointer) {
    const auto inline_return = static_cast<std::uint16_t>(compatibility_inline_pointer - 1);
    bus.write(5, static_cast<std::uint8_t>(inline_return));
    bus.write(6, static_cast<std::uint8_t>(inline_return >> 8));
    bus.write(0, static_cast<std::uint8_t>(drawing.compatibility_address));
    bus.write(1, static_cast<std::uint8_t>(drawing.compatibility_address >> 8));
    bus.read(0x2002);
    bus.read(0xFF); // Initial control observation also occurs for an empty drawing.
    // Literal/repeat data has already been decoded; device state is sampled
    // when each packet is submitted, just as in the compatibility parser.
    for (const auto& packet : drawing.packets) {
        bus.write(0x2006, static_cast<std::uint8_t>(packet.destination >> 8));
        bus.write(0x2006, static_cast<std::uint8_t>(packet.destination));
        const auto control = static_cast<std::uint8_t>((bus.read(0xFF) & 0xFB) | (packet.vertical ? 4 : 0));
        bus.write(0x2000, control); bus.write(0xFF, control);
        for (unsigned i = 0; i < packet.count; ++i)
            bus.write(0x2007, packet.values[packet.repeat ? 0 : i]);
        if ((packet.destination >> 8) == 0x3F) {
            bus.write(0x2006, 0x3F);
            for (unsigned i = 0; i < 3; ++i) bus.write(0x2006, 0);
        }
        bus.write(0, static_cast<std::uint8_t>(packet.compatibility_next));
        bus.write(1, static_cast<std::uint8_t>(packet.compatibility_next >> 8));
        bus.read(0x2002);
    }
}
}
