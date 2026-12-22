#include "gameplay.hpp"
#include "scene_controller.hpp"

#include <array>
#include <cstdint>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>

using namespace golgo13::decomp;

namespace {
void expect_at(bool okay, int line) {
    if (!okay)
        throw std::runtime_error("$F6BC PPU/input gate differs at line " +
                                 std::to_string(line));
}
#define expect(...) expect_at((__VA_ARGS__), __LINE__)

class PpuBus final : public BootBus {
public:
    std::array<std::uint8_t, 65536> memory{};
    std::vector<std::uint16_t> ppu_reads;
    std::vector<std::uint8_t> ppu_address_writes;
    std::uint8_t tile = 0;
    std::uint8_t read(std::uint16_t address) override {
        if (address == 0x2002 || address == 0x2007)
            ppu_reads.push_back(address);
        if (address == 0x2007)
            return ppu_reads.size() == 2 ? 0x12 : tile;
        return memory[address];
    }
    void write(std::uint16_t address, std::uint8_t value) override {
        memory[address] = value;
        if (address == 0x2006)
            ppu_address_writes.push_back(value);
    }
    void wait_for_vblank() override {}
    void set_interrupts_enabled(bool) override {}
    void set_stack_pointer(std::uint8_t) override {}
};

class Calls final : public GameplayCall {
public:
    void call(BootBus&, std::uint16_t) override {}
};

void prepare(PpuBus& bus, std::uint8_t room_code, std::uint8_t mask,
             std::uint8_t tile) {
    bus.memory[0x0014] = 3;
    bus.memory[0x0013] = room_code;
    bus.memory[0x003E] = mask;
    bus.memory[0x0040] = 0x34;
    bus.memory[0x0041] = 0x22;
    bus.memory[0x010B] = 0xC1;
    bus.tile = tile;
}
}

int main(int argc, char** argv) {
    expect(argc == 2);
    std::ifstream rom(argv[1], std::ios::binary);
    expect(static_cast<bool>(rom));
    rom.seekg(16 + 7 * 16384 + (0xF6BC - 0xC000));
    std::array<std::uint8_t, 4> entry{};
    rom.read(reinterpret_cast<char*>(entry.data()), entry.size());
    expect(entry == std::array<std::uint8_t, 4>({0xA5, 0x3E, 0xF0, 0x2B}));

    PpuBus blocked;
    prepare(blocked, 2, 0x40, 0x60);
    Calls blocked_calls;
    SceneController controller;
    controller.import_legacy_state(blocked);
    controller.advance_room_phase(blocked, blocked_calls);
    expect(blocked.ppu_reads.size() >= 3 &&
           blocked.ppu_reads[0] == 0x2002 &&
           blocked.ppu_reads[1] == 0x2007 &&
           blocked.ppu_reads[2] == 0x2007);
    expect(blocked.ppu_address_writes.size() >= 2 &&
           blocked.ppu_address_writes[0] == 0x22 &&
           blocked.ppu_address_writes[1] == 0x34);
    expect(blocked.memory[0x003F] == 0x60 && blocked.memory[0x010B] == 0x81);
    expect(controller.snapshot().room.sampled_ppu_tile == 0x60);
    SceneController resumed;
    resumed.restore(controller.snapshot());
    PpuBus round_trip;
    resumed.export_legacy_state(round_trip);
    expect(round_trip.memory[0x003E] == 0x40 && round_trip.memory[0x003F] == 0x60);
    expect(round_trip.memory[0x0040] == 0x34 && round_trip.memory[0x0041] == 0x22);
    expect(round_trip.memory[0x010B] == 0x81);

    PpuBus low_tile;
    prepare(low_tile, 2, 0x40, 0x5F);
    SceneController low_controller;
    Calls low_calls;
    low_controller.import_legacy_state(low_tile);
    low_controller.advance_room_phase(low_tile, low_calls);
    expect(low_tile.memory[0x010B] == 0xC1);

    PpuBus other_code;
    prepare(other_code, 1, 0x40, 0x80);
    SceneController other_controller;
    Calls other_calls;
    other_controller.import_legacy_state(other_code);
    other_controller.advance_room_phase(other_code, other_calls);
    expect(other_code.memory[0x010B] == 0xC1);

    PpuBus disabled;
    prepare(disabled, 2, 0, 0x80);
    SceneController disabled_controller;
    Calls disabled_calls;
    disabled_controller.import_legacy_state(disabled);
    disabled_controller.advance_room_phase(disabled, disabled_calls);
    expect(!disabled.ppu_reads.empty());
    for (std::uint16_t address : disabled.ppu_reads)
        expect(address == 0x2002); // No PPUDATA sample from $F6BC.
    expect(disabled.ppu_address_writes.size() >= 2 &&
           disabled.ppu_address_writes[0] == 0x3F &&
           disabled.ppu_address_writes[1] == 0);
    expect(disabled.memory[0x010B] == 0xC1);
}
