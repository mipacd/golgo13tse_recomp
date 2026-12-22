#include "native_startup.hpp"
#include "native_fixed_routines.hpp"

#include <stdexcept>

namespace golgo13::decomp {
namespace {
constexpr std::uint16_t PhaseAddresses[]={0,0xC000,0xC012,0xC017,0xC01C,0xC025,
    0xC033,0xC045,0xC057,0xC068,0xC078,0xC07E};

// Fixed ROM byte signatures are admission data, not an execution program.
#include "native_startup_signatures.inc"

template<std::size_t N>
bool matches(const NativeMemoryBus& memory, std::uint16_t address, const std::uint8_t (&bytes)[N]) {
    for (std::size_t i=0;i<N;++i) {
        const auto value=memory.read_prg_bank(7,static_cast<std::uint16_t>(0x8000|((address+i)&0x3FFF)));
        if (!value || *value!=bytes[i]) return false;
    }
    return true;
}
} // namespace

bool NativeStartup::supports_cartridge(const NativeMemoryBus& memory) {
    return matches(memory,0xC000,ResetSignature) && matches(memory,0xC1FD,VideoSignature) &&
        matches(memory,0xC554,MapperSignature) && matches(memory,0xFFFA,VectorSignature);
}

bool NativeStartup::restore(const NativeStartupState& state) noexcept {
    const auto phase=static_cast<unsigned>(state.phase);
    if (phase>static_cast<unsigned>(NativeStartupPhase::Interrupt)) return false;
    if (state.phase==NativeStartupPhase::Interrupt) {
        if (state.cpu.pc!=0xC081 && state.cpu.pc!=0xC000) return false;
    } else if (state.cpu.pc!=PhaseAddresses[phase]) return false;
    if (state.cpu.reset_pending != (state.phase==NativeStartupPhase::PowerOn)) return false;
    state_=state; return true;
}

NativeStartupResult NativeStartup::advance(NativeMachine& machine) {
    auto& s=state_; auto& c=s.cpu;
    if (s.phase==NativeStartupPhase::Ready) return NativeStartupResult::Ready;
    if (s.phase==NativeStartupPhase::Interrupt) return NativeStartupResult::Interrupt;
    if (machine.state().phase!=NativeCyclePhase::Ready) return NativeStartupResult::Unsupported;
    if (s.phase==NativeStartupPhase::PowerOn &&
        (machine.state().cpu_cycles!=0 || machine.ppu().clock().cpu_tick!=1 ||
         !supports_cartridge(machine.memory()))) return NativeStartupResult::Unsupported;
    NativeCpuCycles cpu(machine,c);
    NativeFixedBankRoutines fixed(cpu);
    try {
        switch (s.phase) {
        case NativeStartupPhase::PowerOn:
            machine.idle_cycle(); cpu.interrupt_entry();
            if (c.pc!=0xC000) {
                s.phase=NativeStartupPhase::Interrupt; return NativeStartupResult::Interrupt;
            }
            s.phase=NativeStartupPhase::PrepareHardware; break;
        case NativeStartupPhase::PrepareHardware:
            // $C000-$C011: reset MMC1, disable video, install stack top.
            cpu.implied(); c.flags.interrupt_disable=true;
            cpu.load_accumulator_immediate(); cpu.store_absolute(c.accumulator);
            cpu.implied(); c.flags.interrupt_disable=true;
            cpu.implied(); c.flags.decimal=false;
            cpu.load_x_immediate(); cpu.store_absolute(c.x); cpu.store_absolute(c.x);
            cpu.implied(); --c.x; cpu.nz(c.x);
            cpu.implied(); c.stack_pointer=c.x;
            s.phase=NativeStartupPhase::WaitFirstVblank; break;
        case NativeStartupPhase::WaitFirstVblank:
        case NativeStartupPhase::WaitSecondVblank: {
            // These are consecutive set-poll loops, not clear-then-set waits.
            // Each status sample clears vblank through its timed handler.
            cpu.load_accumulator_absolute(); const bool waiting=!c.flags.negative; cpu.branch(waiting);
            if (!waiting) s.phase=s.phase==NativeStartupPhase::WaitFirstVblank ?
                NativeStartupPhase::WaitSecondVblank : NativeStartupPhase::BeginRamClear;
            break;
        }
        case NativeStartupPhase::BeginRamClear:
            cpu.load_accumulator_immediate(); cpu.store_zero_page(c.accumulator);
            cpu.load_accumulator_immediate(); cpu.store_zero_page(c.accumulator);
            cpu.implied(); c.y=c.accumulator; cpu.nz(c.y);
            s.phase=NativeStartupPhase::ClearRam; break;
        case NativeStartupPhase::ClearRam:
            // $00/$01 address CPU RAM; preserve the old and new RMW writes.
            cpu.store_indirect_y(); cpu.increment_zero_page(); cpu.branch(!c.flags.zero);
            if (c.flags.zero) {
                cpu.increment_zero_page(); cpu.load_x_zero_page(); cpu.compare_x_immediate();
                cpu.branch(c.flags.negative);
                if (!c.flags.negative) s.phase=NativeStartupPhase::ConfigureAudio;
            }
            break;
        case NativeStartupPhase::ConfigureAudio:
            cpu.load_accumulator_immediate(); cpu.store_absolute(c.accumulator); cpu.store_absolute(c.accumulator);
            cpu.load_accumulator_immediate(); cpu.store_absolute(c.accumulator);
            cpu.load_accumulator_immediate(); cpu.store_absolute(c.accumulator);
            s.phase=NativeStartupPhase::ConfigureMapper; break;
        case NativeStartupPhase::ConfigureMapper:
            // Phase $30, control $1F and startup PRG bank five.
            cpu.load_accumulator_immediate(); cpu.store_zero_page(c.accumulator);
            cpu.load_accumulator_immediate(); cpu.store_zero_page(c.accumulator);
            cpu.call_subroutine(); fixed.serial_mapper_write();
            cpu.load_accumulator_immediate(); cpu.store_zero_page(c.accumulator);
            cpu.call_subroutine(); fixed.serial_mapper_write();
            s.phase=NativeStartupPhase::ConfigureVideo; break;
        case NativeStartupPhase::ConfigureVideo:
            cpu.implied(); c.flags.interrupt_disable=false; // CLI polls using the old I.
            cpu.load_accumulator_immediate(); cpu.call_subroutine(); fixed.set_video_register();
            cpu.load_accumulator_immediate(); cpu.call_subroutine(); fixed.set_video_register();
            cpu.store_absolute(c.accumulator); cpu.store_absolute(c.accumulator);
            s.phase=NativeStartupPhase::InitializeResources; break;
        case NativeStartupPhase::InitializeResources:
            // Health 200, ammunition zero, armed attack selector one.
            cpu.load_accumulator_immediate(); cpu.store_zero_page(c.accumulator);
            cpu.load_accumulator_immediate(); cpu.store_zero_page(c.accumulator);
            cpu.store_zero_page(c.accumulator); cpu.store_zero_page(c.accumulator);
            cpu.load_accumulator_immediate(); cpu.store_zero_page(c.accumulator);
            s.phase=NativeStartupPhase::MarkIdle; break;
        case NativeStartupPhase::MarkIdle:
            cpu.implied(); cpu.implied(); cpu.load_accumulator_immediate(); cpu.store_zero_page(c.accumulator);
            s.phase=NativeStartupPhase::Ready; return NativeStartupResult::Ready;
        default: throw std::logic_error("invalid native startup phase");
        }
    } catch (const detail::NativeInterruptBoundary&) {
        s.phase=NativeStartupPhase::Interrupt; return NativeStartupResult::Interrupt;
    }
    return NativeStartupResult::Advanced;
}

} // namespace golgo13::decomp
