#include "audio.hpp"

#include <array>
#include <cstdint>
#include <stdexcept>

using golgo13::decomp::BootBus;
using golgo13::decomp::advance_voice_envelope;
using golgo13::decomp::load_voice_envelope_pointer;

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
        throw std::runtime_error("audio envelope state differs from ROM-derived expectation");
}

int main() {
    MemoryBus bus;
    // $A402 selects the actual higher-priority voice through this ROM table.
    for (unsigned voice=0;voice<8;++voice) {
        const auto pointer=static_cast<std::uint16_t>(0x700+24*voice);
        bus.memory[0xA444+2*voice]=static_cast<std::uint8_t>(pointer);
        bus.memory[0xA445+2*voice]=static_cast<std::uint8_t>(pointer >> 8);
    }
    // Pointer zero and its first two entries from bank $16:$A4B6/$A4CC.
    bus.memory[0xA4B6] = 0xCC;
    bus.memory[0xA4B7] = 0xA4;
    bus.memory[0xA4CC] = 0x1F;
    bus.memory[0xA4CD] = 0x01;
    bus.memory[0xA4CE] = 0x1E;
    bus.memory[0xA4CF] = 0x02;

    load_voice_envelope_pointer(bus, 0, 0xA0);
    expect(bus.memory[0x0705] == 0xCC && bus.memory[0x0706] == 0xA4);
    expect(bus.memory[0x0707] == 2 && bus.memory[0x070E] == 1);
    expect(bus.memory[0x070F] == 0x1F && bus.memory[0x06D0] == 0x1F);

    advance_voice_envelope(bus, 0); // A357: nonzero countdown decrements only.
    expect(bus.memory[0x070E] == 0 && bus.memory[0x0707] == 2);
    advance_voice_envelope(bus, 0); // A363: load the next pair.
    expect(bus.memory[0x0707] == 4 && bus.memory[0x070E] == 2);
    expect(bus.memory[0x070F] == 0x1E && bus.memory[0x06D0] == 0x1E);

    // A397 clamps the level after offset $0D attenuation. A402 prevents the
    // lower voice from replacing its active upper partner's channel shadow.
    bus.memory[0x070D] = 3;
    bus.memory[0x070F] = 0xC0;
    bus.memory[0x0760] = 1; // Voice 4 active: same APU channel as voice 0.
    bus.memory[0x06D0] = 0x55;
    load_voice_envelope_pointer(bus, 0, 0xA0);
    expect(bus.memory[0x070F] == 0xDC && bus.memory[0x06D0] == 0x55);

    // The upper voice itself can replace that shadow.
    load_voice_envelope_pointer(bus, 4, 0xA0);
    expect(bus.memory[0x06D0] == 0x1F);
}
