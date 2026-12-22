#include "gameplay.hpp"

#include <array>
#include <cstdint>
#include <fstream>
#include <stdexcept>
#include <vector>

using golgo13::decomp::BootBus;
using golgo13::decomp::GameplayCall;
using golgo13::decomp::complete_phase_two_scene;

void expect(bool condition) {
    if (!condition)
        throw std::runtime_error("scene finish differs from ROM-derived room-zero state");
}

class MappedBus final : public BootBus {
public:
    std::array<std::uint8_t, 128 * 1024> prg{};
    std::array<std::uint8_t, 65536> memory{};
    std::uint8_t bank = 0;
    std::uint8_t serial_value = 0;
    unsigned serial_bits = 0;
    std::vector<std::uint8_t> bank_changes;
    std::vector<std::uint8_t> chr_zero_writes;
    std::vector<std::uint8_t> chr_one_writes;

    std::uint8_t read(std::uint16_t address) override {
        if (address >= 0xC000)
            return prg[7 * 16384 + address - 0xC000];
        if (address >= 0x8000)
            return prg[bank * 16384 + address - 0x8000];
        return memory[address];
    }
    void write(std::uint16_t address, std::uint8_t value) override {
        if (address == 0xFFFF) {
            serial_value |= static_cast<std::uint8_t>((value & 1) << serial_bits++);
            if (serial_bits == 5) {
                bank = static_cast<std::uint8_t>(serial_value & 7);
                bank_changes.push_back(bank);
                serial_value = 0;
                serial_bits = 0;
            }
        } else if (address == 0xBFFF) {
            chr_zero_writes.push_back(value);
        } else if (address == 0xDFFF) {
            chr_one_writes.push_back(value);
        } else {
            memory[address] = value;
        }
    }
    void wait_for_vblank() override {}
    void set_interrupts_enabled(bool) override {}
    void set_stack_pointer(std::uint8_t) override {}
};

class FinishCalls final : public GameplayCall {
public:
    std::vector<std::uint16_t> addresses;
    void call(BootBus&, std::uint16_t address) override { addresses.push_back(address); }
};

int main(int argc, char** argv) {
    expect(argc == 2);
    MappedBus bus;
    FinishCalls calls;
    std::ifstream rom(argv[1], std::ios::binary);
    expect(static_cast<bool>(rom));
    rom.seekg(16);
    rom.read(reinterpret_cast<char*>(bus.prg.data()), bus.prg.size());
    expect(rom.gcount() == static_cast<std::streamsize>(bus.prg.size()));

    bus.memory[0x0014] = 2;
    bus.memory[0x0017] = 0;
    bus.memory[0x0019] = 0x28;
    bus.memory[0x002C] = 0x09;
    bus.memory[0x002D] = 0x80;
    bus.memory[0x00F9] = 0x15;
    bus.memory[0x00FA] = 0x01;
    bus.memory[0x00FB] = 0;
    bus.memory[0x0100] = 0;
    bus.memory[0x0028] = 0xAA;
    bus.memory[0x0029] = 0xBB;
    bus.memory[0x002A] = 0xCC;
    bus.memory[0x002B] = 0xDD;
    bus.memory[0x0015] = 2;
    complete_phase_two_scene(bus, calls);

    expect(calls.addresses.empty());
    for (std::uint16_t offset = 0; offset < 0x4C; ++offset)
        expect(bus.memory[0x0238 + offset] == bus.prg[7 * 16384 + 0x13EF + offset]);
    expect(bus.bank_changes == std::vector<std::uint8_t>({2, 0}));
    expect(bus.bank == 0 && bus.memory[0x00FB] == 0);
    expect(bus.memory[0x0000] == 0x0C && bus.memory[0x0001] == 0xF7);
    expect(bus.memory[0x0002] == 0xD2 && bus.memory[0x0003] == 0xBE);
    for (std::uint16_t i = 0; i < 16; ++i) {
        expect(bus.memory[0x0140 + i] == bus.prg[2 * 16384 + 0x3B72 + i]);
        expect(bus.memory[0x0150 + i] == bus.prg[2 * 16384 + 0x3ED2 + i]);
    }
    expect(bus.memory[0x0116] == bus.memory[0x0153]);
    expect(bus.memory[0x00FD] == 0x28 && bus.memory[0x2005] == bus.memory[0x00FC]);
    for (std::uint16_t address : {0x0028, 0x0029, 0x002A, 0x002B, 0x0015})
        expect(bus.memory[address] == 0);
    expect(bus.memory[0x0014] == 7 && bus.memory[0x00FE] == 0x18);
    expect(bus.memory[0x2001] == 0x18);
    expect(bus.chr_zero_writes == std::vector<std::uint8_t>({0x15, 10, 5, 2, 1}));
    expect(bus.chr_one_writes == std::vector<std::uint8_t>({1, 0, 0, 0, 0}));
    expect(bus.memory[0x06E0] == 2 && bus.memory[0x06E1] == 6 &&
           bus.memory[0x06E2] == 0x28);
}
