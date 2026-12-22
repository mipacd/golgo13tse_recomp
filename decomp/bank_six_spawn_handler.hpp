#pragma once

#include <cstdint>
#include <optional>

namespace golgo13::decomp {

// Entry code determines the initialized object type. The raw spawn-list
// selector remains independent, supplying the dispatcher's incoming X.
enum class BankSixSpawnHandler : std::uint16_t {
    TypeC0=0x83A8, TypeC2=0x8417, TypeC3=0x842A, TypeC5=0x843D,
    TypeC6=0x84EC, TypeC7=0x851A, TypeC9=0x852A, TypeCA=0x8591,
    TypeCB=0x85FD, TypeCC=0x8621, TypeCE=0x8668, Type51Group=0x8708,
    TypeD6=0x877B, TypeD8Pair=0x8797, TypeD9=0x8837, TypeDB=0x8858,
    TypeDD=0x8880, TypeDF=0x889B, TypeE2=0x88BB, TypeE3=0x88CB,
    TypeE5=0x88E6, TypeE7=0x88F6,
};

inline std::optional<BankSixSpawnHandler> classify_bank_six_spawn_handler(
    std::uint16_t target) noexcept {
    switch (target) {
    case 0x83A8: case 0x8417: case 0x842A: case 0x843D:
    case 0x84EC: case 0x851A: case 0x852A: case 0x8591:
    case 0x85FD: case 0x8621: case 0x8668: case 0x8708:
    case 0x877B: case 0x8797: case 0x8837: case 0x8858:
    case 0x8880: case 0x889B: case 0x88BB: case 0x88CB:
    case 0x88E6: case 0x88F6:
        return static_cast<BankSixSpawnHandler>(target);
    default:
        return std::nullopt;
    }
}

} // namespace golgo13::decomp
