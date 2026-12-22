#include "gameplay.hpp"

#include <array>
#include <cstdint>
#include <stdexcept>

using golgo13::decomp::BootBus;
using golgo13::decomp::GameplayCall;
using golgo13::decomp::advance_gameplay_clock;
using golgo13::decomp::advance_gameplay_phase_one;

class MemoryBus final : public BootBus {
public:
    std::array<std::uint8_t, 65536> memory{};
    std::uint8_t read(std::uint16_t address) override { return memory[address]; }
    void write(std::uint16_t address, std::uint8_t value) override { memory[address] = value; }
    void wait_for_vblank() override {}
    void set_interrupts_enabled(bool) override {}
    void set_stack_pointer(std::uint8_t) override {}
};

void expect(bool condition) {
    if (!condition)
        throw std::runtime_error("gameplay phase state differs from ROM-derived expectation");
}

class PaletteCall final : public GameplayCall {
public:
    unsigned count = 0;
    void call(BootBus& bus, std::uint16_t address) override {
        expect(address == 0xCE7E);
        expect(bus.read(0x4014) == 2); // Sprite DMA happened first.
        expect(bus.read(0x010B) == 0x80);
        ++count;
    }
};

int main() {
    MemoryBus bus;
    PaletteCall palette;
    bus.memory[0x0010] = 0xFF;
    bus.memory[0x0011] = 0x3B;
    bus.memory[0x0012] = 7;
    advance_gameplay_clock(bus);
    expect(bus.memory[0x0010] == 0 && bus.memory[0x0011] == 0 && bus.memory[0x0012] == 8);
    bus.memory[0x0011] = 0x3A;
    advance_gameplay_clock(bus);
    expect(bus.memory[0x0011] == 0x3B && bus.memory[0x0012] == 8);

    bus.memory[0x0014] = 1;
    bus.memory[0x000F] = 1;
    bus.memory[0x0019] = 0xF8;
    bus.memory[0x0018] = 3;
    bus.memory[0x0013] = 0;
    bus.memory[0x0010] = 3;
    advance_gameplay_phase_one(bus, palette);
    expect(palette.count == 0 && bus.memory[0x0014] == 1);
    expect(bus.memory[0x000F] == 0 && bus.memory[0x0018] == 4);
    expect(bus.memory[0x0019] == 0x08 && bus.memory[0x0010] == 2);
    expect(bus.memory[0x00FE] == 0 && bus.memory[0x2001] == 0);

    advance_gameplay_phase_one(bus, palette);
    expect(palette.count == 0 && bus.memory[0x0014] == 2);
    expect(bus.memory[0x010B] == 0 && bus.memory[0x0019] == 0x10);
}
