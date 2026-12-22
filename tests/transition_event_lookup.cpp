#include "encounter_manager.hpp"
#include "scene_controller.hpp"

#include <array>
#include <cstdint>
#include <fstream>
#include <stdexcept>

using namespace golgo13::decomp;

namespace {
void expect(bool okay) {
    if (!okay)
        throw std::runtime_error("$DB07 event lookup differs from fixed-bank ROM table");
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
}
}

int main(int argc, char** argv) {
    expect(argc == 2);
    MemoryBus bus;
    load_fixed_bank(bus, argv[1]);
    // Class zero points at $DB89; its second record is (room 3, scroll 02,
    // flag 0, event 8) in the shipped ROM.
    expect(bus.memory[0xDB81] == 0x89 && bus.memory[0xDB82] == 0xDB);
    expect(bus.memory[0xDB8D] == 3 && bus.memory[0xDB8E] == 2 &&
           bus.memory[0xDB8F] == 0 && bus.memory[0xDB90] == 8);
    RoomState room;
    room.event_class = 0;
    room.active_room = 3;
    room.coarse_scroll = 2;
    room.fine_scroll = 0;
    bus.memory[0x0404] = 0xFF;
    EncounterManager events;
    events.import_legacy_state(bus);
    expect(events.lookup_transition_event(bus, room, 7) == 8);
    expect(events.state().transition_event == 8 && bus.memory[0x0430] == 1);
    expect(bus.memory[0x0000] == 2 && bus.memory[0x0002] == 0x89 &&
           bus.memory[0x0003] == 0xDB);
    expect(events.lookup_transition_event(bus, room, 7) == 0xFF);
    expect(bus.memory[0x0404] == 0xFF);

    // $DB55 branches into the middle of the four INY instructions. This
    // crafted table distinguishes the original +3 cursor from a tidy +4.
    MemoryBus fine_branch;
    fine_branch.memory[0xDB81] = 0x00;
    fine_branch.memory[0xDB82] = 0xD1;
    fine_branch.memory[0xD100] = 4;
    fine_branch.memory[0xD101] = 0x10;
    fine_branch.memory[0xD102] = 0;
    fine_branch.memory[0xD103] = 5;
    fine_branch.memory[0xD104] = 4;
    fine_branch.memory[0xD105] = 0x20;
    fine_branch.memory[0xD106] = 1;
    fine_branch.memory[0xD107] = 9;
    room.active_room = 4;
    room.coarse_scroll = 0;
    room.fine_scroll = 0x20;
    EncounterManager branch_events;
    branch_events.import_legacy_state(fine_branch);
    expect(branch_events.lookup_transition_event(fine_branch, room, 7) == 0xFF);
    room.active_room = 3;
    room.coarse_scroll = 2;
    room.fine_scroll = 0;

    bus.memory[0x0430] = 0;
    bus.memory[0x023B] = 0x77;
    expect(events.lookup_transition_event(bus, room, 6) == 0xFF);
    bus.memory[0x023B] = 0x78;
    expect(events.lookup_transition_event(bus, room, 6) == 8);

    EncounterState blocked = events.state();
    blocked.ppu_transition_state = 1;
    events.restore(blocked);
    bus.memory[0x0404] = 3;
    expect(events.lookup_transition_event(bus, room, 7) == 0xFF);
    expect(bus.memory[0x0404] == 0xFF);
}
