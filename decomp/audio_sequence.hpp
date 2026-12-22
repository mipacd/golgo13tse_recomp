#pragma once
#include "audio_stack.hpp"
#include "audio_voice_binding.hpp"
#include "audio_playback.hpp"

#include "boot.hpp"

#include <array>
#include <cstdint>

namespace golgo13::decomp {

struct NoteTimer;
enum class StreamControl : std::uint8_t;

// Legacy source compatibility only; native ticks never invoke this interface.
struct AudioCall {
    virtual ~AudioCall() = default;
    virtual void call(BootBus& bus, std::uint16_t cpu_address) = 0;
};

enum class AudioTickResult : std::uint8_t { Complete, Unsupported };

struct VoiceState {
    // Driver record at $0700 + 24 * voice. Only bit zero selects execution;
    // inactive records retain bytes and must not be treated as live streams.
    std::uint8_t active = 0;
    std::uint8_t duration = 0;
    std::uint8_t duration_reload = 0;
    // ROM streams use physical PRG bank five, independently of scene $00FB.
    // The annotated captures corroborate this; see fceux_audio_state.md.
    std::uint16_t stream_pointer = 0;
    std::uint16_t envelope_pointer = 0;
    std::uint8_t envelope_offset = 0;
    std::uint8_t undecoded_08 = 0;
    std::uint16_t repeat_address = 0; // $09/$0A, loop restart after $F1.
    // $0B/$0C: conventional stack is $07C0-$07FF; ROM arithmetic can spill.
    std::uint16_t call_stack_pointer = 0;
    std::uint8_t attenuation = 0;
    std::uint8_t envelope_countdown = 0;
    std::uint8_t channel_control = 0;
    std::uint8_t sweep = 0;
    std::uint8_t timer_low = 0;
    std::uint8_t timer_high = 0;
    std::uint8_t repeat_count = 0;
    std::uint8_t note_pitch_delta = 0; // $14, signed table value from $D8-$DF.
    std::uint8_t note_pitch_progress = 0; // $15, wraps before repeated note step.
    std::array<std::uint8_t, 2> undecoded_16_17{};
    bool operator==(const VoiceState& other) const noexcept;
};

struct AudioSnapshot {
    struct InlineDispatch {
        std::uint16_t return_address = 0; // $004C/$004D, inline table base minus one.
        std::uint16_t handler = 0;        // $004E/$004F, shared $A464 target.
        bool operator==(const InlineDispatch& other) const noexcept {
            return return_address == other.return_address && handler == other.handler;
        }
    } inline_dispatch{};
    std::uint8_t return_prg_bank = 0; // $0105, saved by fixed-bank $C0E6
    std::uint8_t queue_count = 0;
    std::array<std::uint8_t, 31> queue_slots{}; // $06E1-$06FF
    std::uint8_t saved_cpu_x = 0;
    std::uint8_t queue_cursor = 0;
    std::uint8_t descriptor_cursor = 0;
    std::uint16_t voice_pointer_scratch = 0;
    std::uint16_t descriptor_pointer_scratch = 0;
    std::uint16_t priority_voice_pointer = 0; // $000A/$000B, $A402 lookup.
    std::uint8_t current_voice = 0; // $F4, live byte selector; can leave 0..7 during a tick.
    // $00F5 is an eight-bit scan mask. A normal scan maps bits to voices;
    // changed selectors can skip or repeat them. Flush folds its nibbles
    // into four APU channel bits; it is not a raw $4015 register snapshot.
    std::uint8_t enabled_channels = 0;
    std::uint8_t temporary_f6 = 0;
    std::uint8_t temporary_f7 = 0;
    std::uint8_t channel_shadow_offset = 0; // $06CF, ($F4 & 3) * 4
    // Driver shadows only; hardware timers, envelopes and sequencer phase
    // require separate state for a resumable emulator save.
    std::array<std::uint8_t, 16> apu_shadows{};
    std::array<VoiceState, 8> voices{};
    std::array<std::uint8_t, 64> call_stack{}; // $07C0-$07FF.
    AudioStackSpillState stack_spill;
    std::array<PulseRestartHistory,2> pulse_restart_history{};
    bool operator==(const AudioSnapshot& other) const noexcept;
};

class AudioSequenceManager {
public:
    const AudioSnapshot& state() const noexcept { return state_; }
    AudioSnapshot snapshot() const noexcept { return state_; }
    void restore(const AudioSnapshot& state) noexcept { state_ = state; suppressed_restarts_=0; }
    void configure_maze_turn_audio(bool enabled) noexcept {
        if(maze_turn_audio_!=enabled){state_.pulse_restart_history={};suppressed_restarts_=0;}
        maze_turn_audio_=enabled;
    }
    std::uint64_t suppressed_pulse_restarts() const noexcept {return suppressed_restarts_;}
    void import_legacy_state(BootBus& bus);
    void export_legacy_state(BootBus& bus) const;

