#include "native_interrupt.hpp"
#include "native_fixed_routines.hpp"

namespace golgo13::decomp {
namespace {
constexpr std::uint16_t IdleAddresses[]={0xC078,0xC079,0xC07A,0xC07C,0xC07E};
constexpr std::uint8_t InterruptSignature[]={0xEA,0xEA,0xA9,0x01,0x85,0x2F,0x4C,0x78,0xC0,
    0x20,0x96,0xC5,0xA5,0xFB,0xD0,0x03,0x4C,0xE3,0xC0,0x4C,0x10,0x80};
bool idle_step(std::uint16_t pc,NativeIdleStep& step) {
    for(unsigned i=0;i<5;++i) if(IdleAddresses[i]==pc) { step=static_cast<NativeIdleStep>(i); return true; }
    return false;
}
}

bool NativeInterruptController::supports_cartridge(const NativeMemoryBus& memory) {
    if(!NativeFixedBankRoutines::supports(memory,NativeFixedRoutine::MapperProgram)) return false;
    for(unsigned i=0;i<sizeof(InterruptSignature);++i) {
        const auto value=memory.read_prg_bank(7,static_cast<std::uint16_t>(0x8078+i));
        if(!value || *value!=InterruptSignature[i]) return false;
    }
    return true;
}

bool NativeInterruptController::restore(const NativeInterruptState& state) noexcept {
    const auto phase=state.phase;
    if(static_cast<unsigned>(phase)>4 || static_cast<unsigned>(state.idle_step)>4 ||
        static_cast<unsigned>(state.entry)>1) return false;
    if(phase==NativeInterruptPhase::Idle && state.cpu.pc!=IdleAddresses[static_cast<unsigned>(state.idle_step)]) return false;
    if(phase==NativeInterruptPhase::Dispatch && state.cpu.pc!=0xC081) return false;
    if(phase==NativeInterruptPhase::ResetEntry && state.cpu.pc!=0xC000) return false;
    if(phase==NativeInterruptPhase::EngineEntry &&
        (state.cpu.pc!=(state.entry==NativeEngineEntry::FixedRoom ? 0xC0E3 : 0x8010) ||
         (state.prg_shadow==0)!=(state.entry==NativeEngineEntry::FixedRoom))) return false;
    if(phase==NativeInterruptPhase::NotStarted && state.cpu.pc!=0) return false;
    state_=state; return true;
}

bool NativeInterruptController::adopt_idle(const NativeMachine& machine,const NativeCpuState& cpu) {
    NativeIdleStep step;
    if(machine.state().phase!=NativeCyclePhase::Ready || !idle_step(cpu.pc,step) ||
        !supports_cartridge(machine.memory())) return false;
    state_={}; state_.cpu=cpu; state_.phase=NativeInterruptPhase::Idle; state_.idle_step=step;
    return true;
}

bool NativeInterruptController::adopt_startup(const NativeMachine& machine,const NativeStartup& startup) {
    if(startup.state().phase==NativeStartupPhase::Ready) return adopt_idle(machine,startup.state().cpu);
    if(startup.state().phase!=NativeStartupPhase::Interrupt || machine.state().phase!=NativeCyclePhase::Ready ||
        !supports_cartridge(machine.memory())) return false;
    NativeInterruptState state; state.cpu=startup.state().cpu;
    state.phase=state.cpu.pc==0xC000 ? NativeInterruptPhase::ResetEntry : NativeInterruptPhase::Dispatch;
    return restore(state);
}

NativeInterruptStep NativeInterruptController::advance(NativeMachine& machine) {
    auto& s=state_;
    if(s.phase==NativeInterruptPhase::NotStarted) return NativeInterruptStep::NotStarted;
    if(s.phase==NativeInterruptPhase::EngineEntry) return NativeInterruptStep::EngineEntered;
    if(s.phase==NativeInterruptPhase::ResetEntry) return NativeInterruptStep::ResetEntered;
    if(machine.state().phase!=NativeCyclePhase::Ready || !supports_cartridge(machine.memory()))
        return NativeInterruptStep::Unsupported;
    NativeCpuCycles cpu(machine,s.cpu); NativeFixedBankRoutines fixed(cpu);
    try {
        if(s.phase==NativeInterruptPhase::Idle) {
            switch(s.idle_step) {
            case NativeIdleStep::FirstNop: cpu.implied(); s.idle_step=NativeIdleStep::SecondNop; break;
            case NativeIdleStep::SecondNop: cpu.implied(); s.idle_step=NativeIdleStep::LoadFlag; break;
            case NativeIdleStep::LoadFlag: cpu.load_accumulator_immediate(); s.idle_step=NativeIdleStep::StoreFlag; break;
            case NativeIdleStep::StoreFlag: cpu.store_zero_page(s.cpu.accumulator); s.idle_step=NativeIdleStep::JumpHead; break;
            case NativeIdleStep::JumpHead: cpu.jump_absolute(); s.idle_step=NativeIdleStep::FirstNop; break;
            }
            return NativeInterruptStep::IdleAdvanced;
        }
        // $C081-$C08D: JSR reloads the full $FB shadow before choosing the
        // fixed/banked entry. Incoming A is not the bank selector. High
        // shadow bits can reset MMC1 or leave a partial serial word.
        cpu.call_subroutine(); fixed.serial_mapper_write();
        cpu.load_accumulator_zero_page(); s.prg_shadow=s.cpu.accumulator;
        cpu.branch(!s.cpu.flags.zero); cpu.jump_absolute();
        s.entry=s.prg_shadow==0 ? NativeEngineEntry::FixedRoom : NativeEngineEntry::Banked;
        s.phase=NativeInterruptPhase::EngineEntry;
        return NativeInterruptStep::EngineEntered;
    } catch(const detail::NativeInterruptBoundary&) {
        if(s.cpu.pc==0xC000) { s.phase=NativeInterruptPhase::ResetEntry; return NativeInterruptStep::ResetEntered; }
        s.phase=NativeInterruptPhase::Dispatch; return NativeInterruptStep::VectorEntered;
    }
}

} // namespace golgo13::decomp
