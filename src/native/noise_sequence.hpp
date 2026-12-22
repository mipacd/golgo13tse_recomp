#pragma once
#include <array>
#include <cassert>
#include <cstdint>

namespace golgo13::native {
namespace noise_detail {
inline constexpr std::array<unsigned,16> periods{{4,8,16,32,64,96,128,160,202,254,380,508,762,1016,2034,4068}};
constexpr std::uint16_t step(std::uint16_t state,bool short_mode) noexcept {
    const unsigned tap=short_mode ? 6 : 1;
    const unsigned bit=(state^(state>>tap))&1;
    return static_cast<std::uint16_t>((state>>1)|(bit<<14));
}
struct Jump {
    std::array<std::uint16_t,256> low{};
    std::array<std::uint16_t,128> high{};
};
constexpr std::uint16_t jump(std::uint16_t state,const Jump& table) noexcept {
    return static_cast<std::uint16_t>(table.low[state&255]^table.high[state>>8]);
}
constexpr Jump make_jump(unsigned count,bool short_mode) noexcept {
    Jump result{};
    for(unsigned part=0;part<256;++part) {
        auto value=static_cast<std::uint16_t>(part);
        for(unsigned i=0;i<count;++i)value=step(value,short_mode);
        result.low[part]=value;
    }
    for(unsigned part=0;part<128;++part) {
        auto value=static_cast<std::uint16_t>(part<<8);
        for(unsigned i=0;i<count;++i)value=step(value,short_mode);
        result.high[part]=value;
    }
    return result;
}
constexpr std::array<std::array<Jump,5>,2> make_jumps() noexcept {
    std::array<std::array<Jump,5>,2> result{};
    for(unsigned mode=0;mode<2;++mode) {
        result[mode][0]=make_jump(2,mode!=0);
        // Compose each transform with itself. This keeps compile-time work
        // small enough for conservative C++17 constexpr evaluation budgets.
        for(unsigned power=1;power<5;++power) {
            const auto& before=result[mode][power-1];auto& after=result[mode][power];
            for(unsigned i=0;i<256;++i)after.low[i]=jump(before.low[i],before);
            for(unsigned i=0;i<128;++i)after.high[i]=jump(before.high[i],before);
        }
    }
    return result;
}
// Linear feedback commutes with XOR. Two byte-slice lookups therefore apply
// 2/4/8/16/32 original edges exactly. 7,680 read-only bytes, no startup work,
// heap, floating-point changes or serialized derived state.
inline constexpr auto jumps=make_jumps();
}

inline unsigned advance_noise_timer(unsigned ticks,unsigned period_index,std::uint32_t& remaining) noexcept {
    assert(period_index<16 && remaining!=0);
    if(ticks<remaining){remaining-=ticks;return 0;}
    ticks-=remaining;const auto period=noise_detail::periods[period_index];
    if(ticks<period){remaining=period-ticks;return 1;}
    // The first five cartridge noise periods are exact powers of two. Quiet
    // voices commonly take this batch path; avoid SH-4's division helper.
    const auto extra=period_index<5 ? ticks>>(period_index+2) : ticks/period;
    remaining=period-(ticks-extra*period);return extra+1;
}

// State is a 15-bit feedback register. Actual sound-state restore validates
// that invariant. Zero is also supported for the linear transform/tests.
inline std::uint16_t advance_noise_sequence(std::uint16_t state,bool short_mode,unsigned count) noexcept {
    assert(state<32768);
    if(count<2)return count ? noise_detail::step(state,short_mode) : state;
    const auto& tables=noise_detail::jumps[short_mode ? 1 : 0];
    while(count>=32){state=noise_detail::jump(state,tables[4]);count-=32;}
    if(count&16)state=noise_detail::jump(state,tables[3]);
    if(count&8)state=noise_detail::jump(state,tables[2]);
    if(count&4)state=noise_detail::jump(state,tables[1]);
    if(count&2)state=noise_detail::jump(state,tables[0]);
    if(count&1)state=noise_detail::step(state,short_mode);
    return state;
}
} // namespace golgo13::native
