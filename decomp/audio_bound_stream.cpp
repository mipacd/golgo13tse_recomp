#include "audio_sequence.hpp"
#include "audio_preview_bus.hpp"
#include "audio_stream_dispatch.hpp"

namespace golgo13::decomp {
namespace {
using Field = VoiceRecordField;

// Data reads, rather than CPU instruction execution. In particular, a
// missing stack-page/peripheral value must not be sampled speculatively.
class BoundProgramReader {
public:
    explicit BoundProgramReader(BootBus& bus) : bus_(bus), binding_(bus) {}
    std::uint8_t byte(std::uint16_t address) {
        const auto value = detail::CpuDataSource(address).read(bus_, 0);
        valid = valid && value.has_value();
        return value.value_or(0);
    }
    std::uint16_t word(std::uint16_t address) {
        const auto low = byte(address);
        return static_cast<std::uint16_t>(low | (byte(static_cast<std::uint16_t>(address + 1)) << 8));
    }
    std::uint8_t field(Field field) {
        const auto value = binding_.read(field);
        valid = valid && value.has_value();
        return value.value_or(0);
    }
    std::uint8_t indirect(std::uint8_t pointer, std::uint8_t offset) {
        return byte(static_cast<std::uint16_t>(word(pointer) + offset));
    }
    bool valid = true;
private:
    BootBus& bus_;
    AudioVoiceBinding binding_;
};
}

bool AudioSequenceManager::try_advance_bound_voice(BootBus& bus, bool preserve_selector) {
    const auto selector = bus.read(0xF4);
    detail::AudioPreviewBus fast_bus(bus);
    auto fast = *this;
    const auto start = [&](AudioSequenceManager& owner, BootBus& memory) {
        const auto result = owner.execute_bound_countdown(memory);
        if (result == BoundVoiceTickResult::Unsupported) return StreamStep::Unsupported;
        if (result == BoundVoiceTickResult::CountdownAdvanced) return StreamStep::Complete;
        return owner.begin_bound_stream(memory) ? StreamStep::Continue : StreamStep::Unsupported;
    };
    auto result = start(fast, fast_bus);
    if (!fast_bus.valid() || result == StreamStep::Unsupported) return false;
    if (result != StreamStep::Complete) {
        auto slow = fast;
        detail::AudioPreviewBus slow_bus(fast_bus);
        for (;;) {
            result = fast.advance_bound_stream_command(fast_bus);
            if (!fast_bus.valid() || result == StreamStep::Unsupported) return false;
            if (result == StreamStep::Complete) break;
            result = fast.advance_bound_stream_command(fast_bus);
            if (!fast_bus.valid() || result == StreamStep::Unsupported) return false;
            if (result == StreamStep::Complete) break;
            result = slow.advance_bound_stream_command(slow_bus);
            if (!slow_bus.valid() || result != StreamStep::Continue) return false;
            // Every command starts at $A105 and reads its execution state
            // from RAM. No cached VoiceState field or incoming CPU flag
            // selects its behavior. Equal RAM proves the next iteration.
            if (fast_bus.same_ram(slow_bus)) return false;
        }
    }
    BoundProgramReader observed(fast_bus);
    if (preserve_selector) {
        observed.indirect(0xF0, 0);
        if (fast_bus.read(0xF4) != selector || !observed.valid) return false;
    }
    result = start(*this, bus);
    while (result == StreamStep::Continue) result = advance_bound_stream_command(bus);
    import_legacy_state(bus);
    return result == StreamStep::Complete;
}

bool AudioSequenceManager::begin_bound_stream(BootBus& bus) {
    // $A0E1: the first envelope tick has already executed. The direct
    // $A363 call reloads an entry even if its delay is still nonzero.
    BoundProgramReader read(bus);
    AudioVoiceBinding binding(bus);
    const auto store = [&](std::uint16_t address, std::uint8_t value) {
        if (!store_audio_ram_byte(bus, address, value)) read.valid = false;
    };
    const auto put = [&](Field field, std::uint8_t value) { store(binding.destination(field), value); };
    put(Field::Duration, read.field(Field::DurationReload));
    put(Field::EnvelopeOffset, 0);
    if (!reload_bound_envelope(bus)) return false;
    put(Field::Sweep, 8);
    store(2, read.field(Field::StreamLow));
    store(3, read.field(Field::StreamHigh));
    store(1, 0);
    import_legacy_state(bus);
    return read.valid;
}

bool AudioSequenceManager::publish_bound_timer(BootBus& bus, bool check_priority) {
    BoundProgramReader read(bus);
    const auto store = [&](std::uint16_t address, std::uint8_t value) {
        if (!store_audio_ram_byte(bus, address, value)) read.valid = false;
    };
    const auto selector = read.byte(0xF4);
    if (check_priority && selector < 4) {
        const auto slot = static_cast<std::uint8_t>((selector | 4) << 1);
        store(0x0A, read.byte(static_cast<std::uint16_t>(0xA444 + slot)));
        store(0x0B, read.byte(static_cast<std::uint16_t>(0xA445 + slot)));
        if ((read.indirect(0x0A, 0) & 1) != 0) return read.valid;
    }
    // $A184 latches X once. Each later record read still resolves $F0.
    const auto offset = read.byte(0x6CF);
    const auto shadow = static_cast<std::uint16_t>(0x6D0 + offset);
    store(shadow, static_cast<std::uint8_t>(read.byte(shadow) | 0x20));
    store(static_cast<std::uint16_t>(shadow + 1), read.field(Field::Sweep));
    store(static_cast<std::uint16_t>(shadow + 2), read.field(Field::TimerLow));
    store(static_cast<std::uint16_t>(shadow + 3), read.field(Field::TimerHigh));
    return read.valid;
}

AudioSequenceManager::StreamStep AudioSequenceManager::advance_bound_stream_command(BootBus& bus) {
    BoundProgramReader read(bus);
    AudioVoiceBinding binding(bus);
    const auto store = [&](std::uint16_t address, std::uint8_t value) {
        if (!store_audio_ram_byte(bus, address, value)) read.valid = false;
    };
    const auto put = [&](Field field, std::uint8_t value) { store(binding.destination(field), value); };
    const auto increment_cursor = [&] { store(1, static_cast<std::uint8_t>(read.byte(1) + 1)); };
    const auto continuation = [&] { return read.valid ? StreamStep::Continue : StreamStep::Unsupported; };
    const auto complete = [&] { return read.valid ? StreamStep::Complete : StreamStep::Unsupported; };
    const auto cursor = read.byte(1);
    increment_cursor(); // $A107 precedes the fetch, even if source aliases $01.
    const auto command = read.indirect(2, cursor);
    if (!read.valid) return StreamStep::Unsupported;

    const auto finish_note = [&]() {
        if (!publish_bound_timer(bus, true)) read.valid = false;
        // $A16E carries the addition across a potentially rebinding low store.
        const unsigned low = unsigned(read.byte(1)) + read.byte(2);
        put(Field::StreamLow, static_cast<std::uint8_t>(low));
        put(Field::StreamHigh, static_cast<std::uint8_t>(read.byte(3) + (low >> 8)));
        return complete();
    };

    if (command < 0x80) {
        auto note = command;
        const auto delta = read.field(Field::PitchDelta);
        if (delta != 0) {
            store(0xF6, delta);
            const auto progress = static_cast<std::uint8_t>(read.field(Field::PitchProgress) + 1);
            put(Field::PitchProgress, progress);
            store(0xF7, progress);
            do {
                note = static_cast<std::uint8_t>(note + read.byte(0xF6));
                if ((note & 15) >= 12) {
                    if ((read.byte(0xF6) & 0x80) != 0) {
                        note = static_cast<std::uint8_t>(note - 4);
                        read.byte(0x0469); // Overlapping BIT on the negative path.
                    } else note = static_cast<std::uint8_t>(note + 5);
                }
                store(0xF7, static_cast<std::uint8_t>(read.byte(0xF7) - 1));
            } while (read.byte(0xF7) != 0);
        }
        const auto index = static_cast<std::uint8_t>((note & 15) << 1);
        store(4, read.byte(static_cast<std::uint16_t>(0xA424 + index)));
        store(5, read.byte(static_cast<std::uint16_t>(0xA425 + index)));
        for (unsigned octave = 0; octave < (note >> 4); ++octave) {
            const auto high = read.byte(5);
            store(5, static_cast<std::uint8_t>(high >> 1));
            store(4, static_cast<std::uint8_t>((read.byte(4) >> 1) | ((high & 1) << 7)));
        }
        put(Field::TimerLow, read.byte(4));
        put(Field::TimerHigh, static_cast<std::uint8_t>(read.byte(5) | 8));
        return finish_note();
    }

    store(6, command);
    const auto slot = static_cast<std::uint8_t>((command & 0x70) >> 4);
    record_inline_dispatch(bus, 0xA1AD, slot);
    auto dispatch = AudioStreamDispatch::from_address(read.word(0x4E));
    if (!dispatch) return StreamStep::Unsupported;
    if (dispatch->handler == AudioStreamHandler::FlowDispatch) {
        record_inline_dispatch(bus, 0xA23D, static_cast<std::uint8_t>(read.byte(6) & 7));
        dispatch = AudioStreamDispatch::from_address(read.word(0x4E));
        if (!dispatch) return StreamStep::Unsupported;
        // Another $A237 executes the identical dispatch: the return-word
        // scratch is now stable, $06 and the ROM table have not changed,
        // and $A464 consumes its own JSR word on every iteration. This is
        // an exact nested dispatch cycle, not a recursion-depth bound.
        if (dispatch->handler == AudioStreamHandler::FlowDispatch) return StreamStep::Unsupported;
    }
    // Dispatch itself publishes scratch. Read $06 at the handler's entry.
    const auto operand = read.byte(6);
    switch (dispatch->handler) {
    case AudioStreamHandler::Duration: {
        const auto duration = read.byte(static_cast<std::uint16_t>(0xA496 + (operand & 31)));
        put(Field::Duration, duration);
        put(Field::DurationReload, duration);
        return continuation();
    }
    case AudioStreamHandler::Envelope: {
        const auto index = static_cast<std::uint8_t>((operand & 31) << 1);
        put(Field::EnvelopeLow, read.byte(static_cast<std::uint16_t>(0xA4B6 + index)));
        put(Field::EnvelopeHigh, read.byte(static_cast<std::uint16_t>(0xA4B7 + index)));
        put(Field::EnvelopeOffset, 0);
        if (!reload_bound_envelope(bus)) read.valid = false;
        return continuation();
    }
    case AudioStreamHandler::DirectTimer:
        put(Field::TimerLow, operand & 15);
        put(Field::TimerHigh, 8);
        return finish_note();
    case AudioStreamHandler::DutyOrPitch:
        if ((operand & 15) < 8) {
            put(Field::ChannelControl, read.field(Field::ChannelControl) & 0x3F);
            put(Field::ChannelControl, static_cast<std::uint8_t>(read.field(Field::ChannelControl) | ((operand & 3) << 6)));
        } else {
            const auto delta = read.byte(static_cast<std::uint16_t>(0xA420 + (operand & 3)));
            const bool unchanged = delta == read.field(Field::PitchDelta);
            put(Field::PitchDelta, delta);
            if (!unchanged) put(Field::PitchProgress, 0);
        }
        return continuation();
    case AudioStreamHandler::Attenuation:
        put(Field::Attenuation, operand & 15);
        return continuation();
    default: break;
    }

    switch (dispatch->handler) {
    case AudioStreamHandler::Jump: {
        const auto offset = read.byte(1);
        const auto low = read.indirect(2, offset);
        const auto high = read.indirect(2, static_cast<std::uint8_t>(offset + 1));
        store(1, 0);
        put(Field::StreamHigh, high); store(3, high);
        put(Field::StreamLow, low); store(2, low);
        return continuation();
    }
    case AudioStreamHandler::BeginRepeat: {
        put(Field::RepeatCount, read.indirect(2, read.byte(1)));
        increment_cursor();
        const unsigned low = unsigned(read.byte(1)) + read.byte(2);
        put(Field::RepeatLow, static_cast<std::uint8_t>(low));
        put(Field::RepeatHigh, static_cast<std::uint8_t>(read.byte(3) + (low >> 8)));
        return continuation();
    }
    case AudioStreamHandler::Repeat: {
        const auto remaining = static_cast<std::uint8_t>(read.field(Field::RepeatCount) - 1);
        if (remaining != 0) {
            put(Field::RepeatCount, remaining);
            const auto low = read.field(Field::RepeatLow);
            const auto high = read.field(Field::RepeatHigh);
            put(Field::StreamHigh, high); store(3, high);
            put(Field::StreamLow, low); store(2, low);
            store(1, 0);
        }
        return continuation();
    }
    case AudioStreamHandler::Call: {
        put(Field::StreamLow, read.indirect(2, read.byte(1))); increment_cursor();
        put(Field::StreamHigh, read.indirect(2, read.byte(1))); increment_cursor();
        const unsigned return_low = unsigned(read.byte(1)) + read.byte(2);
        const auto return_high = static_cast<std::uint8_t>(read.byte(3) + (return_low >> 8));
        const auto stack_low = read.field(Field::StackLow);
        store(8, stack_low);
        const unsigned incremented = unsigned(stack_low) + 2;
        put(Field::StackLow, static_cast<std::uint8_t>(incremented));
        const auto stack_high = read.field(Field::StackHigh);
        store(9, stack_high);
        put(Field::StackHigh, static_cast<std::uint8_t>(stack_high + (incremented >> 8)));
        store(static_cast<std::uint16_t>(read.word(8) + 1), return_high);
        store(read.word(8), static_cast<std::uint8_t>(return_low));
        store(1, 0);
        store(2, read.field(Field::StreamLow));
        store(3, read.field(Field::StreamHigh));
        return continuation();
    }
    case AudioStreamHandler::Return: {
        const auto stack_low = read.field(Field::StackLow);
        put(Field::StackLow, static_cast<std::uint8_t>(stack_low - 2));
        store(8, static_cast<std::uint8_t>(stack_low - 2));
        const auto high = static_cast<std::uint8_t>(read.field(Field::StackHigh) - (stack_low < 2));
        put(Field::StackHigh, high); store(9, high);
        const auto low = read.indirect(8, 0);
        const auto target_high = read.indirect(8, 1);
        put(Field::StreamHigh, target_high); store(3, target_high);
        put(Field::StreamLow, low); store(2, low);
        store(1, 0);
        return continuation();
    }
    case AudioStreamHandler::Sweep: {
        const auto sweep = read.indirect(2, read.byte(1));
        increment_cursor();
        put(Field::Sweep, sweep);
        return continuation();
    }
    case AudioStreamHandler::Stop:
        put(Field::Active, 0);
        // $A334 tests bit two of the live selector, rather than selector>=4.
        if ((read.byte(0xF4) & 4) != 0) {
            const auto index = static_cast<std::uint8_t>((read.byte(0xF4) & 3) << 1);
            store(0xF0, read.byte(static_cast<std::uint16_t>(0xA444 + index)));
            store(0xF1, read.byte(static_cast<std::uint16_t>(0xA445 + index)));
            if (!publish_bound_timer(bus, false)) read.valid = false;
            const auto offset = read.byte(0x6CF);
            // $A348's X remains latched across its stores. $06CF is below
            // every shadow destination and cannot be changed by this call.
            store(static_cast<std::uint16_t>(0x6D0 + offset), static_cast<std::uint8_t>(read.field(Field::ChannelControl) | 0x20));
        }
        return complete();
    default: return StreamStep::Unsupported;
    }
}

} // namespace golgo13::decomp
