#include "cinematic_manager.hpp"

#include <array>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <vector>

using namespace golgo13::decomp;

namespace {
class MemoryBus final : public BootBus {
public:
    std::array<std::uint8_t, 65536> memory{};
    std::uint8_t read(std::uint16_t address) override { return memory[address]; }
    void write(std::uint16_t address, std::uint8_t value) override {
        memory[address] = value;
    }
    void wait_for_vblank() override {}
    void set_interrupts_enabled(bool) override {}
    void set_stack_pointer(std::uint8_t) override {}
};

void expect(bool value) {
    if (!value)
        throw std::runtime_error("phase-six cinematic differs from ROM logic");
}
} // namespace

int main(int argc, char** argv) {
    expect(argc == 2);
    std::ifstream input(argv[1], std::ios::binary);
    const std::vector<std::uint8_t> rom((std::istreambuf_iterator<char>(input)),
                                         std::istreambuf_iterator<char>());
    expect(rom.size() >= 16 + 8 * 16384);
    MemoryBus bus;
    for (std::uint32_t i = 0; i < 0x4000; ++i)
        bus.memory[0xC000 + i] = rom[16 + 7 * 16384 + i];
    expect(bus.memory[0xDF44] == 0xA5 && bus.memory[0xDF45] == 0x29);
    expect(bus.memory[0xE079] == 0xA2 && bus.memory[0xE8D3] == 0xAD);

    CinematicManager manager;
    manager.advance_phase_six(bus, 0);
    expect(manager.state().sequence_frame == 1 && bus.memory[0x0029] == 1);
    for (unsigned i = 0; i < 15; ++i)
        expect(bus.memory[0x0205 + i * 4] == 0xFD);
    const std::uint8_t image = bus.memory[0xDFA5];
    for (unsigned i = 0; i < 8; ++i) {
        expect(bus.memory[0x0260 + i] == bus.memory[0xDFBC + image * 8 + i]);
        expect(bus.memory[0x0268 + i] == bus.memory[0xE00C + i]);
    }
    expect(bus.memory[0x0157] == bus.memory[0xE03C]);
    expect(bus.memory[0x0238] == bus.memory[0xE014] &&
           bus.memory[0x023B] == bus.memory[0xE015]);

    auto state = manager.state();
    state.sequence_frame = 0x1F;
    manager.restore(state);
    manager.advance_phase_six(bus, 0);
    expect(bus.memory[0x0157] == bus.memory[0xE03D]);
    state = manager.state();
    state.sequence_frame = 0x30;
    state.screen_position = 0xC3;
    manager.restore(state);
    manager.advance_phase_six(bus, 0);
    expect(bus.memory[0x0038] == 0xC8 && manager.state().screen_position == 0xC8);

    state = manager.state();
    state.sequence_frame = 0x4F;
    manager.restore(state);
    manager.advance_phase_six(bus, 0);
    expect(bus.memory[0x013D] == 0x40);
    state = manager.state();
    state.sequence_frame = 0x51;
    state.palette_step = 0x4F;
    manager.restore(state);
    bus.memory[0x0140] = 0x20;
    bus.memory[0x0141] = 0x1F;
    manager.advance_phase_six(bus, 1);
    expect(bus.memory[0x013D] == 0x50 && bus.memory[0x0004] == 0x20);
    expect(bus.memory[0x0140] == 0x10 && bus.memory[0x0141] == 0x1F);
    state = manager.state();
    state.palette_step = 0x6F;
    manager.restore(state);
    manager.advance_phase_six(bus, 1);
    expect(bus.memory[0x013D] == 0x70 && bus.memory[0x0140] == 0x0F);
    expect(bus.memory[0x015F] == 0x0F);

    state = manager.state();
    state.sequence_frame = 0x8F;
    manager.restore(state);
    bus.memory[0x0260] = 0xAA;
    manager.advance_phase_six(bus, 0);
    expect(bus.memory[0x0029] == 0x90 && bus.memory[0x0260] == 0xAA);
    expect(bus.memory[0x0238] == bus.memory[0xE016] &&
           bus.memory[0x023B] == bus.memory[0xE017]);

    CinematicManager restored;
    restored.restore(manager.state());
    MemoryBus copy;
    restored.export_legacy_state(copy);
    expect(copy.memory[0x0029] == 0x90 && copy.memory[0x0038] == 0xC8);
    expect(copy.memory[0x013D] == 0x70 && copy.memory[0x0205] == 0xFD);
}
