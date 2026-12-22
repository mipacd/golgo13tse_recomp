#include "audio_sequence.hpp"
#include "special_transition.hpp"

#include <array>
#include <cstdint>
#include <fstream>
#include <stdexcept>

using namespace golgo13::decomp;

namespace {

void expect(bool ok) {
    if (!ok) throw std::runtime_error("special transition differs from ROM");
}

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

void load_bank(MemoryBus& bus, const char* rom_path) {
    std::ifstream rom(rom_path, std::ios::binary);
    expect(static_cast<bool>(rom));
    rom.seekg(16 + 0x1D * 4096);
    rom.read(reinterpret_cast<char*>(bus.memory.data() + 0xD000), 4096);
    expect(rom.gcount() == 4096);
    expect(bus.memory[0xDC48] == 0x20 && bus.memory[0xDC77] == 0xA9);
    expect(bus.memory[0xDE15] == 0x20 && bus.memory[0xDE88] == 0);
    expect(bus.memory[0xDCC4] == 0xD4 && bus.memory[0xDCC5] == 0xDC);
}

MemoryBus prepared(const char* rom_path) {
    MemoryBus bus;
    load_bank(bus, rom_path);
    for (unsigned i = 0; i < 33; ++i) {
        bus.memory[0x025C + i * 4] = 0x11;
        bus.memory[0x025D + i * 4] = 0xAA;
        bus.memory[0x025E + i * 4] = 0xBB;
        bus.memory[0x025F + i * 4] = 0xCC;
    }
    return bus;
}

void check_first_frame(const char* rom_path) {
    MemoryBus bus = prepared(rom_path);
    SpecialTransitionManager transition;
    AudioSequenceManager audio;
    transition.import_legacy_state(bus);
    audio.import_legacy_state(bus);
    const SpriteRecord player{0x70, 0, 0, 0x80};
    const auto result = transition.advance_fade(bus, 0, player, 0, audio);
    expect(result.timer == 1 && !result.enter_bank_two);
    expect(bus.memory[0x0035] == 1 && bus.memory[0x0004] == 0xF8 &&
           bus.memory[0x0005] == 0x20);
    expect(transition.state().template_address == 0xDCD4);
    expect(bus.memory[0x025C] == 0x61 && bus.memory[0x025D] == 0xA0 &&
           bus.memory[0x025E] == 0x03 && bus.memory[0x025F] == 0x99);
    expect(bus.memory[0x0260] == 0x62 && bus.memory[0x0262] == 0x43 &&
           bus.memory[0x0263] == 0xA1);
    expect(bus.memory[0x0264] == 0xF0 && bus.memory[0x0265] == 0xAA);
    expect(bus.memory[0x02DC] == 0xF0 && bus.memory[0x02DF] == 0xCC);
    expect(audio.state().queue_count == 0);

    MemoryBus restored;
    transition.export_legacy_state(restored);
    expect(restored.memory[0x025C] == 0x61 && restored.memory[0x025F] == 0x99);
    expect(restored.memory[0x02DC] == 0xF0);
    expect(restored.memory[0x0002] == 0xD4 && restored.memory[0x0003] == 0xDC);
}

void check_milestones(const char* rom_path) {
    MemoryBus bus = prepared(rom_path);
    SpecialTransitionManager transition;
    AudioSequenceManager audio;
    transition.import_legacy_state(bus);
    audio.import_legacy_state(bus);
    const SpriteRecord player{0x70, 0, 0, 0x80};
    auto result = transition.advance_fade(bus, 1, player, 0, audio);
    expect(result.timer == 2 && !result.enter_bank_two);
    expect(bus.memory[0x06E0] == 1 && bus.memory[0x06E1] == 0x11);
    expect(bus.memory[0x0118] == 0);

    result = transition.advance_fade(bus, 0x0F, player, 0, audio);
    expect(result.timer == 0x10 && !result.enter_bank_two);
    for (unsigned i = 0; i < 16; ++i)
        expect(bus.memory[0x0140 + i] == bus.memory[0xDE0D + (i & 3)]);
    result = transition.advance_fade(bus, 0x10, player, 2, audio);
    expect(result.timer == 0x11);
    for (unsigned i = 0; i < 16; ++i)
        expect(bus.memory[0x0140 + i] == 0x0F);

    bus.memory[0x0004] = 0x55;
    result = transition.advance_fade(bus, 0x3F, player, 0, audio);
    expect(result.timer == 0x40 && result.enter_bank_two);
    expect(bus.memory[0x0004] == 0x55); // Completion skips template setup.
    expect(bus.memory[0x025C] == 0xF0 && bus.memory[0x02DC] == 0xF0);
}

void check_formation(const char* rom_path) {
    MemoryBus bus = prepared(rom_path);
    SpecialTransitionManager transition;
    AudioSequenceManager audio;
    transition.import_legacy_state(bus);
    audio.import_legacy_state(bus);

    auto result = transition.advance_formation(bus, 0, 0, audio);
    expect(result.timer == 1 && !result.enter_bank_two);
    expect(bus.memory[0x0000] == 1);
    expect(bus.memory[0x025C] == 0xDF && bus.memory[0x025D] == 0x82 &&
           bus.memory[0x025E] == 0x03 && bus.memory[0x025F] == 0xB9);
    expect(bus.memory[0x0260] == 0xDF && bus.memory[0x0261] == 0x84 &&
           bus.memory[0x0263] == 0xC1);
    expect(bus.memory[0x028C] == 0xF0); // 13th sprite is still hidden.
    expect(audio.state().queue_count == 0);

    result = transition.advance_formation(bus, 0x2F, 2, audio);
    expect(result.timer == 0x30 && !result.enter_bank_two);
    expect(bus.memory[0x025C] == 0xC0 && bus.memory[0x025F] == 0xC8);
    expect(bus.memory[0x028C] != 0xF0); // Expanded to 18 sprites.
    expect(bus.memory[0x06E0] == 1 && bus.memory[0x06E1] == 0x0E);
    expect(bus.memory[0x0118] == 0xE0);
    for (unsigned i = 0; i < 16; ++i)
        expect(bus.memory[0x0140 + i] == 0x0F);

    result = transition.advance_formation(bus, 0x38, 0, audio);
    expect(result.timer == 0x39);
    expect(bus.memory[0x028C] == 0xF0); // Returned to 12 sprites.
    for (unsigned i = 0; i < 16; ++i)
        expect(bus.memory[0x0140 + i] == bus.memory[0xDE0D + (i & 3)]);

    result = transition.advance_formation(bus, 0x4F, 0, audio);
    expect(result.timer == 0x50 && result.enter_bank_two);
    expect(bus.memory[0x025C] == 0xF0 && bus.memory[0x02DC] == 0xF0);
    MemoryBus restored;
    transition.export_legacy_state(restored);
    expect(restored.memory[0x025C] == 0xF0);
    expect(restored.memory[0x0000] == 1);
}

void check_exit(const char* rom_path) {
    MemoryBus bus = prepared(rom_path);
    SpecialTransitionManager transition;
    AudioSequenceManager audio;
    transition.import_legacy_state(bus);
    audio.import_legacy_state(bus);
    const SpriteRecord player{0x70, 0, 0, 0x80};

    auto result = transition.advance_exit(bus, 1, player, 0, audio);
    expect(result.timer == 2 && !result.return_to_setup);
    expect(bus.memory[0x0004] == 0 && bus.memory[0x0005] == 0);
    expect(bus.memory[0x06E0] == 1 && bus.memory[0x06E1] == 0x11);

    result = transition.advance_exit(bus, 0x1F, player, 0, audio);
    expect(result.timer == 0x20 && bus.memory[0x028C] == 0x70);
    expect(bus.memory[0x028D] == 0xAE && bus.memory[0x028E] == 0 &&
           bus.memory[0x028F] == 0x80);
    expect(bus.memory[0x0139] == 0);

    const SpriteRecord low_player{0x90, 0, 0, 0x80};
    result = transition.advance_exit(bus, 0x5F, low_player, 0, audio);
    expect(result.timer == 0x60 && bus.memory[0x0139] == 0xF1);
    MemoryBus restored;
    transition.export_legacy_state(restored);
    expect(restored.memory[0x0139] == 0xF1);

    bus.memory[0x0014] = 7;
    bus.memory[0x001B] = 1;
    result = transition.advance_exit(bus, 0x7F, player, 0, audio);
    expect(result.timer == 0 && result.return_to_setup);
    expect(bus.memory[0x0014] == 0 && bus.memory[0x001B] == 0 &&
           bus.memory[0x0035] == 0 && bus.memory[0x0139] == 0 &&
           bus.memory[0x0029] == 0x1F);
    expect(bus.memory[0x025C] == 0xF0 && bus.memory[0x028C] == 0xF0);
}

} // namespace

int main(int argc, char** argv) {
    expect(argc == 2);
    check_first_frame(argv[1]);
    check_milestones(argv[1]);
    check_formation(argv[1]);
    check_exit(argv[1]);
}
