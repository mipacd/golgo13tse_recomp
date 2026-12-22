#include "opening_engine.hpp"
#include "opening_frame_dispatch.hpp"

namespace golgo13::decomp {
namespace {
namespace ram {
constexpr std::uint16_t frame_index=0x0500;
constexpr std::uint16_t countdown=0x0526;
}
}

OpeningFrameResult OpeningEngineManager::advance_state(BootBus& bus, AudioSequenceManager& audio) {
    const auto entry_cpu_x=static_cast<std::uint8_t>(state_.frame_index<<1);
    const auto table_entry=static_cast<std::uint16_t>(0x8061+entry_cpu_x);
    const auto handler=static_cast<std::uint16_t>(bus.read(table_entry) | (bus.read(table_entry+1)<<8));
    const auto dispatch=OpeningFrameDispatch::from_address(handler);
    if (!dispatch) return OpeningFrameResult::UnsupportedFrame;
    if (dispatch->uses_palette_transition() && !supports_transition_dispatch(bus))
        return OpeningFrameResult::UnsupportedPalette;
    // Only admitted targets publish scratch or change frame state. Preserve
    // the raw state and doubled-byte index even when a known target moves.
    bus.write(0,static_cast<std::uint8_t>(handler));
    bus.write(1,static_cast<std::uint8_t>(handler>>8));
    switch (dispatch->handler) {
    case OpeningFrameHandler::StartOpening: case OpeningFrameHandler::StartSceneA: case OpeningFrameHandler::StartSceneB: case OpeningFrameHandler::StartTitle:
        advance_initial_state(bus, audio, dispatch->handler); break; // $8139-$8168.
    case OpeningFrameHandler::State04: if (!advance_state_04(bus)) return OpeningFrameResult::UnsupportedStream; break; // $816B/$8AAB.
    case OpeningFrameHandler::State05: advance_state_05(bus, audio, entry_cpu_x); break; // $8176.
    case OpeningFrameHandler::State06:
        if (!advance_state_06(bus)) return OpeningFrameResult::UnsupportedStream;
        // $8190 waits for $92DB to wrap its fourteen-frame OAM cursor.
        if (state_.sprite_frame == 0) {
            ++state_.frame_index;
            state_.countdown = 0x28;
            bus.write(ram::frame_index, state_.frame_index);
            bus.write(ram::countdown, state_.countdown);
        }
        break;
    case OpeningFrameHandler::State12: advance_state_12(bus); break; // $8253.
    case OpeningFrameHandler::State13: advance_state_13(bus); break; // $825E/$874E.
    case OpeningFrameHandler::State14: advance_state_14(bus, audio); break; // $828A/$82E9.
    case OpeningFrameHandler::State15: advance_state_15(bus); break; // $829D/$82E9.
    case OpeningFrameHandler::State16: advance_state_16(bus, audio); break; // $82B7/$82E9.
    case OpeningFrameHandler::State17: advance_state_17(bus); break; // $82C5/$874E.
    case OpeningFrameHandler::State18: advance_countdown_state(bus, 0); break; // $82E0.
    case OpeningFrameHandler::State19:
        if (!advance_state_19(bus)) return OpeningFrameResult::UnsupportedStream; break; // Shared $82FB/$9206.
    case OpeningFrameHandler::State1A:
        advance_state_1a(bus); break; // Shared $8306/$8183.
    case OpeningFrameHandler::State1B:
        advance_state_1b(bus, audio); break; // Shared $8311/$8AE1.
    case OpeningFrameHandler::State1C:
        advance_state_1c(bus); break; // Shared $8322.
    case OpeningFrameHandler::State1D:
        advance_state_1d(bus); break; // Shared $8333/$887E.
    case OpeningFrameHandler::State1E:
        advance_state_1e(bus, audio); break; // Shared $8344/$8AE1.
    case OpeningFrameHandler::State1F:
        advance_countdown_state(bus, 0); break; // Shared $8358.
    case OpeningFrameHandler::State20: advance_state_20(bus); break; // $8361/$903F.
    case OpeningFrameHandler::State21: advance_state_21(bus); break; // $836C/$8F3A.
    case OpeningFrameHandler::State22: advance_state_22(bus); break; // $837A/$0513/$8600.
    case OpeningFrameHandler::State23: case OpeningFrameHandler::State24: advance_empty_state(bus); break; // $8386/$838A.
    case OpeningFrameHandler::State2A: advance_state_2a(bus); break; // $8457.
    case OpeningFrameHandler::State29: advance_state_29(bus, audio); break; // $843C.
    case OpeningFrameHandler::State2B: advance_state_2b(bus); break; // Shared $8488.
    case OpeningFrameHandler::State2C:
        advance_countdown_state(bus, 0); break; // Shared $8496.
    case OpeningFrameHandler::State2D: if (!advance_state_2d(bus, audio)) return OpeningFrameResult::UnsupportedStream; break; // $85BC/$9785/$9681.
    case OpeningFrameHandler::State2E: advance_state_2e(bus, audio, entry_cpu_x); break; // $85C2.
    case OpeningFrameHandler::State2F: advance_state_2f(bus); break; // $85D0/$9681.
    case OpeningFrameHandler::State3A: advance_state_3a(bus, audio, entry_cpu_x); break; // $84CA.
    case OpeningFrameHandler::State3B: advance_state_3b(bus, audio); break; // $84DA/$986D/$9895.
    case OpeningFrameHandler::State3C: advance_state_3c(bus); break; // $84F3.
    case OpeningFrameHandler::State37:
        ++state_.frame_index;
        bus.write(ram::frame_index, state_.frame_index);
        if (!initialize_alternate_scripted_scene(bus)) return OpeningFrameResult::UnsupportedStream;
        break; // $849F/$948C, without state $46's $8971/$9895 tail.
    case OpeningFrameHandler::State38: advance_state_38(bus, audio, entry_cpu_x); break; // $84A5/$8183.
    case OpeningFrameHandler::State39: advance_state_39(bus); break; // $84B0/$9974/$9438.
    case OpeningFrameHandler::State46: if (!advance_state_46(bus)) return OpeningFrameResult::UnsupportedStream; break; // $8513/$849F/$948C.
    case OpeningFrameHandler::State47: advance_state_47(bus, audio, entry_cpu_x); break; // $8520/$8183.
    case OpeningFrameHandler::State48: advance_state_48(bus, audio, entry_cpu_x); break; // $8535/$9895.
    case OpeningFrameHandler::State49: advance_state_49(bus, audio, entry_cpu_x); break; // $8554/$976B.
    case OpeningFrameHandler::State4A: advance_state_4a(bus, audio); break; // $8566/$9848.
    case OpeningFrameHandler::State4B: advance_state_4b(bus, audio, entry_cpu_x); break; // $857E/$895B/$8971.
    case OpeningFrameHandler::State4C: advance_state_4c(bus, audio, entry_cpu_x); break; // $8591.
    case OpeningFrameHandler::State4D: advance_state_4d(bus, audio, entry_cpu_x); break; // $85A8/$8526.
    case OpeningFrameHandler::State4E: if (!advance_state_4e(bus, audio)) return OpeningFrameResult::UnsupportedStream; break; // $8608/$9D4A.
    case OpeningFrameHandler::State4F: advance_state_4f(bus); break; // $860E.
    case OpeningFrameHandler::State50: advance_state_50(bus); break; // $861F.
    case OpeningFrameHandler::State51: advance_state_51(bus); break; // $862D/$814C.
    case OpeningFrameHandler::State52: if (!advance_state_52(bus)) return OpeningFrameResult::UnsupportedStream; break; // $8646/$9A2E.
    case OpeningFrameHandler::State53: advance_state_53(bus); break; // $864C/$8183.
    case OpeningFrameHandler::State54: advance_state_54(bus); break; // $865D.
    case OpeningFrameHandler::State55: if (!advance_state_55(bus)) return OpeningFrameResult::UnsupportedStream; break; // $8672/$9D88.
    case OpeningFrameHandler::State56: advance_state_56(bus); break; // $8678.
    case OpeningFrameHandler::State57: advance_state_57(bus); break; // $868E.
    case OpeningFrameHandler::State58: advance_state_58(bus); break; // $869C/$903F.
    case OpeningFrameHandler::State59: advance_state_59(bus); break; // $86A2/$8F3A.
    case OpeningFrameHandler::State5A: advance_state_5a(bus); break; // $86BB/$0513.
    case OpeningFrameHandler::State5B: if (!advance_state_5b(bus)) return OpeningFrameResult::UnsupportedStream; break; // $86CC/$9D0C.
    case OpeningFrameHandler::State5C: advance_state_5c(bus); break; // $86D2/$8183.
    case OpeningFrameHandler::State5D: advance_state_5d(bus, audio); break; // $86DD/$8AE1.
    case OpeningFrameHandler::State5F: if (!advance_state_5f(bus, audio)) return OpeningFrameResult::UnsupportedStream; break; // $86EA/$9DBB.
    case OpeningFrameHandler::ResetCountdown: // $872B: final title wait, then JMP ($FFFC) to reset.
        state_.countdown = static_cast<std::uint8_t>(state_.countdown - 1);
        bus.write(ram::countdown, state_.countdown);
        if (state_.countdown == 0) {
            reset_entry(bus);
            import_legacy_state(bus);
        }
        break;
    case OpeningFrameHandler::Idle: case OpeningFrameHandler::WaitTitleCountdown: case OpeningFrameHandler::WaitTitleWork: case OpeningFrameHandler::HideTitleA: case OpeningFrameHandler::AdvanceTitleA:
    case OpeningFrameHandler::AdvanceTitleB: case OpeningFrameHandler::HideTitleB: case OpeningFrameHandler::AdvanceTitleC: case OpeningFrameHandler::ReturnToOpening:
        advance_late_title_state(bus, dispatch->handler); break; // $86E9/$86F5-$872A.
    case OpeningFrameHandler::State0C: advance_state_0c(bus, audio); break; // $81EB/$8FED-$903C.
    case OpeningFrameHandler::State0D: advance_state_0d(bus, audio, entry_cpu_x); break; // $81F6/$8E22/$8F5D.
    case OpeningFrameHandler::State0E: advance_state_0e(bus, audio); break; // $820B/$8CC4-$8D37.
    case OpeningFrameHandler::State11: if (!advance_state_11(bus, audio)) return OpeningFrameResult::UnsupportedStream; break; // $8236/$897C.
    case OpeningFrameHandler::State07: advance_countdown_state(bus, 1); break; // $819E.
    case OpeningFrameHandler::State08: advance_palette_wait_state(bus, 0xB4, false, audio); break; // $81AC.
    case OpeningFrameHandler::State09: advance_countdown_state(bus, 3); break; // $81BD.
    case OpeningFrameHandler::State0A: advance_palette_wait_state(bus, 0x1E, true, audio); break; // $81CB.
    case OpeningFrameHandler::State0B: advance_countdown_state(bus, 0); break; // $81E2.
    case OpeningFrameHandler::State0F: advance_countdown_state(bus, 4); break; // $821C.
    case OpeningFrameHandler::State10: advance_palette_wait_state(bus, 0, false, audio); break; // $822A.
    case OpeningFrameHandler::State25: if (!advance_state_25(bus, audio)) return OpeningFrameResult::UnsupportedStream; break;
    case OpeningFrameHandler::State26: advance_state_26(bus, audio); break;
    case OpeningFrameHandler::State27: advance_state_27(bus, audio); break;
    case OpeningFrameHandler::State28: advance_state_28(bus); break;
    case OpeningFrameHandler::ResetWorkArea:
        reset_opening_work_area(bus); break;
    case OpeningFrameHandler::InitializeApu:
        initialize_apu(bus); break;
    case OpeningFrameHandler::StoreEntryHighMask:
        // $8059 leaves A equal to the selected target's high byte.
        set_ppu_mask(bus, static_cast<std::uint8_t>(handler>>8)); break;
    case OpeningFrameHandler::StoreEntryHighAndInitialize:
        finish_initial_state(bus, audio, static_cast<std::uint8_t>(handler>>8)); break;
    }
    return OpeningFrameResult::Complete;
}

} // namespace golgo13::decomp
