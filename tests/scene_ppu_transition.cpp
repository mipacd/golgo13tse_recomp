#include "scene_ppu_transition.hpp"
#include "encounter_manager.hpp"

#include <array>
#include <cstdint>
#include <fstream>
#include <stdexcept>

using golgo13::decomp::BootBus;
using golgo13::decomp::BankThreeRoute;
using golgo13::decomp::EncounterManager;
using golgo13::decomp::initialize_scene_ppu_cursor;
using golgo13::decomp::scene_ppu_state_target;

void expect(bool condition) {
    if (!condition)
        throw std::runtime_error("scene PPU table or cursor differs from ROM");
}

class BankThreeBus : public BootBus {
public:
    std::array<std::uint8_t, 16384> prg{};
    std::array<std::uint8_t, 65536> memory{};

    std::uint8_t read(std::uint16_t address) override {
        return address >= 0x8000 && address < 0xC000
                   ? prg[address - 0x8000] : memory[address];
    }
    void write(std::uint16_t address, std::uint8_t value) override { memory[address] = value; }
    void wait_for_vblank() override {}
    void set_interrupts_enabled(bool) override {}
    void set_stack_pointer(std::uint8_t) override {}
};

class BufferedPpuBus final : public BankThreeBus {
public:
    std::array<std::uint8_t, 0x4000> vram{};
    std::uint16_t ppu_address = 0;
    std::uint8_t read_buffer = 0;
    bool second_address_byte = false;
    unsigned ppu_writes = 0;

    std::uint8_t read(std::uint16_t address) override {
        if (address == 0x2002) {
            second_address_byte = false;
            return memory[address];
        }
        if (address == 0x2007) {
            const std::uint8_t result = read_buffer;
            read_buffer = vram[ppu_address & 0x3FFF];
            ppu_address = static_cast<std::uint16_t>((ppu_address +
                ((memory[0x2000] & 4) != 0 ? 32 : 1)) & 0x3FFF);
            return result;
        }
        return BankThreeBus::read(address);
    }
    void write(std::uint16_t address, std::uint8_t value) override {
        BankThreeBus::write(address, value);
        if (address == 0x2006) {
            if (!second_address_byte)
                ppu_address = static_cast<std::uint16_t>((value & 0x3F) << 8);
            else
                ppu_address = static_cast<std::uint16_t>((ppu_address & 0x3F00) | value);
            second_address_byte = !second_address_byte;
        } else if (address == 0x2007) {
            vram[ppu_address & 0x3FFF] = value;
            ppu_address = static_cast<std::uint16_t>((ppu_address +
                ((memory[0x2000] & 4) != 0 ? 32 : 1)) & 0x3FFF);
            ++ppu_writes;
        }
    }
};

void check_full_transition(const BankThreeBus& rom_bus) {
    BufferedPpuBus bus;
    bus.prg = rom_bus.prg;
    bus.memory[0x00FF] = 0xB4;
    bus.memory[0x0019] = 0x08;
    bus.memory[0x0402] = 1;
    for (unsigned i = 0; i < 0x100; ++i)
        bus.vram[0x2000 + i] = static_cast<std::uint8_t>(0x20 + i);
    for (unsigned i = 0; i < 8; ++i)
        bus.vram[0x23C8 + i] = static_cast<std::uint8_t>(0xA0 + i);

    EncounterManager manager;
    manager.import_legacy_state(bus);
    for (unsigned capture = 0; capture < 4; ++capture)
        manager.advance_scene_ppu_transition(bus);
    expect(manager.state().ppu_transition_state == 2);
    expect(manager.state().transition_text_offset == 1); // $8128 falls into first draw strip.
    expect(manager.state().ppu_cursor_base == 0x88);
    expect(manager.state().transition_tiles[0] == 0xA8 &&
           manager.state().transition_tiles[0x10] == 0xC8 &&
           manager.state().transition_tiles[0x20] == 0xE8 &&
           manager.state().transition_tiles[0x30] == 0x08);
    for (unsigned i = 0; i < 8; ++i)
        expect(manager.state().transition_attributes[i] == 0xA0 + i);

    for (unsigned draw = 0; draw < 4; ++draw)
        manager.advance_scene_ppu_transition(bus);
    expect(manager.state().ppu_transition_state == 3 &&
           manager.state().transition_text_offset == 0);
    expect(bus.vram[0x2088] == bus.prg[0x2DE] &&
           bus.vram[0x2089] == bus.prg[0x2DF]);
    for (unsigned i = 0; i < 4; ++i)
        expect(bus.vram[0x23C8 + ((manager.state().ppu_attribute_index + i) & 7)] == 0xFF);

    const unsigned writes_before_wait = bus.ppu_writes;
    manager.advance_scene_ppu_transition(bus);
    expect(bus.ppu_writes == writes_before_wait);
    auto state = manager.state();
    state.transition_text_ready = 1;
    state.transition_text_tile = 0x5A;
    manager.restore(state);
    manager.advance_scene_ppu_transition(bus);
    expect(bus.ppu_writes == writes_before_wait + 1 &&
           manager.state().transition_text_ready == 0 &&
           manager.state().transition_text_tile == 0xFF);

    state = manager.state();
    state.ppu_transition_state = 4; // The text route advances this state.
    state.transition_text_delay = 0;
    manager.restore(state);
    for (unsigned delay = 0; delay < 14; ++delay)
        manager.advance_scene_ppu_transition(bus);
    expect(manager.state().ppu_transition_state == 5 &&
           manager.state().transition_text_delay == 0);
    for (unsigned clear = 0; clear < 4; ++clear)
        manager.advance_scene_ppu_transition(bus);
    expect(manager.state().ppu_transition_state == 9);
    expect(bus.vram[0x2088] == 0xFF);
    manager.advance_scene_ppu_transition(bus);
    expect(manager.state().ppu_transition_state == 10);
    for (unsigned i = 0; i < 4; ++i) {
        const unsigned attr = (manager.state().ppu_attribute_index + i) & 7;
        expect(bus.vram[0x23C8 + attr] == 0xA0 + attr);
    }

    unsigned replay_calls = 0;
    while (manager.state().ppu_transition_state == 10 && replay_calls++ < 80)
        manager.advance_scene_ppu_transition(bus);
    expect(manager.state().ppu_transition_state == 0 &&
           manager.state().route == BankThreeRoute::None &&
           bus.memory[0x0402] == 0);
    expect(bus.vram[0x2088] == 0xA8);
}

