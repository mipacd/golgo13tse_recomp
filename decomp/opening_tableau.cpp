#include "opening_engine.hpp"
#include "audio_sequence.hpp"
#include "frame_flow.hpp"

namespace golgo13::decomp {
namespace {
namespace ram {
constexpr std::uint16_t frame_index=0x0500;
constexpr std::uint16_t opening_section=0x012A;
constexpr std::uint16_t setup_variant=0x050F;
constexpr std::uint16_t handoff_timer=0x0038;
constexpr std::uint16_t countdown=0x0526;
constexpr std::uint16_t work_low=0x0528;
constexpr std::uint16_t work_high=0x0529;
}
}

void OpeningEngineManager::prepare_tableau_video(BootBus& bus, std::uint8_t chr_bank_zero) {
    // Shared $814C/$8FDE/$895B/$8971/$8944 setup. The callers retain
    // their different palette/stream order and post-upload state stores.
    set_ppu_mask(bus, static_cast<std::uint8_t>(bus.read(0x00FE) & 0xE7));
    state_.mapper_control_shadow = 0x1C;
    state_.chr_bank_zero_shadow = chr_bank_zero;
    state_.chr_bank_one_shadow = 0x0D;
    bus.write(0x00F8, state_.mapper_control_shadow);
    bus.write(0x00F9, state_.chr_bank_zero_shadow);
    bus.write(0x00FA, state_.chr_bank_one_shadow);
    write_mmc1_control(bus, state_.mapper_control_shadow);
    write_mmc1_chr_bank_zero(bus, state_.chr_bank_zero_shadow);
    write_mmc1_chr_bank_one(bus, state_.chr_bank_one_shadow);
    clear_transition_palette(bus);
    hide_sprites_for_handoff(bus);
    bus.read(0x2002);
    bus.write(0x2006, 0x20);
    bus.write(0x2006, 0);
    for (unsigned i = 0; i < 1024; ++i)
        bus.write(0x2007, 0xFF);
}

bool OpeningEngineManager::advance_state_4e(BootBus& bus,
    AudioSequenceManager& audio) {
    // $8608 -> $9D4A: initialize the next title tableau. $90B9 only
    // resets the PPU shadows; it does not write the live registers.
    ++state_.frame_index;
    bus.write(ram::frame_index, state_.frame_index);
    prepare_tableau_video(bus,0x1F);
    std::uint8_t stream_cpu_x=0;
    if (!upload_scene_stream(bus, 0x9D66, &stream_cpu_x)) return false;
    state_.transition_palette[15] = 0x20;
    state_.countdown = 0x78;
    bus.write(0x014F, 0x20);
    bus.write(ram::countdown, state_.countdown);
    bus.write(0x00FF, 0x30);
    bus.write(0x00FE, 0x06);
    bus.write(0x00FD, 0);
    bus.write(0x00FC, 0);
    audio.import_legacy_state(bus);
    audio.queue_command(bus, 0x0A, stream_cpu_x); // $90B9 preserves upload X.
    return true;
}

bool OpeningEngineManager::advance_state_5f(BootBus& bus,
                                             AudioSequenceManager& audio) {
    // $86EA -> $9DBB: enter opening section six with a blank nametable,
    // install the $9E01 PPU stream, and arm the next timed tableau.
    ++state_.frame_index;
    state_.opening_section = 6;
    bus.write(ram::frame_index, state_.frame_index);
    bus.write(ram::opening_section, state_.opening_section);
    prepare_tableau_video(bus,0x0B);
    state_.transition_palette[15] = 0x20;
    bus.write(0x014F, state_.transition_palette[15]);
    std::uint8_t stream_cpu_x=0;
    if (!upload_scene_stream(bus, 0x9DDC, &stream_cpu_x)) return false; // Inline pointer to $9E01.
    ++state_.setup_variant;
    state_.handoff_timer = 0xC8;
    state_.countdown = 0x1E;
    state_.work_low = 0x80;
    state_.work_high = 2;
    bus.write(ram::setup_variant, state_.setup_variant);
    bus.write(ram::handoff_timer, state_.handoff_timer);
    bus.write(ram::countdown, state_.countdown);
    bus.write(ram::work_low, state_.work_low);
    bus.write(ram::work_high, state_.work_high);
    bus.write(0x00FF, 0x30); // $90B9 resets shadows only.
    bus.write(0x00FE, 0x06);
    bus.write(0x00FD, 0);
    bus.write(0x00FC, 0);
    audio.import_legacy_state(bus);
    audio.queue_command(bus, 0x0B, stream_cpu_x);
    audio.queue_command(bus, 0x29, stream_cpu_x);
    return true;
}

} // namespace golgo13::decomp
