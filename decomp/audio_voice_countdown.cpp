#include "audio_sequence.hpp"
#include "audio_preview_bus.hpp"

namespace golgo13::decomp {
namespace {
std::uint16_t word(BootBus& bus, std::uint16_t address) {
    const auto low=bus.read(address);
    return static_cast<std::uint16_t>(low | (bus.read(static_cast<std::uint16_t>(address+1))<<8));
}
}

BoundVoiceTickResult AudioSequenceManager::try_advance_bound_voice_countdown(BootBus& bus) {
    return advance_bound_countdown(bus,false);
}

BoundVoiceTickResult AudioSequenceManager::advance_bound_countdown(BootBus& bus, bool preserve_selector) {
    const auto selector=bus.read(0xF4);
    const auto base=word(bus,0xF0);
    // Canonical timer-only ticks cannot alias the pointer, selector or
    // channel shadow. Their two record stores are known ordinary RAM;
    // avoid copying a transaction image for this proven bounded path.
    if (base>=0x700 && base<=0x7A8 && (base-0x700)%24==0 &&
        bus.read(base+14)!=0 && bus.read(base+1)!=1)
        return execute_bound_countdown(bus);
    detail::AudioPreviewBus memory(bus);
    auto preview=*this;
    const auto result=preview.execute_bound_countdown(memory);
    if (!memory.valid()) return BoundVoiceTickResult::Unsupported;
    if (result!=BoundVoiceTickResult::CountdownAdvanced) return result;
    // Compatibility callers can require a stable selector. The complete
    // live driver follows selector changes instead of using this guard.
    if (preserve_selector &&
        (memory.read(0xF4)!=selector || !detail::CpuDataSource(word(memory,0xF0)).read(memory,0)))
        return BoundVoiceTickResult::Unsupported;
    return execute_bound_countdown(bus);
}

BoundVoiceTickResult AudioSequenceManager::execute_bound_countdown(BootBus& bus) {
    struct Reconcile {
        AudioSequenceManager& owner; BootBus& bus;
        ~Reconcile() { owner.import_legacy_state(bus); }
    } reconcile{*this,bus};
    state_.channel_shadow_offset=static_cast<std::uint8_t>((bus.read(0xF4)&3)<<2);
    bus.write(0x06CF,state_.channel_shadow_offset);
    if (!advance_bound_envelope(bus)) return BoundVoiceTickResult::Unsupported;
    AudioVoiceBinding binding(bus);
    // $A0D7 reads after the envelope and any of its indirect stores.
    const auto duration=binding.read(VoiceRecordField::Duration);
    if (!duration) return BoundVoiceTickResult::Unsupported;
    if (*duration==1) return BoundVoiceTickResult::StreamBoundary;
    if (!store_audio_ram_byte(bus,binding.destination(VoiceRecordField::Duration),
            static_cast<std::uint8_t>(*duration-1))) return BoundVoiceTickResult::Unsupported;
    return BoundVoiceTickResult::CountdownAdvanced;
}

bool AudioSequenceManager::advance_bound_envelope(BootBus& bus) {
    AudioVoiceBinding binding(bus);
    const auto store = [&](VoiceRecordField field, std::uint8_t value) {
        return store_audio_ram_byte(bus,binding.destination(field),value);
    };
    const auto countdown=binding.read(VoiceRecordField::EnvelopeCountdown);
    if (!countdown) return false;
    if (*countdown!=0)
        return store(VoiceRecordField::EnvelopeCountdown,static_cast<std::uint8_t>(*countdown-1));

    return reload_bound_envelope(bus);
}

bool AudioSequenceManager::reload_bound_envelope(BootBus& bus) {
    AudioVoiceBinding binding(bus);
    const auto store = [&](VoiceRecordField field, std::uint8_t value) {
        return store_audio_ram_byte(bus,binding.destination(field),value);
    };

    const auto low=binding.read(VoiceRecordField::EnvelopeLow);
    if (!low) return false;
    if (!store_audio_ram_byte(bus,4,*low)) return false;
    const auto high=binding.read(VoiceRecordField::EnvelopeHigh);
    if (!high) return false;
    if (!store_audio_ram_byte(bus,5,*high)) return false;
    const auto offset=binding.read(VoiceRecordField::EnvelopeOffset);
    if (!offset) return false;
    const auto control=detail::CpuDataSource(word(bus,4)).read(bus,*offset);
    if (!control) return false;
    const auto delay=detail::CpuDataSource(word(bus,4)).read(bus,static_cast<std::uint8_t>(*offset+1));
    if (!delay) return false;
    const auto live_offset=binding.read(VoiceRecordField::EnvelopeOffset);
    if (!live_offset || !store(VoiceRecordField::EnvelopeOffset,static_cast<std::uint8_t>(*live_offset+2))) return false;
    if (!store(VoiceRecordField::EnvelopeCountdown,*delay)) return false;
    const auto channel=binding.read(VoiceRecordField::ChannelControl);
    if (!channel) return false;
    if (!store_audio_ram_byte(bus,4,static_cast<std::uint8_t>(*channel&0xC0))) return false;
    const auto merged=static_cast<std::uint8_t>(*control | (*channel&0xC0));
    if (!store_audio_ram_byte(bus,4,merged)) return false;
    auto output=merged;
    if ((merged&0x10)!=0) {
        const auto attenuation=binding.read(VoiceRecordField::Attenuation);
        if (!attenuation) return false;
        const unsigned level=merged&0x0F;
        const auto volume=static_cast<std::uint8_t>(level>=*attenuation ? (level-*attenuation)&15 : 0);
        output=static_cast<std::uint8_t>((merged&0xD0) | volume);
        if (!store_audio_ram_byte(bus,4,static_cast<std::uint8_t>(merged&0xD0))) return false;
        bus.read(0x04A5); // Overlapping BIT skips the alternate LDA $04.
    }
    if (!store(VoiceRecordField::ChannelControl,output)) return false;

    // $A402 consumes the live selector, not the entry's logical voice.
    const auto selector=bus.read(0xF4);
    if (selector<4) {
        const auto index=static_cast<std::uint8_t>((selector|4)<<1);
        bus.write(0x0A,bus.read(static_cast<std::uint16_t>(0xA444+index)));
        bus.write(0x0B,bus.read(static_cast<std::uint16_t>(0xA445+index)));
        const auto active=detail::CpuDataSource(word(bus,0x0A)).read(bus,0);
        if (!active) return false;
        if ((*active&1)!=0) return true;
    }
    const auto live_control=binding.read(VoiceRecordField::ChannelControl);
    if (!live_control) return false;
    // X can be changed by a record alias at $06CF. Preserve the full byte
    // offset and retain writes beyond the ordinary sixteen APU shadows.
    return store_audio_ram_byte(bus,static_cast<std::uint16_t>(0x06D0+bus.read(0x06CF)),*live_control);
}

} // namespace golgo13::decomp
