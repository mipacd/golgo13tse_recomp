#pragma once
#include "gameplay_events.hpp"
#include "input_feedback.hpp"
#include <algorithm>
#include <optional>
namespace golgo13::native {
// Host presentation state only. Poll with a monotonic millisecond clock, not
// display counts. Weaker shots must not truncate a stronger active effect.
class FeedbackOutput {
public:
    void enabled(bool value) noexcept {if(value!=enabled_)pending_={};enabled_=value;}
    bool enabled() const noexcept {return enabled_;}
    void submit(const decomp::GameplayEvents& events) noexcept {
        if(!enabled_)return;
        for(unsigned i=0;i<events.counts.size();++i)if(events.counts[i]) {
            const auto pulse=golgo::host::feedback_pulse(static_cast<golgo::host::FeedbackEvent>(i));
            pending_.low=std::max(pending_.low,pulse.low);pending_.high=std::max(pending_.high,pulse.high);
            pending_.milliseconds=std::max(pending_.milliseconds,pulse.milliseconds);
        }
    }
    bool cancel() noexcept {const bool was_active=active_.milliseconds!=0;pending_={};active_={};deadline_=0;return was_active;}
    std::optional<golgo::host::FeedbackPulse> poll(std::uint64_t now,bool available,bool blocked) noexcept {
        if(!available || blocked || !enabled_) {
            const bool stop=cancel();if(stop && available)return golgo::host::FeedbackPulse{};return std::nullopt;
        }
        const bool expired=active_.milliseconds && now>=deadline_;
        if(expired)active_={};
        if(pending_.milliseconds) {
            const auto old=active_;const auto old_deadline=deadline_;
            if(!active_.milliseconds)deadline_=now;
            active_.low=std::max(active_.low,pending_.low);active_.high=std::max(active_.high,pending_.high);
            deadline_=std::max(deadline_,now+pending_.milliseconds);pending_={};
            active_.milliseconds=static_cast<unsigned>(deadline_-now);
            if(active_.low!=old.low || active_.high!=old.high || deadline_!=old_deadline || expired)return active_;
        }
        if(expired)return golgo::host::FeedbackPulse{};
        return std::nullopt;
    }
private:
    bool enabled_=false;
    golgo::host::FeedbackPulse pending_{},active_{};
    std::uint64_t deadline_=0;
};
} // namespace golgo13::native
