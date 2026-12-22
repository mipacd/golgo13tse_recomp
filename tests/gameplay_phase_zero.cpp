#include "gameplay.hpp"

#include <array>
#include <cstdint>
#include <stdexcept>

using golgo13::decomp::BootBus;
using golgo13::decomp::GameplayCall;
using golgo13::decomp::PhaseZeroResult;
using golgo13::decomp::advance_gameplay_phase_zero;

class MemoryBus final : public BootBus {
public:
    std::array<std::uint8_t, 65536> memory{};
    unsigned sprite_dmas = 0;
    unsigned status_reads = 0;
    std::uint8_t read(std::uint16_t address) override {
        if (address == 0x2002) ++status_reads;
        return memory[address];
    }
    void write(std::uint16_t address, std::uint8_t value) override {
        memory[address] = value;
        if (address == 0x4014) ++sprite_dmas;
    }
    void wait_for_vblank() override {}
    void set_interrupts_enabled(bool) override {}
    void set_stack_pointer(std::uint8_t) override {}
};

void expect(bool condition) {
    if (!condition)
        throw std::runtime_error("phase-zero state differs from ROM-derived expectation");
}

class SelectorCall final : public GameplayCall {
public:
    unsigned calls = 0;
    void call(BootBus&, std::uint16_t address) override {
        expect(address == 0xFD61);
        ++calls;
    }
};

int main() {
    MemoryBus normal;
    SelectorCall selector;
    expect(advance_gameplay_phase_zero(normal, selector) == PhaseZeroResult::Waiting);
    expect(normal.memory[0x0106] == 3 && normal.memory[0x0014] == 0);
    expect(normal.memory[0x00F8] == 0x1F && normal.memory[0x00FB] == 0);
    expect(normal.memory[0x00F9] == 0x1F && normal.sprite_dmas == 2);
    expect(normal.status_reads == 2 && selector.calls == 0);

    // Next call follows the $0106>=3 branch, initializes room zero, and
    // queues command zero. Its X-save side effect is $F0 at $0118.
    normal.memory[0x8009] = 0xE3;
    normal.memory[0x800A] = 0x81;
    normal.memory[0x800B] = 0x40;
    normal.memory[0x800C] = 0x22;
    normal.memory[0x800D] = 0x15;
    normal.memory[0x800E] = 0x01;
    expect(advance_gameplay_phase_zero(normal, selector) == PhaseZeroResult::Initialized);
    expect(normal.memory[0x0014] == 1 && normal.memory[0x000F] == 0x10);
    expect(normal.memory[0x002C] == 0x09 && normal.memory[0x002D] == 0x80);
    expect(normal.memory[0x06E0] == 1 && normal.memory[0x06E1] == 0);
    expect(normal.memory[0x0118] == 0xF0 && normal.sprite_dmas == 2);

    MemoryBus special;
    special.memory[0x012A] = 3;
    special.memory[0x010B] = 0x1F; // Bit 2 is ignored by the check.
    special.memory[0x010C] = 0x53;
    expect(advance_gameplay_phase_zero(special, selector) == PhaseZeroResult::Waiting);
    expect(special.memory[0x0106] == 1 && special.memory[0x00F9] == 0x0F);
    expect(selector.calls == 0);
    expect(advance_gameplay_phase_zero(special, selector) == PhaseZeroResult::Waiting);
    expect(selector.calls == 0); // Selector one is handled by SetupMenuManager.
    expect(special.memory[0x0106] == 1 && special.memory[0x02D8] == 0x70);
}
