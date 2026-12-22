#include "encounter_manager.hpp"

#include <array>
#include <cstdint>
#include <fstream>
#include <stdexcept>

using namespace golgo13::decomp;

namespace {
void expect(bool okay) {
    if (!okay)
        throw std::runtime_error("$92B7 transition text differs from ROM logic");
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

void load_bank_three(MemoryBus& bus, const char* path) {
    std::ifstream rom(path, std::ios::binary);
    expect(static_cast<bool>(rom));
    rom.seekg(16 + 3 * 16384);
    rom.read(reinterpret_cast<char*>(bus.memory.data() + 0x8000), 16384);
    expect(rom.gcount() == 16384);
    expect(bus.memory[0x92B7] == 0xAD && bus.memory[0x92BA] == 0xD0 &&
           bus.memory[0x9361] == 0x60);
    expect(bus.memory[0x9427] == 0x4F && bus.memory[0x9428] == 0x94 &&
           bus.memory[0x944F] == 0x40 && bus.memory[0x9450] == 0x93);
}
}

int main(int argc, char** argv) {
    expect(argc == 2);
    MemoryBus bus;
    load_bank_three(bus, argv[1]);
    bus.memory[0x0404] = 0;
    bus.memory[0x042D] = 0x28;
    bus.memory[0x0421] = 3;
    bus.memory[0x0402] = 1;
    bus.memory[0x00FB] = 3;
    EncounterManager text;
    text.import_legacy_state(bus);
    for (unsigned i = 0; i < 4; ++i)
        text.advance_transition_text(bus);
    expect(bus.memory[0x0056] == 0x4F && bus.memory[0x0057] == 0x94 &&
           bus.memory[0x041F] == 4 && bus.memory[0x0422] == 0 &&
           bus.memory[0x0423] == 0xFF && bus.memory[0x0425] == 0x49 &&
           bus.memory[0x0426] == 0x20);
    text.advance_transition_text(bus);
    expect(bus.memory[0x041F] == 0 && bus.memory[0x0425] == 0x69 &&
           bus.memory[0x0423] == 0x93 && bus.memory[0x0422] == 2 &&
           bus.memory[0x0427] == 1);
    for (unsigned i = 0; i < 5; ++i)
        text.advance_transition_text(bus);
    expect(bus.memory[0x0423] == 0x84 && bus.memory[0x0422] == 3);

    EncounterManager restored;
    restored.restore(text.state());
    MemoryBus copy;
    restored.export_legacy_state(copy);
    expect(copy.memory[0x0056] == 0x4F && copy.memory[0x0057] == 0x94 &&
           copy.memory[0x0422] == 3 && copy.memory[0x0423] == 0x84 &&
           copy.memory[0x0425] == 0x69 && copy.memory[0x0427] == 1);

    MemoryBus commands;
    load_bank_three(commands, argv[1]);
    commands.memory[0x9701] = 0xFF;
    commands.memory[0x9702] = 0x40;
    commands.memory[0x9703] = 0x2E;
    commands.memory[0x9704] = 0xAA;
    commands.memory[0x9705] = 0x43;
    EncounterState state;
    state.route = BankThreeRoute::NametableTransition;
    state.prg_bank_shadow = 3;
    state.return_prg_bank = 0;
    state.ppu_transition_state = 3;
    state.stream_pointer_a = 0x9700;
    state.transition_text_offset = 1;
    state.transition_text_delay = 4;
    state.ppu_cursor = 0x3F;
    state.ppu_cursor_base = 0x20;
    EncounterManager command_text;
    command_text.restore(state);
    command_text.export_legacy_state(commands);
    command_text.advance_transition_text(commands);
    expect(commands.memory[0x0425] == 0x61 &&
           commands.memory[0x0423] == 0xAA &&
           commands.memory[0x0422] == 5 &&
           commands.memory[0x0427] == 1);

    state = command_text.state();
    state.transition_text_delay = 4;
    command_text.restore(state);
    command_text.export_legacy_state(commands);
    commands.memory[0x010B] = 0x80;
    command_text.advance_transition_text(commands);
    expect(commands.memory[0x041F] == 0 && commands.memory[0x0422] == 0 &&
           commands.memory[0x0402] == 0 && commands.memory[0x00FB] == 0 &&
           commands.memory[0x010B] == 0 && commands.memory[0x0421] == 4);
}
