#include "actor_hitbox_assets.hpp"
namespace golgo13::decomp {
ActorHitboxAssets::ActorHitboxAssets(const std::vector<std::uint8_t>& program) {
    if(program.size()!=131072)return;
    const auto byte=[&](unsigned at)->std::optional<std::uint8_t>{
        if(at<0x8000 || at>0xffff)return {};
        return program[(at<0xc000 ? 6 : 7)*16384+(at&0x3fff)];
    };
    const auto word=[&](unsigned at)->std::optional<unsigned>{
        const auto lo=byte(at),hi=byte(at+1);if(!lo || !hi)return {};
        return unsigned(*lo)|(unsigned(*hi)<<8);
    };
    for(unsigned type=0;type<64;++type) {
        const auto table=word(0xa800+type*2);if(!table)continue;
        for(unsigned variant=0;variant<32;++variant) {
            const auto image=word(*table+variant*2);if(!image)continue;
            const auto extent=byte(*image+1);if(!extent || *image<0x8000)continue;
            const auto index=type*32+variant;sources_[index]=static_cast<std::uint16_t>(*image);extents_[index]=*extent;
        }
    }
}
} // namespace golgo13::decomp
