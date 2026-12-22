#include "input_feedback.hpp"
#include "cyc_core.h"
#include "cyc_mod.h"
#include "cpu6502.h"
#include "mod_function_hooks.h"
#include <algorithm>
#include <array>
#include <cstdlib>

namespace golgo::host {
namespace {
bool enabled=false;
FeedbackPulse pending;
std::array<std::uint64_t,4> counts{};
const char* ids[]={"golgo.feedback.side-damage","golgo.feedback.pan-damage","golgo.feedback.maze-damage","golgo.feedback.ground-shot","golgo.feedback.flight-shot","golgo.feedback.water-shot","golgo.feedback.pan-shot","golgo.feedback.maze-shot","golgo.feedback.grenade","golgo.feedback.sniper-shot","golgo.feedback.trap-fall"};
bool maze() { const auto* r=cyc_cpu_ram(); return r[0xFB]==4 && r[0x14]==0x20; }
bool side() { const auto* r=cyc_cpu_ram(); return (r[0xFB]==0 || r[0xFB]==6) && r[0x14]>=3 && r[0x14]<=5; }
int observe(std::uint16_t address) {
    if (cyc_mod_isolated()) return 0;
    const auto* r=cyc_cpu_ram();
    switch (address) {
    case 0xF9C5: if (side() && cyc_mod_peek(static_cast<std::uint16_t>(0xFA1D+cpu.y))) feedback_event(FeedbackEvent::Damage); break;
    case 0x8419: if (r[0xFB]==2 && r[0x14]>=0x10 && r[0x14]<=0x13 && r[3]) feedback_event(FeedbackEvent::Damage); break;
    case 0xB43B: if (maze() && cpu.a) feedback_event(FeedbackEvent::Damage); break;
    // These debit/commit sites follow accepted firing, not held buttons.
    // Observe before cheat arithmetic can cancel the resource change.
    case 0xEF10: case 0xF4AF: case 0xF299: if (side()) feedback_event(FeedbackEvent::Projectile); break;
    case 0xB04A: if (r[0xFB]==1 && r[0x14]>=0x10 && r[0x14]<=0x13) feedback_event(FeedbackEvent::Projectile); break;
    case 0x8DC3: if (maze()) feedback_event(FeedbackEvent::Projectile); break;
    case 0x8DAF: if (maze()) feedback_event(FeedbackEvent::Grenade); break;
    case 0x84D4: if (r[0xFB]==5 && r[0x14]==4) feedback_event(FeedbackEvent::Projectile); break;
    // $A551 begins the normal visual-event controller's collapsing-floor
    // sequence. Its later $A698 accelerates the downward camera movement.
    case 0xA551: if (maze()) feedback_event(FeedbackEvent::TrapFall); break;
    }
    return 0; // Preserve every original instruction, register and bus write.
}
struct Registration {
    Registration() {
        const std::uint16_t addresses[]={0xF9C5,0x8419,0xB43B,0xEF10,0xF4AF,0xF299,0xB04A,0x8DC3,0x8DAF,0x84D4,0xA551};
        for (unsigned i=0;i<11;++i)
            if (!nes_mod_register_function_entry_plugin(ids[i],addresses[i],observe)) std::abort();
    }
} registration;
}
void feedback_event(FeedbackEvent event) {
    if (!enabled) return;
    ++counts[static_cast<unsigned>(event)];
    const auto pulse=feedback_pulse(event);
    pending.low=std::max(pending.low,pulse.low); pending.high=std::max(pending.high,pulse.high);
    pending.milliseconds=std::max(pending.milliseconds,pulse.milliseconds);
}
void set_vibration(bool value) {
    enabled=value; pending={};
    for (const auto* id:ids) nes_mod_set_function_hook_enabled(id,value);
}
bool vibration_enabled() { return enabled; }
FeedbackPulse take_feedback() { const auto result=pending; pending={}; return result; }
void clear_feedback() { pending={}; }
std::uint64_t feedback_count(FeedbackEvent event) { return counts[static_cast<unsigned>(event)]; }
}
