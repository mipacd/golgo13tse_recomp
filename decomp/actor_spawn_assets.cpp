#include "actor_spawn_assets.hpp"
#include <optional>
namespace golgo13::decomp {
ActorSpawnAssets::ActorSpawnAssets(const std::vector<std::uint8_t>& program) {
    if(program.size()!=8*16384)return;
    const auto byte=[&](unsigned address)->std::optional<std::uint8_t>{
        if(address<0x8000 || address>0xffff)return std::nullopt;
        return program[(address<0xc000 ? 6 : 7)*16384+(address&0x3fff)];
    };
    const auto word=[&](unsigned address)->std::optional<std::uint16_t>{
        const auto low=byte(address),high=byte(address+1);if(!low || !high)return std::nullopt;
        return std::uint16_t(*low|(*high<<8));
    };
    for(unsigned room=0;room<rooms_.size();++room){
        auto& list=rooms_[room];const auto address=word(0xb500+2*room);if(!address)continue;
        list.compatibility_address=*address;
        for(unsigned i=0;i<63;++i){
            const unsigned offset=4+4*i;const auto coordinate=byte(*address+offset+1);
            if(!coordinate)break;
            if(*coordinate>=0xfe){list.valid=true;break;}
            const auto selector=byte(*address+offset),aux=byte(*address+offset+2),marker=byte(*address+offset+3);
            if(!selector || !aux || !marker)break;
            const auto target=word(0x8158+std::uint8_t(*selector<<1));if(!target)break;
            list.entries.push_back({*selector,*coordinate,*aux,*marker,std::uint8_t(offset),*target});
        }
        if(list.entries.size()==63)list.valid=true;
        if(!list.valid)list.entries.clear();
    }
}
} // namespace golgo13::decomp
