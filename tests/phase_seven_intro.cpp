#include "sprite_motion.hpp"

#include <array>
#include <cstdint>
#include <fstream>
#include <stdexcept>

using namespace golgo13::decomp;

namespace {

void expect(bool value) {
    if (!value)
        throw std::runtime_error("phase-seven intro differs from ROM flow");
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

void load_fixed_d_bank(MemoryBus& bus, const char* path) {
    std::ifstream rom(path, std::ios::binary);
    expect(static_cast<bool>(rom));
    rom.seekg(16 + 0x1D * 4096);
    rom.read(reinterpret_cast<char*>(bus.memory.data() + 0xD000), 4096);
    expect(rom.gcount() == 4096);
    expect(bus.memory[0xD32D] == 0xA5 && bus.memory[0xD3A4] == 0xA5);
}

void check_case(const char* rom, std::uint8_t timer, std::uint8_t held,
                std::uint8_t initial_animation, std::uint8_t expected_timer,
                std::uint8_t expected_animation, std::uint8_t expected_step) {
    MemoryBus bus;
    load_fixed_d_bank(bus, rom);
    bus.memory[0x0030] = 0;
    bus.memory[0x0031] = timer;
    bus.memory[0x0037] = initial_animation;
    for (std::uint16_t offset = 0; offset < 0x4C; ++offset)
        bus.memory[0x0238 + offset] = 0xAA;
    SpriteMotionManager sprites;
    sprites.import_legacy_state(bus);
    sprites.advance_phase_seven_intro(bus, held);
    expect(sprites.state().work_31 == expected_timer);
    expect(sprites.state().animation_state == expected_animation);
    expect(sprites.state().scene_step == expected_step);
    expect(bus.memory[0x0030] == expected_step && bus.memory[0x0031] == expected_timer);
    expect(bus.memory[0x0037] == expected_animation);
    for (std::uint16_t offset = 0; offset < 0x4C; ++offset) {
        const std::uint8_t expected = expected_step == 0
            ? bus.memory[0xD3EF + expected_animation * 0x4C + offset] : 0xAA;
        expect(bus.memory[0x0238 + offset] == expected);
    }
    MemoryBus restored;
    sprites.export_legacy_state(restored);
    expect(restored.memory[0x0030] == expected_step);
    expect(restored.memory[0x0031] == expected_timer);
    expect(restored.memory[0x0037] == expected_animation);
    expect(restored.memory[0x0238] == bus.memory[0x0238]);
}

} // namespace

int main(int argc, char** argv) {
    expect(argc == 2);
    check_case(argv[1], 0, 0, 2, 0, 2, 0);         // Wait for A.
    check_case(argv[1], 0, 1, 0, 1, 0, 0);         // A begins the sequence.
    check_case(argv[1], 0x0D, 0, 0, 0x0E, 1, 0); // Second template.
    check_case(argv[1], 0x1B, 0, 1, 0x1C, 2, 0); // Third template.
    check_case(argv[1], 0x29, 0, 2, 0x2A, 3, 1); // Advance stage.
    check_case(argv[1], 0xFF, 0, 3, 0, 0, 0);    // Eight-bit wrap.
    check_case(argv[1], 0, 0, 3, 0, 3, 1);       // Preserved prior selector.
}
