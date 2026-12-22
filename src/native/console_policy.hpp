#pragma once
#include <array>
#include <cstdint>

namespace golgo13::native {

enum class ConsoleView : std::uint8_t { Game, Menu, Stopped, Disconnected };
inline ConsoleView console_view(bool connected,bool menu,bool failed) noexcept {
    if(!connected)return ConsoleView::Disconnected;
    if(menu)return ConsoleView::Menu;
    return failed ? ConsoleView::Stopped : ConsoleView::Game;
}

// Pure host policies: no KOS/SDL types and no emulated-port bit convention.
inline std::uint8_t console_buttons(std::uint32_t held,const std::array<std::uint32_t,8>& bindings) noexcept {
    std::uint8_t buttons=0;
    for(unsigned i=0;i<bindings.size();++i)if(held&bindings[i])buttons|=1u<<i;
    return buttons;
}
class ConsoleAutofire {
public:
    std::uint8_t apply(std::uint8_t buttons,bool held,bool blocked) noexcept {
        if(!held || blocked){tick_=0;return buttons;}
        const bool fire=tick_<3;tick_=(tick_+1)%6;
        return static_cast<std::uint8_t>(buttons|(fire ? 1 : 0));
    }
private:
    unsigned tick_=0;
};
class ConsoleFrameClock {
public:
    void reset(std::uint64_t now) noexcept {deadline_=now;fraction_=0;}
    bool due(std::uint64_t now) const noexcept {return now>=deadline_;}
    void advance() noexcept {
        // 60.0988 logical updates/second. Avoid double arithmetic and a
        // rounded period accumulating drift on SH-4 and other small CPUs.
        constexpr std::uint64_t numerator=10000000000ull,denominator=600988;
        deadline_+=numerator/denominator;
        fraction_+=numerator%denominator;
        if(fraction_>=denominator){fraction_-=denominator;++deadline_;}
    }
    std::uint64_t deadline() const noexcept {return deadline_;}
private:
    std::uint64_t deadline_=0;
    std::uint32_t fraction_=0;
};

// Authored 3x5 glyphs for the VMU and a small console pause/error surface.
// It is independent of the reference runtime's overlay/font implementation.
inline const std::uint8_t* console_glyph(char character) noexcept {
    static constexpr std::uint8_t letters[26][5]={
        {2,5,7,5,5},{6,5,6,5,6},{3,4,4,4,3},{6,5,5,5,6},
        {7,4,6,4,7},{7,4,6,4,4},{3,4,5,5,3},{5,5,7,5,5},
        {7,2,2,2,7},{1,1,1,5,2},{5,5,6,5,5},{4,4,4,4,7},
        {5,7,7,5,5},{5,7,7,7,5},{2,5,5,5,2},{6,5,6,4,4},
        {2,5,5,3,1},{6,5,6,5,5},{3,4,2,1,6},{7,2,2,2,2},
        {5,5,5,5,7},{5,5,5,5,2},{5,5,7,7,5},{5,5,2,5,5},
        {5,5,2,2,2},{7,1,2,4,7}};
    static constexpr std::uint8_t digits[10][5]={
        {7,5,5,5,7},{2,6,2,2,7},{7,1,7,4,7},{7,1,7,1,7},{5,5,7,1,1},
        {7,4,7,1,7},{7,4,7,5,7},{7,1,1,1,1},{7,5,7,5,7},{7,5,7,1,7}};
    if(character>='A' && character<='Z')return letters[character-'A'];
    if(character>='0' && character<='9')return digits[character-'0'];
    return nullptr;
}

} // namespace golgo13::native
