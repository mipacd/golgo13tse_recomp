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
        throw std::runtime_error("$8BB9 object animation differs at line " +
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
    expect(bus.memory[0x8BB9] == 0xA5 && bus.memory[0x8BBD] == 0xF0 &&
           bus.memory[0x8C7D] == 0x60);
    constexpr std::uint8_t first_block[] = {
        0xB0, 0, 0x35, 0x44, 0xBC, 1, 0x3D, 0x7F, 2, 2, 4, 4
    };
    for (unsigned i = 0; i < 12; ++i)
        expect(bus.memory[0x9A2A + i] == first_block[i]);
}

void setup(MemoryBus& bus, std::uint16_t visual) {
    bus.memory[0x005C] = 0;
    bus.memory[0x005D] = 3;
    bus.memory[0x0070] = static_cast<std::uint8_t>(visual);
    bus.memory[0x0071] = static_cast<std::uint8_t>(visual >> 8);
}
}

int main(int argc, char** argv) {
    expect(argc == 2);
    MemoryBus bus;
    load_bank_three(bus, argv[1]);
    setup(bus, 0x9A2A);
    bus.memory[0x0408] = 0x7E;
    bus.memory[0x040A] = 3;
    EncounterManager animation;
    animation.import_legacy_state(bus);
    animation.advance_object_animation(bus, 1);
    expect(bus.memory[0x0408] == 0x7E && bus.memory[0x040A] == 3 &&
           bus.memory[0x0301] == 0);
    animation.advance_object_animation(bus, 2);
    expect(bus.memory[0x0408] == 0 && bus.memory[0x0409] == 1 &&
           bus.memory[0x0301] == 0xB4 && bus.memory[0x0305] == 0xB6);
    expect(bus.memory[0x040A] == 0 && bus.memory[0x040B] == 1 &&
           bus.memory[0x0309] == 0xBE && bus.memory[0x0000] == 2);

    EncounterManager resumed;
    resumed.restore(animation.state());
    MemoryBus copy;
    resumed.export_legacy_state(copy);
    expect(copy.memory[0x0070] == 0x2A && copy.memory[0x0071] == 0x9A &&
           copy.memory[0x0408] == 0 && copy.memory[0x0409] == 1 &&
           copy.memory[0x040A] == 0 && copy.memory[0x040B] == 1);

    MemoryBus high_state;
    load_bank_three(high_state, argv[1]);
    setup(high_state, 0x9A2A);
    high_state.memory[0x0418] = 5;
    high_state.memory[0x0408] = 0x7E;
    EncounterManager paused;
    paused.import_legacy_state(high_state);
    paused.advance_object_animation(high_state, 2);
    expect(high_state.memory[0x0408] == 0x7E && high_state.memory[0x0301] == 0);

    MemoryBus second_only;
    load_bank_three(second_only, argv[1]);
    setup(second_only, 0x9A2A + 3 * 12);
    second_only.memory[0x040A] = 3;
    EncounterManager second;
    second.import_legacy_state(second_only);
    second.advance_object_animation(second_only, 2);
    expect(second_only.memory[0x0408] == 0 && second_only.memory[0x040A] == 0 &&
           second_only.memory[0x040B] == 1 && second_only.memory[0x0309] == 0x52);

    MemoryBus busy_state;
    load_bank_three(busy_state, argv[1]);
    setup(busy_state, 0x9A2A);
    busy_state.memory[0x0418] = 1;
    busy_state.memory[0x040A] = 3;
    EncounterManager busy;
    busy.import_legacy_state(busy_state);
    busy.advance_object_animation(busy_state, 2);
    expect(busy_state.memory[0x040A] == 3 && busy_state.memory[0x0309] == 0);

    MemoryBus zeros;
    setup(zeros, 0x1000);
    zeros.memory[0x1000] = 0x20;
    zeros.memory[0x1004] = 0xFF;
    zeros.memory[0x1007] = 1;
    zeros.memory[0x1008] = 0;
    zeros.memory[0x1009] = 2;
    EncounterManager skip_zero;
    skip_zero.import_legacy_state(zeros);
    skip_zero.advance_object_animation(zeros, 2);
    expect(zeros.memory[0x0409] == 2 && zeros.memory[0x0301] == 0x28 &&
           zeros.memory[0x0305] == 0x2A);

    MemoryBus terminal;
    setup(terminal, 0x1000);
    terminal.memory[0x1000] = 0x20;
    terminal.memory[0x1004] = 0xFF;
    terminal.memory[0x1007] = 0xFF;
    terminal.memory[0x0408] = 0xFE;
    EncounterManager stop_at_ff;
    stop_at_ff.import_legacy_state(terminal);
    stop_at_ff.advance_object_animation(terminal, 2);
    expect(terminal.memory[0x0408] == 0xFF && terminal.memory[0x0409] == 0 &&
           terminal.memory[0x0301] == 0);

    MemoryBus second_zero;
    setup(second_zero, 0x1000);
    second_zero.memory[0x1000] = 0xFF;
    second_zero.memory[0x1004] = 0x30;
    second_zero.memory[0x100A] = 1;
    second_zero.memory[0x100B] = 0;
    EncounterManager skip_second_zero;
    skip_second_zero.import_legacy_state(second_zero);
    skip_second_zero.advance_object_animation(second_zero, 2);
    expect(second_zero.memory[0x040B] == 0 && second_zero.memory[0x0309] == 0x30);
}
