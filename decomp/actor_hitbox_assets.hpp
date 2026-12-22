#pragma once
#include <array>
#include <cstdint>
#include <optional>
#include <vector>
namespace golgo13::decomp {
struct ActorHitboxDefinition {
    std::uint16_t compatibility_address=0;
    std::uint8_t packed_extent=0;
    unsigned width() const noexcept {return (packed_extent&15)*4;}
    unsigned height() const noexcept {return (packed_extent>>4)*4;}
};
// Ground actor template headers are immutable data, even while bank zero
// executes collision. Hidden actors have no reliable rendered extent cache.
class ActorHitboxAssets {
public:
    explicit ActorHitboxAssets(const std::vector<std::uint8_t>& program);
    std::optional<ActorHitboxDefinition> ground(unsigned type,unsigned variant) const noexcept {
        const auto index=(type&63)*32+(variant&31);
        if(!sources_[index])return {};
        return ActorHitboxDefinition{sources_[index],extents_[index]};
    }
private:
    std::array<std::uint8_t,64*32> extents_{};
    std::array<std::uint16_t,64*32> sources_{};
};
} // namespace golgo13::decomp
