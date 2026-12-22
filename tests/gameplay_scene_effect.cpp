#include "gameplay.hpp"

#include <array>
#include <cstdint>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>

using golgo13::decomp::BootBus;
using golgo13::decomp::GameplayCall;
using golgo13::decomp::advance_phase_two_scene_effect;

#define expect(condition) do { \
    if (!(condition)) throw std::runtime_error("scene effect assertion at line " + std::to_string(__LINE__)); \
} while (false)

class MemoryBus final : public BootBus {
public:
    std::array<std::uint8_t, 65536> memory{};
    std::vector<std::uint16_t> reads;
    std::vector<std::uint8_t> ppu_data;
    std::vector<std::uint8_t> prg_bank_bits;
    std::uint8_t read(std::uint16_t address) override {
        reads.push_back(address);
        return memory[address];
    }
    void write(std::uint16_t address, std::uint8_t value) override {
        memory[address] = value;
        if (address == 0x2007) ppu_data.push_back(value);
        if (address == 0xFFFF) prg_bank_bits.push_back(value);
    }
    void wait_for_vblank() override {}
    void set_interrupts_enabled(bool) override {}
    void set_stack_pointer(std::uint8_t) override {}
};

class EffectCalls final : public GameplayCall {
public:
    std::vector<std::uint16_t> addresses;
    void call(BootBus&, std::uint16_t address) override { addresses.push_back(address); }
};

