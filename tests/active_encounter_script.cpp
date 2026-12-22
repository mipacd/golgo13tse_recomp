#include "encounter_manager.hpp"

#include <array>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <vector>

using namespace golgo13::decomp;

namespace {
std::array<std::uint8_t,14> dispatch_table{};

class MemoryBus final : public BootBus {
public:
    MemoryBus() {
        for (unsigned i=0; i<dispatch_table.size(); ++i) memory[0x8CFE + i]=dispatch_table[i];
    }
    std::array<std::uint8_t, 65536> memory{};
    std::vector<std::uint8_t> ppu_data;
    std::uint8_t read(std::uint16_t address) override { return memory[address]; }
    void write(std::uint16_t address, std::uint8_t value) override {
        memory[address] = value;
        if (address == 0x2007)
            ppu_data.push_back(value);
    }
    void wait_for_vblank() override {}
    void set_interrupts_enabled(bool) override {}
    void set_stack_pointer(std::uint8_t) override {}
};

void expect(bool condition) {
    if (!condition)
        throw std::runtime_error("active encounter script differs from ROM logic");
}

EncounterState base_state() {
    EncounterState state;
    state.route = BankThreeRoute::Encounter;
    state.frame_stage = 4;
    state.stage_countdown = 1;
    state.object_address = 0x0600;
    return state;
}

} // namespace

int main(int argc, char** argv) {
    expect(argc == 2);
    std::ifstream input(argv[1], std::ios::binary);
    const std::vector<std::uint8_t> rom((std::istreambuf_iterator<char>(input)),
                                         std::istreambuf_iterator<char>());
    const std::size_t table = 16 + 3 * 16384 + (0x8CFE - 0x8000);
    expect(rom.size() > table + 13);
    for (unsigned i=0; i<dispatch_table.size(); ++i) dispatch_table[i]=rom[table+i];
    const std::array<std::uint16_t, 7> targets = {
        0x8A3A, 0x8969, 0x8A21, 0x89DE, 0x8C7E, 0x8D5C, 0x8DF3};
    for (std::size_t i = 0; i < targets.size(); ++i)
        expect(static_cast<std::uint16_t>(rom[table + i * 2] |
            (rom[table + i * 2 + 1] << 8)) == targets[i]);

    // State four exits on button bit one and sets the scene step to eight.
    MemoryBus timed;
    EncounterManager manager;
    auto state = base_state();
    state.script_state = 4;
    manager.restore(state);
    manager.export_legacy_state(timed);
    timed.memory[0x010B] = 2;
    manager.advance_active_script(timed, 1);
    expect(timed.memory[0x0030] == 8 && timed.memory[0x041D] == 0);
    expect(timed.memory[0x0402] == 0 && manager.state().route == BankThreeRoute::None);
    expect(timed.memory[0x062F] == 0xF0);

    MemoryBus timeout;
    state = base_state();
    state.script_state = 4;
    state.program_delay = 0xB3;
    manager.restore(state);
    manager.export_legacy_state(timeout);
    manager.advance_active_script(timeout, 1);
    expect(timeout.memory[0x0402] == 0 && timeout.memory[0x0030] == 0);

    // Two (duration, tile) streams advance independently; reaching $FF on
    // side A skips side B until the following frame.
    MemoryBus paired;
    state = base_state();
    state.script_state = 5;
    state.stream_pointer_a = 0x6100;
    state.stream_pointer_b = 0x6200;
    manager.restore(state);
    manager.export_legacy_state(paired);
    paired.memory[0x6100] = 0;
    paired.memory[0x6101] = 0x20;
    paired.memory[0x6102] = 1;
    paired.memory[0x6103] = 0x30;
    paired.memory[0x6104] = 0xFF;
    paired.memory[0x6200] = 1;
    paired.memory[0x6201] = 0x40;
    paired.memory[0x6202] = 0xFF;
    manager.advance_active_script(paired, 1);
    expect(paired.memory[0x0601] == 0x30 && paired.memory[0x0605] == 0x32);
    expect(paired.memory[0x040A] == 1 && paired.memory[0x0409] == 1);
    manager.advance_active_script(paired, 1);
    expect(paired.memory[0x0418] == 0x25 && paired.memory[0x040B] == 1);
    manager.advance_active_script(paired, 1);
    expect(paired.memory[0x0402] == 0 && paired.memory[0x0601] == 0xF0);

    // The high-bit variant copies palette colors and enters state six when
    // both streams terminate. State six uploads one 16-byte half per call.
    MemoryBus fading;
    state = base_state();
    state.script_state = 0x85;
    state.stream_pointer_a = 0x6100;
    state.stream_pointer_b = 0x6200;
    manager.restore(state);
    manager.export_legacy_state(fading);
    fading.memory[0x6100] = 0;
    fading.memory[0x6102] = 0xFF;
    fading.memory[0x6200] = 0;
    fading.memory[0x6202] = 0xFF;
    for (unsigned i = 0; i < 32; ++i)
        fading.memory[0x0140 + i] = static_cast<std::uint8_t>(0x30 + i);
    manager.advance_active_script(fading, 1);
    expect(fading.memory[0x0418] == 0x95);
    manager.advance_active_script(fading, 1);
    expect(fading.memory[0x0418] == 0x86 && fading.memory[0x040B] == 0x30);
    expect(fading.memory[0x0440] == 0x30 && fading.memory[0x045F] == 0x4F);
    manager.advance_active_script(fading, 1);
    expect(fading.memory[0x0440] == 0x20 && fading.memory[0x0409] == 4);
    expect(fading.ppu_data.size() == 16 && fading.ppu_data[0] == 0x20);
    EncounterManager resumed;
    resumed.restore(manager.state());
    MemoryBus resumed_bus;
    resumed.export_legacy_state(resumed_bus);
    expect(resumed_bus.memory[0x0440] == 0x20 &&
           resumed_bus.memory[0x045F] == 0x4F);
    fading.memory[0x040B] = 0xF0;
    state = manager.state();
    state.animation_index_b = 0xF0;
    manager.restore(state);
    fading.memory[0x0011] = 0x3B;
    for (int i = 0; i < 3; ++i)
        manager.advance_active_script(fading, 1);
    expect(fading.memory[0x0402] == 0 && manager.state().route == BankThreeRoute::None);

    // Countdown two selects the next five-byte record without reinitializing
    // the list or object frame.
    MemoryBus next;
    state = base_state();
    state.stage_countdown = 2;
    state.current_record = 0x6300;
    state.visual_block_pointer = 0x9A2A;
    manager.restore(state);
    manager.export_legacy_state(next);
    next.memory[0x6300] = 0x45;
    next.memory[0x6301] = 0x97;
    next.memory[0x6302] = 0x10;
    next.memory[0x6303] = 0x20;
    manager.advance_active_script(next, 1);
    expect(manager.state().program_pointer == 0x9745);
    expect(next.memory[0x0411] == 1 && next.memory[0x0418] == 0);
    expect(next.memory[0x060D] == 0x10 && next.memory[0x0611] == 0x12);
}
