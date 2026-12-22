#pragma once

#include "native_cpu_cycles.hpp"

namespace golgo13::decomp {

enum class NativeStartupPhase : std::uint8_t {
    PowerOn, PrepareHardware, WaitFirstVblank, WaitSecondVblank,
    BeginRamClear, ClearRam, ConfigureAudio, ConfigureMapper,
    ConfigureVideo, InitializeResources, MarkIdle, Ready, Interrupt
};

struct NativeStartupState {
    NativeCpuState cpu{};
    NativeStartupPhase phase=NativeStartupPhase::PowerOn;
};

enum class NativeStartupResult : std::uint8_t { Advanced, Ready, Interrupt, Unsupported };

// Source-level reset ($C000-$C080), with original instruction/bus timing.
// Each advance completes a named startup block, one polling iteration, or
// one RAM-clear iteration. No opcode interpreter or address-call fallback.
// Save/restore the matching NativeMachineSnapshot with this state.
class NativeStartup {
public:
    const NativeStartupState& state() const noexcept { return state_; }
    NativeStartupState snapshot() const noexcept { return state_; }
    bool restore(const NativeStartupState& state) noexcept;
    NativeStartupResult advance(NativeMachine& machine);
    static bool supports_cartridge(const NativeMemoryBus& memory);

private:
    NativeStartupState state_{};
};

} // namespace golgo13::decomp
