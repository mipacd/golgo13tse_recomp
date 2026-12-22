#include "gameplay.hpp"

#include <array>
#include <cstdint>
#include <stdexcept>

using golgo13::decomp::BootBus;
using golgo13::decomp::try_start_phase_three_encounter;

void expect(bool condition) {
    if (!condition)
        throw std::runtime_error("phase-three encounter entry differs from decoded $D255 path");
}

class RamBus final : public BootBus {
public:
    std::array<std::uint8_t, 65536> memory{};
    std::uint8_t read(std::uint16_t address) override { return memory[address]; }
    void write(std::uint16_t address, std::uint8_t value) override { memory[address] = value; }
    void wait_for_vblank() override {}
    void set_interrupts_enabled(bool) override {}
    void set_stack_pointer(std::uint8_t) override {}
};

RamBus scene_with_marked_object(std::uint8_t player_y, std::uint8_t player_x) {
    RamBus bus;
    bus.memory.fill(0x55);
    bus.memory[0x0014] = 3;
    bus.memory[0x0015] = 0;
    bus.memory[0x0113] = 0;
    bus.memory[0x0301] = 2;
    bus.memory[0x0317] = 0x01; // Ordinary object; the next record is marked.
    bus.memory[0x0327] = 0x83;
    bus.memory[0x0321] = 0x64;
    bus.memory[0x0322] = 0x70;
    bus.memory[0x0323] = 0x68;
    bus.memory[0x0324] = 2;
    bus.memory[0x0238] = player_y;
    bus.memory[0x023B] = player_x;
    return bus;
}

int main() {
    auto started = scene_with_marked_object(0x64, 0x70);
    expect(try_start_phase_three_encounter(started));
    expect(started.memory[0x0400] == 3 && started.memory[0x0402] == 2);
    expect(started.memory[0x0000] == 0x64 && started.memory[0x0001] == 0x70);
    expect(started.memory[0x0410] == 0 && started.memory[0x0403] == 0);
    expect(started.memory[0x00FB] == 3 && started.memory[0x0113] == 1);
    expect(started.memory[0x005C] == 0x70 && started.memory[0x005D] == 2);
    expect(started.memory[0x0002] == 0x68 && started.memory[0x0004] == 0xE0);
    expect(started.memory[0x0258] == 0xF0 && started.memory[0x0267] == 0xF0);
    expect(started.memory[0x0268] == 0x55 && started.memory[0x0270] == 0xF0);
    expect(started.memory[0x02DF] == 0xF0 && started.memory[0x02E0] == 0x55);

    auto vertical_edge = scene_with_marked_object(0x54, 0x70); // -16 accepted.
    expect(try_start_phase_three_encounter(vertical_edge));
    auto vertical_miss = scene_with_marked_object(0x75, 0x70); // +17 rejected.
    expect(!try_start_phase_three_encounter(vertical_miss));
    expect(vertical_miss.memory[0x0400] == 3 && vertical_miss.memory[0x00FB] == 0x55);
    expect(vertical_miss.memory[0x0000] == 0x64 && vertical_miss.memory[0x0001] == 0x70);

    auto horizontal_edge = scene_with_marked_object(0x64, 0x85); // +21 accepted.
    expect(try_start_phase_three_encounter(horizontal_edge));
    auto horizontal_miss = scene_with_marked_object(0x64, 0x86); // +22 rejected.
    expect(!try_start_phase_three_encounter(horizontal_miss));

    auto wrong_phase = scene_with_marked_object(0x64, 0x70);
    wrong_phase.memory[0x0014] = 4;
    expect(!try_start_phase_three_encounter(wrong_phase));
    expect(wrong_phase.memory[0x0400] == 0x55);
}
