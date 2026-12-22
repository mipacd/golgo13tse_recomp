#pragma once

#include "boot.hpp"
#include "cpu_data_source.hpp"

namespace golgo13::decomp {

enum class VoiceRecordField : std::uint8_t {
    Active=0, Duration=1, DurationReload=2, StreamLow=3, StreamHigh=4,
    EnvelopeLow=5, EnvelopeHigh=6, EnvelopeOffset=7,
    RepeatLow=9, RepeatHigh=10, StackLow=11, StackHigh=12,
    Attenuation=13, EnvelopeCountdown=14, ChannelControl=15,
    Sweep=16, TimerLow=17, TimerHigh=18, RepeatCount=19,
    PitchDelta=20, PitchProgress=21
};

enum class BoundVoiceTickResult : std::uint8_t {
    CountdownAdvanced, StreamBoundary, Unsupported
};

// A live view of the record selected by $F0/$F1. An indirect store can
// change that pointer, so resolve it for every field operation. VoiceState
// continues to own canonical records; other written RAM uses audio spill.
class AudioVoiceBinding {
public:
    explicit AudioVoiceBinding(BootBus& bus) noexcept : bus_(bus) {}
    std::optional<std::uint8_t> read(VoiceRecordField field) const {
        return detail::CpuDataSource(pointer()).read(bus_,static_cast<std::uint8_t>(field));
    }
    std::uint16_t destination(VoiceRecordField field) const {
        return static_cast<std::uint16_t>(pointer()+static_cast<std::uint8_t>(field));
    }
private:
    std::uint16_t pointer() const {
        const auto low=bus_.read(0xF0);
        return static_cast<std::uint16_t>(low | (bus_.read(0xF1)<<8));
    }
    BootBus& bus_;
};

} // namespace golgo13::decomp
