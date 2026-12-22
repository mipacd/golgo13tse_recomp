#include "scene_controller.hpp"

#include <array>
#include <cstdint>
#include <fstream>
#include <stdexcept>

using namespace golgo13::decomp;

namespace {
void expect(bool okay) {
    if (!okay)
        throw std::runtime_error("$E5FD overlay transition differs from ROM control flow");
}

class MemoryBus final : public BootBus {
public:
    std::array<std::uint8_t, 65536> memory{};
    unsigned sprite_dmas = 0;
    std::uint8_t read(std::uint16_t address) override { return memory[address]; }
    void write(std::uint16_t address, std::uint8_t value) override {
        memory[address] = value;
        if (address == 0x4014)
            ++sprite_dmas;
    }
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
    expect(bus.memory[0xE5FD] == 0xA5 && bus.memory[0xE5FE] == 0x14 &&
           bus.memory[0xE5FF] == 0xC9);
}
}

int main(int argc, char** argv) {
    expect(argc == 2);
    MemoryBus bus;
    load_fixed_bank(bus, argv[1]);
    bus.memory[0x0014] = 3;
    bus.memory[0x010D] = 0x08;
    bus.memory[0x0238] = 0x43;
    bus.memory[0x023B] = 0x79;
    bus.memory[0x0500] = 0x66;
    bus.memory[0x0117] = 0xAA;
    SceneController scene;
    scene.import_legacy_state(bus);
    scene.advance_overlay_transition(bus);
    expect(bus.memory[0x013A] == 2 && bus.memory[0x013B] == 0x43 &&
           bus.memory[0x013C] == 0x79);
    expect(bus.memory[0x00FB] == 1 && bus.memory[0x0500] == 0 &&
           bus.memory[0x0117] == 0);
    expect(scene.overlay().countdown == 2 && scene.overlay().saved_x == 0x79);
    expect(scene.snapshot().opening.frame_index == 0 &&
           scene.snapshot().opening.prg_bank_shadow == 1);
    expect(scene.snapshot().encounter.prg_bank_shadow == 1);

    bus.memory[0x0238] = 0x10;
    bus.memory[0x023B] = 0x20;
    scene.advance_overlay_transition(bus);
    expect(bus.memory[0x013A] == 1 && bus.memory[0x0238] == 0x43 &&
           bus.memory[0x023B] == 0x79 && bus.sprite_dmas == 1);
    for (std::uint16_t offset = 0; offset < 4; ++offset)
        expect(bus.memory[0x0200 + offset] == bus.memory[0xCC9B + offset]);

    // Final countdown invokes $D177's already translated queue helper and
    // restores the ROM's $18 PPU mask.
    bus.memory[0xD1B7] = 0x12;
    bus.memory[0xD1B8] = 0x03;
    scene.advance_overlay_transition(bus);
    expect(bus.memory[0x013A] == 0 && bus.memory[0x00FE] == 0x18 &&
           bus.memory[0x2001] == 0x18);
    expect(bus.memory[0x06E0] == 2 && bus.memory[0x06E1] == 0x12 &&
           bus.memory[0x06E2] == 3);
    expect(scene.snapshot().audio.queue_count == 2);

    SceneController resumed;
    resumed.restore(scene.snapshot());
    MemoryBus round_trip;
    resumed.export_legacy_state(round_trip);
    expect(round_trip.memory[0x013A] == 0 && round_trip.memory[0x013B] == 0x43 &&
           round_trip.memory[0x013C] == 0x79);
    expect(round_trip.memory[0x06E0] == 2 && round_trip.memory[0x06E2] == 3);

    MemoryBus excluded;
    excluded.memory[0x0014] = 7;
    excluded.memory[0x010D] = 0x08;
    SceneController no_overlay;
    no_overlay.import_legacy_state(excluded);
    no_overlay.advance_overlay_transition(excluded);
    expect(excluded.memory[0x013A] == 0 && excluded.memory[0x00FB] == 0);

    MemoryBus no_start;
    no_start.memory[0x0014] = 3;
    SceneController idle;
    idle.import_legacy_state(no_start);
    idle.advance_overlay_transition(no_start);
    expect(no_start.memory[0x013A] == 0 && no_start.memory[0x00FB] == 0);
}
