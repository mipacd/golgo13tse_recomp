#include "audio_sequence.hpp"
#include "audio_preview_bus.hpp"
#include "cpu_data_source.hpp"

namespace golgo13::decomp {
namespace {
constexpr std::uint16_t queue_count_address=0x06E0;
constexpr std::uint16_t queue_first_address=0x06E1;
constexpr std::uint16_t voice_table=0xA444;
constexpr std::uint16_t stack_table=0xA454;
constexpr std::uint16_t descriptor_table=0xA5A6;
std::uint16_t word(BootBus& bus, std::uint16_t address) {
    const auto low=bus.read(address);
    return static_cast<std::uint16_t>(low | (bus.read(static_cast<std::uint16_t>(address+1))<<8));
}
}

bool AudioSequenceManager::try_dispatch_command(BootBus& bus) {
    return preview_and_execute_commands(bus,false);
}

bool AudioSequenceManager::drain_commands(BootBus& bus) {
    if (bus.read(queue_count_address)==0) {
        state_.queue_count=0;
        return true;
    }
    return preview_and_execute_commands(bus,true);
}

bool AudioSequenceManager::preview_and_execute_commands(BootBus& bus, bool drain) {
    detail::AudioPreviewBus fast_bus(bus);
    auto fast=*this;
    CommandExecution fast_cursor;
    fast_cursor.drain=drain;
    detail::AudioPreviewBus slow_bus(fast_bus);
    auto slow=fast;
    auto slow_cursor=fast_cursor;
    for (;;) {
        auto step=fast.advance_command_execution(fast_bus,fast_cursor);
        if (!fast_bus.valid() || step==CommandStep::Unsupported) return false;
        if (step==CommandStep::Complete) break;
        step=fast.advance_command_execution(fast_bus,fast_cursor);
        if (!fast_bus.valid() || step==CommandStep::Unsupported) return false;
        if (step==CommandStep::Complete) break;
        step=slow.advance_command_execution(slow_bus,slow_cursor);
        if (!slow_bus.valid() || step!=CommandStep::Continue) return false;
        if (fast_cursor==slow_cursor && fast_bus.same_ram(slow_bus) && fast.state_==slow.state_)
            return false;
    }
    CommandExecution cursor;
    cursor.drain=drain;
    for (;;) {
        const auto step=advance_command_execution(bus,cursor);
        if (step!=CommandStep::Continue) return step==CommandStep::Complete;
    }
}

AudioSequenceManager::CommandStep AudioSequenceManager::advance_command_execution(
    BootBus& bus, CommandExecution& execution) {
    struct Reconcile {
        AudioSequenceManager& owner; BootBus& bus;
        ~Reconcile() { owner.import_legacy_state(bus); }
    } reconcile{*this,bus};
    using Stage=CommandExecution::Stage;
    if (!execution.started) {
        execution.started=true;
        if (execution.drain) {
            if (bus.read(queue_count_address)==0) return CommandStep::Complete;
            bus.write(0,0);
        }
    }
    const auto store_voice = [&](std::uint8_t offset, std::uint8_t value) {
        // Each STA ($F0),Y resolves the live pointer again, including when
        // the preceding store changed $F0/$F1 through a RAM alias.
        return store_audio_ram_byte(bus,static_cast<std::uint16_t>(word(bus,0xF0)+offset),value);
    };
    if (execution.stage==Stage::Next) {
        if (!execution.drain) return CommandStep::Complete;
        bus.write(0,static_cast<std::uint8_t>(bus.read(0)+1));
        const auto remaining=static_cast<std::uint8_t>(bus.read(queue_count_address)-1);
        bus.write(queue_count_address,remaining);
        if (remaining==0) return CommandStep::Complete;
        execution.stage=Stage::Begin;
        return CommandStep::Continue;
    }
    if (execution.stage==Stage::Begin) {
        const auto queue_address=static_cast<std::uint16_t>(queue_first_address+bus.read(0));
        const auto command=bus.read(queue_address);
        execution.event={command,0};
        if (command==0) {
            for (unsigned voice=0;voice<8;++voice) {
                const auto index=static_cast<std::uint16_t>(2*voice);
                bus.write(0xF0,bus.read(voice_table+index));
                bus.write(0xF1,bus.read(voice_table+index+1));
                if (!store_voice(0,0)) return CommandStep::Unsupported;
            }
            execution.event.voices=0xFF;
            bus.audio_command(execution.event);
            execution.stage=Stage::Next;
            return CommandStep::Continue;
        }
        const auto id=static_cast<std::uint8_t>(command-1);
        bus.write(queue_address,id);
        const auto index=static_cast<std::uint8_t>(id<<1);
        bus.write(0xF2,bus.read(static_cast<std::uint16_t>(descriptor_table+index)));
        bus.write(0xF3,bus.read(static_cast<std::uint16_t>(descriptor_table+index+1)));
        bus.write(1,0);
        execution.stage=Stage::Record;
        return CommandStep::Continue;
    }

    const auto voice=detail::CpuDataSource(word(bus,0xF2)).read(bus,bus.read(1));
    if (!voice) return CommandStep::Unsupported;
    if (*voice==0xFF) {
        bus.audio_command(execution.event);
        execution.stage=Stage::Next;
        return CommandStep::Continue;
    }
    // Values above seven index unrelated words beyond the voice table.
    // Their register/record context is not a canonical audio voice.
    if (*voice>=8) return CommandStep::Unsupported;
    execution.event.voices|=static_cast<std::uint8_t>(1u<<*voice);
    const auto index=static_cast<std::uint16_t>(2*(*voice));
    bus.write(0xF0,bus.read(voice_table+index));
    bus.write(0xF1,bus.read(voice_table+index+1));
    for (int offset=23;offset>=0;--offset)
        if (!store_voice(static_cast<std::uint8_t>(offset),0)) return CommandStep::Unsupported;
    if (!store_voice(0,1)) return CommandStep::Unsupported;
    if (!store_voice(11,bus.read(stack_table+index))) return CommandStep::Unsupported;
    if (!store_voice(12,bus.read(stack_table+index+1))) return CommandStep::Unsupported;
    bus.write(1,static_cast<std::uint8_t>(bus.read(1)+1));
    const auto low_index=bus.read(1);
    const auto low=detail::CpuDataSource(word(bus,0xF2)).read(bus,low_index);
    if (!low) return CommandStep::Unsupported;
    const auto high_index=static_cast<std::uint8_t>(low_index+1);
    const auto high=detail::CpuDataSource(word(bus,0xF2)).read(bus,high_index);
    if (!high) return CommandStep::Unsupported;
    bus.write(1,high_index);
    if (!store_voice(4,*high) || !store_voice(3,*low) || !store_voice(1,1)) return CommandStep::Unsupported;
    const auto next=static_cast<std::uint8_t>(bus.read(1)+1);
    bus.write(1,next);
    if (next==0) {
        bus.audio_command(execution.event);
        execution.stage=Stage::Next;
    }
    return CommandStep::Continue;
}

} // namespace golgo13::decomp
