#include "encounter_manager.hpp"

#include <array>
#include <cstdint>
#include <fstream>
#include <stdexcept>
#include <string>

using namespace golgo13::decomp;

namespace {
void expect_at(bool okay, int line) {
    if (!okay)
        throw std::runtime_error("$893D/$8D0C animation differs at line " +
                                 std::to_string(line));
}
#define expect(condition) expect_at((condition), __LINE__)

class MemoryBus final : public BootBus {
public:
    std::array<std::uint8_t, 65536> memory{};
    std::uint8_t read(std::uint16_t address) override { return memory[address]; }
    void write(std::uint16_t address, std::uint8_t value) override { memory[address] = value; }
    void wait_for_vblank() override {}
    void set_interrupts_enabled(bool) override {}
    void set_stack_pointer(std::uint8_t) override {}
};

void load_bank_three(MemoryBus& bus, const char* path) {
    std::ifstream rom(path, std::ios::binary);
    expect(static_cast<bool>(rom));
    rom.seekg(16 + 3 * 16384);
    rom.read(reinterpret_cast<char*>(bus.memory.data() + 0x8000), 16384);
    expect(rom.gcount() == 16384);
    expect(bus.memory[0x893D] == 0xA5 && bus.memory[0x894F] == 0x4C &&
           bus.memory[0x8D0C] == 0xAC && bus.memory[0x8D53] == 0x20 &&
           bus.memory[0x8D56] == 0x20);
    expect(bus.memory[0x8EBD] == 0xC5 && bus.memory[0x8EBE] == 0x8E &&
           bus.memory[0x8EC1] == 0xDF && bus.memory[0x8EC2] == 0x8E);
}

void setup(MemoryBus& bus) {
    bus.memory[0x005C] = 0;
    bus.memory[0x005D] = 3;
    bus.memory[0x006E] = 0;
    bus.memory[0x006F] = 0x11;
    bus.memory[0x0408] = 9;
    bus.memory[0x0409] = 8;
    bus.memory[0x040A] = 7;
    bus.memory[0x040B] = 6;
}
}

int main(int argc, char** argv) {
    expect(argc == 2);
    MemoryBus bus;
    load_bank_three(bus, argv[1]);
    setup(bus);
    bus.memory[0x1100] = 0x44;
    bus.memory[0x1101] = 0;
    bus.memory[0x1102] = 0;
    EncounterManager animation;
    animation.import_legacy_state(bus);
    animation.begin_scripted_animation(bus);
    expect(bus.memory[0x0418] == 5 && bus.memory[0x032D] == 0xFF &&
           bus.memory[0x0408] == 0 && bus.memory[0x0409] == 0 &&
           bus.memory[0x040A] == 0 && bus.memory[0x040B] == 0);
    expect(bus.memory[0x0056] == 0xC5 && bus.memory[0x0057] == 0x8E &&
           bus.memory[0x0058] == 0xDF && bus.memory[0x0059] == 0x8E);
    expect(bus.memory[0x0301] == 0xB4 && bus.memory[0x0305] == 0xB6 &&
           bus.memory[0x0309] == 0xBC && bus.memory[0x041B] == 0);

    EncounterManager resumed;
    resumed.restore(animation.state());
    MemoryBus copy;
    resumed.export_legacy_state(copy);
    expect(copy.memory[0x0056] == 0xC5 && copy.memory[0x0057] == 0x8E &&
           copy.memory[0x0058] == 0xDF && copy.memory[0x0059] == 0x8E &&
           copy.memory[0x006E] == 0 && copy.memory[0x006F] == 0x11 &&
           copy.memory[0x0418] == 5);

    // The 6502 Y index wraps when the program offset is $FE. Both $48 and
    // other unmatched controls enter the same state-five initializer.
    MemoryBus wrap;
    load_bank_three(wrap, argv[1]);
    setup(wrap);
    wrap.memory[0x041B] = 0xFE;
    wrap.memory[0x11FF] = 1;
    wrap.memory[0x1100] = 1;
    EncounterManager wrapped_animation;
    wrapped_animation.import_legacy_state(wrap);
    wrapped_animation.begin_scripted_animation(wrap);
    expect(wrap.memory[0x0056] == 0xDA && wrap.memory[0x0057] == 0x8E &&
           wrap.memory[0x0058] == 0xE6 && wrap.memory[0x0059] == 0x8E &&
           wrap.memory[0x041B] == 0xFE);
}
