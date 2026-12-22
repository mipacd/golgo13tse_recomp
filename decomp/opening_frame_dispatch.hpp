#pragma once

#include <cstdint>
#include <optional>

namespace golgo13::decomp {

// Native entry addresses selected by $804F. A handler identifies code;
// the live $0500 byte remains its input and is never replaced by a slot.
enum class OpeningFrameHandler : std::uint16_t {
    StartOpening = 0x8139,
    StartSceneA = 0x8153,
    StartSceneB = 0x8158,
    StartTitle = 0x815D,
    Idle = 0x86E9,
    WaitTitleCountdown = 0x86F5,
    WaitTitleWork = 0x8701,
    HideTitleA = 0x870D,
    AdvanceTitleA = 0x8713,
    AdvanceTitleB = 0x8717,
    HideTitleB = 0x871B,
    AdvanceTitleC = 0x8721,
    ReturnToOpening = 0x8725,
    ResetCountdown = 0x872B,
    State04 = 0x816B,
    State05 = 0x8176,
    State06 = 0x818A,
    State07 = 0x819E,
    State08 = 0x81AC,
    State09 = 0x81BD,
    State0A = 0x81CB,
    State0B = 0x81E2,
    State0C = 0x81EB,
    State0D = 0x81F6,
    State0E = 0x820B,
    State0F = 0x821C,
    State10 = 0x822A,
    State11 = 0x8236,
    State12 = 0x8253,
    State13 = 0x825E,
    State14 = 0x828A,
    State15 = 0x829D,
    State16 = 0x82B7,
    State17 = 0x82C5,
    State18 = 0x82E0,
    State19 = 0x82FB,
    State1A = 0x8306,
    State1B = 0x8311,
    State1C = 0x8322,
    State1D = 0x8333,
    State1E = 0x8344,
    State1F = 0x8358,
    State20 = 0x8361,
    State21 = 0x836C,
    State22 = 0x837A,
    State23 = 0x8386,
    State24 = 0x838A,
    State25 = 0x83B3,
    State26 = 0x83C2,
    State27 = 0x83DB,
    State28 = 0x83EC,
    State29 = 0x843C,
    State2A = 0x8457,
    State2B = 0x8488,
    State2C = 0x8496,
    State2D = 0x85BC,
    State2E = 0x85C2,
    State2F = 0x85D0,
    State37 = 0x849F,
    State38 = 0x84A5,
    State39 = 0x84B0,
    State3A = 0x84CA,
    State3B = 0x84DA,
    State3C = 0x84F3,
    State46 = 0x8513,
    State47 = 0x8520,
    State48 = 0x8535,
    State49 = 0x8554,
    State4A = 0x8566,
    State4B = 0x857E,
    State4C = 0x8591,
    State4D = 0x85A8,
    State4E = 0x8608,
    State4F = 0x860E,
    State50 = 0x861F,
    State51 = 0x862D,
    State52 = 0x8646,
    State53 = 0x864C,
    State54 = 0x865D,
    State55 = 0x8672,
    State56 = 0x8678,
    State57 = 0x868E,
    State58 = 0x869C,
    State59 = 0x86A2,
    State5A = 0x86BB,
    State5B = 0x86CC,
    State5C = 0x86D2,
    State5D = 0x86DD,
    State5F = 0x86EA,
    ResetWorkArea = 0x8966,
    InitializeApu = 0x90A0,
    StoreEntryHighMask = 0xC203,
    StoreEntryHighAndInitialize = 0x813B,
};

struct OpeningFrameDispatch {
    std::uint16_t cpu_address = 0;
    OpeningFrameHandler handler = OpeningFrameHandler::Idle;
    // Classify the actual callee, not its current table slot. These entries
    // consume $8AE1 before other frame effects, including shared aliases.
    bool uses_palette_transition() const noexcept {
        switch (handler) {
        case OpeningFrameHandler::State08: case OpeningFrameHandler::State0A:
        case OpeningFrameHandler::State10: case OpeningFrameHandler::State14:
        case OpeningFrameHandler::State16: case OpeningFrameHandler::State1B:
        case OpeningFrameHandler::State1E: case OpeningFrameHandler::State27:
        case OpeningFrameHandler::State29: case OpeningFrameHandler::State5D:
            return true;
        default: return false;
        }
    }
    static std::optional<OpeningFrameDispatch> from_address(std::uint16_t target) noexcept {
        switch (target) {
        case 0x8139:
        case 0x8153:
        case 0x8158:
        case 0x815D:
        case 0x86E9:
        case 0x86F5:
        case 0x8701:
        case 0x870D:
        case 0x8713:
        case 0x8717:
        case 0x871B:
        case 0x8721:
        case 0x8725:
        case 0x872B:
        case 0x816B:
        case 0x8176:
        case 0x818A:
        case 0x819E:
        case 0x81AC:
        case 0x81BD:
        case 0x81CB:
        case 0x81E2:
        case 0x81EB:
        case 0x81F6:
        case 0x820B:
        case 0x821C:
        case 0x822A:
        case 0x8236:
        case 0x8253:
        case 0x825E:
        case 0x828A:
        case 0x829D:
        case 0x82B7:
        case 0x82C5:
        case 0x82E0:
        case 0x82FB:
        case 0x8306:
        case 0x8311:
        case 0x8322:
        case 0x8333:
        case 0x8344:
        case 0x8358:
        case 0x8361:
        case 0x836C:
        case 0x837A:
        case 0x8386:
        case 0x838A:
        case 0x83B3:
        case 0x83C2:
        case 0x83DB:
        case 0x83EC:
        case 0x843C:
        case 0x8457:
        case 0x8488:
        case 0x8496:
        case 0x85BC:
        case 0x85C2:
        case 0x85D0:
        case 0x849F:
        case 0x84A5:
        case 0x84B0:
        case 0x84CA:
        case 0x84DA:
        case 0x84F3:
        case 0x8513:
        case 0x8520:
        case 0x8535:
        case 0x8554:
        case 0x8566:
        case 0x857E:
        case 0x8591:
        case 0x85A8:
        case 0x8608:
        case 0x860E:
        case 0x861F:
        case 0x862D:
        case 0x8646:
        case 0x864C:
        case 0x865D:
        case 0x8672:
        case 0x8678:
        case 0x868E:
        case 0x869C:
        case 0x86A2:
        case 0x86BB:
        case 0x86CC:
        case 0x86D2:
        case 0x86DD:
        case 0x86EA:
        case 0x8966:
        case 0x90A0:
        case 0xC203:
        case 0x813B:
            return OpeningFrameDispatch{target, static_cast<OpeningFrameHandler>(target)};
        default: return std::nullopt;
        }
    }
};

} // namespace golgo13::decomp
