#include "audio_sequence.hpp"
#include "audio_preview_bus.hpp"
#include "cpu_data_source.hpp"

#include <cassert>

namespace golgo13::decomp {
namespace {
std::uint16_t word(BootBus& bus, std::uint16_t address) {
    const auto low = bus.read(address);
    return static_cast<std::uint16_t>(low | (bus.read(static_cast<std::uint16_t>(address+1)) << 8));
}

// These already have named AudioSnapshot owners. Spill storage must not
// introduce a second serialized value for the same byte.
bool named_audio_byte(std::uint16_t address) noexcept {
    return address <= 1 || (address >= 0x0A && address <= 0x0B) ||
        (address >= 0x4C && address <= 0x4F) || (address >= 0xF0 && address <= 0xF7) ||
        address == 0x105 || address == 0x118 || address >= 0x6CF;
}
}

void AudioStackSpillState::retain(std::uint16_t address, std::uint8_t value) noexcept {
    assert(address < values_.size());
    written_.insert(address); values_[address] = value; has_bytes_ = true;
}

void AudioStackSpillState::synchronize(BootBus& bus) {
    if (!has_bytes_) return;
    written_.for_each([&](unsigned address){values_[address]=bus.read(static_cast<std::uint16_t>(address));});
}

void AudioStackSpillState::export_legacy_state(BootBus& bus) const {
    for_each_byte([&](std::uint16_t address, std::uint8_t value) { bus.write(address,value); });
}

bool AudioStackSpillState::operator==(const AudioStackSpillState& other) const noexcept {
    if (has_bytes_ != other.has_bytes_ || written_ != other.written_) return false;
    if (!has_bytes_) return true;
    bool equal=true;
    written_.for_each([&](unsigned address){equal&=values_[address]==other.values_[address];});
    return equal;
}

bool AudioSequenceManager::store_audio_ram_byte(
    BootBus& bus, std::uint16_t address, std::uint8_t value) {
    // Mapper/WRAM writes and CPU stack-page accesses need additional
    // execution context. Canonical RAM and its mirrors are ordinary storage.
    if (address >= 0x2000) return false;
    const auto physical = static_cast<std::uint16_t>(address & 0x7FF);
    if (physical >= 0x100 && physical < 0x200) return false;
    bus.write(address,value);
    if (!named_audio_byte(physical)) state_.stack_spill.retain(physical,value);
    return true;
}

bool AudioSequenceManager::advance_substream_stack(
    BootBus& bus, std::uint8_t voice, SubstreamStackOperation operation) {
    if (voice >= state_.voices.size()) return false;
    detail::AudioPreviewBus memory(bus); auto preview = *this;
    if (!preview.advance_substream_stack_unchecked(memory,voice,operation) || !memory.valid()) return false;
    return advance_substream_stack_unchecked(bus,voice,operation);
}

bool AudioSequenceManager::advance_substream_stack_unchecked(
    BootBus& bus, std::uint8_t voice, SubstreamStackOperation operation) {
    import_legacy_state(bus);
    auto& selected = state_.voices[voice];
    const auto base = static_cast<std::uint16_t>(0x700 + 24*voice);
    const auto incoming_voice_pointer = state_.voice_pointer_scratch;
    const auto incoming_voice_selector = state_.current_voice;
    if (operation == SubstreamStackOperation::Call) {
        // $A2A8: store each operand before advancing the byte cursor. An
        // operand may read the voice field overwritten by the previous one.
        const auto stream = word(bus,2);
        const auto target_low = bus.read(static_cast<std::uint16_t>(stream + state_.descriptor_cursor));
        selected.stream_pointer = static_cast<std::uint16_t>((selected.stream_pointer & 0xFF00) | target_low);
        bus.write(base+3,target_low);
        ++state_.descriptor_cursor; bus.write(1,state_.descriptor_cursor);
        const auto target_high = bus.read(static_cast<std::uint16_t>(stream + state_.descriptor_cursor));
        selected.stream_pointer = static_cast<std::uint16_t>((selected.stream_pointer & 0xFF) | (target_high << 8));
        bus.write(base+4,target_high);
        ++state_.descriptor_cursor; bus.write(1,state_.descriptor_cursor);
        const auto return_address = static_cast<std::uint16_t>(stream + state_.descriptor_cursor);

        const auto stack = selected.call_stack_pointer;
        const auto low = static_cast<std::uint8_t>(stack);
        bus.write(8,low);
        const unsigned incremented = unsigned(low)+2;
        selected.call_stack_pointer = static_cast<std::uint16_t>((stack & 0xFF00) |
            static_cast<std::uint8_t>(incremented));
        bus.write(base+11,static_cast<std::uint8_t>(incremented));
        const auto high = static_cast<std::uint8_t>(stack >> 8);
        bus.write(9,high);
        selected.call_stack_pointer = static_cast<std::uint16_t>(stack+2);
        bus.write(base+12,static_cast<std::uint8_t>(high + (incremented >> 8)));
        if (!store_audio_ram_byte(bus,static_cast<std::uint16_t>(word(bus,8)+1),
                static_cast<std::uint8_t>(return_address >> 8))) return false;
        // STA ($08),Y resolves the pointer again after the high-byte store.
        if (!store_audio_ram_byte(bus,word(bus,8),static_cast<std::uint8_t>(return_address))) return false;

        // A stack that changes the live voice binding needs a different
        // record/caller context for subsequent commands. Keep that bridge.
        if (word(bus,0xF0) != incoming_voice_pointer || bus.read(0xF4) != incoming_voice_selector) return false;
        // Reconcile stack stores that overlapped any selected voice field.
        import_voice(bus,voice);
        state_.descriptor_cursor = 0; bus.write(1,0);
        bus.write(2,static_cast<std::uint8_t>(selected.stream_pointer));
        bus.write(3,static_cast<std::uint8_t>(selected.stream_pointer >> 8));
    } else {
        // $A2F4 publishes the decremented pointer before reading its bytes.
        // This matters when the popped word aliases that pointer or a voice.
        selected.call_stack_pointer = static_cast<std::uint16_t>(selected.call_stack_pointer-2);
        const auto stack = selected.call_stack_pointer;
        bus.write(base+11,static_cast<std::uint8_t>(stack));
        bus.write(8,static_cast<std::uint8_t>(stack));
        bus.write(base+12,static_cast<std::uint8_t>(stack >> 8));
        bus.write(9,static_cast<std::uint8_t>(stack >> 8));
        const auto low = detail::CpuDataSource(word(bus,8)).read(bus,0);
        if (!low) return false;
        const auto high = detail::CpuDataSource(word(bus,8)).read(bus,1);
        if (!high) return false;
        selected.stream_pointer = static_cast<std::uint16_t>((selected.stream_pointer & 0xFF) | (*high << 8));
        bus.write(base+4,*high); bus.write(3,*high);
        selected.stream_pointer = static_cast<std::uint16_t>((*high << 8) | *low);
        bus.write(base+3,*low); bus.write(2,*low);
        state_.descriptor_cursor = 0; bus.write(1,0);
    }
    import_legacy_state(bus);
    return true;
}

} // namespace golgo13::decomp
