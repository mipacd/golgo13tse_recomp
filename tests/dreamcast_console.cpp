#include "../src/platform/dreamcast/console_model.hpp"
extern "C" {
#include "../vendor/nesrecomp/runner/cyc/cyc_overlay.h"
}
#include <cstdlib>
#include <iostream>
using namespace golgo;
void require(bool ok,const char* message){if(!ok){std::cerr<<message<<'\n';std::exit(1);}}
int main(){
    using namespace dreamcast;
    for(const auto mode:{VideoMode::Anamorphic480,VideoMode::DreamHal720}){
        const auto native=picture_rect(mode,false),wide=picture_rect(mode,true);
        require(native.x==80 && native.width==480,"native modes must stay centred at physical 4:3 on a 16:9 display");
        require(wide.x==0 && wide.width==640,"side-scrolling wide content must fill the anamorphic output");
    }
    require(picture_rect(VideoMode::Standard480,false).width==640,"480p 4:3 uses the full raster");
    require(picture_rect(VideoMode::Standard480,true).height==360,"wide content on a 4:3 output must letterbox instead of squeezing");
    unsigned last=0;
    for(const auto event:{host::FeedbackEvent::Projectile,host::FeedbackEvent::Damage,host::FeedbackEvent::TrapFall}){
        const auto command=rumble_command(host::feedback_pulse(event));const unsigned strength=(command>>8)&7;
        require(strength>last && strength<=7,"Maple minor/moderate/high feedback must be distinct and ordered");
        require(((command>>12)&7)==strength && (command&0xff)==0x11,"Maple must select motor one and balanced power");last=strength;
    }
    require(rumble_command({})==0x10,"zero pulse must stop motor one");
    const auto first=hud_lcd(200,400,cyc_overlay_glyph),second=hud_lcd(199,399,cyc_overlay_glyph);
    require(first!=second,"VMU Life/Bullet image must change with both counters");
    require(hud_lcd(1000,1000,cyc_overlay_glyph)==hud_lcd(999,999,cyc_overlay_glyph),"VMU digits must clamp before overflowing the screen");
    unsigned upper=0,lower=0;for(unsigned y=0;y<32;++y)for(unsigned x=0;x<6;++x)(y<16 ? upper : lower)|=first[y*6+x];
    require(upper && lower,"both VMU counter rows must be visible");
    std::cout<<"Dreamcast video framing, Maple effects and VMU HUD passed\n";
}
