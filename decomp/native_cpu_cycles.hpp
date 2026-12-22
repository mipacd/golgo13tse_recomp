#pragma once

#include "native_machine.hpp"

namespace golgo13::decomp {

struct NativeCpuFlags {
    bool carry=false, zero=false, interrupt_disable=false;
    bool decimal=false, overflow=false, negative=false;
};

// Actual execution state, separate from game RAM and scene counters.
// Power-on matches the original runtime's initially zero CPU registers.
struct NativeCpuState {
    std::uint16_t pc=0;
    std::uint8_t accumulator=0, x=0, y=0, stack_pointer=0;
    NativeCpuFlags flags{};
    bool reset_pending=true, nmi_pending=false, irq_pending=false;
};

namespace detail { struct NativeInterruptBoundary {}; }

// Explicit bus spellings for validated native programs. No opcode decoding.
class NativeCpuCycles {
public:
    NativeMachine& machine;
    NativeCpuState& cpu;
    NativeCpuCycles(NativeMachine& m, NativeCpuState& c) : machine(m), cpu(c) {}

    void poll(bool branch_crossing=false) {
        if (machine.ppu().clock().pending_nmi) cpu.nmi_pending=true;
        if (!branch_crossing || !cpu.irq_pending)
            cpu.irq_pending=machine.state().sampled_irq && !cpu.flags.interrupt_disable;
    }
    std::uint8_t read(std::uint16_t address, bool polling=false, bool done=false,
                      bool branch_crossing=false) {
        machine.begin_cycle(address, NativeCycleKind::Read);
        if (polling || branch_crossing) poll(branch_crossing);
        const auto value=machine.read_cycle_data(); machine.finish_cycle(done); return value;
    }
    void write(std::uint16_t address, std::uint8_t value, bool polling=false, bool done=false) {
        machine.begin_cycle(address, NativeCycleKind::Write);
        if (polling) poll();
        machine.write_cycle_data(value); machine.finish_cycle(done);
    }
    void nz(std::uint8_t value) { cpu.flags.zero=value==0; cpu.flags.negative=(value&0x80)!=0; }
    std::uint8_t operand(bool polling=false, bool done=false) {
        const auto value=read(cpu.pc,polling,done); ++cpu.pc; return value;
    }
    void fetch() {
        machine.begin_cycle(cpu.pc, NativeCycleKind::Fetch);
        machine.read_cycle_data(); machine.finish_cycle();
        if (cpu.reset_pending || cpu.nmi_pending || cpu.irq_pending) {
            interrupt_entry(); throw detail::NativeInterruptBoundary{};
        }
        ++cpu.pc;
    }
    void implied() { fetch(); read(cpu.pc,true,true); }
    void load_accumulator_immediate() { fetch(); cpu.accumulator=operand(true,true); nz(cpu.accumulator); }
    void load_x_immediate() { fetch(); cpu.x=operand(true,true); nz(cpu.x); }
    void load_x_zero_page() { fetch(); const auto zp=operand(); cpu.x=read(zp,true,true); nz(cpu.x); }
    void load_y_immediate() { fetch(); cpu.y=operand(true,true); nz(cpu.y); }
    void load_accumulator_zero_page() { fetch(); const auto zp=operand(); cpu.accumulator=read(zp,true,true); nz(cpu.accumulator); }
    void load_accumulator_absolute() {
        fetch(); const auto lo=operand(); const auto hi=operand();
        cpu.accumulator=read(static_cast<std::uint16_t>(lo|(hi<<8)),true,true); nz(cpu.accumulator);
    }
    void store_zero_page(std::uint8_t value) { fetch(); const auto zp=operand(); write(zp,value,true,true); }
    void jump_absolute() {
        fetch(); const auto lo=operand(); const auto hi=operand(true,true);
        cpu.pc=static_cast<std::uint16_t>(lo|(hi<<8));
    }
    void and_immediate() { fetch(); cpu.accumulator&=operand(true,true); nz(cpu.accumulator); }
    void xor_immediate() { fetch(); cpu.accumulator^=operand(true,true); nz(cpu.accumulator); }
    void and_absolute() {
        fetch(); const auto lo=operand(); const auto hi=operand();
        cpu.accumulator&=read(static_cast<std::uint16_t>(lo|(hi<<8)),true,true); nz(cpu.accumulator);
    }
    void or_zero_page() {
        fetch(); const auto zp=operand(); cpu.accumulator|=read(zp,true,true); nz(cpu.accumulator);
    }
    void increment_x() { implied(); ++cpu.x; nz(cpu.x); }
    void decrement_x() { implied(); --cpu.x; nz(cpu.x); }
    void decrement_y() { implied(); --cpu.y; nz(cpu.y); }
    void shift_accumulator_right() {
        implied(); cpu.flags.carry=(cpu.accumulator&1)!=0; cpu.accumulator>>=1; nz(cpu.accumulator);
    }
    void load_accumulator_absolute_x() {
        fetch(); const auto lo=operand(); const auto hi=operand();
        const auto base=static_cast<std::uint16_t>(lo|(hi<<8));
        const auto address=static_cast<std::uint16_t>(base+cpu.x);
        if (((base^address)&0xFF00)!=0) read(static_cast<std::uint16_t>(address-0x100));
        cpu.accumulator=read(address,true,true); nz(cpu.accumulator);
    }
    void rotate_absolute_x() {
        fetch(); const auto lo=operand(); const auto hi=operand();
        const auto base=static_cast<std::uint16_t>(lo|(hi<<8));
        const auto address=static_cast<std::uint16_t>(base+cpu.x);
        read(static_cast<std::uint16_t>((base&0xFF00)|(address&0xFF)));
        const auto old=read(address); write(address,old);
        const auto value=static_cast<std::uint8_t>((old>>1)|(cpu.flags.carry<<7));
        cpu.flags.carry=(old&1)!=0; nz(value); write(address,value,true,true);
    }
    void push_accumulator() {
        fetch(); read(cpu.pc); write(static_cast<std::uint16_t>(0x100|cpu.stack_pointer),cpu.accumulator,true,true);
        --cpu.stack_pointer;
    }
    void pull_accumulator() {
        fetch(); read(cpu.pc); read(static_cast<std::uint16_t>(0x100|cpu.stack_pointer)); ++cpu.stack_pointer;
        cpu.accumulator=read(static_cast<std::uint16_t>(0x100|cpu.stack_pointer),true,true); nz(cpu.accumulator);
    }
    void return_interrupt() {
        fetch(); read(cpu.pc); const auto sp=cpu.stack_pointer;
        read(static_cast<std::uint16_t>(0x100|sp));
        const auto p=read(static_cast<std::uint16_t>(0x100|static_cast<std::uint8_t>(sp+1)));
        auto& f=cpu.flags; f.carry=(p&1)!=0; f.zero=(p&2)!=0; f.interrupt_disable=(p&4)!=0;
        f.decimal=(p&8)!=0; f.overflow=(p&0x40)!=0; f.negative=(p&0x80)!=0;
        const auto lo=read(static_cast<std::uint16_t>(0x100|static_cast<std::uint8_t>(sp+2)));
        const auto hi=read(static_cast<std::uint16_t>(0x100|static_cast<std::uint8_t>(sp+3)),true,true);
        cpu.stack_pointer=static_cast<std::uint8_t>(sp+3); cpu.pc=static_cast<std::uint16_t>(lo|(hi<<8));
    }
    void store_absolute(std::uint8_t value) {
        fetch(); const auto lo=operand(); const auto hi=operand();
        write(static_cast<std::uint16_t>(lo|(hi<<8)),value,true,true);
    }
    void store_indirect_y() {
        fetch(); const auto zp=operand();
        const auto lo=read(zp); const auto hi=read(static_cast<std::uint8_t>(zp+1));
        const auto base=static_cast<std::uint16_t>(lo|(hi<<8));
        const auto address=static_cast<std::uint16_t>(base+cpu.y);
        read(static_cast<std::uint16_t>((base&0xFF00)|(address&0xFF)));
        write(address,cpu.accumulator,true,true);
    }
    void increment_zero_page() {
        fetch(); const auto zp=operand(); const auto old=read(zp);
        write(zp,old); const auto value=static_cast<std::uint8_t>(old+1); nz(value);
        write(zp,value,true,true);
    }
    void compare_x_immediate() {
        fetch(); const auto value=operand(true,true);
        cpu.flags.carry=cpu.x>=value; nz(static_cast<std::uint8_t>(cpu.x-value));
    }
    void branch(bool taken) {
        fetch();
        const auto displacement=operand(true,!taken);
        if (!taken) return;
        const auto next=cpu.pc;
        const int relative=displacement<128 ? displacement : static_cast<int>(displacement)-256;
        const auto target=static_cast<std::uint16_t>(next+relative);
        const bool crossing=((next^target)&0xFF00)!=0;
        read(next,false,!crossing);
        if (crossing) read(static_cast<std::uint16_t>((next&0xFF00)|(target&0xFF)),false,true,true);
        cpu.pc=target;
    }
    void call_subroutine() {
        fetch(); const auto lo=operand(); const auto ret=cpu.pc; const auto sp=cpu.stack_pointer;
        read(static_cast<std::uint16_t>(0x100|sp));
        write(static_cast<std::uint16_t>(0x100|sp),static_cast<std::uint8_t>(ret>>8));
        write(static_cast<std::uint16_t>(0x100|static_cast<std::uint8_t>(sp-1)),static_cast<std::uint8_t>(ret));
        const auto hi=read(cpu.pc,true,true);
        cpu.stack_pointer=static_cast<std::uint8_t>(sp-2);
        cpu.pc=static_cast<std::uint16_t>(lo|(hi<<8));
    }
    void return_subroutine() {
        fetch(); read(cpu.pc); const auto sp=cpu.stack_pointer;
        read(static_cast<std::uint16_t>(0x100|sp));
        const auto lo=read(static_cast<std::uint16_t>(0x100|static_cast<std::uint8_t>(sp+1)));
        const auto hi=read(static_cast<std::uint16_t>(0x100|static_cast<std::uint8_t>(sp+2)));
        const auto ret=static_cast<std::uint16_t>(lo|(hi<<8)); read(ret,true,true);
        cpu.stack_pointer=static_cast<std::uint8_t>(sp+2); cpu.pc=static_cast<std::uint16_t>(ret+1);
    }
    void interrupt_entry() {
        read(cpu.pc);
        if (cpu.reset_pending) {
            for (unsigned i=0;i<3;++i) {
                read(static_cast<std::uint16_t>(0x100|cpu.stack_pointer),i==2);
                --cpu.stack_pointer;
            }
        } else {
            write(static_cast<std::uint16_t>(0x100|cpu.stack_pointer),static_cast<std::uint8_t>(cpu.pc>>8));
            --cpu.stack_pointer;
            write(static_cast<std::uint16_t>(0x100|cpu.stack_pointer),static_cast<std::uint8_t>(cpu.pc));
            --cpu.stack_pointer;
            const auto& f=cpu.flags;
            const auto status=static_cast<std::uint8_t>((f.negative<<7)|(f.overflow<<6)|0x20|
                (f.decimal<<3)|(f.interrupt_disable<<2)|(f.zero<<1)|f.carry);
            write(static_cast<std::uint16_t>(0x100|cpu.stack_pointer),status,true);
            --cpu.stack_pointer;
        }
        const std::uint16_t vector=cpu.nmi_pending ? 0xFFFA : cpu.reset_pending ? 0xFFFC : 0xFFFE;
        if (cpu.nmi_pending) machine.take_nmi_edge();
        const auto lo=read(vector); const auto hi=read(static_cast<std::uint16_t>(vector+1),false,true);
        cpu.pc=static_cast<std::uint16_t>(lo|(hi<<8));
        cpu.reset_pending=cpu.nmi_pending=cpu.irq_pending=false; cpu.flags.interrupt_disable=true;
    }
};

} // namespace golgo13::decomp
