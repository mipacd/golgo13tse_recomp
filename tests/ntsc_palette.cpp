#include <cstdint>
#include <cstdlib>
#include <iostream>
extern "C" {
extern std::uint32_t hw_palette_argb[512];
void hw_palette_init(void);
}
void require(bool condition,const char* message) {
    if (!condition) { std::cerr<<message<<'\n'; std::exit(1); }
}
int main() {
    hw_palette_init();
    const auto sky=hw_palette_argb[0x22],brick=hw_palette_argb[7];
    const auto red=[](std::uint32_t p) { return (p>>16)&255; };
    const auto green=[](std::uint32_t p) { return (p>>8)&255; };
    const auto blue=[](std::uint32_t p) { return p&255; };
    require(blue(sky)>200 && green(sky)>red(sky)+20,"$22 must be blue, not purple");
    require(red(brick)>3*green(brick) && red(brick)>3*blue(brick),"$07 brick must be predominantly red");
    require(hw_palette_argb[0x20]==hw_palette_argb[0x30],"$20 and $30 share the white voltage");
    for (int emphasis=0;emphasis<8;++emphasis) {
        for (int level=0;level<4;++level) {
            for (int hue : {14,15}) require(hw_palette_argb[emphasis*64+level*16+hue]==0xFF000000,"$xE/$xF must remain black under emphasis");
        }
    }
    for (int level=0;level<4;++level) {
        const auto neutral=hw_palette_argb[level*16];
        require(red(neutral)==green(neutral) && red(neutral)==blue(neutral),"neutral column must not acquire a hue");
    }
    for (auto pixel : hw_palette_argb) require((pixel>>24)==255,"all 512 colors must be opaque");
    std::cout<<"NES blue sky/red brick hue, white voltage, emphasis black and neutral colors passed\n";
}
