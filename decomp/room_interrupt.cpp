#include "scene_controller.hpp"

#include "banked_preview_bus.hpp"
#include "gameplay.hpp"
#include "scene_ppu_dispatch.hpp"

#include <array>
#include <utility>

namespace golgo13::decomp {
namespace {
class InterruptProbe final : public GameplayCall {
public:
    unsigned calls = 0;
    void call(BootBus&, std::uint16_t) override { ++calls; }
};
class OpeningProbe final : public OpeningCall {
public:
    unsigned calls=0;
    void call(BootBus&,std::uint16_t) override { ++calls; }
};

class PreviewInput final : public InputSource {
public:
    explicit PreviewInput(InputFrame value) : value_(value) {}
    InputFrame sample() override { return value_; }
private:
    InputFrame value_;
};


bool supports_phase_body(BootBus& bus) {
    const auto phase = bus.read(0x14);
    // Collision paths preserve byte-wrapped traversal for every raw count.
    // The complete private scene execution checks actual nested support.
    if (phase == 0 && bus.read(0x106) >= 3 &&
        !RoomManager::supports_initial_parameters(bus,bus.read(0x29))) return false;
    const bool uses_ppu_dispatch = (phase >= 7 && phase != 0x0C) ||
        ((phase == 1 || (phase >= 3 && phase <= 5)) &&
            bus.read(0x35) == 0 && bus.read(0x15) == 0);
    if (!uses_ppu_dispatch) return true;
    const auto state = bus.read(0x421);
    detail::BankedPreviewBus bank_three(bus, 3);
    const auto dispatch = ScenePpuDispatch::read(bank_three, state);
    return dispatch.has_value() && bank_three.valid();
}

bool supports_fixed_entry(BootBus& bus) {
    constexpr std::array<std::pair<std::uint16_t, std::uint16_t>, 5> entries{{
        {0xC9FD,0xC1FD}, {0xCA00,0xC23C}, {0xCA0B,0xE664},
        {0xCA89,0xE939}, {0xCB95,0xC0E6}}};
    for (const auto& entry : entries)
        if (bus.read(entry.first) != 0x20 ||
            (bus.read(entry.first + 1) | (bus.read(entry.first + 2) << 8)) != entry.second)
            return false;
    return true;
}
}

std::optional<std::uint8_t> SceneController::advance_room_interrupt_body(
    BootBus& bus, GameplayCall& calls, std::uint8_t incoming_cpu_x, InputSource* input) {
    import_legacy_state(bus);
    room_interrupt_entry_x_ = incoming_cpu_x;
    room_interrupt_result_x_.reset();
    set_ppu_control(bus, static_cast<std::uint8_t>(bus.read(0xFF) & 0x7F));
    advance_clock(bus);
    const auto finish_interrupt = [&] {
        // Setup queues sound through the compatibility helper; scene
        // completion can also change phase, room and overlay-owned RAM.
        import_legacy_state(bus);

        if (audio_.advance_mapped_tick(bus,encounters_.state().prg_bank_shadow)!=AudioTickResult::Complete)
            return false;
        import_legacy_state(bus);
        const auto countdown = overlay_.countdown;
        const bool allowed = phases_.permits_overlay_transition();
        advance_overlay_transition(bus);
        set_ppu_control(bus, static_cast<std::uint8_t>(bus.read(0xFF) | 0x80));
        room_interrupt_result_x_ = !allowed || countdown == 0 ? 0x10 : countdown == 2 ? 4 :
            static_cast<std::uint8_t>(rooms_.state().active_room << 1);
        return true;
    };
    if (overlay_.countdown != 0) {
        // $CA03 -> $CB95 bypasses both retry lookup and room dispatch.
        if (!finish_interrupt()) { room_interrupt_entry_x_.reset(); return std::nullopt; }
    } else if (opening_.gameplay_handoff_pending()) {
        // $E664 returns one: $CA0E jumps directly to the NMI-enable RTI.
        // No room, input, audio or overlay body runs after a retry handoff.
        const auto retry = opening_.retry_room(bus, phases_.state().sound_variant,
                                               opening_.state().death_room);
        if (!retry) {
            room_interrupt_entry_x_.reset();
            return std::nullopt;
        }
        const auto death_room = opening_.state().death_room;
        advance_pending_gameplay_handoff(bus, *retry);
        set_ppu_control(bus, static_cast<std::uint8_t>(bus.read(0xFF) | 0x80));
        room_interrupt_result_x_ = death_room >= 0x78 ? 0x20 :
            death_room >= 0x50 && death_room != 0x69 ? 0x10 : 0;
        import_legacy_state(bus);
    } else if (phases_.state().phase == GameplayPhase::Special) {
        // $CA19 rejoins $CB9B directly: no DMA, input, audio or overlay.
        room_interrupt_result_x_ = advance_room_transition_dispatch(bus, calls, incoming_cpu_x);
        set_ppu_control(bus, static_cast<std::uint8_t>(bus.read(0xFF) | 0x80));
        import_legacy_state(bus);
    } else if (static_cast<std::uint8_t>(phases_.state().phase) <= 2) {
        switch (phases_.state().phase) {
        case GameplayPhase::Setup: advance_phase_zero(bus, calls, input); break;
        case GameplayPhase::ScrollTransition:
            if (!advance_phase_one(bus, calls)) {
                room_interrupt_entry_x_.reset(); return std::nullopt;
            }
            break;
        case GameplayPhase::SceneEffects:
            if (!advance_phase_two(bus, calls)) {
                room_interrupt_entry_x_.reset(); return std::nullopt;
            }
            break;
        default: break;
        }
        // $CA59/$CA63/$CA76 rejoin $CB8E, bypassing shared room events,
        // input and vitals. Only the audio/overlay/NMI epilogue follows.
        if (!finish_interrupt()) { room_interrupt_entry_x_.reset(); return std::nullopt; }
    } else {
        if (advance_room_phase(bus, calls, input) == RoomPhaseResult::Unsupported) {
            room_interrupt_entry_x_.reset(); return std::nullopt;
        }
    }
    room_interrupt_entry_x_.reset();
    return room_interrupt_result_x_;
}

std::optional<std::uint8_t> SceneController::try_advance_room_interrupt(
    BootBus& bus, GameplayCall& calls, std::uint8_t incoming_cpu_x, InputSource* input) {
    const auto phase = bus.read(0x14);
    // $CA79-$CAE6 uses the phase-seven body for every remaining phase
    // byte after setup, phases 3-6 and the explicit $0C transition route.
    if (bus.read(0xFB) != 0 || bus.read(0x600) == 0x60)
        return std::nullopt;
    if (bus.read(0x13A) == 0 && bus.read(0x13E) == 0 && !supports_phase_body(bus))
        return std::nullopt;
    if (!supports_fixed_entry(bus)) return std::nullopt;

    // Sampled tile $3F affects control flow only at the $60 input gate and
    // $E961[CHR1] jump threshold. Other uses are data copies to PPU caches.
    // These cut points represent every branch combination without reading
    // production hardware. Late input cannot choose an object/stream here.
    const bool samples_tile = bus.read(0x13A) == 0 && bus.read(0x13E) == 0 &&
        (phase == 3 || phase == 5) && bus.read(0x3E) != 0;
    const std::array<std::uint8_t,3> samples{{0,0x60,
        bus.read(static_cast<std::uint16_t>(0xE961 + bus.read(0xFA)))}};
    if (!owned_execution_) for (unsigned sample = 0; sample < (samples_tile ? samples.size() : 1); ++sample) {
        detail::BankedPreviewBus preview_bus(bus, 0, samples[sample]);
        auto preview = *this;
        InterruptProbe probe;
        PreviewInput preview_input({bus.read(0x10B),bus.read(0x10C),bus.read(0x10D)});
        if (!preview.advance_room_interrupt_body(preview_bus, probe, incoming_cpu_x,
                input != nullptr ? &preview_input : nullptr) || !preview_bus.valid() || probe.calls != 0)
            return std::nullopt;
    }
    return advance_room_interrupt_body(bus, calls, incoming_cpu_x, input);
}

std::optional<SceneProgramResult> SceneController::advance_scene_ram_program_body(
    BootBus& bus, GameplayCall& calls, std::uint8_t incoming_cpu_x, InputSource* input) {
    import_legacy_state(bus);
    const auto saved_input = opening_.begin_scene_ram_program(bus);
    room_interrupt_entry_x_ = incoming_cpu_x;
    bool terminated = false;
    const bool handled = try_advance_fixed_opening_tick(bus, calls, &terminated, input);
    room_interrupt_entry_x_.reset();
    if (!handled) return std::nullopt;
    if (terminated) {
        if (!room_interrupt_result_x_) return std::nullopt;
        return SceneProgramResult{SceneProgramReturn::Interrupt, *room_interrupt_result_x_};
    }
    opening_.finish_scene_ram_program(bus, saved_input);
    import_legacy_state(bus);
    return SceneProgramResult{SceneProgramReturn::Subroutine, 0}; // $8973 hides through X wrap.
}

std::optional<SceneProgramResult> SceneController::try_advance_scene_ram_program(
    BootBus& bus, GameplayCall& calls, std::uint8_t incoming_cpu_x, InputSource* input) {
    if (bus.read(0xFB) != 5 || bus.read(0x600) != 0x60 ||
        bus.read(0xC0E3) != 0x4C || bus.read(0xC0E4) != 0xF9 || bus.read(0xC0E5) != 0xC9)
        return std::nullopt;
    if (!supports_fixed_entry(bus)) return std::nullopt;
    // $0568 must still be the copied 75-byte bank-five program. Its calls
    // use absolute addresses; changed code is not a translated RAM program.
    constexpr std::array<std::uint8_t,75> program{{
        0xAD,0x0B,0x01,0x48,0xAD,0x0C,0x01,0x48,0xAD,0x0D,0x01,0x48,0xA9,0x00,0x8D,
        0x0B,0x01,0x8D,0x0C,0x01,0x8D,0x0D,0x01,0x85,0xFB,0x20,0x96,0xC5,0x20,0xE3,
        0xC0,0xA9,0x05,0x85,0xFB,0x20,0x96,0xC5,0xCE,0x41,0x05,0xD0,0x0E,0xCE,0x42,
        0x05,0xD0,0x09,0xA9,0x00,0x8D,0x00,0x06,0xA9,0x40,0x85,0x14,0xA2,0xE0,0x20,
        0x73,0x89,0x68,0x8D,0x0D,0x01,0x68,0x8D,0x0C,0x01,0x68,0x8D,0x0B,0x01,0x60}};
    for (unsigned i = 0; i < program.size(); ++i) {
        const auto byte = bus.read_prg_bank(5, static_cast<std::uint16_t>(0x8EEF + i));
        if (!byte || *byte != program[i] || bus.read(static_cast<std::uint16_t>(0x568 + i)) != *byte)
            return std::nullopt;
    }
    if (bus.read(0x13A) == 0 && bus.read(0x13E) == 0 && !supports_phase_body(bus))
        return std::nullopt;
    const bool samples_tile = bus.read(0x13A) == 0 && bus.read(0x13E) == 0 &&
        (bus.read(0x14) == 3 || bus.read(0x14) == 5) && bus.read(0x3E) != 0;
    const std::array<std::uint8_t,3> samples{{0,0x60,
        bus.read(static_cast<std::uint16_t>(0xE961 + bus.read(0xFA)))}};
    if (!owned_execution_) for (unsigned sample = 0; sample < (samples_tile ? samples.size() : 1); ++sample) {
        detail::BankedPreviewBus preview_bus(bus, 5, samples[sample]);
        auto preview = *this;
        InterruptProbe probe;
        PreviewInput preview_input({}); // Input was cleared before nested setup polls.
        if (!preview.advance_scene_ram_program_body(preview_bus, probe, incoming_cpu_x,
                input != nullptr ? &preview_input : nullptr) || !preview_bus.valid() || probe.calls != 0)
            return std::nullopt;
    }
    return advance_scene_ram_program_body(bus, calls, incoming_cpu_x, input);
}

bool SceneController::try_advance_bank_five_interrupt(BootBus& bus, OpeningCall& calls,
    std::uint8_t incoming_cpu_x, InputSource* input, std::uint8_t* outgoing_cpu_x) {
    if (bus.read(0xFB)!=5 || bus.read(0x8010)!=0xAD || bus.read(0x804E)!=0x40 ||
        bus.read(0x8035)!=0x20 || bus.read(0x8036)!=0x4F || bus.read(0x8037)!=0x80 ||
        bus.read(0xFFFC)!=0 || bus.read(0xFFFD)!=0xC0) return false;
    const bool samples_tile=bus.read(0x600)==0x60 && bus.read(0x13A)==0 && bus.read(0x13E)==0 &&
        (bus.read(0x14)==3 || bus.read(0x14)==5) && bus.read(0x3E)!=0;
    const std::array<std::uint8_t,3> samples{{0,0x60,
        bus.read(static_cast<std::uint16_t>(0xE961+bus.read(0xFA)))}};
    if (!owned_execution_) for (unsigned sample=0;sample<(samples_tile ? samples.size() : 1);++sample) {
        detail::BankedPreviewBus preview_bus(bus,5,samples[sample]);
        auto preview=*this;
        preview.import_legacy_state(preview_bus);
        OpeningProbe probe; PreviewInput preview_input({});
        const auto result=preview.advance_opening_interrupt_body(preview_bus,probe,
            input ? &preview_input : nullptr,incoming_cpu_x);
        if (!result || !preview_bus.valid() || probe.calls!=0) return false;
    }
    import_legacy_state(bus);
    const auto result=advance_opening_interrupt_body(bus,calls,input,incoming_cpu_x);
    if (!result) return false;
    if (outgoing_cpu_x) *outgoing_cpu_x=*result;
    return true;
}

} // namespace golgo13::decomp
