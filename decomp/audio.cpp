#include "audio.hpp"
#include "audio_sequence.hpp"

namespace golgo13::decomp {

void queue_sound_command(BootBus& bus, std::uint8_t command, std::uint8_t cpu_x) {
    AudioSequenceManager audio;
    audio.import_legacy_state(bus);
    audio.queue_command(bus, command, cpu_x);
}

void flush_apu_channel_registers(BootBus& bus) {
    AudioSequenceManager audio;
    audio.import_legacy_state(bus);
    audio.flush_apu_registers(bus);
}

NoteTimer decode_note_timer(BootBus& bus, std::uint8_t note) {
    return AudioSequenceManager{}.note_timer(bus, note);
}

StreamControl classify_stream_control(std::uint8_t command) {
    return AudioSequenceManager{}.control_type(command);
}

void load_voice_duration(BootBus& bus, std::uint8_t voice, std::uint8_t command) {
    AudioSequenceManager audio;
    audio.import_legacy_state(bus);
    audio.load_duration(bus, voice, command);
}

void load_voice_envelope_pointer(BootBus& bus, std::uint8_t voice, std::uint8_t command) {
    AudioSequenceManager audio;
    audio.import_legacy_state(bus);
    audio.load_envelope_pointer(bus, voice, command);
}

void advance_voice_envelope(BootBus& bus, std::uint8_t voice) {
    AudioSequenceManager audio;
    audio.import_legacy_state(bus);
    audio.advance_envelope(bus, voice);
}

} // namespace golgo13::decomp
