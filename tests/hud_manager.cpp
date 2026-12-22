#include "hud_manager.hpp"

#include <array>
#include <cstdint>
#include <fstream>
#include <stdexcept>

using namespace golgo13::decomp;

namespace {
void expect(bool okay) {
    if (!okay)
        throw std::runtime_error("$C929 HUD translation differs from ROM logic");
}

class MemoryBus final : public BootBus {
public:
    std::array<std::uint8_t, 65536> memory{};
    std::uint8_t read(std::uint16_t address) override { return memory[address]; }
    void write(std::uint16_t address, std::uint8_t value) override { memory[address] = value; }
    void wait_for_vblank() override {}
    void set_interrupts_enabled(bool) override {}
    void set_stack_pointer(std::uint8_t) override {}
};

void load_fixed_bank(MemoryBus& bus, const char* path) {
    std::ifstream rom(path, std::ios::binary);
    expect(static_cast<bool>(rom));
    rom.seekg(16 + 7 * 16384);
    rom.read(reinterpret_cast<char*>(bus.memory.data() + 0xC000), 16384);
    expect(rom.gcount() == 16384);
    expect(bus.memory[0xC929] == 0xA5 && bus.memory[0xC92B] == 0xC9);
    constexpr std::uint8_t first_template[] = {
        0x0C, 0xFE, 0, 0x2C, 0x0C, 0xFE, 0, 0x24,
        0x0C, 0xFE, 0, 0x1C, 0x0C, 0xE2, 0, 0x10
    };
    for (unsigned i = 0; i < 16; ++i)
        expect(bus.memory[0xC9B9 + i] == first_template[i]);
}
}

int main(int argc, char** argv) {
    expect(argc == 2);
    MemoryBus bus;
    load_fixed_bank(bus, argv[1]);
    bus.memory[0x0038] = 123;
    HudManager hud;
    hud.import_legacy_state(bus);
    hud.advance(bus, 6, 0, 42);
    expect(bus.memory[0x02E0] == 0x0C && bus.memory[0x02E1] == 0xEA &&
           bus.memory[0x02E5] == 0xE8 && bus.memory[0x02E9] == 0xE6 &&
           bus.memory[0x02ED] == 0xE2);
    expect(bus.memory[0x0000] == 3 && bus.memory[0x0001] == 2 &&
           bus.memory[0x0002] == 1 && bus.memory[0x0003] == 0xF9 &&
           bus.memory[0x0004] == 0 && bus.memory[0x0005] == 0);

    hud.advance(bus, 6, 1, 42);
    expect(bus.memory[0x02F0] == 0x18 && bus.memory[0x02F1] == 0xE8 &&
           bus.memory[0x02F5] == 0xEC && bus.memory[0x02F9] == 0xFE &&
           bus.memory[0x02FD] == 0xE0);
    expect(bus.memory[0x0000] == 2 && bus.memory[0x0001] == 4 &&
           bus.memory[0x0002] == 0 && bus.memory[0x0003] == 0xF8);

    hud.advance(bus, 0x10, 0, 0);
    expect(bus.memory[0x02E0] == 0x0C && bus.memory[0x02E3] == 0x2C &&
           bus.memory[0x02EC] == 0x0C && bus.memory[0x02EF] == 0x10);
    hud.advance(bus, 0x30, 1, 42);
    expect(bus.memory[0x02F0] == 0x18 && bus.memory[0x02F3] == 0x2C);

    const HudState saved = hud.snapshot();
    HudManager resumed;
    resumed.restore(saved);
    MemoryBus restored;
    resumed.export_legacy_state(restored);
    expect(restored.memory[0x0038] == 123 && restored.memory[0x0039] == 0 &&
           restored.memory[0x02E1] == bus.memory[0x02E1] &&
           restored.memory[0x02F1] == bus.memory[0x02F1]);
    const auto before = bus.memory;
    hud.advance(bus, 7, 0, 42);
    expect(bus.memory == before);

    // $C1A9 wraps its hundreds counter, then $C994 preserves the carry
    // from ASL when selecting the hundreds tile.
    MemoryBus large;
    load_fixed_bank(large, argv[1]);
    large.memory[0x0038] = 0xFF;
    large.memory[0x0039] = 0xFF;
    HudManager large_hud;
    large_hud.import_legacy_state(large);
    large_hud.advance(large, 6, 0, 0);
    expect(large.memory[0x0002] == 143 && large.memory[0x02E9] == 3 &&
           large.memory[0x02E5] == 0xEA && large.memory[0x02E1] == 0xEE);
}
