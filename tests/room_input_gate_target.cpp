#include "scene_controller.hpp"

#include <array>
#include <cstdint>
#include <fstream>
#include <stdexcept>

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
        throw std::runtime_error("$F29D room input target differs from ROM logic");
}

RoomManager room(std::uint8_t fine_scroll = 8, std::uint8_t vertical_scroll = 0) {
    RoomManager manager;
    RoomState state;
    state.fine_scroll = fine_scroll;
    state.vertical_scroll = vertical_scroll;
    state.sample_ppu_address = 0x2345;
    manager.restore(state);
    return manager;
}
} // namespace

int main(int argc, char** argv) {
    expect(argc == 2);
    std::ifstream rom(argv[1], std::ios::binary);
    expect(static_cast<bool>(rom));
    rom.seekg(16 + 7 * 16384 + (0xF29D - 0xC000));
    std::array<std::uint8_t, 4> entry{};
    rom.read(reinterpret_cast<char*>(entry.data()), entry.size());
    expect(entry == std::array<std::uint8_t, 4>({0xA9, 0x00, 0x85, 0x3E}));
    rom.seekg(16 + 7 * 16384 + (0xC4C8 - 0xC000));
    rom.read(reinterpret_cast<char*>(entry.data()), entry.size());
    expect(entry == std::array<std::uint8_t, 4>({0xA5, 0x03, 0x18, 0x65}));

    MemoryBus ground;
    auto ground_room = room();
    ground_room.update_input_gate(ground, 0, {0x10, 0, 0, 0x20}, 0);
    expect(ground_room.state().input_gate_mask == 1);
    expect(ground_room.state().sample_ppu_address == 0x20E5);
    expect(ground.memory[0x0002] == 0x3F && ground.memory[0x0003] == 0x27);
    expect(ground.memory[0x0040] == 0xE5 && ground.memory[0x0041] == 0x20);

    MemoryBus horizontal;
    auto horizontal_room = room();
    horizontal_room.update_input_gate(horizontal, 2, {0x11, 0, 0, 0x78}, 0x80);
    expect(horizontal_room.state().input_gate_mask == 0x80);
    expect(horizontal_room.state().sample_ppu_address == 0x2072);

    MemoryBus vertical;
    auto vertical_room = room();
    vertical_room.update_input_gate(vertical, 2, {0x10, 0, 0, 0x71}, 0x10);
    expect(vertical_room.state().input_gate_mask == 0x10);
    expect(vertical_room.state().sample_ppu_address == 0x2030);

    MemoryBus diagonal;
    auto diagonal_room = room();
    diagonal_room.update_input_gate(diagonal, 2, {0x10, 0, 0, 0x70}, 0x90);
    expect(diagonal_room.state().input_gate_mask == 0x90);
    expect(diagonal_room.state().sample_ppu_address == 0x2031);
    diagonal_room.update_input_gate(diagonal, 2, {0x10, 0, 0, 0x70}, 0x30);
    expect(diagonal_room.state().input_gate_mask == 0);
    expect(diagonal_room.state().sample_ppu_address == 0x2031);

    MemoryBus wrapped;
    auto wrapped_room = room(0x18, 0x20);
    wrapped_room.update_input_gate(wrapped, 0, {0xD0, 0, 0, 0xF8}, 0);
    expect(wrapped_room.state().sample_ppu_address == 0x2062);
    expect(wrapped.memory[0x0002] == 0xFF && wrapped.memory[0x0003] == 0xFF);

    MemoryBus inactive;
    auto inactive_room = room();
    inactive_room.update_input_gate(inactive, 1, {0x10, 0, 0, 0x20}, 0xFF);
    expect(inactive_room.state().input_gate_mask == 0);
    expect(inactive_room.state().sample_ppu_address == 0x2345);
}
