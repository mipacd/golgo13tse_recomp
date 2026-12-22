#pragma once

#include "sprite_motion.hpp"
#include <array>
#include <cstdint>
#include <optional>
#include <vector>

namespace golgo13::decomp {

enum class SceneEffectFamily : std::uint8_t { Primary, Secondary };

// Immutable decoded assets for the fixed engine's phase-two room effects.
// Compatibility addresses are data provenance/save projections, never calls.
class SceneEffectAssets {
public:
    struct Event {
        std::uint8_t room = 0, packed = 0;
        std::uint8_t scroll() const noexcept { return packed & 15; }
        std::uint8_t effect() const noexcept { return packed >> 4; }
    };
    struct EventList {
        std::uint16_t compatibility_address = 0;
        std::vector<Event> entries;
    };
    struct Packet {
        std::uint16_t destination = 0;
        bool vertical = false;
        bool repeat = false;
        std::uint8_t count = 0; // Decoded 1..64, including encoded zero.
        std::vector<std::uint8_t> values;
        std::uint16_t compatibility_next = 0;
    };
    struct Drawing {
        std::uint16_t compatibility_address = 0;
        std::vector<Packet> packets;
    };
    explicit SceneEffectAssets(const std::vector<std::uint8_t>& program);
    // Raw selectors outside identified, terminating immutable assets retain
    // the checked compatibility reader; they are not normalized to a room.
    const EventList* events(SceneEffectFamily family, std::uint8_t event_class) const noexcept;
    const Drawing* drawing(SceneEffectFamily family, std::uint8_t effect) const noexcept;
    const Drawing* overlay() const noexcept { return overlay_ ? &*overlay_ : nullptr; }
    const std::array<std::uint8_t, 8>& compatibility_stub() const noexcept { return stub_; }
    const std::array<SpriteRecord, 12>& sprites() const noexcept { return sprites_; }
    // A byte cursor may wrap outside the nine canonical fade steps. Retain
    // its complete original 256-byte data window for portable continuation.
    std::uint8_t fade_byte(std::uint8_t cursor) const noexcept { return fade_[cursor]; }
    bool supports_drawing_setup() const noexcept { return drawing_setup_; }
private:
    std::array<std::array<std::optional<EventList>, 4>, 2> events_{};
    std::array<std::array<std::optional<Drawing>, 16>, 2> drawings_{};
    std::optional<Drawing> overlay_;
    std::array<std::uint8_t, 8> stub_{};
    std::array<SpriteRecord, 12> sprites_{};
    std::array<std::uint8_t, 256> fade_{};
    bool drawing_setup_ = false;
};

// Submit decoded drawing packets in the original observable device order.
// Scratch stores retain the explicit compatibility/save projection only.
void upload_scene_effect_drawing(BootBus& bus, const SceneEffectAssets::Drawing& drawing,
                                 std::uint16_t compatibility_inline_pointer);

}
