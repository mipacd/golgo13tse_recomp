#include "audio_sequence.hpp"

#include "audio.hpp"
#include "cpu_data_source.hpp"

#include <cassert>
#include <tuple>

namespace golgo13::decomp {
namespace {
namespace ram {
constexpr std::uint16_t queue_cursor = 0x0000;
constexpr std::uint16_t descriptor_cursor = 0x0001;
constexpr std::uint16_t voice_pointer = 0x00F0;
constexpr std::uint16_t descriptor_pointer = 0x00F2;
constexpr std::uint16_t current_voice = 0x00F4;
constexpr std::uint16_t enabled_channels = 0x00F5;
constexpr std::uint16_t temporary_f6 = 0x00F6;
constexpr std::uint16_t temporary_f7 = 0x00F7;
constexpr std::uint16_t saved_cpu_x = 0x0118;
constexpr std::uint16_t return_prg_bank = 0x0105;
constexpr std::uint16_t channel_shadow_offset = 0x06CF;
constexpr std::uint16_t apu_shadows = 0x06D0;
constexpr std::uint16_t queue_count = 0x06E0;
constexpr std::uint16_t queue_first = 0x06E1;
constexpr std::uint16_t voice_first = 0x0700;
constexpr std::uint16_t call_stack_first = 0x07C0;
}

std::uint16_t read_word(BootBus& bus, std::uint16_t address) {
    return static_cast<std::uint16_t>(bus.read(address) | (bus.read(address + 1) << 8));
}

void write_word(BootBus& bus, std::uint16_t address, std::uint16_t value) {
    bus.write(address, static_cast<std::uint8_t>(value));
    bus.write(address + 1, static_cast<std::uint8_t>(value >> 8));
}

std::uint16_t voice_address(std::uint8_t voice) {
    return static_cast<std::uint16_t>(ram::voice_first + 24 * voice);
}
}

bool VoiceState::operator==(const VoiceState& other) const noexcept {
    return std::tie(active, duration, duration_reload, stream_pointer, envelope_pointer,
        envelope_offset, undecoded_08, repeat_address, call_stack_pointer, attenuation,
        envelope_countdown, channel_control, sweep, timer_low, timer_high, repeat_count,
        note_pitch_delta, note_pitch_progress, undecoded_16_17) ==
        std::tie(other.active, other.duration, other.duration_reload, other.stream_pointer,
        other.envelope_pointer, other.envelope_offset, other.undecoded_08, other.repeat_address,
        other.call_stack_pointer, other.attenuation, other.envelope_countdown, other.channel_control,
        other.sweep, other.timer_low, other.timer_high, other.repeat_count, other.note_pitch_delta,
        other.note_pitch_progress, other.undecoded_16_17);
}

bool AudioSnapshot::operator==(const AudioSnapshot& other) const noexcept {
    return std::tie(inline_dispatch, return_prg_bank, queue_count, queue_slots, saved_cpu_x,
        queue_cursor, descriptor_cursor, voice_pointer_scratch, descriptor_pointer_scratch,
        priority_voice_pointer, current_voice, enabled_channels, temporary_f6, temporary_f7,
        channel_shadow_offset, apu_shadows, voices, call_stack, stack_spill, pulse_restart_history) ==
        std::tie(other.inline_dispatch, other.return_prg_bank, other.queue_count, other.queue_slots,
        other.saved_cpu_x, other.queue_cursor, other.descriptor_cursor, other.voice_pointer_scratch,
        other.descriptor_pointer_scratch, other.priority_voice_pointer, other.current_voice,
        other.enabled_channels, other.temporary_f6, other.temporary_f7, other.channel_shadow_offset,
        other.apu_shadows, other.voices, other.call_stack, other.stack_spill, other.pulse_restart_history);
}

void AudioSequenceManager::import_voice(BootBus& bus, std::uint8_t voice) {
    const std::uint16_t base = voice_address(voice);
    VoiceState& v = state_.voices[voice];
    v.active = bus.read(base);
    v.duration = bus.read(base + 1);
    v.duration_reload = bus.read(base + 2);
    v.stream_pointer = read_word(bus, base + 3);
    v.envelope_pointer = read_word(bus, base + 5);
    v.envelope_offset = bus.read(base + 7);
    v.undecoded_08 = bus.read(base + 8);
    v.repeat_address = read_word(bus, base + 9);
    v.call_stack_pointer = read_word(bus, base + 11);
    v.attenuation = bus.read(base + 13);
    v.envelope_countdown = bus.read(base + 14);
    v.channel_control = bus.read(base + 15);
    v.sweep = bus.read(base + 16);
    v.timer_low = bus.read(base + 17);
    v.timer_high = bus.read(base + 18);
    v.repeat_count = bus.read(base + 19);
    v.note_pitch_delta = bus.read(base + 20);
    v.note_pitch_progress = bus.read(base + 21);
    for (unsigned i = 0; i < 2; ++i)
        v.undecoded_16_17[i] = bus.read(static_cast<std::uint16_t>(base + 22 + i));
}

void AudioSequenceManager::export_voice(BootBus& bus, std::uint8_t voice) const {
    const std::uint16_t base = voice_address(voice);
    const VoiceState& v = state_.voices[voice];
    bus.write(base, v.active);
    bus.write(base + 1, v.duration);
    bus.write(base + 2, v.duration_reload);
    write_word(bus, base + 3, v.stream_pointer);
    write_word(bus, base + 5, v.envelope_pointer);
    bus.write(base + 7, v.envelope_offset);
    bus.write(base + 8, v.undecoded_08);
    write_word(bus, base + 9, v.repeat_address);
    write_word(bus, base + 11, v.call_stack_pointer);
    bus.write(base + 13, v.attenuation);
    bus.write(base + 14, v.envelope_countdown);
    bus.write(base + 15, v.channel_control);
    bus.write(base + 16, v.sweep);
    bus.write(base + 17, v.timer_low);
    bus.write(base + 18, v.timer_high);
    bus.write(base + 19, v.repeat_count);
    bus.write(base + 20, v.note_pitch_delta);
    bus.write(base + 21, v.note_pitch_progress);
    for (unsigned i = 0; i < 2; ++i)
        bus.write(static_cast<std::uint16_t>(base + 22 + i), v.undecoded_16_17[i]);
}

void AudioSequenceManager::import_legacy_state(BootBus& bus) {
    state_.stack_spill.synchronize(bus);
    state_.inline_dispatch = {read_word(bus,0x004C), read_word(bus,0x004E)};
    state_.return_prg_bank = bus.read(ram::return_prg_bank);
    state_.queue_count = bus.read(ram::queue_count);
    for (unsigned i = 0; i < state_.queue_slots.size(); ++i)
        state_.queue_slots[i] = bus.read(static_cast<std::uint16_t>(ram::queue_first + i));
    state_.saved_cpu_x = bus.read(ram::saved_cpu_x);
    state_.queue_cursor = bus.read(ram::queue_cursor);
    state_.descriptor_cursor = bus.read(ram::descriptor_cursor);
    state_.voice_pointer_scratch = read_word(bus, ram::voice_pointer);
    state_.descriptor_pointer_scratch = read_word(bus, ram::descriptor_pointer);
    state_.priority_voice_pointer = read_word(bus, 0x000A);
    state_.current_voice = bus.read(ram::current_voice);
    state_.enabled_channels = bus.read(ram::enabled_channels);
    state_.temporary_f6 = bus.read(ram::temporary_f6);
    state_.temporary_f7 = bus.read(ram::temporary_f7);
    state_.channel_shadow_offset = bus.read(ram::channel_shadow_offset);
    for (unsigned i = 0; i < state_.apu_shadows.size(); ++i)
        state_.apu_shadows[i] = bus.read(static_cast<std::uint16_t>(ram::apu_shadows + i));
    for (std::uint8_t voice = 0; voice < 8; ++voice)
        import_voice(bus, voice);
    for (unsigned i = 0; i < state_.call_stack.size(); ++i)
        state_.call_stack[i] = bus.read(static_cast<std::uint16_t>(
            ram::call_stack_first + i));
}

void AudioSequenceManager::export_legacy_state(BootBus& bus) const {
    state_.stack_spill.export_legacy_state(bus);
    write_word(bus,0x004C,state_.inline_dispatch.return_address);
    write_word(bus,0x004E,state_.inline_dispatch.handler);
    bus.write(ram::return_prg_bank, state_.return_prg_bank);
    bus.write(ram::queue_count, state_.queue_count);
    for (unsigned i = 0; i < state_.queue_slots.size(); ++i)
        bus.write(static_cast<std::uint16_t>(ram::queue_first + i), state_.queue_slots[i]);
    bus.write(ram::saved_cpu_x, state_.saved_cpu_x);
    bus.write(ram::queue_cursor, state_.queue_cursor);
    bus.write(ram::descriptor_cursor, state_.descriptor_cursor);
    write_word(bus, ram::voice_pointer, state_.voice_pointer_scratch);
    write_word(bus, ram::descriptor_pointer, state_.descriptor_pointer_scratch);
    write_word(bus, 0x000A, state_.priority_voice_pointer);
    bus.write(ram::current_voice, state_.current_voice);
    bus.write(ram::enabled_channels, state_.enabled_channels);
    bus.write(ram::temporary_f6, state_.temporary_f6);
    bus.write(ram::temporary_f7, state_.temporary_f7);
    bus.write(ram::channel_shadow_offset, state_.channel_shadow_offset);
    for (unsigned i = 0; i < state_.apu_shadows.size(); ++i)
        bus.write(static_cast<std::uint16_t>(ram::apu_shadows + i), state_.apu_shadows[i]);
    for (std::uint8_t voice = 0; voice < 8; ++voice)
        export_voice(bus, voice);
    for (unsigned i = 0; i < state_.call_stack.size(); ++i)
        bus.write(static_cast<std::uint16_t>(ram::call_stack_first + i),
                  state_.call_stack[i]);
}

void AudioSequenceManager::queue_command(BootBus& bus, std::uint8_t command,
                                         std::uint8_t cpu_x) {
    state_.saved_cpu_x = cpu_x;
    state_.queue_count = static_cast<std::uint8_t>(state_.queue_count + 1);
    const auto index = state_.queue_count;
    bus.write(ram::saved_cpu_x, state_.saved_cpu_x);
    bus.write(ram::queue_count, state_.queue_count);
    const std::uint16_t address = static_cast<std::uint16_t>(
        ram::queue_count + state_.queue_count);
    bus.write(address, command);
    if (index == 0) {
        // $C235 indexes from $06E0. A wrapped index writes the command
        // over the count itself; it is not a queue slot at index -1.
        state_.queue_count = command;
    } else if (index <= state_.queue_slots.size()) {
        state_.queue_slots[index - 1] = command;
    } else if (address < ram::call_stack_first) {
        // The ROM does not cap its queue. Overflow can overwrite one of
        // the typed voice records at $0700-$07BF.
        import_voice(bus, static_cast<std::uint8_t>((address - ram::voice_first) / 24));
    } else {
        state_.call_stack[address - ram::call_stack_first] = command;
    }
}

bool AudioSequenceManager::advance_voice_countdown(BootBus& bus,
                                                    std::uint8_t voice) {
    assert(voice < 8);
    if (read_word(bus,0xF0)!=voice_address(voice) || bus.read(0xF4)!=voice) return false;
    return advance_bound_countdown(bus,true)==BoundVoiceTickResult::CountdownAdvanced;
}

bool AudioSequenceManager::advance_voice_stream_boundary(BootBus& bus, std::uint8_t voice) {
    assert(voice < 8);
    // Compatibility entry for a selected canonical voice. The parser itself
    // follows the live binding through every subsequent field operation.
    if (read_word(bus, 0xF0) != voice_address(voice) || bus.read(0xF4) != voice ||
            bus.read(static_cast<std::uint16_t>(voice_address(voice) + 1)) != 1)
        return false;
    return try_advance_bound_voice(bus, true);
}

AudioTickResult AudioSequenceManager::advance_tick(BootBus& bus,AudioSceneActivity activity) {
    return try_advance_tick(bus,activity) ? AudioTickResult::Complete : AudioTickResult::Unsupported;
}

AudioTickResult AudioSequenceManager::advance_mapped_tick(BootBus& bus,
    std::uint8_t active_prg_bank,AudioSceneActivity activity) {
    // $C0E6-$C0FD. The saved bank is RAM-visible because the native driver
    // reads $0105 on return, so retain it in the snapshot and bridge.
    state_.return_prg_bank = active_prg_bank;
    bus.write(ram::return_prg_bank, state_.return_prg_bank);
    bus.write(0x00FB, 5);
    write_mmc1_prg_bank(bus, 5);
    const auto result=advance_tick(bus,activity);
    state_.return_prg_bank = bus.read(ram::return_prg_bank);
    bus.write(0x00FB, state_.return_prg_bank);
    write_mmc1_prg_bank(bus, state_.return_prg_bank);
    state_.stack_spill.synchronize(bus);
    return result;
}

void AudioSequenceManager::flush_apu_registers(BootBus& bus,AudioSceneActivity activity) {
    state_.enabled_channels = bus.read(ram::enabled_channels);
    const std::uint8_t enabled = state_.enabled_channels;
    bus.write(0x4015, static_cast<std::uint8_t>((enabled | (enabled >> 4)) & 0x0F));
    for (std::uint16_t channel = 0; channel < 4; ++channel) {
        const std::uint16_t shadow = static_cast<std::uint16_t>(ram::apu_shadows + channel * 4);
        const std::uint16_t apu = static_cast<std::uint16_t>(0x4000 + channel * 4);
        std::uint8_t control = bus.read(shadow);
        if(maze_turn_audio_ && channel<2) {
            // Parsing can use relocated live bindings. Import the canonical
            // music/priority owners before deciding whether this is a restore.
            import_voice(bus,static_cast<std::uint8_t>(channel));
            import_voice(bus,static_cast<std::uint8_t>(channel+4));
            const auto& music=state_.voices[channel];
            PulseRestartObservation note{{control,bus.read(shadow+1),bus.read(shadow+2),bus.read(shadow+3)},
                music.stream_pointer,music.duration,(enabled&(1u<<channel))!=0};
            const bool restoration=activity==AudioSceneActivity::MazeViewRefresh &&
                (enabled&(0x10u<<channel)) && !state_.voices[channel+4].active;
            const auto filtered=filter_pulse_restart(state_.pulse_restart_history[channel],note,restoration);
            if(filtered!=control)++suppressed_restarts_;
            control=filtered;
        }
        const std::uint8_t written = static_cast<std::uint8_t>(control & ~0x20u);
        bus.write(apu, written);
        bus.write(shadow, written);
        state_.apu_shadows[channel * 4] = written;
        if ((control & 0x20) != 0) {
            for (std::uint16_t reg = 1; reg < 4; ++reg) {
                const std::uint8_t value = bus.read(static_cast<std::uint16_t>(shadow + reg));
                bus.write(static_cast<std::uint16_t>(apu + reg), value);
                state_.apu_shadows[channel * 4 + reg] = value;
            }
        }
    }
}

NoteTimer AudioSequenceManager::note_timer(BootBus& bus, std::uint8_t note) const {
    assert(note < 0x80);
    const std::uint16_t address = static_cast<std::uint16_t>(
        0xA424 + (note & 0x0F) * 2);
    std::uint16_t timer = read_word(bus, address);
    timer >>= note >> 4;
    return {static_cast<std::uint8_t>(timer),
            static_cast<std::uint8_t>((timer >> 8) | 0x08)};
}

StreamControl AudioSequenceManager::control_type(std::uint8_t command) const {
    assert(command >= 0x80);
    switch ((command & 0x70) >> 4) {
    case 0:
    case 1: return StreamControl::Duration;
    case 2:
    case 3: return StreamControl::Envelope;
    case 4: return StreamControl::DirectTimer;
    case 5: return StreamControl::Pitch;
    case 6: return StreamControl::Attenuation;
    default: return StreamControl::Flow;
    }
}

void AudioSequenceManager::load_duration(BootBus& bus, std::uint8_t voice,
                                         std::uint8_t command) {
    assert(voice < 8 && command >= 0x80 && command < 0xA0);
    const std::uint8_t duration = bus.read(static_cast<std::uint16_t>(
        0xA496 + (command & 0x1F)));
    VoiceState& v = state_.voices[voice];
    v.duration = duration;
    v.duration_reload = duration;
    const std::uint16_t base = voice_address(voice);
    bus.write(base + 1, duration);
    bus.write(base + 2, duration);
}

void AudioSequenceManager::load_next_envelope_entry(BootBus& bus,
                                                    std::uint8_t voice) {
    VoiceState& v = state_.voices[voice];
    write_word(bus, 0x0004, v.envelope_pointer); // $A367/$A36C.
    const std::uint8_t offset = v.envelope_offset;
    const std::uint8_t entry_control = bus.read(static_cast<std::uint16_t>(
        v.envelope_pointer + offset));
    v.envelope_countdown = bus.read(static_cast<std::uint16_t>(
        v.envelope_pointer + static_cast<std::uint8_t>(offset + 1)));
    v.envelope_offset = static_cast<std::uint8_t>(offset + 2);
    std::uint8_t control = static_cast<std::uint8_t>(
        entry_control | (v.channel_control & 0xC0));
    const std::uint16_t base = voice_address(voice);
    bus.write(base + 7, v.envelope_offset);
    bus.write(base + 14, v.envelope_countdown);
    bus.write(0x0004, v.channel_control & 0xC0);
    bus.write(0x0004, control);
    if ((control & 0x10) != 0) {
        const int level = static_cast<int>(control & 0x0F) - v.attenuation;
        control = static_cast<std::uint8_t>((control & 0xD0) |
            (level > 0 ? static_cast<std::uint8_t>(level & 0x0F) : 0));
        bus.write(0x0004, control & 0xD0);
        bus.read(0x04A5); // $A3B0's overlapping BIT skips LDA $04.
    }
    v.channel_control = control;
    bus.write(base + 15, v.channel_control);
    if (!higher_priority_voice_active(bus, voice)) {
        const std::uint16_t shadow = static_cast<std::uint16_t>(
            ram::apu_shadows + 4 * (voice & 3));
        state_.apu_shadows[4 * (voice & 3)] = control;
        bus.write(shadow, control);
    }
    state_.stack_spill.synchronize(bus);
}

bool AudioSequenceManager::higher_priority_voice_active(BootBus& bus, std::uint8_t voice) {
    if (voice >= 4) return false;
    state_.priority_voice_pointer = read_word(bus,
        static_cast<std::uint16_t>(0xA444 + (voice + 4) * 2));
    write_word(bus, 0x000A, state_.priority_voice_pointer);
    return (bus.read(state_.priority_voice_pointer) & 1) != 0;
}

void AudioSequenceManager::record_inline_dispatch(BootBus& bus,
    std::uint16_t return_address, std::uint8_t slot) {
    state_.inline_dispatch.return_address = return_address;
    write_word(bus, 0x004C, return_address);
    state_.inline_dispatch.handler = read_word(bus,
        static_cast<std::uint16_t>(return_address + 1 + 2 * slot));
    write_word(bus, 0x004E, state_.inline_dispatch.handler);
}

void AudioSequenceManager::load_envelope_pointer(BootBus& bus,
                                                 std::uint8_t voice,
                                                 std::uint8_t command) {
    assert(voice < 8 && command >= 0xA0 && command < 0xC0);
    VoiceState& v = state_.voices[voice];
    v.envelope_pointer = read_word(bus, static_cast<std::uint16_t>(
        0xA4B6 + 2 * (command & 0x1F)));
    v.envelope_offset = 0;
    const std::uint16_t base = voice_address(voice);
    write_word(bus, base + 5, v.envelope_pointer);
    bus.write(base + 7, 0);
    load_next_envelope_entry(bus, voice);
}

void AudioSequenceManager::advance_envelope(BootBus& bus, std::uint8_t voice) {
    assert(voice < 8);
    VoiceState& v = state_.voices[voice];
    if (v.envelope_countdown != 0) {
        --v.envelope_countdown;
        bus.write(voice_address(voice) + 14, v.envelope_countdown);
        return;
    }
    load_next_envelope_entry(bus, voice);
}

} // namespace golgo13::decomp
