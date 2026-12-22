#pragma once
#include <cstdint>

namespace golgo::host {
enum class FeedbackEvent { Projectile, Damage, Grenade, TrapFall };
struct FeedbackPulse { std::uint16_t low=0, high=0; unsigned milliseconds=0; };
inline FeedbackPulse feedback_pulse(FeedbackEvent event) {
    switch (event) {
    case FeedbackEvent::Projectile: return {8192,12288,55};
    case FeedbackEvent::Damage: return {32768,32768,180};
    case FeedbackEvent::Grenade: return {32768,32768,220};
    case FeedbackEvent::TrapFall: return {57344,49152,450};
    }
    return {};
}
// A held optional button pulses NES A at roughly ten shots per second. The
// game still decides whether a shot can fire. Count game ticks, not displays.
class AutofireButton {
public:
    std::uint8_t apply(std::uint8_t buttons,bool held,bool blocked) {
        if (!held || blocked) { tick_=0; return buttons; }
        const bool on=tick_<3; tick_=(tick_+1)%6;
        return static_cast<std::uint8_t>(buttons | (on ? 0x80 : 0));
    }
private:
    unsigned tick_=0;
};
// Adapter hooks observe accepted ROM actions; platform output drains pulses
// after emulation. No controller API belongs in the game model.
void feedback_event(FeedbackEvent event);
void set_vibration(bool enabled);
bool vibration_enabled();
FeedbackPulse take_feedback();
void clear_feedback();
std::uint64_t feedback_count(FeedbackEvent event);
}
