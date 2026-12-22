#pragma once

#include "boot.hpp"
#include "scene_input.hpp"

#include <array>
#include <cstdint>

namespace golgo13::decomp {

class AudioSequenceManager;
struct AudioCall;

// Bank-one $85A0/$85AC saves and restores RAM shadows, not MMC1/PPU
// hardware state. Field order follows $F8-$FF and its copy at $0510-$0517.
// Entry $E622 has already selected PRG shadow one before this copy: the
// captured prg_bank is one, not the interrupted gameplay bank. Resume
// explicitly selects zero at $80BF. See fceux_pause_state.md.
struct PauseVideoState {
    std::uint8_t mapper_control = 0, chr_bank_zero = 0, chr_bank_one = 0, prg_bank = 0;
    std::uint8_t vertical_scroll = 0, horizontal_scroll = 0, ppu_mask = 0, ppu_control = 0;
    std::array<std::uint8_t,8> bytes() const noexcept;
    static PauseVideoState from_bytes(const std::array<std::uint8_t,8>& bytes) noexcept;
};

struct PauseOverlayState {
    std::uint8_t frame_index = 0; // $0500; doubled byte offset into $8041.
    PauseVideoState saved_video{}; // $0510-$0517; aliases maze map metadata, not a machine save.
    std::uint16_t remaining_ticks = 0; // $0550/$0551, conventional borrow.
    std::uint8_t auxiliary_edge_count = 0; // $0552, capped at $C8 by $80FD.
    std::uint8_t previous_port_sample = 0; // $0553, raw $4016, not pad buttons.
    // Initialized by $83D5. $8146 and $85B8 are RTS in the shipped ROM;
    // the text/counter display routines following them are unreachable here.
    std::uint16_t inactive_text_delay = 0; // $0554/$0555.
    std::uint8_t inactive_text_upload_pending = 0, inactive_text_step = 0;
};

// Optional peripheral input is separate from remapped NES button input.
// The original code tests a rising raw $4016 bit $04. Its device meaning
// is unclassified; do not turn a logical button into this bit implicitly.
struct PausePeripheralSource {
    virtual ~PausePeripheralSource() = default;
    virtual std::uint8_t sample_port_one() = 0;
};

class PauseOverlayManager {
public:
    const PauseOverlayState& state() const noexcept { return state_; }
    PauseOverlayState snapshot() const noexcept { return state_; }
    void restore(const PauseOverlayState& state) noexcept { state_ = state; }
    void import_legacy_state(BootBus& bus);
    void export_legacy_state(BootBus& bus) const;
    // Fixed $E5FD selects this bank's first frame; physical mapping is later.
    void enter(BootBus& bus);
    bool supports_frame(BootBus& bus) const;
    // $802F: select known native code by the actual target word. Unknown
    // targets return false before scratch stores or input/hardware effects.
    // The caller owns import and preflight of nested audio/data operations.
    bool advance_frame(BootBus& bus, SceneInputManager& input,
        AudioSequenceManager& audio, AudioCall& calls, InputSource* buttons = nullptr,
        PausePeripheralSource* peripheral = nullptr);
    // Caller preflights audio/ROM before committing this complete interrupt.
    bool advance_interrupt(BootBus& bus, SceneInputManager& input,
        AudioSequenceManager& audio, AudioCall& calls, InputSource* buttons = nullptr,
        PausePeripheralSource* peripheral = nullptr);

private:
    void advance_frame_index(BootBus& bus);
    void save_video(BootBus& bus);
    void capture_video_shadows(BootBus& bus);
    void restore_video_shadows(BootBus& bus);
    void check_start(BootBus& bus, const SceneInputManager& input);
    void sample_peripheral(BootBus& bus, PausePeripheralSource* peripheral);
    bool initialize_display(BootBus& bus, SceneInputManager& input,
        AudioSequenceManager& audio, InputSource* buttons);
    void advance_live(BootBus& bus, SceneInputManager& input, InputSource* buttons,
        PausePeripheralSource* peripheral);
    void resume_gameplay(BootBus& bus, SceneInputManager& input, AudioSequenceManager& audio);
    bool advance_audio_tail(BootBus& bus, AudioSequenceManager& audio, AudioCall& calls);
    void clear_nametable(BootBus& bus);
    PauseOverlayState state_{};
};

} // namespace golgo13::decomp
