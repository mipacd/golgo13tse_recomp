#include "gameplay_vitals.hpp"
#include "scene_controller.hpp"
#include "audio_sequence.hpp"
#include "gameplay.hpp"

#include <array>
#include <cstdint>
#include <fstream>
#include <stdexcept>

using namespace golgo13::decomp;

namespace {
void expect(bool value) {
    if (!value) throw std::runtime_error("gameplay vitals differ from ROM flow");
}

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

void check_rom(const char* path) {
    std::ifstream rom(path, std::ios::binary);
    expect(static_cast<bool>(rom));
    rom.seekg(16 + 7 * 16384 + 0x2883); // $E883 in the fixed 16 KiB bank.
    std::array<std::uint8_t, 6> entry{};
    rom.read(reinterpret_cast<char*>(entry.data()), entry.size());
    expect(rom.gcount() == static_cast<std::streamsize>(entry.size()));
    expect(entry == std::array<std::uint8_t, 6>{{
        0x20, 0x16, 0xE9, 0xAD, 0x3D, 0x01}});
    rom.seekg(16 + 7 * 16384 + 0x28CA);
    std::array<std::uint8_t, 6> decrement{};
    rom.read(reinterpret_cast<char*>(decrement.data()), decrement.size());
    expect(decrement == std::array<std::uint8_t, 6>{{
        0xC6, 0x38, 0xC9, 0xFF, 0xD0, 0x02}});
}

void check_alert_and_clock() {
    MemoryBus bus;
    bus.memory[0x0038] = 0x31;
    GameplayVitalsManager vitals;
    OpeningEngineManager opening;
    AudioSequenceManager audio;
    vitals.import_legacy_state(bus);
    audio.import_legacy_state(bus);
    expect(!vitals.advance(bus, 8, 0, 0x12, audio, opening));
    expect(vitals.state().alert_active == 1 && bus.memory[0x0117] == 1);
    expect(bus.memory[0x06E0] == 1 && bus.memory[0x06E1] == 0x42 &&
           bus.memory[0x0118] == 1);
    bus.memory[0x0038] = 0x32;
    vitals.import_legacy_state(bus);
    expect(!vitals.advance(bus, 8, 0, 0x12, audio, opening));
    expect(vitals.state().alert_active == 0 && bus.memory[0x0117] == 0);
    expect(bus.memory[0x06E0] == 2 && bus.memory[0x06E2] == 0x44 &&
           bus.memory[0x0118] == 0);

    // $E8CC compares the still-current A=$09, so low-byte underflow does
    // not decrement the high byte. Both clocks must match the ROM gate.
    bus.memory[0x0038] = 0;
    bus.memory[0x0039] = 1;
    vitals.import_legacy_state(bus);
    expect(!vitals.advance(bus, 8, 0, 0x12, audio, opening));
    expect(vitals.state().health == 0x0100);
    expect(!vitals.advance(bus, 9, 1, 0x12, audio, opening));
    expect(vitals.state().health == 0x0100);
    expect(!vitals.advance(bus, 9, 4, 0x12, audio, opening));
    expect(vitals.state().health == 0x01FF && bus.memory[0x0039] == 1);
    expect(bus.memory[0x0038] == 0xFF);
}

void check_fade_and_handoff() {
    MemoryBus bus;
    GameplayVitalsManager vitals;
    OpeningEngineManager opening;
    AudioSequenceManager audio;
    vitals.import_legacy_state(bus);
    audio.import_legacy_state(bus);
    expect(!vitals.advance(bus, 0, 0, 0x17, audio, opening));
    expect(vitals.state().fade_step == 1 && bus.memory[0x013D] == 1);
    bus.memory[0x013D] = 0x40;
    bus.memory[0x0140] = 0x30;
    bus.memory[0x0141] = 0x2F;
    vitals.import_legacy_state(bus);
    expect(!vitals.advance(bus, 0, 0, 0x17, audio, opening));
    expect(bus.memory[0x0140] == 0x20 && bus.memory[0x0141] == 0x2F);
    expect(vitals.state().fade_step == 0x41 && bus.memory[0x0004] == 0x30);

    bus.memory[0x013D] = 0x7F;
    bus.memory[0x0140] = 0x20;
    bus.memory[0x0117] = 1; // Keep alert sound out of the handoff tick.
    vitals.import_legacy_state(bus);
    expect(vitals.advance(bus, 0, 0, 0x17, audio, opening));
    expect(vitals.state().fade_step == 0 && bus.memory[0x013D] == 0);
    for (std::uint16_t i = 0; i < 32; ++i)
        expect(bus.memory[0x0140 + i] == 0x0F);
    expect(bus.memory[0x00FB] == 5 && bus.memory[0x0500] == 3 &&
           bus.memory[0x013F] == 0x17);
    expect(opening.state().prg_bank_shadow == 5 &&
           opening.state().frame_index == 3 && opening.state().death_room == 0x17);
    expect(bus.memory[0x06E0] == 2 && bus.memory[0x06E2] == 0x0B &&
           bus.memory[0x0118] == 0x20);
}

void check_scene_snapshot() {
    MemoryBus bus;
    bus.memory[0x0014] = 3;
    bus.memory[0x0038] = 0x34;
    bus.memory[0x0039] = 1;
    bus.memory[0x013D] = 0x52;
    bus.memory[0x0117] = 1;
    SceneController scene;
    scene.import_legacy_state(bus);
    expect(scene.vitals().state().health == 0x0134 &&
           scene.vitals().state().fade_step == 0x52);
    SceneController restored;
    restored.restore(scene.snapshot());
    MemoryBus copy;
    restored.export_legacy_state(copy);
    expect(copy.memory[0x0038] == 0x34 && copy.memory[0x0039] == 1 &&
           copy.memory[0x013D] == 0x52 && copy.memory[0x0117] == 1);
}

class NoGameplayCalls final : public GameplayCall {
public:
    void call(BootBus&, std::uint16_t) override {
        throw std::runtime_error("unexpected callback in bank-six return");
    }
};

void check_bank_six_return(const char* path) {
    MemoryBus bus;
    std::ifstream rom(path, std::ios::binary);
    expect(static_cast<bool>(rom));
    rom.seekg(16 + 7 * 16384); // Fixed $C000-$FFFF bank.
    rom.read(reinterpret_cast<char*>(bus.memory.data() + 0xC000), 16384);
    expect(rom.gcount() == 16384);
    bus.memory[0x0014] = 3;
    bus.memory[0x0038] = 0x31;
    bus.memory[0x0035] = 1;
    bus.memory[0x003A] = 0x27;
    bus.memory[0x0600] = 0x60; // Take the ROM's early shared-tail exit.
    bus.memory[0x0404] = 0xFF;
    SceneController scene;
    scene.import_legacy_state(bus);
    NoGameplayCalls calls;
    scene.advance_bank_six_return(bus, calls);
    expect(bus.memory[0x00FB] == 0 && scene.encounters().state().prg_bank_shadow == 0);
    expect(bus.memory[0x0117] == 1 && scene.vitals().state().alert_active == 1);
    expect(bus.memory[0x06E1] == 0x42 && bus.memory[0x0118] == 1);
    expect(scene.hud().state().primary_count == 0x31);
    expect(bus.memory[0x010B] == 0);
}
} // namespace

int main(int argc, char** argv) {
    expect(argc == 2);
    check_rom(argv[1]);
    check_alert_and_clock();
    check_fade_and_handoff();
    check_scene_snapshot();
    check_bank_six_return(argv[1]);
}
