#pragma once

#include "native_startup.hpp"

namespace golgo13::decomp {

enum class NativeIdleStep : std::uint8_t { FirstNop, SecondNop, LoadFlag, StoreFlag, JumpHead };
enum class NativeInterruptPhase : std::uint8_t { NotStarted, Idle, Dispatch, EngineEntry, ResetEntry };
enum class NativeEngineEntry : std::uint8_t { FixedRoom, Banked };

struct NativeInterruptState {
    NativeCpuState cpu{};
    NativeInterruptPhase phase=NativeInterruptPhase::NotStarted;
    NativeIdleStep idle_step=NativeIdleStep::JumpHead;
    NativeEngineEntry entry=NativeEngineEntry::Banked;
    std::uint8_t prg_shadow=0;
};
enum class NativeInterruptStep : std::uint8_t {
    NotStarted, IdleAdvanced, VectorEntered, EngineEntered, ResetEntered, Unsupported
};

// Timed idle loop and common interrupt prologue. EngineEntry is a handoff
// to translated engine code, not an instruction interpreter or frame skip.
class NativeInterruptController {
public:
    const NativeInterruptState& state() const noexcept { return state_; }
    NativeInterruptState snapshot() const noexcept { return state_; }
    bool restore(const NativeInterruptState& state) noexcept;
    bool adopt_startup(const NativeMachine& machine,const NativeStartup& startup);
    // Resume only after an engine's actual RTI returned to the idle loop.
    bool adopt_idle(const NativeMachine& machine,const NativeCpuState& cpu);
    NativeInterruptStep advance(NativeMachine& machine);
    static bool supports_cartridge(const NativeMemoryBus& memory);

private:
    NativeInterruptState state_{};
};

} // namespace golgo13::decomp
