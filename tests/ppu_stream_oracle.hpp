#pragma once
#include "boot.hpp"
#include <array>
#include <stdexcept>
#include <string>

namespace golgo13::test {
// Original $C100/$C170 instructions with private CPU-stack bookkeeping.
inline std::uint8_t run_original_ppu(golgo13::decomp::BootBus& bus, std::uint16_t inline_pointer,
    std::uint16_t entry=0xC100, bool reject_unstable_data=false) {
    std::array<std::uint8_t,256> stack{};
    std::array<bool,256> touched{};
    std::uint8_t sp=0xFD, a=0, x=0, y=0;
    bool c=false,z=false,n=false;
    std::uint16_t pc=entry;
    unsigned depth=1;
    const auto push=[&](std::uint8_t value) { stack[sp]=value; touched[sp]=true; --sp; };
    const auto pop=[&]() { return stack[++sp]; };
    const auto read=[&](std::uint16_t address) {
        if (address<0x2000) address &= 0x7FF;
        if (address>=0x100 && address<0x200 && touched[address&255]) return stack[address&255];
        return bus.read(address);
    };
    const auto write=[&](std::uint16_t address,std::uint8_t value) {
        if (address>=0x100 && address<0x200 && touched[address&255]) stack[address&255]=value;
        else bus.write(address,value);
    };
    const auto fetch=[&]() { return read(pc++); };
    const auto word=[&]() { const auto low=fetch(); return std::uint16_t(low | (fetch()<<8)); };
    const auto flags=[&](std::uint8_t value) { z=value==0; n=(value&0x80)!=0; };
    const auto load=[&](std::uint8_t value) { a=value; flags(a); };
    const auto branch=[&](bool take) {
        const auto offset=fetch();
        if (take) pc=static_cast<std::uint16_t>(pc+(offset<128 ? int(offset) : int(offset)-256));
    };
    const auto ret=static_cast<std::uint16_t>(inline_pointer-1);
    push(static_cast<std::uint8_t>(ret>>8)); push(static_cast<std::uint8_t>(ret));
    for (unsigned step=0;step<10000000;++step) {
        const auto op=fetch();
        switch(op) {
        case 0x20: { const auto target=word(); const auto address=std::uint16_t(pc-1);
            push(address>>8); push(static_cast<std::uint8_t>(address)); ++depth; pc=target; break; }
        case 0x60: { const auto low=pop(); pc=std::uint16_t((low | (pop()<<8))+1);
            if (--depth==0) return x; break; }
        case 0xBA: x=sp; flags(x); break;
        case 0xBD: load(read(std::uint16_t(word()+x))); break;
        case 0xAD: load(read(word())); break;
        case 0xA5: load(read(fetch())); break;
        case 0xA9: load(fetch()); break;
        case 0xA0: y=fetch(); flags(y); break;
        case 0xA2: x=fetch(); flags(x); break;
        case 0xAE: x=read(word()); flags(x); break;
        case 0xAA: x=a; flags(x); break;
        case 0xA8: y=a; flags(y); break;
        case 0x98: load(y); break;
        case 0x8A: load(x); break;
        case 0xB1: { const auto zp=fetch(); const auto address=std::uint16_t(read(zp) |
            (read(static_cast<std::uint8_t>(zp+1))<<8));
            const auto data=std::uint16_t(address+y);
            const auto physical=data&0x7FF;
            if (reject_unstable_data && ((data>=0x2000 && data<0x6000) ||
                    (data<0x2000 && physical>=0x100 && physical<0x200)))
                throw std::runtime_error("PPU oracle unsupported data source at "+std::to_string(data));
            load(read(data)); break; }
        case 0x85: write(fetch(),a); break;
        case 0x8D: write(word(),a); break;
        case 0x9D: write(std::uint16_t(word()+x),a); break;
        case 0x8E: write(word(),x); break;
        case 0x8C: write(word(),y); break;
        case 0xE8: ++x; flags(x); break;
        case 0xC8: ++y; flags(y); break;
        case 0x88: --y; flags(y); break;
        case 0xCA: --x; flags(x); break;
        case 0x48: push(a); break;
        case 0x68: load(pop()); break;
        case 0x08: push(static_cast<std::uint8_t>(0x30 | c | (z?2:0) | (n?0x80:0))); break;
        case 0x28: { const auto p=pop(); c=(p&1)!=0; z=(p&2)!=0; n=(p&0x80)!=0; break; }
        case 0x18: c=false; break;
        case 0x38: c=true; break;
        case 0x65:
        case 0x6D: { const auto value=read(op==0x65 ? std::uint16_t(fetch()) : word()); const unsigned sum=unsigned(a)+value+c;
            c=sum>255; load(static_cast<std::uint8_t>(sum)); break; }
        case 0xCE: { const auto address=word(); const auto value=static_cast<std::uint8_t>(read(address)-1);
            write(address,value); flags(value); break; }
        case 0x09: load(static_cast<std::uint8_t>(a|fetch())); break;
        case 0x29: load(static_cast<std::uint8_t>(a&fetch())); break;
        case 0x0A: c=(a&0x80)!=0; load(static_cast<std::uint8_t>(a<<1)); break;
        case 0x4A: c=(a&1)!=0; load(static_cast<std::uint8_t>(a>>1)); break;
        case 0x6A: { const auto old=c; c=(a&1)!=0;
            load(static_cast<std::uint8_t>((a>>1)|(old?0x80:0))); break; }
        case 0xC9: { const auto value=fetch(); c=a>=value; flags(static_cast<std::uint8_t>(a-value)); break; }
        case 0x10: branch(!n); break;
        case 0x30: branch(n); break;
        case 0x90: branch(!c); break;
        case 0xB0: branch(c); break;
        case 0xD0: branch(!z); break;
        case 0x4C: pc=word(); break;
        case 0x6C: { const auto pointer=word(); pc=std::uint16_t(read(pointer) |
            (read(std::uint16_t((pointer&0xFF00)|((pointer+1)&255)))<<8)); break; }
        default: throw std::runtime_error("PPU oracle opcode/address "+std::to_string(op)+"/"+std::to_string(pc-1));
        }
    }
    throw std::runtime_error("PPU oracle did not terminate");
}

} // namespace golgo13::test
