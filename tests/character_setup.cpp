#include "sprite_motion.hpp"
#include "gameplay.hpp"

#include <array>
#include <cstdint>
#include <fstream>
#include <stdexcept>
#include <vector>

using namespace golgo13::decomp;

namespace {
void expect(bool okay) {
    if (!okay)
        throw std::runtime_error("$F4B8 character setup differs from ROM routine");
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

class Calls final : public GameplayCall {
public:
    std::vector<std::uint16_t> addresses;
    void call(BootBus&, std::uint16_t address) override { addresses.push_back(address); }
};

void load_fixed_bank(MemoryBus& bus, const char* path) {
    std::ifstream rom(path, std::ios::binary);
    expect(static_cast<bool>(rom));
    rom.seekg(16 + 7 * 16384);
    rom.read(reinterpret_cast<char*>(bus.memory.data() + 0xC000), 16384);
    expect(rom.gcount() == 16384);
    expect(bus.memory[0xF4B8] == 0xA9 && bus.memory[0xF4BE] == 0xA0);
    expect(bus.memory[0xF538] == 0xB0 && bus.memory[0xF5C5] == 0xB0);
}

MemoryBus setup_bus(const char* path, std::uint8_t room_code) {
    MemoryBus bus;
    load_fixed_bank(bus, path);
    bus.memory[0x800B] = static_cast<std::uint8_t>(room_code << 4);
    bus.memory[0x0030] = 9;
    bus.memory[0x0031] = 8;
    bus.memory[0x0037] = 7;
    for (std::uint16_t address = 0x0238; address < 0x0268; ++address)
        bus.memory[address] = 0xA5;
    return bus;
}
}

int main(int argc, char** argv) {
    expect(argc == 2);
    Calls calls;
    MemoryBus code_zero = setup_bus(argv[1], 0);
    SpriteMotionManager sprites;
    sprites.import_legacy_state(code_zero);
    sprites.initialize_character(code_zero, 0x8009, 0x23);
    expect(calls.addresses.empty());
    expect(code_zero.memory[0x0013] == 0 && code_zero.memory[0x0030] == 0 &&
           code_zero.memory[0x0031] == 0 && code_zero.memory[0x0037] == 0);
    expect(code_zero.memory[0x0238] == 0x21 && code_zero.memory[0x0239] == 2 &&
           code_zero.memory[0x023A] == 0 && code_zero.memory[0x023B] == 0x38);
    expect(code_zero.memory[0x023C] == 0x21 && code_zero.memory[0x023D] == 4 &&
           code_zero.memory[0x023E] == 0 && code_zero.memory[0x023F] == 0x40);
    expect(code_zero.memory[0x0240] == 0xA5 && code_zero.memory[0x0032] == 1);

    MemoryBus code_one = setup_bus(argv[1], 1);
    sprites.import_legacy_state(code_one);
    sprites.initialize_character(code_one, 0x8009, 0x23);
    expect(code_one.memory[0x0013] == 1 && code_one.memory[0x0238] == 0x20 &&
           code_one.memory[0x023B] == 0x30);
    for (std::uint16_t address = 0x023A; address <= 0x024A; address += 4)
        expect(code_one.memory[address] == 0);
    expect(code_one.memory[0x024E] == 0xA5);

    MemoryBus code_two = setup_bus(argv[1], 2);
    sprites.import_legacy_state(code_two);
    sprites.initialize_character(code_two, 0x8009, 0x23);
    expect(code_two.memory[0x0013] == 2 && code_two.memory[0x0238] == 0x20 &&
           code_two.memory[0x0239] == 0 && code_two.memory[0x023B] == 0x38);
    expect(code_two.memory[0x023C] == 0x20 && code_two.memory[0x023D] == 2 &&
           code_two.memory[0x023F] == 0x40 && code_two.memory[0x0240] == 0xA5);

    MemoryBus code_three = setup_bus(argv[1], 3);
    sprites.import_legacy_state(code_three);
    sprites.initialize_character(code_three, 0x8009, 0x23);
    for (std::uint16_t address = 0x023A; address <= 0x0256; address += 4)
        expect(code_three.memory[address] == 0);
    expect(code_three.memory[0x025A] == 0xA5);

    MemoryBus code_four = setup_bus(argv[1], 4);
    sprites.import_legacy_state(code_four);
    sprites.initialize_character(code_four, 0x8009, 0x23);
    expect(calls.addresses.empty());
    expect(code_four.memory[0x0013] == 4 && code_four.memory[0x0037] == 0);
    for (std::uint16_t offset = 0; offset < 0x4C; ++offset)
        expect(code_four.memory[0x0238 + offset] ==
               code_four.memory[0xD3EF + offset]);

    SpriteMotionState second_template = sprites.snapshot();
    second_template.animation_state = 1;
    sprites.restore(second_template);
    sprites.load_character_template(code_four);
    for (std::uint16_t offset = 0; offset < 0x4C; ++offset)
        expect(code_four.memory[0x0238 + offset] ==
               code_four.memory[0xD43B + offset]);

    // Five additions pass through a carry at the fourth ADC: X=$7D.
    second_template.animation_state = 5;
    sprites.restore(second_template);
    sprites.load_character_template(code_four);
    for (std::uint16_t offset = 0; offset < 0x4C; ++offset)
        expect(code_four.memory[0x0238 + offset] ==
               code_four.memory[0xD3EF + static_cast<std::uint8_t>(0x7D + offset)]);

    const SpriteMotionState saved = sprites.snapshot();
    SpriteMotionManager resumed;
    resumed.restore(saved);
    MemoryBus copy;
    resumed.export_legacy_state(copy);
    expect(copy.memory[0x0013] == 4 && copy.memory[0x0037] == 5);
    for (std::uint16_t address = 0x0238; address < 0x0284; ++address)
        expect(copy.memory[address] == code_four.memory[address]);
}
