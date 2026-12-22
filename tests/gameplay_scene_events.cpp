#include "gameplay.hpp"

#include <array>
#include <cstdint>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>

using golgo13::decomp::BootBus;
using golgo13::decomp::GameplayCall;
using golgo13::decomp::update_phase_two_scene_event;

class MemoryBus final : public BootBus {
public:
    std::array<std::uint8_t, 65536> memory{};
    std::vector<std::uint8_t> chr_zero_writes;
    std::vector<std::uint8_t> chr_one_writes;
    std::uint8_t read(std::uint16_t address) override { return memory[address]; }
    void write(std::uint16_t address, std::uint8_t value) override {
        memory[address] = value;
        if (address == 0xBFFF) chr_zero_writes.push_back(value);
        if (address == 0xDFFF) chr_one_writes.push_back(value);
    }
    void wait_for_vblank() override {}
    void set_interrupts_enabled(bool) override {}
    void set_stack_pointer(std::uint8_t) override {}
};

#define expect(condition) do { \
    if (!(condition)) throw std::runtime_error("scene event assertion at line " + std::to_string(__LINE__)); \
} while (false)

class SceneCall final : public GameplayCall {
public:
    void call(BootBus&, std::uint16_t address) override {
        (void)address;
        expect(false); // Character setup no longer crosses a callback.
    }
};

int main(int argc, char** argv) {
    expect(argc == 2);
    MemoryBus bus;
    SceneCall calls;
    std::ifstream rom(argv[1], std::ios::binary);
    expect(static_cast<bool>(rom));
    rom.seekg(16 + 0x1D * 4096);
    rom.read(reinterpret_cast<char*>(bus.memory.data() + 0xD000), 4096);
    expect(rom.gcount() == 4096);
    rom.seekg(16 + 9);
    rom.read(reinterpret_cast<char*>(bus.memory.data() + 0x8009), 6);
    expect(rom.gcount() == 6);
    bus.memory[0x002C] = 0x09;
    bus.memory[0x002D] = 0x80;

    // Class 0, room 0, scroll 0: no secondary event, then primary effect 1.
    bus.memory[0x0016] = 0;
    bus.memory[0x0017] = 0;
    bus.memory[0x0018] = 0;
    update_phase_two_scene_event(bus, calls);
    expect(bus.memory[0x0438] == 0x80 && bus.memory[0x0405] == 0);
    expect((bus.memory[0] | (bus.memory[1] << 8)) == 0xD8B1);
    update_phase_two_scene_event(bus, calls);
    expect(bus.memory[0x0438] == 0x80 && bus.memory[0x0405] == 1);
    expect(bus.memory[0x050E] == 0);
    expect((bus.memory[0] | (bus.memory[1] << 8)) == 0xD893);
    expect(bus.chr_one_writes == std::vector<std::uint8_t>({0x0D, 6, 3, 1, 0}));
    expect(bus.chr_zero_writes == std::vector<std::uint8_t>({0x1F, 0x0F, 7, 3, 1}));

    // Scroll 1 passes the room-0 primary event. The routine clears its state
    // and enters $D13A when the next room entry is higher than the current
    // one. Room 0 uses code 4, whose $F4B8 path copies the $D3EF template.
    bus.memory[0x0018] = 1;
    update_phase_two_scene_event(bus, calls);
    expect(bus.memory[0x0438] == 0 && bus.memory[0x0405] == 0);
    expect(bus.memory[0x0238] == bus.memory[0xD3EF]);

    // A secondary event is present at room 3 / scroll 7, with effect ID 2.
    bus.memory[0x0017] = 3;
    bus.memory[0x0018] = 7;
    update_phase_two_scene_event(bus, calls);
    expect(bus.memory[0x0438] == 0 && bus.memory[0x0405] == 2);
    expect(bus.chr_one_writes.size() == 15);

    bus.memory[0x0438] = 0x81; // Intermediate effect state skips this lookup.
    update_phase_two_scene_event(bus, calls);
    expect(bus.memory[0x0438] == 0x81);

    // A live SceneController supplies its RoomState directly. Legacy RAM
    // may still contain a previous room until a compatibility mirror runs.
    golgo13::decomp::RoomState selected_room;
    selected_room.event_class = 0;
    selected_room.active_room = 3;
    selected_room.coarse_scroll = 7;
    bus.memory[0x0017] = 0;
    bus.memory[0x0018] = 0;
    bus.memory[0x0438] = 0;
    update_phase_two_scene_event(bus, calls, selected_room);
    expect(bus.memory[0x0405] == 2 && bus.memory[0x0438] == 0);
    expect(bus.memory[0x0017] == 0 && bus.memory[0x0018] == 0);
}
