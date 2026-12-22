#pragma once

#include <cstdint>

namespace golgo13::decomp {

// Bank-two room tables use different byte-wrapped strides. Keep the raw
// enclosing room for special-case branches; an aliased table index does
// not turn another room into $52 or the special encounter room $69.
class PanZoomRoomTables {
public:
    explicit PanZoomRoomTables(std::uint8_t room) noexcept : room_(room) {}

    std::uint8_t relative_room() const noexcept {
        return static_cast<std::uint8_t>(room_ - 0x50);
    }
    std::uint8_t object_list_offset() const noexcept { return scaled_offset(1); }
    std::uint8_t descriptor_offset() const noexcept { return scaled_offset(2); }
    std::uint8_t target_offset() const noexcept { return scaled_offset(3); }
    std::uint8_t return_offset() const noexcept {
        // $81AA clears ASL carry before ADC. Only the low byte survives TAY.
        const auto index = relative_room();
        return static_cast<std::uint8_t>(static_cast<std::uint8_t>(index << 1) + index);
    }
    std::uint16_t descriptor_address() const noexcept {
        return static_cast<std::uint16_t>(0x9150 + descriptor_offset());
    }
    std::uint16_t activation_sound_address() const noexcept {
        return static_cast<std::uint16_t>(0x8174 + relative_room());
    }

private:
    std::uint8_t scaled_offset(unsigned shift) const noexcept {
        // Convert SBC's result to a byte before shifting. Shifting the
        // negative promoted expression (room - $50) is undefined in C++17.
        return static_cast<std::uint8_t>(relative_room() << shift);
    }
    std::uint8_t room_;
};

} // namespace golgo13::decomp
