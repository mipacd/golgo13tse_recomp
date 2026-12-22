#include "actor_sprite_layout.hpp"
#include "native_memory_bus.hpp"
namespace golgo13::native {
std::optional<ActorSpriteLayout> ActorSpriteLayout::ground(const decomp::NativeCartridgeImage& image,unsigned type,unsigned variant) noexcept {
    const auto header=image.actor_hitboxes().ground(type,variant);if(!header)return {};
    const auto& program=image.program_data();
    const unsigned offset=6*16384+header->compatibility_address-0x8000;
    if(offset+2>program.size())return {};
    const unsigned count=program[offset]&31;
    if(offset+2+count*4>program.size())return {};
    ActorSpriteLayout result;result.components_=program.data()+offset+2;result.count_=count;return result;
}
} // namespace golgo13::native
