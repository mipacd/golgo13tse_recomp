#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <utility>

// Test-only register/data model. It has no CPU interpreter, scanline
// scheduler, rendering or APU emulation. Waits retain the existing semantic
// harness contract. Captured CIRAM, palette, OAM and mapper state are kept
// separate from CPU shadows and the CPU's DMA source page.
template<class CpuBus>
class CapturedPpuBus final : public CpuBus {
public:
    using Chr = std::array<std::uint8_t, 131072>;
    explicit CapturedPpuBus(const CpuBus& cpu, std::shared_ptr<const Chr> chr)
        : CpuBus(cpu), chr_(std::move(chr)) { this->mirror_cpu_ram = true; }

    std::array<std::uint8_t,2048> ciram{};
    std::array<std::uint8_t,32> palette{};
    std::array<std::uint8_t,256> oam{};
    std::array<std::uint8_t,4> mapper{};
    std::uint8_t control=0, mask=0, status=0, oam_address=0;
    std::uint16_t address=0, temporary_address=0;
    std::uint8_t fine_x=0, read_buffer=0, io_latch=0;
    bool second_write=false;
    std::uint8_t mapper_latch=0, mapper_bits=0;

    bool same_video(const CapturedPpuBus& other) const {
        return ciram==other.ciram && palette==other.palette && oam==other.oam &&
            mapper==other.mapper && control==other.control && mask==other.mask &&
            status==other.status && oam_address==other.oam_address &&
            address==other.address && temporary_address==other.temporary_address &&
            fine_x==other.fine_x && read_buffer==other.read_buffer &&
            io_latch==other.io_latch && second_write==other.second_write &&
            mapper_latch==other.mapper_latch && mapper_bits==other.mapper_bits;
    }

    std::optional<std::uint8_t> read_prg_bank(std::uint8_t bank, std::uint16_t cpu) const override {
        if (bank==7 && cpu>=0x8000 && cpu<0xC000)
            return this->memory[0xC000 + cpu-0x8000];
        return CpuBus::read_prg_bank(bank,cpu);
    }

    std::optional<std::uint8_t> peek_ppu_memory(std::uint16_t ppu) const override {
        ppu &= 0x3FFF;
        if (ppu<0x2000) {
            const auto bank=(mapper[0]&0x10) != 0 ? mapper[1+(ppu>>12)] :
                static_cast<std::uint8_t>((mapper[1]&0x1E)+(ppu>>12));
            return (*chr_)[4096*(bank&31)+(ppu&0xFFF)];
        }
        if (ppu<0x3F00) return ciram[nametable_offset(ppu)];
        return palette[palette_offset(ppu)];
    }

    std::uint8_t read(std::uint16_t cpu) override {
        if (cpu>=0x8000) {
            const auto mode=(mapper[0]>>2)&3;
            const bool upper=cpu>=0xC000;
            const auto bank=static_cast<std::uint8_t>(mode<2 ? (mapper[3]&6)+upper :
                mode==2 ? (upper ? mapper[3]&7 : 0) : (upper ? 7 : mapper[3]&7));
            return *read_prg_bank(bank,static_cast<std::uint16_t>(0x8000+(cpu&0x3FFF)));
        }
        if (cpu<0x2000 || cpu>=0x4000) return CpuBus::read(cpu);
        ++this->hardware_reads;
        switch (cpu&7) {
        case 2: {
            const auto value=static_cast<std::uint8_t>((status&0xE0)|(io_latch&0x1F));
            status &= 0x7F; second_write=false; io_latch=value;
            return value;
        }
        case 4:
            io_latch=oam[oam_address]; return io_latch;
        case 7: {
            const auto ppu=static_cast<std::uint16_t>(address&0x3FFF);
            auto value=read_buffer;
            if (ppu>=0x3F00) {
                value=static_cast<std::uint8_t>((*peek_ppu_memory(ppu)&((mask&1) ? 0x30 : 0x3F))|(io_latch&0xC0));
                read_buffer=*peek_ppu_memory(static_cast<std::uint16_t>(ppu-0x1000));
            } else read_buffer=*peek_ppu_memory(ppu);
            advance_address(); io_latch=value; return value;
        }
        default: return io_latch;
        }
    }

    void write(std::uint16_t cpu, std::uint8_t value) override {
        if (cpu>=0x8000) {
            // ROM bytes are immutable; these writes reach the mapper only.
            this->writes.emplace_back(cpu,value);
            if ((value&0x80)!=0) { mapper_latch=mapper_bits=0; mapper[0]|=0x0C; }
            else {
                mapper_latch|=static_cast<std::uint8_t>((value&1)<<mapper_bits);
                if (++mapper_bits==5) {
                    mapper[(cpu>>13)&3]=mapper_latch;
                    mapper_latch=mapper_bits=0;
                }
            }
            const auto mode=(mapper[0]>>2)&3;
            this->mapped=static_cast<std::uint8_t>(mode<2 ? mapper[3]&6 : mode==2 ? 0 : mapper[3]&7);
            return;
        }
        CpuBus::write(cpu,value);
        if (cpu==0x4014) {
            for (unsigned i=0;i<256;++i)
                store_oam(static_cast<std::uint8_t>(oam_address+i),this->read(static_cast<std::uint16_t>((value<<8)+i)));
            return;
        }
        if (cpu<0x2000 || cpu>=0x4000) return;
        io_latch=value;
        switch (cpu&7) {
        case 0:
            control=value;
            temporary_address=static_cast<std::uint16_t>((temporary_address&0x73FF)|((value&3)<<10));
            break;
        case 1: mask=value; break;
        case 3: oam_address=value; break;
        case 4: store_oam(oam_address++,value); break;
        case 5:
            if (!second_write) {
                fine_x=value&7;
                temporary_address=static_cast<std::uint16_t>((temporary_address&0x7FE0)|(value>>3));
            } else temporary_address=static_cast<std::uint16_t>((temporary_address&0x0C1F)|((value&7)<<12)|((value&0xF8)<<2));
            second_write=!second_write; break;
        case 6:
            if (!second_write) temporary_address=static_cast<std::uint16_t>((temporary_address&0xFF)|((value&0x3F)<<8));
            else {
                temporary_address=static_cast<std::uint16_t>((temporary_address&0x7F00)|value);
                address=temporary_address;
            }
            second_write=!second_write; break;
        case 7: {
            const auto ppu=static_cast<std::uint16_t>(address&0x3FFF);
            if (ppu>=0x3F00) palette[palette_offset(ppu)]=value&0x3F;
            else if (ppu>=0x2000) ciram[nametable_offset(ppu)]=value;
            // This cartridge has CHR ROM, not writable pattern RAM.
            advance_address(); break;
        }
        default: break;
        }
    }

private:
    std::shared_ptr<const Chr> chr_;
    void advance_address() { address=static_cast<std::uint16_t>((address+((control&4) ? 32 : 1))&0x7FFF); }
    void store_oam(std::uint8_t at, std::uint8_t value) { oam[at]=(at&3)==2 ? value&0xE3 : value; }
    unsigned nametable_offset(std::uint16_t ppu) const {
        constexpr unsigned pages[4][4]={{0,0,0,0},{1,1,1,1},{0,1,0,1},{0,0,1,1}};
        return 1024*pages[mapper[0]&3][((ppu-0x2000)&0xFFF)/1024]+(ppu&0x3FF);
    }
    static unsigned palette_offset(std::uint16_t ppu) {
        unsigned offset=ppu&31;
        if ((offset&0x13)==0x10) offset&=15;
        return offset;
    }
};
