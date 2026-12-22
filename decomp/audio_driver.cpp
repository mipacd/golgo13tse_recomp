#include "audio_sequence.hpp"
#include "audio_preview_bus.hpp"

#include <cassert>

namespace golgo13::decomp {

void AudioSequenceManager::begin_driver_scan(BootBus& bus) {
    // $A013-$A017. The scan selector and accumulated mask are independent
    // live bytes: a relocated voice or stream stack can change either.
    state_.enabled_channels=0;
    state_.current_voice=0;
    bus.write(0xF5,0);
    bus.write(0xF4,0);
}

AudioSequenceManager::StreamStep AudioSequenceManager::advance_driver_scan(
    BootBus& bus, DriverExecution& execution) {
    switch (execution.stage) {
    case DriverExecution::Stage::Select: {
        // $A019-$A02C: ASL/TAX wraps the table offset in eight bits. The
        // selector itself is not restricted to the eight canonical records.
        state_.current_voice=bus.read(0xF4);
        const auto offset=static_cast<std::uint8_t>(state_.current_voice<<1);
        const auto low=bus.read(static_cast<std::uint16_t>(0xA444+offset));
        bus.write(0xF0,low);
        const auto high=bus.read(static_cast<std::uint16_t>(0xA445+offset));
        bus.write(0xF1,high);
        state_.voice_pointer_scratch=static_cast<std::uint16_t>(low | (high<<8));
        const auto active=AudioVoiceBinding(bus).read(VoiceRecordField::Active);
        if (!active) return StreamStep::Unsupported;
        execution.stage=(*active&1) ? DriverExecution::Stage::Voice : DriverExecution::Stage::FinishVoice;
        return StreamStep::Continue;
    }
    case DriverExecution::Stage::Voice: {
        const auto result=execute_bound_countdown(bus);
        if (result==BoundVoiceTickResult::Unsupported) return StreamStep::Unsupported;
        if (result==BoundVoiceTickResult::StreamBoundary) {
            if (!begin_bound_stream(bus)) return StreamStep::Unsupported;
            execution.stage=DriverExecution::Stage::Stream;
        } else execution.stage=DriverExecution::Stage::FinishVoice;
        return StreamStep::Continue;
    }
    case DriverExecution::Stage::Stream: {
        const auto result=advance_bound_stream_command(bus);
        if (result==StreamStep::Unsupported) return result;
        if (result==StreamStep::Complete) execution.stage=DriverExecution::Stage::FinishVoice;
        return StreamStep::Continue;
    }
    case DriverExecution::Stage::FinishVoice: {
        // $A031-$A03E resolves the pointer again after the voice call,
        // rotates the live mask, then increments the live selector. A
        // selector changed by the voice can skip, repeat or wrap the scan.
        const auto active=AudioVoiceBinding(bus).read(VoiceRecordField::Active);
        if (!active) return StreamStep::Unsupported;
        state_.enabled_channels=static_cast<std::uint8_t>((bus.read(0xF5)>>1) | ((*active&1)<<7));
        bus.write(0xF5,state_.enabled_channels);
        state_.current_voice=static_cast<std::uint8_t>(bus.read(0xF4)+1);
        bus.write(0xF4,state_.current_voice);
        if (state_.current_voice==8) return StreamStep::Complete;
        execution.stage=DriverExecution::Stage::Select;
        return StreamStep::Continue;
    }
    }
    return StreamStep::Unsupported;
}

bool AudioSequenceManager::try_advance_tick(BootBus& bus,AudioSceneActivity activity) {
    detail::AudioPreviewBus fast_bus(bus);
    auto fast=*this;
    if (!fast.drain_commands(fast_bus) || !fast_bus.valid()) return false;
    fast.begin_driver_scan(fast_bus);
    DriverExecution fast_execution;
    auto slow=fast;
    detail::AudioPreviewBus slow_bus(fast_bus);
    DriverExecution slow_execution;
    for (;;) {
        auto result=fast.advance_driver_scan(fast_bus,fast_execution);
        if (!fast_bus.valid() || result==StreamStep::Unsupported) return false;
        if (result==StreamStep::Complete) break;
        result=fast.advance_driver_scan(fast_bus,fast_execution);
        if (!fast_bus.valid() || result==StreamStep::Unsupported) return false;
        if (result==StreamStep::Complete) break;
        result=slow.advance_driver_scan(slow_bus,slow_execution);
        if (!slow_bus.valid() || result!=StreamStep::Continue) return false;
        // At these boundaries no incoming CPU flag or cached VoiceState
        // selects behavior. Equal execution position and all CPU RAM prove
        // an exact cycle, including cycles across voice/stream boundaries.
        if (fast_execution==slow_execution && fast_bus.same_ram(slow_bus)) return false;
    }

    if (!drain_commands(bus)) return false; // Already proved on isolated RAM.
    begin_driver_scan(bus);
    DriverExecution execution;
    auto result=StreamStep::Continue;
    while (result==StreamStep::Continue) result=advance_driver_scan(bus,execution);
    assert(result==StreamStep::Complete);
    if (result!=StreamStep::Complete) return false;
    flush_apu_registers(bus,activity);
    import_legacy_state(bus);
    bus.audio_tick(state_);
    return true;
}

} // namespace golgo13::decomp
