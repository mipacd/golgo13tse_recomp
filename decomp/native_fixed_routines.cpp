#include "native_fixed_routines.hpp"

namespace golgo13::decomp {
namespace {
struct RoutineControlTransfer {};
#include "native_fixed_signatures.inc"
constexpr std::uint16_t Entries[]={0xC554,0xC56A,0xC580,0xC596,0xC1FD,0xC203,
    0xC1E4,0xC196,0xC25E,0xC2D9};
template<std::size_t N>
bool matches(const NativeMemoryBus& memory,std::uint16_t address,const std::uint8_t (&bytes)[N]) {
    for(std::size_t i=0;i<N;++i) {
        const auto value=memory.read_prg_bank(7,static_cast<std::uint16_t>(0x8000|((address+i)&0x3FFF)));
        if(!value || *value!=bytes[i]) return false;
    }
    return true;
}
}

std::uint16_t NativeFixedBankRoutines::entry(NativeFixedRoutine routine) noexcept {
    const auto index=static_cast<unsigned>(routine);
    return index<10 ? Entries[index] : 0;
}

bool NativeFixedBankRoutines::supports(const NativeMemoryBus& memory,NativeFixedRoutine routine) {
    const auto index=static_cast<unsigned>(routine);
    if(index>=10 || memory.program_bank(0xC000)!=7) return false;
    if(index<4) {
        if(!matches(memory,0xC554,MapperSignature)) return false;
        // A serial commit may remap the executing fixed-bank code. Refuse
        // before effects if any store would do that; do not assume an empty
        // shift register or silently finish in another physical ROM bank.
        auto preview=memory;
        const auto value=memory.state().cpu_ram[0xF8+index];
        const auto port=static_cast<std::uint16_t>(0x9FFF+0x2000*index);
        for(unsigned bit=0;bit<5;++bit) {
            preview.write_mapper(port,static_cast<std::uint8_t>(value>>bit));
            if(preview.program_bank(0xC000)!=7) return false;
        }
        return true;
    }
    if(index<6) return matches(memory,0xC1FD,VideoSignature);
    if(routine==NativeFixedRoutine::TransferSprites) return matches(memory,0xC1E4,SpriteSignature);
    if(routine==NativeFixedRoutine::RestoreScroll) return matches(memory,0xC196,ScrollSignature);
    if(routine==NativeFixedRoutine::UploadPalette)
        return matches(memory,0xC25E,PaletteSignature) && matches(memory,0xC1FD,VideoSignature);
    return matches(memory,0xC2D9,ControllerSignature);
}

NativeRoutineResult NativeFixedBankRoutines::run(NativeFixedRoutine routine) {
    if(cpu_.machine.state().phase!=NativeCyclePhase::Ready || cpu_.cpu.pc!=entry(routine) ||
        !supports(cpu_.machine.memory(),routine)) return NativeRoutineResult::Unsupported;
    try {
        switch(routine) {
        case NativeFixedRoutine::MapperControl: case NativeFixedRoutine::MapperCharacterZero:
        case NativeFixedRoutine::MapperCharacterOne: case NativeFixedRoutine::MapperProgram: serial_mapper_write(); break;
        case NativeFixedRoutine::PpuControl: case NativeFixedRoutine::PpuMask: set_video_register(); break;
        case NativeFixedRoutine::TransferSprites: transfer_sprites(); break;
        case NativeFixedRoutine::RestoreScroll: restore_scroll(); break;
        case NativeFixedRoutine::UploadPalette: upload_palette(); break;
        case NativeFixedRoutine::PollControllers: poll_controllers(); break;
        }
    } catch(const detail::NativeInterruptBoundary&) { return NativeRoutineResult::Interrupt; }
      catch(const RoutineControlTransfer&) { return NativeRoutineResult::ControlTransfer; }
    return NativeRoutineResult::Complete;
}

void NativeFixedBankRoutines::serial_mapper_write() {
    auto& cpu=cpu_; auto& c=cpu.cpu;
    cpu.load_accumulator_zero_page();
    for(unsigned bit=0;bit<5;++bit) {
        cpu.store_absolute(c.accumulator);
        if(bit!=4) cpu.shift_accumulator_right();
    }
    cpu.return_subroutine();
}
void NativeFixedBankRoutines::set_video_register() {
    cpu_.store_zero_page(cpu_.cpu.accumulator); cpu_.store_absolute(cpu_.cpu.accumulator); cpu_.return_subroutine();
}
void NativeFixedBankRoutines::transfer_sprites() {
    cpu_.load_accumulator_immediate(); cpu_.store_absolute(cpu_.cpu.accumulator);
    cpu_.load_accumulator_immediate(); cpu_.store_absolute(cpu_.cpu.accumulator); cpu_.return_subroutine();
}
void NativeFixedBankRoutines::restore_scroll() {
    cpu_.load_accumulator_absolute();
    for(unsigned i=0;i<3;++i) { cpu_.load_accumulator_zero_page(); cpu_.store_absolute(cpu_.cpu.accumulator); }
    cpu_.return_subroutine();
}
void NativeFixedBankRoutines::begin_palette() {
    cpu_.load_accumulator_zero_page(); cpu_.and_immediate();
    cpu_.call_subroutine(); set_video_register();
    cpu_.load_accumulator_absolute(); cpu_.load_y_immediate(); cpu_.store_absolute(cpu_.cpu.y);
    cpu_.load_x_immediate(); cpu_.store_absolute(cpu_.cpu.x); cpu_.return_subroutine();
}
void NativeFixedBankRoutines::end_palette() {
    cpu_.store_absolute(cpu_.cpu.y); cpu_.load_accumulator_immediate();
    for(unsigned i=0;i<3;++i) cpu_.store_absolute(cpu_.cpu.accumulator);
    cpu_.return_subroutine();
}
void NativeFixedBankRoutines::upload_palette() {
    cpu_.call_subroutine(); begin_palette();
    do {
        cpu_.load_accumulator_absolute_x(); cpu_.store_absolute(cpu_.cpu.accumulator);
        cpu_.increment_x(); cpu_.compare_x_immediate(); cpu_.branch(cpu_.cpu.flags.negative);
    } while(cpu_.cpu.flags.negative);
    cpu_.call_subroutine(); end_palette(); cpu_.return_subroutine();
}
void NativeFixedBankRoutines::read_controller_port() {
    cpu_.load_y_immediate();
    do {
        cpu_.load_accumulator_absolute_x(); cpu_.store_zero_page(cpu_.cpu.accumulator);
        cpu_.shift_accumulator_right(); cpu_.or_zero_page(); cpu_.shift_accumulator_right();
        cpu_.rotate_absolute_x(); cpu_.decrement_y(); cpu_.branch(!cpu_.cpu.flags.zero);
    } while(!cpu_.cpu.flags.zero);
    cpu_.return_subroutine();
}
void NativeFixedBankRoutines::poll_controllers() {
    cpu_.load_accumulator_absolute(); cpu_.push_accumulator(); cpu_.load_x_immediate();
    cpu_.store_absolute(cpu_.cpu.x); cpu_.decrement_x(); cpu_.store_absolute(cpu_.cpu.x);
    cpu_.call_subroutine(); read_controller_port();
    if(cpu_.cpu.pc!=0xC2E9) throw RoutineControlTransfer{};
    cpu_.increment_x();
    cpu_.call_subroutine(); read_controller_port();
    if(cpu_.cpu.pc!=0xC2ED) throw RoutineControlTransfer{};
    cpu_.pull_accumulator();
    cpu_.xor_immediate(); cpu_.and_absolute(); cpu_.store_absolute(cpu_.cpu.accumulator); cpu_.return_subroutine();
}

} // namespace golgo13::decomp
