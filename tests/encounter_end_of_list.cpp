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
        throw std::runtime_error("$89BA encounter end differs at line " +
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
    expect(bus.memory[0x89BA] == 0xAE && bus.memory[0x89C6] == 0x20 &&
           bus.memory[0x89F5] == 0xEE);
    expect(bus.memory[0x8CCD] == 0x01 && bus.memory[0x8CD6] == 0x81 &&
           bus.memory[0x8CDB] == 0xC1);
}

void setup(MemoryBus& bus, std::uint8_t encounter_id) {
    bus.memory[0x0400] = encounter_id;
    bus.memory[0x0402] = 2;
    bus.memory[0x0403] = 0;
    bus.memory[0x00FB] = 3;
    bus.memory[0x00FF] = 0x83;
    bus.memory[0x00FD] = 0x20;
    bus.memory[0x0414] = 0x28;
    bus.memory[0x005C] = 0;
    bus.memory[0x005D] = 3;
    bus.memory[0x006A] = 0x76;
    bus.memory[0x006B] = 0x98;
    bus.memory[0x006C] = 0x90;
    bus.memory[0x006D] = 0x98;
}
}

int main(int argc, char** argv) {
    expect(argc == 2);

    MemoryBus restart;
    load_bank_three(restart, argv[1]);
    setup(restart, 0); // ROM flag $01: input-driven restart.
    EncounterManager sequence;
    sequence.import_legacy_state(restart);
    sequence.advance_end_of_list(restart, 0);
    expect(restart.memory[0x0418] == 3 && restart.memory[0x041E] == 1 &&
           restart.memory[0x0402] == 2);
    sequence.advance_end_of_list(restart, 1);
    expect(restart.memory[0x040C] == 1);
    EncounterManager resumed;
    resumed.restore(sequence.state());
    MemoryBus copy;
    resumed.export_legacy_state(copy);
    expect(copy.memory[0x040C] == 1 && copy.memory[0x041E] == 1 &&
           copy.memory[0x006A] == 0x76 && copy.memory[0x006B] == 0x98 &&
           copy.memory[0x006C] == 0x90 && copy.memory[0x006D] == 0x98);
    for (unsigned i = 0; i < 3; ++i)
        sequence.advance_end_of_list(restart, 1);
    expect(restart.memory[0x040C] == 0 && restart.memory[0x006C] == 0x76 &&
           restart.memory[0x006D] == 0x98 && restart.memory[0x041C] == 1 &&
           restart.memory[0x0411] == 2 && restart.memory[0x0418] == 3);

    MemoryBus marker;
    load_bank_three(marker, argv[1]);
    setup(marker, 0);
    marker.memory[0x041E] = 0x14;
    marker.memory[0x032D] = 0xFF;
    EncounterManager waiting;
    waiting.import_legacy_state(marker);
    waiting.advance_end_of_list(marker, 0);
    expect(marker.memory[0x041E] == 0 && marker.memory[0x032D] == 0x5E &&
           marker.memory[0x032F] == 0x88);

    MemoryBus immediate;
    load_bank_three(immediate, argv[1]);
    setup(immediate, 9); // ROM flag $81: immediate exit.
    EncounterManager exit_now;
    exit_now.import_legacy_state(immediate);
    exit_now.advance_end_of_list(immediate, 0);
    expect(immediate.memory[0x0402] == 0 && immediate.memory[0x00FB] == 0 &&
           immediate.memory[0x0300] == 0xF0 && immediate.memory[0x032F] == 0xF0 &&
           immediate.memory[0x00FD] == 0x28 && immediate.memory[0x00FF] == 0x81);

    MemoryBus completed;
    load_bank_three(completed, argv[1]);
    setup(completed, 14); // ROM flag $C1: persistent completion state.
    completed.memory[0x041D] = 2;
    EncounterManager hold;
    hold.import_legacy_state(completed);
    hold.advance_end_of_list(completed, 0);
    expect(completed.memory[0x0418] == 4 && completed.memory[0x041D] == 0 &&
           completed.memory[0x0402] == 2 && completed.memory[0x00FB] == 3);

    MemoryBus cancel;
    load_bank_three(cancel, argv[1]);
    setup(cancel, 0);
    EncounterManager cancelled;
    cancelled.import_legacy_state(cancel);
    cancelled.advance_end_of_list(cancel, 2);
    expect(cancel.memory[0x0402] == 0 && cancel.memory[0x00FB] == 0 &&
           cancel.memory[0x010D] == 0);
}