    // Fixed $C22C and bank-five $A044/$A000 command dispatcher.
    void queue_command(BootBus& bus, std::uint8_t command, std::uint8_t cpu_x);
    // $A044 prefix and $A000 queue drain. Execute on isolated RAM first;
    // reject unsafe data/destinations, unknown voice indices and exact cycles
    // without production mutation. Finite descriptors have no record cap.
    bool try_dispatch_command(BootBus& bus);
    bool drain_commands(BootBus& bus);
    // Complete $A000 tick, including command drain, the live $F4/$F5 scan
    // and APU flush. Unsupported data or an exact scan/stream cycle returns
    // false before production RAM, queue or hardware writes.
    bool try_advance_tick(BootBus& bus,AudioSceneActivity activity=AudioSceneActivity::Ordinary);
    AudioTickResult advance_tick(BootBus& bus,AudioSceneActivity activity=AudioSceneActivity::Ordinary);
    // Source-compatible adapter; the address callback is never invoked.
    AudioTickResult advance_tick(BootBus& bus, AudioCall&) { return advance_tick(bus); }
    // $A0C9-$A0E0: advance an active voice that has another timed tick.
    // Returns false at a stream boundary, for the native parser or ROM bridge.
    bool advance_voice_countdown(BootBus& bus, std::uint8_t voice);
    // $A0C9-$A0E0 at the live $F0/$F1 binding, with channel selector $F4.
    // Commit only a complete countdown. Boundary/unsupported results leave
    // production state unchanged, including any speculative envelope work.
    BoundVoiceTickResult try_advance_bound_voice_countdown(BootBus& bus);
    // Complete $A0C9 with a live, potentially relocated voice binding.
    // Finite streams commit atomically; unknown targets, unsafe accesses
    // and exact control cycles leave the bus and snapshot unchanged.
    bool try_advance_bound_voice(BootBus& bus, bool preserve_selector = false);
    // $A0C9: native stream-boundary path for duration/envelope/pitch/
    // attenuation and pitch-step controls and $F0-$F7 flow (jump/repeat/call/return,
    // sweep override, and voice stop),
    // followed by a note
    // or $C0-$CF direct timer.
    // Executes first on isolated RAM, following mutable scratch/voice/stack
    // stream aliases and CPU RAM mirrors. Returns false before any production
    // mutation for I/O, unknown dispatch, invalid stack or a control cycle.
    // Finite streams have no command-count cutoff.
    // Entry requires $F0/$F1 and $F4 to select this canonical voice, as
    // installed by the original driver. Use try_advance_bound_voice for
    // a relocated record or a complete live-binding prefix.
    bool advance_voice_stream_boundary(BootBus& bus, std::uint8_t voice);
    // $A2A8/$A2F4 prefixes. The caller supplies the selected typed voice;
    // scratch contains the stream/operand cursor as at the ROM entry.
    // Atomic rejection for unsafe stack accesses or changed voice context.
    bool advance_substream_stack(BootBus& bus, std::uint8_t voice,
                                 SubstreamStackOperation operation);
    // Fixed-bank $C0E6: map bank five, tick, then restore the live return bank.
    // On Unsupported, driver RAM/APU are untouched; mapper/bookkeeping writes
    // still occur. Whole-frame entries provide enclosing atomic admission.
    AudioTickResult advance_mapped_tick(BootBus& bus, std::uint8_t active_prg_bank,
        AudioSceneActivity activity=AudioSceneActivity::Ordinary);
    AudioTickResult advance_mapped_tick(BootBus& bus, std::uint8_t bank, AudioCall&) {
        return advance_mapped_tick(bus,bank);
    }