void check_column_wrap(const BankThreeBus& rom_bus) {
    BufferedPpuBus bus;
    bus.prg = rom_bus.prg;
    bus.memory[0x0019] = 0xA8; // $8261 selects cursor $9C, column 28.
    bus.memory[0x0402] = 1;
    for (unsigned i = 0; i < 4; ++i)
        bus.vram[0x209C + i] = static_cast<std::uint8_t>(0xA0 + i);
    for (unsigned i = 0; i < 12; ++i)
        bus.vram[0x2080 + i] = static_cast<std::uint8_t>(0xB0 + i);
    EncounterManager manager;
    manager.import_legacy_state(bus);
    manager.advance_scene_ppu_transition(bus);
    expect(manager.state().ppu_transition_state == 1);
    for (unsigned i = 0; i < 4; ++i)
        expect(manager.state().transition_tiles[i] == 0xA0 + i);
    for (unsigned i = 0; i < 12; ++i)
        expect(manager.state().transition_tiles[4 + i] == 0xB0 + i);

    auto state = manager.state();
    state.ppu_transition_state = 2;
    state.transition_text_offset = 0;
    manager.restore(state);
    manager.advance_scene_ppu_transition(bus);
    for (unsigned i = 0; i < 4; ++i)
        expect(bus.vram[0x209C + i] == bus.prg[0x2DE + i]);
    for (unsigned i = 0; i < 12; ++i)
        expect(bus.vram[0x2080 + i] == bus.prg[0x2E2 + i]);
}

int main(int argc, char** argv) {
    expect(argc == 2);
    BankThreeBus bus;
    std::ifstream rom(argv[1], std::ios::binary);
    expect(static_cast<bool>(rom));
    rom.seekg(16 + 3 * 16384);
    rom.read(reinterpret_cast<char*>(bus.prg.data()), bus.prg.size());
    expect(rom.gcount() == static_cast<std::streamsize>(bus.prg.size()));

    constexpr std::array<std::uint16_t, 11> targets = {
        0x8094, 0x809F, 0x812B, 0x819C, 0x81E1, 0x81FC,
        0x8201, 0x8206, 0x820B, 0x821C, 0x825D,
    };
    for (std::uint8_t state = 0; state < targets.size(); ++state) {
        bus.memory[0x0421] = state;
        expect(scene_ppu_state_target(bus) == targets[state]);
    }
    bus.memory[0x0421] = 11;
    expect(scene_ppu_state_target(bus) == 0);

    constexpr std::array<std::uint8_t, 8> cursors = {
        0x88, 0x8C, 0x90, 0x94, 0x98, 0x9C, 0x80, 0x84,
    };
    for (std::uint8_t row = 0; row < cursors.size(); ++row) {
        bus.memory[0x0019] = static_cast<std::uint8_t>(row * 32 + 8);
        initialize_scene_ppu_cursor(bus);
        expect(bus.memory[0x042D] == cursors[row]);
        expect(bus.memory[0x0425] == cursors[row]);
        expect(bus.memory[0x042E] == ((cursors[row] & 0x1F) >> 2));
    }
    check_full_transition(bus);
    check_column_wrap(bus);
}
