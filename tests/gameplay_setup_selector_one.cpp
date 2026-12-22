#include "gameplay.hpp"
#include "scene_controller.hpp"

#include <array>
#include <cstdint>
#include <fstream>
#include <stdexcept>
#include <string>

using namespace golgo13::decomp;

namespace {

void expect_at(bool ok, int line) {
    if (!ok) throw std::runtime_error("selector-one result differs at line " +
                                      std::to_string(line));
}
#define expect(ok) expect_at((ok), __LINE__)

class MemoryBus final : public BootBus {
public:
    std::array<std::uint8_t, 65536> memory{};
    std::array<std::uint8_t, 16> palette_writes{};
    unsigned palette_count = 0;
    unsigned status_reads = 0;
    unsigned sprite_dmas = 0;
    std::uint8_t read(std::uint16_t address) override {
        if (address == 0x2002) ++status_reads;
        return memory[address];
    }
    void write(std::uint16_t address, std::uint8_t value) override {
        memory[address] = value;
        if (address == 0x2007 && palette_count < palette_writes.size())
            palette_writes[palette_count++] = value;
        if (address == 0x4014) ++sprite_dmas;
    }
    void wait_for_vblank() override {}
    void set_interrupts_enabled(bool) override {}
    void set_stack_pointer(std::uint8_t) override {}
};

class NoCallbacks final : public GameplayCall {
public:
    void call(BootBus&, std::uint16_t) override {
        throw std::runtime_error("selector one reached a legacy callback");
    }
};

class LogicalInput final : public InputSource {
public:
    InputFrame sample() override { return {0x20, 0, 0}; }
};

void load_fixed_bank(MemoryBus& bus, const char* path) {
    std::ifstream rom(path, std::ios::binary);
    expect(static_cast<bool>(rom));
    rom.seekg(16 + 0x1F * 4096);
    rom.read(reinterpret_cast<char*>(bus.memory.data() + 0xF000), 4096);
    expect(rom.gcount() == 4096);
    expect(bus.memory[0xFD61] == 0xA9 && bus.memory[0xFDAA] == 0xA9);
    expect(bus.memory[0xFE8C] == 0 && bus.memory[0xFE8E] == 2 &&
           bus.memory[0xFEA6] == 0xFF);
}

void run_case(const char* rom, std::uint8_t choice, std::uint8_t held,
              std::uint8_t pressed, std::uint8_t frame,
              std::uint8_t expected_choice, bool confirmed) {
    MemoryBus bus;
    load_fixed_bank(bus, rom);
    bus.memory[0x0014] = 0;
    bus.memory[0x0010] = frame;
    bus.memory[0x0106] = 1;
    bus.memory[0x0107] = choice;
    bus.memory[0x010B] = held;
    bus.memory[0x010D] = pressed;
    bus.memory[0x00FD] = 0x28;
    bus.memory[0x00FC] = 0x30;
    NoCallbacks callbacks;
    LogicalInput input;
    SceneController scene;
    scene.import_legacy_state(bus);
    expect(scene.advance_phase_zero(bus, callbacks, &input) == PhaseZeroResult::Waiting);
    const SceneSnapshot saved = scene.snapshot();
    expect(saved.phase_state.setup_selector == (confirmed ? SetupStage::ApplyChoice : SetupStage::Menu));
    expect(saved.phase_state.setup_choice == expected_choice);
    expect(saved.room.chr_bank_zero == (confirmed ? 0 : 0x1F));
    expect(bus.memory[0x0106] == static_cast<std::uint8_t>(saved.phase_state.setup_selector) &&
           bus.memory[0x0107] == expected_choice);
    expect(bus.memory[0x02D8] == 0x70 && bus.memory[0x02DC] == 0x70);
    expect(bus.memory[0x02D9] == bus.memory[0xFE7C + (expected_choice & 0x0F)]);
    expect(bus.memory[0x02DD] == bus.memory[0xFE7C + (expected_choice >> 4)]);
    expect(bus.memory[0x02DB] == 0x80 && bus.memory[0x02DF] == 0x78);
    expect(saved.setup_menu.cursors[0].tile == bus.memory[0x02D9]);
    expect(bus.palette_count == 16 && bus.status_reads == 4);
    expect(bus.sprite_dmas == 2 && bus.memory[0x00FE] == 0x10);
    for (unsigned i = 0; i < 16; ++i)
        expect(bus.palette_writes[i] == bus.memory[0xFE6C + i]);
    expect(bus.memory[0x010B] == 0x20); // Logical input sampled at $FE68.

    SceneController resumed;
    resumed.restore(saved);
    MemoryBus copy;
    resumed.export_legacy_state(copy);
    expect(copy.memory[0x02D9] == bus.memory[0x02D9] &&
           copy.memory[0x02DD] == bus.memory[0x02DD]);
}

} // namespace

int main(int argc, char** argv) {
    expect(argc == 2);
    run_case(argv[1], 0, 0x10, 0, 0, 2, false); // Next choice.
    run_case(argv[1], 2, 0x20, 0, 0, 0, false); // Previous choice.
    run_case(argv[1], 0, 0x20, 0, 0, 0, false); // Lower boundary.
    run_case(argv[1], 2, 0x10, 0, 1, 2, false); // Eight-frame cadence.
    run_case(argv[1], 2, 0, 1, 0, 2, true);     // Confirm and CHR reset.
}
