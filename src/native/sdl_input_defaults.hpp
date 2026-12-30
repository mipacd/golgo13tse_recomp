#pragma once
#include "input_profile.hpp"
#include <SDL.h>

namespace golgo13::native {
inline InputProfile sdl_input_defaults(bool vita){
    InputProfile p;
    constexpr SDL_Scancode keys[]{SDL_SCANCODE_Z,SDL_SCANCODE_X,SDL_SCANCODE_RSHIFT,SDL_SCANCODE_RETURN,
        SDL_SCANCODE_UP,SDL_SCANCODE_DOWN,SDL_SCANCODE_LEFT,SDL_SCANCODE_RIGHT,SDL_SCANCODE_ESCAPE};
    constexpr SDL_GameControllerButton buttons[]{SDL_CONTROLLER_BUTTON_A,SDL_CONTROLLER_BUTTON_X,
        SDL_CONTROLLER_BUTTON_BACK,SDL_CONTROLLER_BUTTON_START,SDL_CONTROLLER_BUTTON_DPAD_UP,
        SDL_CONTROLLER_BUTTON_DPAD_DOWN,SDL_CONTROLLER_BUTTON_DPAD_LEFT,SDL_CONTROLLER_BUTTON_DPAD_RIGHT,SDL_CONTROLLER_BUTTON_GUIDE};
    for(unsigned i=0;i<9;++i){p.keys[i]={BindingKind::Key,static_cast<std::uint16_t>(keys[i])};p.controller[i]={BindingKind::Button,static_cast<std::uint16_t>(buttons[i])};}
    p.controller[9]={BindingKind::AxisPositive,SDL_CONTROLLER_AXIS_TRIGGERRIGHT};
    p.keys[10]={BindingKind::Key,SDL_SCANCODE_TAB};p.controller[10]={BindingKind::Button,SDL_CONTROLLER_BUTTON_LEFTSTICK};
    if(vita){
        p.keys={};p.devices=InputDevices::Controller;
        p.controller[1]={BindingKind::Button,SDL_CONTROLLER_BUTTON_B}; // NES B: Circle.
        p.controller[8]={BindingKind::Button,SDL_CONTROLLER_BUTTON_Y}; // Menu: Triangle.
        p.controller[9]={BindingKind::Button,SDL_CONTROLLER_BUTTON_RIGHTSHOULDER};
        p.controller[10]={BindingKind::Button,SDL_CONTROLLER_BUTTON_LEFTSHOULDER};
    }
    return p;
}
inline void migrate_vita_input(InputProfile& p){
    p.devices=InputDevices::Controller;p.keys={};
    auto& menu=p.controller[static_cast<unsigned>(InputAction::Menu)];
    if(menu.kind==BindingKind::None || (menu.kind==BindingKind::Button && menu.code==SDL_CONTROLLER_BUTTON_GUIDE))
        menu={BindingKind::Button,SDL_CONTROLLER_BUTTON_Y};
    auto& b=p.controller[static_cast<unsigned>(InputAction::B)];
    if(b.kind==BindingKind::Button && b.code==SDL_CONTROLLER_BUTTON_X)
        b={BindingKind::Button,SDL_CONTROLLER_BUTTON_B};
}
}