int main(int argc, char** argv) {
    expect(argc == 2);
    MemoryBus bus;
    EffectCalls calls;
    std::ifstream rom(argv[1], std::ios::binary);
    expect(static_cast<bool>(rom));
    rom.seekg(16 + 3 * 16384); // $DA0A maps PRG bank three at $8000.
    rom.read(reinterpret_cast<char*>(bus.memory.data() + 0x8000), 16384);
    expect(rom.gcount() == 16384);
    rom.seekg(16 + 0x1D * 4096);
    rom.read(reinterpret_cast<char*>(bus.memory.data() + 0xD000), 4096);
    expect(rom.gcount() == 4096);

    // Primary effect 1: $DA0A maps its bank-three pointer table before the
    // RAM stub at $0005 uploads the selected PPU stream.
    bus.memory[0x0405] = 1;
    bus.memory[0x0438] = 0x80;
    bus.memory[0x0202] = 0x03;
    bus.memory[0x02FE] = 0x03;
    advance_phase_two_scene_effect(bus, calls);
    expect(calls.addresses.empty());
    expect(bus.ppu_data.size() == 0x440 + 17 + 3);
    expect(bus.ppu_data[0] == 0x6B && bus.ppu_data[0x3FF] == 0x6B);
    expect(bus.ppu_data[0x400] == 0xFF && bus.ppu_data[0x43F] == 0xFF);
    expect(bus.ppu_data[0x440] == 0xA1);
    expect(bus.ppu_data[bus.ppu_data.size() - 3] == 0x80 &&
           bus.ppu_data[bus.ppu_data.size() - 2] == 0x82 &&
           bus.ppu_data.back() == 0x93);
    expect(bus.prg_bank_bits == std::vector<std::uint8_t>({3, 1, 0, 0, 0}));
    for (std::uint16_t i = 0; i < 8; ++i)
        if (i != 0 && i != 1 && i != 3 && i != 4) // $05/$06 and $08/$09 are reused.
            expect(bus.memory[0x0005 + i] == bus.memory[0xDA45 + i]);
    expect(bus.memory[0x0008] == 0x46 && bus.memory[0x0009] == 0x83);
    expect(bus.memory[0x0005] == 0xFD && bus.memory[0x0006] == 0xD8);
    expect(bus.memory[0x0000] == 0xB5 && bus.memory[0x0001] == 0xDA);
    expect(bus.memory[0x0438] == 0x81 && bus.memory[0x0439] == 0x24);
    expect(bus.memory[0x043A] == 0x28 && bus.memory[0x014F] == 0x0F);
    for (std::uint16_t address = 0x0150; address <= 0x0153; ++address)
        expect(bus.memory[address] == 0x0F);
    expect(bus.memory[0x0202] == 0x23 && bus.memory[0x02FE] == 0x23);
    for (std::uint16_t i = 0; i < 0x30; ++i)
        expect(bus.memory[0x0280 + i] == bus.memory[0xDAD7 + i]);

    bus.memory[0x00FE] = 0x01;
    bus.memory[0x00FF] = 0x84;
    advance_phase_two_scene_effect(bus, calls);
    expect(bus.memory[0x0438] == 0x82 && bus.memory[0x00FE] == 0x19);
    expect(bus.memory[0x2001] == 0x19 && bus.memory[0x00FF] == 0x80);

    bus.memory[0x043A] = 2;
    advance_phase_two_scene_effect(bus, calls);
    expect(bus.memory[0x043A] == 1 && bus.memory[0x0439] == 0x24);
    advance_phase_two_scene_effect(bus, calls);
    expect(bus.memory[0x0439] == 0x20);
    expect(bus.memory[0x043A] == bus.memory[0xDAB6 + 0x20]);
    expect(bus.memory[0x0151] == bus.memory[0xDAB6 + 0x1F]);
    expect(bus.memory[0x0152] == bus.memory[0xDAB6 + 0x1E]);
    expect(bus.memory[0x014F] == bus.memory[0xDAB6 + 0x1D]);

    // The final schedule group removes both render bits, clears an OAM
    // attribute bit, hides twelve sprites, and enters the scene-reset tail.
    bus.memory[0x0439] = 4;
    bus.memory[0x043A] = 1;
    bus.memory[0x002C] = 0x09;
    bus.memory[0x002D] = 0x80;
    bus.memory[0x800B] = 0x40; // Room-code-four $F4B8 route copies $D3EF.
    bus.memory[0x0202] = 0xFF;
    bus.memory[0x02FE] = 0xFF;
    advance_phase_two_scene_effect(bus, calls);
    expect(bus.memory[0x0438] == 0 && bus.memory[0x00FE] == 0x18);
    expect(bus.memory[0x00FF] == 0x80 && bus.memory[0x0202] == 0xDF);
    expect(bus.memory[0x02FE] == 0xDF && bus.memory[0x0280] == 0xF0);
    expect(bus.memory[0x02AC] == 0xF0 && calls.addresses.empty());
    expect(bus.memory[0x0238] == bus.memory[0xD3EF]);

    // Secondary effect 2 exposes a separate pointer table and counts only
    // on frames where the gameplay clock's low bit is clear.
    calls.addresses.clear();
    bus.memory[0x00FE] = 1;
    bus.memory[0x00FF] = 0x80;
    bus.memory[0x0405] = 2;
    bus.memory[0x0438] = 0;
    const auto ppu_before_secondary = bus.ppu_data.size();
    advance_phase_two_scene_effect(bus, calls);
    expect(calls.addresses.empty());
    expect(bus.ppu_data.size() == ppu_before_secondary + 0x440 + 72);
    expect(bus.prg_bank_bits.size() == 20); // $C4EB maps/restores bank two.
    expect(bus.memory[0x0008] == 0x7B && bus.memory[0x0009] == 0x84);
    expect(bus.memory[0x0005] == 7 && bus.memory[0x0006] == 0);
    expect(bus.memory[0x0438] == 1 && bus.memory[0x043A] == 0x96);
    expect(bus.memory[0x014F] == 0x20);
    advance_phase_two_scene_effect(bus, calls);
    expect(bus.memory[0x0438] == 2 && bus.memory[0x00FE] == 0x09);
    bus.memory[0x0010] = 1;
    bus.memory[0x043A] = 1;
    advance_phase_two_scene_effect(bus, calls);
    expect(bus.memory[0x043A] == 1 && bus.memory[0x0438] == 2);
    bus.memory[0x0010] = 2;
    advance_phase_two_scene_effect(bus, calls);
    expect(bus.memory[0x0438] == 0x80 && bus.memory[0x0405] == 0);
    expect(bus.memory[0x00FE] == 1 && bus.memory[0x00FF] == 0x80);
}
