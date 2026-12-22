#pragma once
#include <cstdint>
#include <optional>
namespace golgo13::decomp {class NativeCartridgeImage;}
namespace golgo13::native {
struct ActorSpriteComponent {std::uint8_t y=0,tile=0,attributes=0,x=0;};
// Borrowed immutable sprite-layout data; the cartridge image outlives this
// view. The header's five-bit count bounds every component read.
class ActorSpriteLayout {
public:
    static std::optional<ActorSpriteLayout> ground(const decomp::NativeCartridgeImage&,unsigned type,unsigned variant) noexcept;
    unsigned size() const noexcept {return count_;}
    ActorSpriteComponent component(unsigned index) const noexcept {
        if(index>=count_)return {};
        const auto* p=components_+index*4;return {p[0],p[1],p[2],p[3]};
    }
private:
    const std::uint8_t* components_=nullptr;
    unsigned count_=0;
};
} // namespace golgo13::native
