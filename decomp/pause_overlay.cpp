#include "pause_overlay.hpp"
#include "pause_frame_dispatch.hpp"

#include "audio_sequence.hpp"
#include "frame_flow.hpp"
#include "ppu_stream.hpp"

namespace golgo13::decomp {
namespace {
std::uint16_t word(BootBus& bus, std::uint16_t address) {
    return static_cast<std::uint16_t>(bus.read(address) | (bus.read(address + 1) << 8));
}
}

std::array<std::uint8_t,8> PauseVideoState::bytes() const noexcept {
    return {{mapper_control,chr_bank_zero,chr_bank_one,prg_bank,
             vertical_scroll,horizontal_scroll,ppu_mask,ppu_control}};
}
PauseVideoState PauseVideoState::from_bytes(const std::array<std::uint8_t,8>& bytes) noexcept {
    return {bytes[0],bytes[1],bytes[2],bytes[3],bytes[4],bytes[5],bytes[6],bytes[7]};
}

void PauseOverlayManager::import_legacy_state(BootBus& bus) {
    state_.frame_index = bus.read(0x0500);
    std::array<std::uint8_t,8> saved{};
    for (unsigned i=0;i<saved.size();++i) saved[i]=bus.read(0x0510+i);
    state_.saved_video=PauseVideoState::from_bytes(saved);
    state_.remaining_ticks=word(bus,0x0550);
    state_.auxiliary_edge_count=bus.read(0x0552);
    state_.previous_port_sample=bus.read(0x0553);
    state_.inactive_text_delay=word(bus,0x0554);
    state_.inactive_text_upload_pending=bus.read(0x0556);
    state_.inactive_text_step=bus.read(0x0557);
}
void PauseOverlayManager::export_legacy_state(BootBus& bus) const {
    bus.write(0x0500,state_.frame_index);
    const auto saved=state_.saved_video.bytes();
    for (unsigned i=0;i<saved.size();++i) bus.write(0x0510+i,saved[i]);
    bus.write(0x0550,static_cast<std::uint8_t>(state_.remaining_ticks));
    bus.write(0x0551,static_cast<std::uint8_t>(state_.remaining_ticks >> 8));
    bus.write(0x0552,state_.auxiliary_edge_count);
    bus.write(0x0553,state_.previous_port_sample);
    bus.write(0x0554,static_cast<std::uint8_t>(state_.inactive_text_delay));
    bus.write(0x0555,static_cast<std::uint8_t>(state_.inactive_text_delay >> 8));
    bus.write(0x0556,state_.inactive_text_upload_pending);
    bus.write(0x0557,state_.inactive_text_step);
}
void PauseOverlayManager::enter(BootBus& bus) {
    state_.frame_index=0;
    bus.write(0x00FB,1);
    bus.write(0x0500,state_.frame_index);
}
bool PauseOverlayManager::supports_frame(BootBus& bus) const {
    const auto offset = static_cast<std::uint8_t>(state_.frame_index << 1);
    return PauseFrameDispatch::from_address(
        word(bus, static_cast<std::uint16_t>(0x8041 + offset))).has_value();
}
void PauseOverlayManager::advance_frame_index(BootBus& bus) {
    ++state_.frame_index;
    bus.write(0x0500,state_.frame_index);
}
void PauseOverlayManager::save_video(BootBus& bus) {
    advance_frame_index(bus);
    capture_video_shadows(bus);
    set_ppu_mask(bus,0);
}
void PauseOverlayManager::capture_video_shadows(BootBus& bus) {
    std::array<std::uint8_t,8> saved{};
    for (int i=7;i>=0;--i) {
        saved[i]=bus.read(static_cast<std::uint16_t>(0x00F8+i));
        bus.write(static_cast<std::uint16_t>(0x0510+i),saved[i]);
    }
    state_.saved_video=PauseVideoState::from_bytes(saved);
}
void PauseOverlayManager::restore_video_shadows(BootBus& bus) {
    const auto saved=state_.saved_video.bytes();
    for (int i=7;i>=0;--i) bus.write(static_cast<std::uint16_t>(0x00F8+i),saved[i]);
}
void PauseOverlayManager::check_start(BootBus& bus, const SceneInputManager& input) {
    if ((input.state().player_one_pressed & 8)!=0) advance_frame_index(bus);
}
void PauseOverlayManager::sample_peripheral(BootBus& bus, PausePeripheralSource* peripheral) {
    if (state_.auxiliary_edge_count>=0xC8 || (state_.remaining_ticks & 1)!=0) return;
    bus.write(0x4016,1); bus.write(0x4016,0);
    const auto sample=peripheral ? peripheral->sample_port_one() : bus.read(0x4016);
    bus.write(0x0553,sample);
    if ((static_cast<std::uint8_t>(~state_.previous_port_sample) & sample & 4)!=0) {
        ++state_.auxiliary_edge_count;
        bus.write(0x0552,state_.auxiliary_edge_count);
    }
    state_.previous_port_sample=sample;
}
void PauseOverlayManager::clear_nametable(BootBus& bus) {
    bus.read(0x2002);
    bus.write(0x2006,0x20); bus.write(0x2006,0);
    for (unsigned i=0;i<1024;++i) bus.write(0x2007,0xFF);
}
bool PauseOverlayManager::initialize_display(BootBus& bus, SceneInputManager& input,
    AudioSequenceManager& audio, InputSource* buttons) {
    // Only this selected frame executes these three C100 calls. Inline
    // words are data; altered executable targets are not native uploads.
    for (const std::uint16_t call : {0x83D5,0x8402,0x8407})
        if (bus.read(call)!=0x20 || word(bus,static_cast<std::uint16_t>(call+1))!=0xC100)
            return false;
    advance_frame_index(bus);
    PpuCommandStreamParser stream;
    constexpr auto policy=PpuStreamSourcePolicy::RejectStackRam;
    if (!stream.upload_unchecked(bus,0x83D8,policy)) return false;
    bus.write(0x00FD,8); bus.write(0x00FC,0);
    state_.inactive_text_delay=0; state_.auxiliary_edge_count=0;
    state_.inactive_text_upload_pending=0; state_.inactive_text_step=0;
    for (const std::uint16_t address : {0x0554,0x0555,0x0552,0x0556,0x0557}) bus.write(address,0);
    bus.write(0x00F8,0x1D); bus.write(0x00F9,0x0C);
    write_mmc1_control(bus,0x1D); write_mmc1_chr_bank_zero(bus,0x0C);
    clear_nametable(bus);
    if (!stream.upload_unchecked(bus,0x8405,policy)) return false;
    if (!stream.upload_unchecked(bus,0x840A,policy)) return false;
    const auto cpu_x=stream.state().cpu_x;
    for (int i=3;i>=0;--i) bus.write(static_cast<std::uint16_t>(0x0200+i),
        bus.read(static_cast<std::uint16_t>(0x859C+i)));
    for (unsigned i=0x38;i<0x100;++i) bus.write(0x0200+i,0xF0);
    restore_ppu_scroll(bus);
    state_.remaining_ticks=0x3434;
    bus.write(0x0550,0x34); bus.write(0x0551,0x34);
    bus.write(0x4010,0); bus.write(0x4011,0); bus.write(0x4015,0x0F); bus.write(0x4017,0xC0);
    audio.import_legacy_state(bus);
    audio.queue_command(bus,0,cpu_x); audio.queue_command(bus,1,cpu_x);
    input.poll(bus,buttons); // $805A, after both queued sound commands.
    return true;
}
void PauseOverlayManager::advance_live(BootBus& bus, SceneInputManager& input,
    InputSource* buttons, PausePeripheralSource* peripheral) {
    // $8146 and the conditional $85B8 call are literal RTS instructions.
    set_ppu_mask(bus,0x1E);
    bus.write(0x00FA,3); write_mmc1_chr_bank_one(bus,3);
    // Start is tested before this frame polls either controller.
    check_start(bus,input);
    input.poll(bus,buttons);
    sample_peripheral(bus,peripheral);
    // $8083 uses BVS/BVC: wait for sprite-zero hit, not vblank. The first
    // bank supplies the pause heading above the original Y=$3E marker.
    bus.wait_for_sprite_zero_hit();
    const auto marker_y=bus.read(0x0200);
    bus.present_background_band({0,PauseDisplayLayout::sky_end(marker_y),BackgroundSource::Scroll});
    bus.write(0x00FA,0x0E); write_mmc1_chr_bank_one(bus,0x0E);
    // LDX #10, LDY #37; first inner loop has 37 iterations, then nine
    // 256-iteration loops. Includes loads and taken/non-taken branches.
    bus.elapse_cpu_cycles(11748);
    // Include the serial CHR-write settling rows at both ends of the delay.
    // CPU-source OAM is stable here; all hosts retain the same tile bands.
    bus.present_background_band({0,PauseDisplayLayout::portrait_end(marker_y),BackgroundSource::Scroll});
    bus.write(0x00FA,0x0D); write_mmc1_chr_bank_one(bus,0x0D);
}
void PauseOverlayManager::resume_gameplay(BootBus& bus, SceneInputManager& input,
    AudioSequenceManager& audio) {
    set_ppu_mask(bus,0);
    clear_palette(bus); clear_nametable(bus);
    restore_video_shadows(bus);
    restore_ppu_scroll(bus);
    write_mmc1_control(bus,state_.saved_video.mapper_control);
    write_mmc1_chr_bank_zero(bus,state_.saved_video.chr_bank_zero);
    write_mmc1_chr_bank_one(bus,state_.saved_video.chr_bank_one);
    bus.write(0x00FB,0);
    input.restore({8,8,8}); input.export_legacy_state(bus);
    audio.import_legacy_state(bus); audio.queue_command(bus,0,0);
}
bool PauseOverlayManager::advance_audio_tail(BootBus& bus, AudioSequenceManager& audio,
    AudioCall& calls) {
    if (state_.remaining_ticks!=0) {
        if ((state_.remaining_ticks & 0xFF)==0)
            bus.write(0x0551,static_cast<std::uint8_t>((state_.remaining_ticks >> 8)-1));
        --state_.remaining_ticks;
        bus.write(0x0550,static_cast<std::uint8_t>(state_.remaining_ticks));
    }
    const auto previous_bank=bus.read(0x00FB);
    bus.write(0x00FB,1);
    audio.import_legacy_state(bus);
    const auto result=audio.advance_mapped_tick(bus,1);
    bus.write(0x00FB,previous_bank);
    return result==AudioTickResult::Complete;
}
bool PauseOverlayManager::advance_frame(BootBus& bus, SceneInputManager& input,
    AudioSequenceManager& audio, AudioCall& calls, InputSource* buttons,
    PausePeripheralSource* peripheral) {
    const auto offset=static_cast<std::uint8_t>(state_.frame_index << 1);
    const auto handler=word(bus,static_cast<std::uint16_t>(0x8041+offset));
    const auto dispatch=PauseFrameDispatch::from_address(handler);
    if (!dispatch) return false;
    // A direct idle entry executes its own RTS. The live body always
    // calls $8146, and calls $85B8 only at countdown one before the tail.
    const bool live=dispatch->handler==PauseFrameHandler::Live;
    if ((live || dispatch->handler==PauseFrameHandler::Idle) && bus.read(0x8146)!=0x60)
        return false;
    if ((dispatch->handler==PauseFrameHandler::IdleAlternate || (live && state_.remaining_ticks==1)) &&
        bus.read(0x85B8)!=0x60) return false;
    bus.write(0,static_cast<std::uint8_t>(handler)); bus.write(1,static_cast<std::uint8_t>(handler >> 8));
    switch (dispatch->handler) {
    case PauseFrameHandler::SaveAndBlank: save_video(bus); break;
    case PauseFrameHandler::InitializeAndPoll:
        if (!initialize_display(bus,input,audio,buttons)) return false;
        break;
    case PauseFrameHandler::Live: advance_live(bus,input,buttons,peripheral); break;
    case PauseFrameHandler::Resume: resume_gameplay(bus,input,audio); break;
    case PauseFrameHandler::Blank: set_ppu_mask(bus,0); break;
    case PauseFrameHandler::CheckStart: check_start(bus,input); break;
    case PauseFrameHandler::CountdownAndAudio:
        if (!advance_audio_tail(bus,audio,calls)) return false;
        break;
    case PauseFrameHandler::SamplePeripheral: sample_peripheral(bus,peripheral); break;
    case PauseFrameHandler::ClearNametable: clear_nametable(bus); break;
    case PauseFrameHandler::Idle: case PauseFrameHandler::IdleAlternate: break;
    case PauseFrameHandler::SaveVideo: capture_video_shadows(bus); break;
    case PauseFrameHandler::RestoreVideo: restore_video_shadows(bus); break;
    case PauseFrameHandler::AudioTick:
        audio.import_legacy_state(bus);
        if (audio.advance_mapped_tick(bus,bus.read(0xFB))!=AudioTickResult::Complete) return false;
        break;
    case PauseFrameHandler::StoreEntryHighMask:
        // $8039 leaves A equal to the selected target's high byte.
        set_ppu_mask(bus,static_cast<std::uint8_t>(handler >> 8)); break;
    case PauseFrameHandler::ClearPalette: clear_palette(bus); break;
    case PauseFrameHandler::PollControllers: input.poll(bus,buttons); break;
    case PauseFrameHandler::WriteMapperControl: write_mmc1_control(bus,bus.read(0xF8)); break;
    case PauseFrameHandler::WriteChrBankOne: write_mmc1_chr_bank_one(bus,bus.read(0xFA)); break;
    }
    // Audio bindings can write owned pause fields; a second tail in this
    // interrupt must observe their live values, not the pre-dispatch copy.
    import_legacy_state(bus);
    return true;
}
bool PauseOverlayManager::advance_interrupt(BootBus& bus, SceneInputManager& input,
    AudioSequenceManager& audio, AudioCall& calls, InputSource* buttons,
    PausePeripheralSource* peripheral) {
    if (!supports_frame(bus)) return false;
    bus.read(0x2002); set_ppu_control(bus,0x10); transfer_sprites_to_oam(bus);
    if (!advance_frame(bus,input,audio,calls,buttons,peripheral)) return false;
    if (!advance_audio_tail(bus,audio,calls)) return false;
    bus.elapse_cpu_cycles(1281); // LDY #0, 256 DEY/BNE iterations.
    bus.read(0x2002); set_ppu_control(bus,0xB0);
    import_legacy_state(bus);
    return true;
}

} // namespace golgo13::decomp