    // Selected decoded bytecode and APU operations.
    void flush_apu_registers(BootBus& bus,AudioSceneActivity activity=AudioSceneActivity::Ordinary);
    NoteTimer note_timer(BootBus& bus, std::uint8_t note) const;
    StreamControl control_type(std::uint8_t command) const;
    void load_duration(BootBus& bus, std::uint8_t voice, std::uint8_t command);
    void load_envelope_pointer(BootBus& bus, std::uint8_t voice, std::uint8_t command);
    void advance_envelope(BootBus& bus, std::uint8_t voice);

private:
    enum class StreamStep : std::uint8_t { Continue, Complete, Unsupported };
    // A transient execution position, never serialized: the public tick
    // commits atomically. Decisions at each position use owned/live RAM.
    struct DriverExecution {
        enum class Stage : std::uint8_t { Select, Voice, Stream, FinishVoice };
        Stage stage = Stage::Select;
        bool operator==(const DriverExecution& other) const noexcept { return stage==other.stage; }
    };
    void begin_driver_scan(BootBus& bus);
    StreamStep advance_driver_scan(BootBus& bus, DriverExecution& execution);
    bool advance_substream_stack_unchecked(BootBus& bus, std::uint8_t voice,
                                           SubstreamStackOperation operation);
    bool store_audio_ram_byte(BootBus& bus, std::uint16_t address, std::uint8_t value);
    BoundVoiceTickResult advance_bound_countdown(BootBus& bus, bool preserve_selector);
    BoundVoiceTickResult execute_bound_countdown(BootBus& bus);
    bool advance_bound_envelope(BootBus& bus);
    bool reload_bound_envelope(BootBus& bus);
    bool begin_bound_stream(BootBus& bus);
    StreamStep advance_bound_stream_command(BootBus& bus);
    bool publish_bound_timer(BootBus& bus, bool check_priority);
    void import_voice(BootBus& bus, std::uint8_t voice);
    void export_voice(BootBus& bus, std::uint8_t voice) const;
    void load_next_envelope_entry(BootBus& bus, std::uint8_t voice);
    enum class CommandStep : std::uint8_t { Continue, Complete, Unsupported };
    struct CommandExecution {
        enum class Stage : std::uint8_t { Begin, Record, Next };
        Stage stage = Stage::Begin;
        bool drain = false;
        bool started = false;
        AudioCommandEvent event{};
        bool operator==(const CommandExecution& other) const noexcept {
            return stage==other.stage && drain==other.drain && started==other.started &&
                event.command==other.event.command && event.voices==other.event.voices;
        }
    };
    CommandStep advance_command_execution(BootBus& bus, CommandExecution& execution);
    bool preview_and_execute_commands(BootBus& bus, bool drain);
    bool higher_priority_voice_active(BootBus& bus, std::uint8_t voice);
    void record_inline_dispatch(BootBus& bus, std::uint16_t return_address,
                                std::uint8_t slot);
    AudioSnapshot state_{};
    bool maze_turn_audio_=false;
    std::uint64_t suppressed_restarts_=0;
};

} // namespace golgo13::decomp
