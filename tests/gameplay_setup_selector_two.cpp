#include "gameplay.hpp"
#include "scene_controller.hpp"

#include <array>
#include <cstdint>
#include <fstream>
#include <stdexcept>

using namespace golgo13::decomp;

namespace {

void expect(bool value) {
    if (!value)
        throw std::runtime_error("selector-two result differs from ROM flow");
}

class MemoryBus final : public BootBus {
public:
    std::array<std::uint8_t, 65536> memory{};
    unsigned status_reads = 0;
    unsigned sprite_dmas = 0;
    std::uint8_t read(std::uint16_t address) override {
        if (address == 0x2002)
            ++status_reads;
        return memory[address];
    }
    void write(std::uint16_t address, std::uint8_t value) override {
        memory[address] = value;
        if (address == 0x4014)
            ++sprite_dmas;
    }
    void wait_for_vblank() override {}
    void set_interrupts_enabled(bool) override {}
    void set_stack_pointer(std::uint8_t) override {}
};

class NoCallbacks final : public GameplayCall {
public:
    void call(BootBus&, std::uint16_t) override {
        throw std::runtime_error("selector two still reached a legacy callback");
    }
};

class LogicalInput final : public InputSource {
public:
    InputFrame sample() override { return {0x40, 0x20, 0x08}; }
};

void load_fixed_bank(MemoryBus& bus, const char* path) {
    std::ifstream rom(path, std::ios::binary);
    expect(static_cast<bool>(rom));
    rom.seekg(16 + 0x1F * 4096);
    rom.read(reinterpret_cast<char*>(bus.memory.data() + 0xF000), 4096);
    expect(rom.gcount() == 4096);
}

void check_choice(const char* rom, std::uint8_t choice,
                  std::uint8_t old_variant, std::uint8_t expected_variant) {
    MemoryBus bus;
    load_fixed_bank(bus, rom);
    expect(bus.memory[0xFE38] == 0xAD && bus.memory[0xFE39] == 0x07);
    expect(bus.memory[0xFE8C] == 0 && bus.memory[0xFEA6] == 0xFF);
    bus.memory[0x0106] = 2;
    bus.memory[0x0107] = choice;
    bus.memory[0x0100] = old_variant;
    bus.memory[0x003A] = 0x77;
    NoCallbacks callbacks;
    LogicalInput input;
    SceneController scene;
    scene.import_legacy_state(bus);
    expect(scene.advance_phase_zero(bus, callbacks, &input) == PhaseZeroResult::Waiting);
    const SceneSnapshot saved = scene.snapshot();
    expect(saved.phase_state.setup_selector == SetupStage::Ready && saved.phase_state.setup_choice == choice);
    expect(saved.phase_state.sound_variant == expected_variant);
    expect(saved.room.pending_room == choice && saved.room.spawn_coordinate == 0x77);
    expect(saved.room.chr_bank_zero == 0x1F);
    expect(saved.sprites.ammo_low == (choice == 0 ? 0 : 0x32));
    expect(saved.input.player_one_held == 0x40 && saved.input.player_two_held == 0x20);
    expect(bus.memory[0x0029] == choice && bus.memory[0x002B] == 0x77);
    expect(bus.memory[0x003A] == saved.sprites.ammo_low);
    expect(bus.memory[0x0100] == expected_variant && bus.memory[0x0106] == 3);
    expect(bus.memory[0x00F9] == 0x1F && bus.status_reads == 2);
    expect(bus.sprite_dmas == 2);

    SceneController resumed;
    resumed.restore(saved);
    MemoryBus restored;
    resumed.export_legacy_state(restored);
    expect(restored.memory[0x0107] == choice);
    expect(restored.memory[0x0100] == expected_variant);
    expect(restored.memory[0x0029] == choice);
    expect(restored.memory[0x00F9] == 0x1F);
}

} // namespace

int main(int argc, char** argv) {
    expect(argc == 2);
    check_choice(argv[1], 0, 0x44, 0);
    check_choice(argv[1], 2, 0x44, 1);
    check_choice(argv[1], 0x7E, 0x44, 0x44);
}
