#include "input_profile.hpp"
#include <algorithm>
#include <istream>
#include <ostream>
#include <stdexcept>

namespace golgo13::native {
namespace {
constexpr int axis_threshold=8192;
bool valid_binding(InputBinding b,bool controller) noexcept {
    switch(b.kind) {
    case BindingKind::None:return b.code==0;
    case BindingKind::Key:return !controller && b.code<512;
    case BindingKind::Button:return controller && b.code<32;
    case BindingKind::AxisNegative:
    case BindingKind::AxisPositive:return controller && b.code<16;
    }
    return false;
}
bool any_control(const PhysicalInput& input,bool controller) {
    if(!controller)return std::any_of(input.keys.begin(),input.keys.end(),[](bool b){return b;});
    if(!input.connected)return false;
    return std::any_of(input.buttons.begin(),input.buttons.end(),[](bool b){return b;}) ||
        std::any_of(input.axes.begin(),input.axes.end(),[](int v){return v>axis_threshold || v<-axis_threshold;});
}
}
bool valid_input_profile(const InputProfile& p) noexcept {
    if(static_cast<unsigned>(p.devices)>2)return false;
    for(unsigned i=0;i<input_action_count;++i)
        if(!valid_binding(p.keys[i],false) || !valid_binding(p.controller[i],true))return false;
    const auto menu=static_cast<unsigned>(InputAction::Menu);
    return p.keys[menu].kind!=BindingKind::None || p.controller[menu].kind!=BindingKind::None;
}
bool binding_held(const InputBinding& b,const PhysicalInput& input) noexcept {
    if(!input.focused)return false;
    switch(b.kind) {
    case BindingKind::None:return false;
    case BindingKind::Key:return b.code<input.keys.size() && input.keys[b.code];
    case BindingKind::Button:return input.connected && b.code<input.buttons.size() && input.buttons[b.code];
    case BindingKind::AxisNegative:return input.connected && b.code<input.axes.size() && input.axes[b.code]<-axis_threshold;
    case BindingKind::AxisPositive:return input.connected && b.code<input.axes.size() && input.axes[b.code]>axis_threshold;
    }
    return false;
}
InputMapper::InputMapper(InputProfile p):profile_(p) {
    if(!valid_input_profile(p))throw std::invalid_argument("Invalid native input profile");
}
bool InputMapper::replace(const InputProfile& p) noexcept {
    if(!valid_input_profile(p))return false;
    profile_=p;previous_=0;capture_=false;armed_=false;suppress_until_release();return true;
}
void InputMapper::begin_capture(InputAction action,bool controller) {
    if(static_cast<unsigned>(action)>=input_action_count)throw std::invalid_argument("Invalid input action");
    action_=action;controller_=controller;capture_=true;armed_=false;
    suppress_until_release();
}
CaptureResult InputMapper::poll_capture(const PhysicalInput& p,bool cancel,bool clear) {
    if(!capture_)return CaptureResult::Idle;
    if(cancel || clear) {
        if(clear) {
            auto next=profile_;
            (controller_ ? next.controller : next.keys)[static_cast<unsigned>(action_)]={};
            if(!valid_input_profile(next)){capture_=false;suppress_until_release();return CaptureResult::Rejected;}
            profile_=next;
        }
        capture_=false;suppress_until_release();return clear ? CaptureResult::Cleared : CaptureResult::Cancelled;
    }
    if(!p.focused || (controller_ && !p.connected))return CaptureResult::Waiting;
    if(!armed_){armed_=!any_control(p,controller_);return CaptureResult::Waiting;}
    InputBinding candidate;
    if(!controller_) {
        for(unsigned i=0;i<p.keys.size();++i)if(p.keys[i]){candidate={BindingKind::Key,static_cast<std::uint16_t>(i)};break;}
    } else {
        for(unsigned i=0;i<p.buttons.size();++i)if(p.buttons[i]){candidate={BindingKind::Button,static_cast<std::uint16_t>(i)};break;}
        if(candidate.kind==BindingKind::None)for(unsigned i=0;i<p.axes.size();++i) {
            if(p.axes[i]>axis_threshold || p.axes[i]<-axis_threshold) {
                candidate={p.axes[i]>0 ? BindingKind::AxisPositive : BindingKind::AxisNegative,static_cast<std::uint16_t>(i)};break;
            }
        }
    }
    if(candidate.kind==BindingKind::None)return CaptureResult::Waiting;
    (controller_ ? profile_.controller : profile_.keys)[static_cast<unsigned>(action_)]=candidate;
    capture_=false;suppress_until_release();return CaptureResult::Captured;
}
MappedInput InputMapper::sample(const PhysicalInput& p) {
    std::uint16_t held=0;
    for(unsigned i=0;i<input_action_count;++i) {
        // Host menu/map remain available from either device. Input-source
        // preference controls gameplay, without locking users out of settings.
        const bool host=i==static_cast<unsigned>(InputAction::Menu) || i==static_cast<unsigned>(InputAction::Map);
        if(((host || profile_.devices!=InputDevices::Controller) && binding_held(profile_.keys[i],p)) ||
           ((host || profile_.devices!=InputDevices::Keyboard) && binding_held(profile_.controller[i],p)))held|=1u<<i;
    }
    if(capture_ || release_) {
        if(!capture_ && !any_control(p,false) && !any_control(p,true))release_=false;
        previous_=held;return {};
    }
    const auto pressed=static_cast<std::uint16_t>(held&~previous_);previous_=held;
    return {held,pressed};
}
std::uint8_t InputMapper::game_buttons(const MappedInput& p,bool blocked) noexcept {
    if(blocked){autofire_.apply(0,false,true);return 0;}
    return autofire_.apply(static_cast<std::uint8_t>(p.held&255),p.down(InputAction::Autofire),false);
}
bool write_input_profile(std::ostream& s,const std::string& platform,const InputProfile& p) {
    if(!valid_input_profile(p) || platform.empty() || platform.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_")!=std::string::npos)return false;
    s<<"GOLGO_NATIVE_INPUT 1 "<<platform<<'\n'<<"devices "<<unsigned(p.devices)<<'\n';
    for(unsigned i=0;i<input_action_count;++i)for(unsigned device=0;device<2;++device) {
        const auto b=(device ? p.controller : p.keys)[i];
        s<<(device ? "pad " : "key ")<<i<<' '<<unsigned(b.kind)<<' '<<b.code<<'\n';
    }
    s<<"END\n";return bool(s);
}
bool read_input_profile(std::istream& s,const std::string& platform,InputProfile& output,std::string& error) {
    InputProfile next;std::string magic,tag;unsigned version=0,devices=0;
    if(!(s>>magic>>version>>tag) || magic!="GOLGO_NATIVE_INPUT" || version!=1 || tag!=platform ||
       !(s>>magic>>devices) || magic!="devices" || devices>2){error="INVALID INPUT PROFILE HEADER";return false;}
    next.devices=static_cast<InputDevices>(devices);
    std::array<std::array<bool,input_action_count>,2> seen{};
    for(unsigned line=0;line<input_action_count*2;++line) {
        unsigned action=0,kind=0,code=0;
        if(!(s>>magic>>action>>kind>>code) || (magic!="key" && magic!="pad") ||
           action>=input_action_count || kind>4 || code>65535){error="INVALID INPUT BINDING";return false;}
        const unsigned device=magic=="pad";
        if(seen[device][action]){error="DUPLICATE INPUT BINDING";return false;}
        seen[device][action]=true;
        (device ? next.controller : next.keys)[action]={static_cast<BindingKind>(kind),static_cast<std::uint16_t>(code)};
    }
    if(!(s>>magic) || magic!="END" || (s>>tag) || !valid_input_profile(next)){error="INVALID INPUT PROFILE";return false;}
    output=next;error.clear();return true;
}
} // namespace golgo13::native
