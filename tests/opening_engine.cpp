#include "opening_engine.hpp"
#include "scene_controller.hpp"
#include "gameplay.hpp"

#include <array>
#include <cstdint>
#include <fstream>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

using namespace golgo13::decomp;

namespace {

void expect_at(bool condition, int line) {
    if (!condition)
        throw std::runtime_error("opening state differs from ROM-derived control flow at line " +
                                 std::to_string(line));
}
#define expect(condition) expect_at((condition), __LINE__)

class OpeningBus final : public BootBus {
public:
    std::array<std::uint8_t, 65536> memory{};
    std::unique_ptr<std::array<std::uint8_t, 16384>> bank_zero;
    std::array<std::uint8_t, 16384> bank_one{};
    std::array<std::uint8_t, 16384> bank_two{};
    bool map_prg = false;
    std::uint8_t mapped_prg_bank = 5;
    std::uint8_t prg_serial_bits = 0;
    std::uint8_t prg_serial_count = 0;
    unsigned sprite_dmas = 0;
    unsigned sprite_zero_waits = 0;
    unsigned vblank_waits = 0;
    unsigned idle_cpu_cycles = 0;
    std::vector<std::uint8_t> chr_one_writes;
    std::vector<std::uint8_t> prg_bank_commits;
    std::vector<std::uint8_t> ppu_data_writes;
    std::uint8_t read(std::uint16_t address) override {
        if (map_prg && bank_zero && mapped_prg_bank == 0 &&
            address >= 0x8000 && address < 0xC000)
            return (*bank_zero)[address - 0x8000];
        if (map_prg && mapped_prg_bank == 1 &&
            address >= 0x8000 && address < 0xC000)
            return bank_one[address - 0x8000];
        if (map_prg && mapped_prg_bank == 2 &&
            address >= 0x8000 && address < 0xC000)
            return bank_two[address - 0x8000];
        return memory[address];
    }
    void write(std::uint16_t address, std::uint8_t value) override {
        memory[address] = value;
        if (address == 0x4014) ++sprite_dmas;
        if (address == 0xDFFF) chr_one_writes.push_back(value);
        if (address == 0x2007) ppu_data_writes.push_back(value);
        if (map_prg && address == 0xFFFF) {
            prg_serial_bits = static_cast<std::uint8_t>(
                prg_serial_bits | ((value & 1) << prg_serial_count));
            if (++prg_serial_count == 5) {
                mapped_prg_bank = prg_serial_bits;
                prg_bank_commits.push_back(mapped_prg_bank);
                prg_serial_bits = 0;
                prg_serial_count = 0;
            }
        }
    }
    void wait_for_vblank() override { ++vblank_waits; }
    void wait_for_sprite_zero_hit() override { ++sprite_zero_waits; }
    void elapse_cpu_cycles(std::uint16_t cycles) override { idle_cpu_cycles += cycles; }
    void set_interrupts_enabled(bool) override {}
    void set_stack_pointer(std::uint8_t) override {}
};

class Calls final : public OpeningCall, public GameplayCall {
public:
    std::vector<std::uint16_t> addresses;
    void call(BootBus&, std::uint16_t address) override { addresses.push_back(address); }
};

class SceneTickProbe final {
public:
    unsigned ticks = 0;
    void advance(BootBus& bus) {
        expect(bus.read(0x00FB) == 0);
        expect(bus.read(0x010B) == 0 && bus.read(0x010C) == 0 &&
               bus.read(0x010D) == 0);
        ++ticks;
    }
};

class StartInput final : public InputSource {
public:
    InputFrame sample() override { return {0x08, 0, 0x08}; }
};

void load_bank_five(OpeningBus& bus, const char* path) {
    std::ifstream rom(path, std::ios::binary);
    expect(static_cast<bool>(rom));
    rom.seekg(16 + 5 * 16384);
    rom.read(reinterpret_cast<char*>(bus.memory.data() + 0x8000), 16384);
    expect(rom.gcount() == 16384);
}

void load_fixed_gameplay_bank(OpeningBus& bus, const char* path) {
    std::ifstream rom(path, std::ios::binary);
    expect(static_cast<bool>(rom));
    rom.seekg(16 + 0x1C * 4096);
    rom.read(reinterpret_cast<char*>(bus.memory.data() + 0xC000), 4096);
    expect(rom.gcount() == 4096);
}

void load_bank_one(OpeningBus& bus, const char* path) {
    std::ifstream rom(path, std::ios::binary);
    expect(static_cast<bool>(rom));
    rom.seekg(16 + 1 * 16384);
    rom.read(reinterpret_cast<char*>(bus.bank_one.data()), 16384);
    expect(rom.gcount() == 16384);
    bus.map_prg = true;
}

void load_bank_two(OpeningBus& bus, const char* path) {
    std::ifstream rom(path, std::ios::binary);
    expect(static_cast<bool>(rom));
    rom.seekg(16 + 2 * 16384);
    rom.read(reinterpret_cast<char*>(bus.bank_two.data()), 16384);
    expect(rom.gcount() == 16384);
    bus.map_prg = true;
}

void check_initial_states(const char* path) {
    constexpr std::array<std::uint8_t, 5> entries{{0, 1, 2, 3, 3}};
    constexpr std::array<std::uint8_t, 5> variants{{0, 0, 0, 0x32, 0x33}};
    constexpr std::array<std::uint8_t, 5> next{{0x04, 0x2B, 0x3D, 0x5F, 0x68}};
    for (std::size_t route = 0; route < entries.size(); ++route) {
        OpeningBus bus;
        load_bank_five(bus, path);
        expect(bus.memory[0x8139] == 0xA9 && bus.memory[0x8153] == 0xA9 &&
               bus.memory[0x8158] == 0xA9 && bus.memory[0x815D] == 0xA9 &&
               bus.memory[0x8966] == 0xA9 && bus.memory[0x90B3] == 0x20 &&
               bus.memory[0x90A0] == 0xA9);
        bus.memory[0x0500] = entries[route];
        bus.memory[0x050F] = variants[route];
        bus.memory[0x00FB] = 5;
        bus.memory[0x0109] = 0x2C;
        bus.memory[0x010A] = 0x20;
        for (std::uint16_t address = 0x0510; address < 0x0600; ++address)
            bus.memory[address] = 0xA5;
        OpeningEngineManager opening;
        opening.import_legacy_state(bus);
        AudioSequenceManager audio;
        Calls calls;
        opening.advance_state(bus, calls, audio);
        expect(calls.addresses.empty() && bus.memory[0x0500] == next[route] &&
               bus.memory[0x050F] == variants[route]);
        for (std::uint16_t address = 0x0510; address < 0x0600; ++address)
            expect(bus.memory[address] == 0);
        expect(bus.memory[0x0109] == 0x2C && bus.memory[0x010A] == 0x20 &&
               bus.memory[0x00FF] == 0x30 && bus.memory[0x00FE] == 0x06 &&
               bus.memory[0x00FD] == 0 && bus.memory[0x00FC] == 0 &&
               bus.memory[0x2001] == 0x06);
        expect(bus.memory[0x4010] == 0 && bus.memory[0x4011] == 0 &&
               bus.memory[0x4015] == 0x0F && bus.memory[0x4017] == 0xC0 &&
               bus.memory[0x06E0] == 1 && bus.memory[0x06E1] == 0);
        expect(opening.snapshot().scene_scroll_delay == 0 &&
               opening.snapshot().scene_upload_tiles[0] == 0 &&
               opening.snapshot().scene_ram_program[0] == 0);
        for (std::uint16_t i = 0; i < 32; ++i)
            expect(bus.memory[0x0140 + i] == 0x0F);
        for (std::uint16_t i = 0; i < 256; ++i)
            expect(bus.memory[0x0200 + i] == 0xF0);
    }
}

void check_reset_wait_states(const char* path) {
    OpeningBus bus;
    load_bank_five(bus, path);
    expect(bus.memory[0x8457] == 0xCE && bus.memory[0x8488] == 0xEE &&
           bus.memory[0x8496] == 0xCE);
    AudioSequenceManager audio;
    Calls calls;
    OpeningEngineManager opening;

    bus.memory[0x0500] = 0x2B;
    bus.memory[0x00FE] = 0x1E;
    bus.memory[0x0140] = 0x22;
    opening.import_legacy_state(bus);
    opening.advance_state(bus, calls, audio);
    expect(bus.memory[0x0500] == 0x2C && bus.memory[0x0526] == 0x3C &&
           bus.memory[0x0140] == 0x0F && bus.memory[0x00FE] == 0x06 &&
           bus.memory[0x2001] == 0x06 && calls.addresses.empty());
    bus.memory[0x0526] = 1;
    opening.import_legacy_state(bus);
    opening.advance_state(bus, calls, audio);
    expect(bus.memory[0x0500] == 0x2D && bus.memory[0x0526] == 0);
    bus.memory[0x0500] = 0x2C;
    bus.memory[0x0526] = 0;
    opening.import_legacy_state(bus);
    opening.advance_state(bus, calls, audio);
    expect(bus.memory[0x0500] == 0x2C && bus.memory[0x0526] == 0xFF);

    bus.memory[0x0500] = 0x2A;
    bus.memory[0x0526] = 1;
    opening.import_legacy_state(bus);
    opening.advance_state(bus, calls, audio);
    expect(bus.memory[0x0500] == 0 && bus.memory[0x0526] == 0);
    bus.memory[0x0500] = 0x2A;
    opening.import_legacy_state(bus);
    opening.advance_state(bus, calls, audio);
    expect(bus.memory[0x0500] == 0x2A && bus.memory[0x0526] == 0xFF &&
           calls.addresses.empty());

    // The frame table points $3D/$3E at the same two ROM handlers.
    bus.memory[0x0500] = 0x3D;
    opening.import_legacy_state(bus);
    opening.advance_state(bus, calls, audio);
    expect(bus.memory[0x0500] == 0x3E && bus.memory[0x0526] == 0x3C);
    bus.memory[0x0526] = 1;
    opening.import_legacy_state(bus);
    opening.advance_state(bus, calls, audio);
    expect(bus.memory[0x0500] == 0x3F && bus.memory[0x0526] == 0 &&
           calls.addresses.empty());
}

void check_reused_section_handlers(const char* path) {
    constexpr std::array<std::uint16_t, 7> handlers{{
        0x82FB, 0x8306, 0x8311, 0x8322, 0x8333, 0x8344, 0x8358
    }};
    for (std::uint8_t first : {std::uint8_t{0x30}, std::uint8_t{0x3F}}) {
        OpeningBus bus;
        load_bank_five(bus, path);
        load_bank_one(bus, path);
        for (std::uint8_t i = 0; i < handlers.size(); ++i) {
            const std::uint16_t entry = static_cast<std::uint16_t>(
                0x8061 + 2 * (first + i));
            expect((bus.memory[entry] | (bus.memory[entry + 1] << 8)) ==
                   handlers[i]);
        }
        bus.memory[0x0500] = first;
        bus.memory[0x00FB] = 5;
        bus.memory[0x00FE] = 0x1E;
        bus.memory[0x050F] = 2;
        OpeningEngineManager opening;
        opening.import_legacy_state(bus);
        AudioSequenceManager audio;
        Calls calls;
        opening.advance_state(bus, calls, audio);
        expect(bus.memory[0x0500] == first + 1 && bus.memory[0x012A] == 3);
        opening.advance_state(bus, calls, audio);
        expect(bus.memory[0x0500] == first + 2 && bus.memory[0x052D] == 5);
        bus.memory[0x052C] = 15;
        opening.import_legacy_state(bus);
        opening.advance_state(bus, calls, audio);
        expect(bus.memory[0x0500] == first + 3 && bus.memory[0x0526] == 0x3C);
        bus.memory[0x0526] = 1;
        opening.import_legacy_state(bus);
        opening.advance_state(bus, calls, audio);
        expect(bus.memory[0x0500] == first + 4 && bus.memory[0x0141] == 0x0F);
        bus.memory[0x052B] = 0x58;
        opening.import_legacy_state(bus);
        opening.advance_state(bus, calls, audio);
        expect(bus.memory[0x0500] == first + 5 && bus.memory[0x052D] == 6);
        bus.memory[0x052C] = 11;
        bus.memory[0x00FE] = 0x1E;
        opening.import_legacy_state(bus);
        opening.advance_state(bus, calls, audio);
        expect(bus.memory[0x0500] == first + 6 && bus.memory[0x0526] == 0x28 &&
               bus.memory[0x00FE] == 0x06);
        bus.memory[0x0526] = 1;
        opening.import_legacy_state(bus);
        opening.advance_state(bus, calls, audio);
        expect(bus.memory[0x0500] == first + 7 && bus.memory[0x0526] == 0 &&
               calls.addresses.empty());
    }
}

void check_title_repeat_transition(const char* path) {
    OpeningBus bus;
    load_bank_five(bus, path);
    expect(bus.memory[0x843C] == 0x20 && bus.memory[0x8451] == 0x20 &&
           bus.memory[0x8C48] == 0x20);
    bus.memory[0x0500] = 0x29;
    bus.memory[0x052D] = 8;
    bus.memory[0x00FB] = 5;
    bus.memory[0x00FA] = 0x0D;
    bus.memory[0x00FE] = 0x1E;
    OpeningEngineManager opening;
    opening.import_legacy_state(bus);
    AudioSequenceManager audio;
    Calls calls;
    opening.advance_state(bus, calls, audio);
    expect(bus.memory[0x0500] == 0x29 && bus.memory[0x052C] == 1 &&
           bus.memory[0x052D] == 8 && calls.addresses.empty());
    expect(bus.chr_one_writes.size() == 10 && bus.sprite_zero_waits == 1 &&
           bus.idle_cpu_cycles == 1001 && bus.memory[0x06E0] == 0);

    bus.memory[0x052C] = 15;
    opening.import_legacy_state(bus);
    opening.advance_state(bus, calls, audio);
    expect(bus.memory[0x0500] == 0x2A && bus.memory[0x052C] == 0 &&
           bus.memory[0x052D] == 0 && bus.memory[0x0526] == 0x3C);
    expect(bus.memory[0x06E0] == 1 && bus.memory[0x06E1] == 0 &&
           bus.memory[0x0118] == 0x10 && bus.chr_one_writes.size() == 10 &&
           calls.addresses.empty());

    // Kind three's completion runs the descending $895B palette loop,
    // leaving CPU X at $FF for the sound queue tail.
    OpeningBus alternate;
    load_bank_five(alternate, path);
    alternate.memory[0x0500] = 0x29;
    alternate.memory[0x052D] = 3;
    alternate.memory[0x052C] = 15;
    alternate.memory[0x00FB] = 5;
    OpeningEngineManager other;
    other.import_legacy_state(alternate);
    AudioSequenceManager other_audio;
    other.advance_state(alternate, calls, other_audio);
    expect(alternate.memory[0x0500] == 0x2A &&
           alternate.memory[0x0118] == 0xFF &&
           alternate.memory[0x0140] == 0x0F && calls.addresses.empty());

    alternate.memory[0x0500] = 0x29;
    alternate.memory[0x052D] = 11;
    other.import_legacy_state(alternate);
    const auto unsupported_before=alternate.memory;
    expect(other.advance_state(alternate,calls,other_audio)==OpeningFrameResult::UnsupportedPalette);
    expect(calls.addresses.empty() && alternate.memory==unsupported_before);
}

void check_later_handoff_handlers(const char* path) {
    OpeningBus wait;
    load_bank_five(wait, path);
    expect(wait.memory[0x85C2] == 0xCE && wait.memory[0x84CA] == 0xAD &&
           wait.memory[0x84F3] == 0xCE);
    wait.memory[0x0500] = 0x2E;
    wait.memory[0x0526] = 2;
    wait.memory[0x00FB] = 5;
    OpeningEngineManager opening;
    opening.import_legacy_state(wait);
    AudioSequenceManager audio;
    Calls calls;
    opening.advance_state(wait, calls, audio);
    expect(wait.memory[0x0500] == 0x2E && wait.memory[0x0526] == 1 &&
           wait.memory[0x06E0] == 0);
    opening.advance_state(wait, calls, audio);
    expect(wait.memory[0x0500] == 0x2F && wait.memory[0x0526] == 0 &&
           wait.memory[0x06E0] == 1 && wait.memory[0x06E1] == 0x15 &&
           wait.memory[0x0118] == 0x5C && calls.addresses.empty());

    OpeningBus gate;
    load_bank_five(gate, path);
    gate.memory[0x0500] = 0x3A;
    gate.memory[0x00FB] = 5;
    OpeningEngineManager gated;
    gated.import_legacy_state(gate);
    AudioSequenceManager gate_audio;
    gated.advance_state(gate, calls, gate_audio);
    expect(gate.memory[0x0500] == 0x3A && gate.memory[0x06E0] == 0);
    gate.memory[0x010D] = 0x02;
    gated.advance_state(gate, calls, gate_audio);
    expect(gate.memory[0x0500] == 0x3A && gate.memory[0x06E0] == 0);
    gate.memory[0x010D] = 0x01;
    gated.advance_state(gate, calls, gate_audio);
    expect(gate.memory[0x0500] == 0x3B && gate.memory[0x06E0] == 1 &&
           gate.memory[0x06E1] == 0x0F && gate.memory[0x0118] == 0x74 &&
           calls.addresses.empty());

    OpeningBus handoff;
    load_bank_five(handoff, path);
    handoff.memory[0x0500] = 0x3C;
    handoff.memory[0x0526] = 2;
    handoff.memory[0x00FB] = 5;
    handoff.memory[0x0035] = 7;
    handoff.memory[0x0014] = 7;
    OpeningEngineManager leaving;
    leaving.import_legacy_state(handoff);
    leaving.advance_state(handoff, calls, audio);
    expect(handoff.memory[0x0526] == 1 && handoff.memory[0x00FB] == 5 &&
           handoff.memory[0x0028] == 0);
    leaving.advance_state(handoff, calls, audio);
    expect(handoff.memory[0x0500] == 0x3C && handoff.memory[0x0526] == 0 &&
           handoff.memory[0x00FB] == 0 && handoff.memory[0x0035] == 0 &&
           handoff.memory[0x0014] == 0 && handoff.memory[0x0507] == 1 &&
           handoff.memory[0x0028] == 1 && handoff.memory[0x0029] == 3 &&
           handoff.memory[0x002A] == 0x70 && handoff.memory[0x002B] == 0xAA &&
           calls.addresses.empty());
    expect(leaving.snapshot().scene_handoff_marker == 1 &&
           leaving.snapshot().handoff_palette_hold == 0 &&
           leaving.snapshot().pending_scene[3] == 0xAA);
    OpeningEngineManager restored;
    restored.restore(leaving.snapshot());
    OpeningBus copy;
    restored.export_legacy_state(copy);
    expect(copy.memory[0x0507] == 1 && copy.memory[0x0028] == 1 &&
           copy.memory[0x0029] == 3 && copy.memory[0x002B] == 0xAA &&
           copy.memory[0x0035] == 0);
}

void check_state_two_d_scene(const char* path) {
    OpeningBus bus;
    load_bank_five(bus, path);
    expect(bus.memory[0x85BC] == 0xEE && bus.memory[0x9785] == 0xA9 &&
           bus.memory[0x9681] == 0xA0 && bus.memory[0x997B] == 0x20 &&
           bus.memory[0x97A9] == 0xDF && bus.memory[0x97AA] == 0x97);
    bus.memory[0x0500] = 0x2D;
    bus.memory[0x00FB] = 5;
    bus.memory[0x00FE] = 0x1E;
    OpeningEngineManager opening;
    opening.import_legacy_state(bus);
    AudioSequenceManager audio;
    Calls calls;
    opening.advance_state(bus, calls, audio);
    expect(calls.addresses.empty() && bus.memory[0x0500] == 0x2E &&
           bus.memory[0x0526] == 0x12 && bus.memory[0x0501] == 0x28 &&
           bus.memory[0x0502] == 0xC0 && bus.memory[0x0510] == 1 &&
           bus.memory[0x0511] == 0x78);
    expect(bus.memory[0x00F8] == 0x1D && bus.memory[0x00F9] == 0x1A &&
           bus.memory[0x00FA] == 0x0D && bus.memory[0x00FE] == 0x06);
    expect(bus.ppu_data_writes.size() >= 1024);
    for (std::size_t i = 0; i < 1024; ++i)
        expect(bus.ppu_data_writes[i] == 0xFF);
    expect(bus.memory[0x014F] == 0x0F && bus.memory[0x0150] == 0x22 &&
           bus.memory[0x0151] == 0x31 && bus.memory[0x0143] == 0x0F);
    expect(bus.memory[0x0200] == 0x70 && bus.memory[0x0201] == 0x71 &&
           bus.memory[0x0202] == 0x20 && bus.memory[0x0203] == 0xA4);
    expect(bus.memory[0x0238] == 0x44 && bus.memory[0x0239] == 0x3C &&
           bus.memory[0x023A] == 1 && bus.memory[0x023B] == 0);
    expect(bus.memory[0x0294] == 0x44 && bus.memory[0x0295] == 0xCE &&
           bus.memory[0x0296] == 1 && bus.memory[0x0297] == 8 &&
           bus.memory[0x02A8] == 0xF0);
    expect(bus.memory[0x06E0] == 1 && bus.memory[0x06E1] == 0 &&
           bus.memory[0x0118] == 0);
    const OpeningState saved = opening.snapshot();
    expect(saved.cutscene_pose == 1 && saved.cutscene_template_limit == 0x78 &&
           saved.opening_oam[0] == 0x70 && saved.opening_oam[0x94] == 0x44);
    OpeningEngineManager restored;
    restored.restore(saved);
    OpeningBus copy;
    restored.export_legacy_state(copy);
    expect(copy.memory[0x0510] == 1 && copy.memory[0x0511] == 0x78 &&
           copy.memory[0x0200] == 0x70 && copy.memory[0x0294] == 0x44);

    expect(bus.memory[0x85D0] == 0xA9 && bus.memory[0x85DC] == 0x20 &&
           bus.memory[0x85DF] == 0x2C && bus.memory[0x85FA] == 0xAD &&
           bus.memory[0x8601] == 0xEE);
    bus.memory[0x0500] = 0x2F;
    opening.import_legacy_state(bus);
    opening.advance_state(bus, calls, audio);
    expect(bus.memory[0x0500] == 0x2F && bus.memory[0x0510] == 2 &&
           bus.memory[0x00F9] == 0x0F && bus.memory[0x00FE] == 0x1E &&
           bus.memory[0x0297] == 0x30 && bus.sprite_zero_waits == 1 &&
           bus.idle_cpu_cycles == 3864 && calls.addresses.empty());
    bus.memory[0x010D] = 0x08;
    opening.advance_state(bus, calls, audio);
    expect(bus.memory[0x0500] == 0x30 && bus.memory[0x0510] == 3 &&
           bus.memory[0x00F9] == 0x0F && bus.memory[0x00FE] == 0x06 &&
           bus.sprite_zero_waits == 2 && bus.idle_cpu_cycles == 7728 &&
           calls.addresses.empty());
}

void check_state_three_b_script(const char* path) {
    OpeningBus bus;
    load_bank_five(bus, path);
    expect(bus.memory[0x84DA] == 0x20 && bus.memory[0x986D] == 0x20 &&
           bus.memory[0x9895] == 0x0A && bus.memory[0x98D5] == 0xE5 &&
           bus.memory[0x98DD] == 0x2D);
    bus.memory[0x0500] = 0x3B;
    bus.memory[0x00FB] = 5;
    OpeningEngineManager opening;
    opening.import_legacy_state(bus);
    AudioSequenceManager audio;
    Calls calls;
    opening.advance_state(bus, calls, audio);
    expect(bus.memory[0x0500] == 0x3B && bus.memory[0x0505] == 1 &&
           bus.memory[0x06E0] == 0 && calls.addresses.empty());
    expect(bus.memory[0x0200] == 0x57 && bus.memory[0x0201] == 0xD4 &&
           bus.memory[0x0202] == 0x21 && bus.memory[0x0203] == 0x68);
    expect(bus.memory[0x023C] == 0x67 && bus.memory[0x023D] == 0xDC &&
           bus.memory[0x023E] == 0x21 && bus.memory[0x023F] == 0x80);
    expect(opening.snapshot().cutscene_script_tick == 1 &&
           opening.snapshot().opening_oam[0] == 0x57);

    bus.memory[0x0505] = 0x7F;
    opening.import_legacy_state(bus);
    opening.advance_state(bus, calls, audio);
    expect(bus.memory[0x0500] == 0x3C && bus.memory[0x0505] == 0 &&
           bus.memory[0x0526] == 0x5A && bus.memory[0x0140] == 0x0F &&
           bus.memory[0x015F] == 0x0F && bus.memory[0x06E0] == 1 &&
           bus.memory[0x06E1] == 0 && bus.memory[0x0118] == 0xFF && // $895B clears after the sprite loop.
           calls.addresses.empty());
    const OpeningState saved = opening.snapshot();
    OpeningEngineManager restored;
    restored.restore(saved);
    OpeningBus copy;
    restored.export_legacy_state(copy);
    expect(copy.memory[0x0505] == 0 && copy.memory[0x0200] == 0x57 &&
           copy.memory[0x0526] == 0x5A);
}

void check_script_choice_states(const char* path) {
    OpeningBus bus;
    load_bank_five(bus, path);
    expect(bus.memory[0x8520] == 0xEE && bus.memory[0x8535] == 0xAD &&
           bus.memory[0x8554] == 0x20 && bus.memory[0x976B] == 0xEE &&
           bus.memory[0x9955] == 0x34 && bus.memory[0x977D] == 0x17);
    bus.memory[0x00FB] = 5;
    bus.memory[0x0500] = 0x47;
    bus.memory[0x00FE] = 0x06;
    OpeningEngineManager opening;
    opening.import_legacy_state(bus);
    AudioSequenceManager audio;
    Calls calls;

    opening.advance_state(bus, calls, audio);
    expect(bus.memory[0x0500] == 0x48 && bus.memory[0x00FE] == 0x1E &&
           bus.memory[0x0528] == 0x72 && bus.memory[0x0529] == 4 &&
           bus.memory[0x06E0] == 1 && bus.memory[0x06E1] == 0x1E &&
           bus.memory[0x0118] == 0x8E && calls.addresses.empty());
    opening.advance_state(bus, calls, audio);
    expect(bus.memory[0x0500] == 0x48 && bus.memory[0x06E0] == 1);

    bus.memory[0x0528] = bus.memory[0x0529] = 0;
    opening.import_legacy_state(bus);
    opening.advance_state(bus, calls, audio);
    expect(bus.memory[0x0528] == 0x72 && bus.memory[0x0529] == 4 &&
           bus.memory[0x06E0] == 2 && bus.memory[0x06E2] == 0x1E &&
           bus.memory[0x0118] == 0x90);

    bus.memory[0x010D] = 2;
    opening.advance_state(bus, calls, audio);
    expect(bus.memory[0x0500] == 0x49 && bus.memory[0x0200] == 0x6F &&
           bus.memory[0x0201] == 0xE0 && bus.memory[0x0202] == 0x22 &&
           bus.memory[0x0203] == 0x70 && bus.memory[0x06E0] == 3 &&
           bus.memory[0x06E3] == 0x1D && bus.memory[0x0118] == 0x3C &&
           calls.addresses.empty());

    bus.memory[0x010D] = 0;
    opening.advance_state(bus, calls, audio);
    expect(bus.memory[0x0504] == 1 && bus.memory[0x0159] == 0x17 &&
           bus.memory[0x06E0] == 3);
    for (unsigned tick = 0; tick < 3; ++tick)
        opening.advance_state(bus, calls, audio);
    expect(bus.memory[0x0504] == 4 && bus.memory[0x0159] == 0x07);
    bus.memory[0x0528] = bus.memory[0x0529] = 0;
    opening.import_legacy_state(bus);
    opening.advance_state(bus, calls, audio);
    expect(bus.memory[0x0500] == 0x49 && bus.memory[0x06E0] == 4 &&
           bus.memory[0x06E4] == 0x1E && bus.memory[0x0118] == 0x92);
    bus.memory[0x010D] = 1;
    opening.advance_state(bus, calls, audio);
    expect(bus.memory[0x0500] == 0x4A && bus.memory[0x06E0] == 5 &&
           bus.memory[0x06E5] == 0x0F && bus.memory[0x0118] == 0x92 &&
           calls.addresses.empty());
    OpeningEngineManager restored;
    restored.restore(opening.snapshot());
    OpeningBus copy;
    restored.export_legacy_state(copy);
    expect(copy.memory[0x0504] == 6 && copy.memory[0x0159] ==
           bus.memory[0x0159]);
}

void check_script_pause_states(const char* path) {
    for (std::uint8_t phase : {std::uint8_t{0x4B}, std::uint8_t{0x4C}}) {
        OpeningBus waiting;
        load_bank_five(waiting, path);
        waiting.memory[0x00FB] = 5;
        waiting.memory[0x0500] = phase;
        waiting.memory[0x0526] = 2;
        OpeningEngineManager waiting_opening;
        waiting_opening.import_legacy_state(waiting);
        AudioSequenceManager waiting_audio;
        Calls waiting_calls;
        waiting_opening.advance_state(waiting, waiting_calls, waiting_audio);
        expect(waiting.memory[0x0500] == phase && waiting.memory[0x0526] == 1 &&
               waiting.memory[0x0528] == 0x72 && waiting.memory[0x0529] == 4 &&
               waiting.memory[0x06E1] == 0x1E &&
               waiting.memory[0x0118] == static_cast<std::uint8_t>(phase * 2) &&
               waiting_calls.addresses.empty());
    }
    OpeningBus bus;
    load_bank_five(bus, path);
    expect(bus.memory[0x857E] == 0xCE && bus.memory[0x8591] == 0xCE &&
           bus.memory[0x85A8] == 0xAD && bus.memory[0x895B] == 0xA9);
    bus.memory[0x00FB] = 5;
    bus.memory[0x0500] = 0x4B;
    bus.memory[0x0526] = 1;
    bus.memory[0x0140] = 0x22;
    bus.memory[0x0200] = 0x44;
    OpeningEngineManager opening;
    opening.import_legacy_state(bus);
    AudioSequenceManager audio;
    Calls calls;
    opening.advance_state(bus, calls, audio);
    expect(bus.memory[0x0500] == 0x4C && bus.memory[0x0526] == 0xF0 &&
           bus.memory[0x0140] == 0x0F && bus.memory[0x0200] == 0xF0 &&
           opening.snapshot().opening_oam[0] == 0xF0 && calls.addresses.empty());

    bus.memory[0x0526] = 1;
    opening.import_legacy_state(bus);
    opening.advance_state(bus, calls, audio);
    expect(bus.memory[0x0500] == 0x4D && bus.memory[0x0526] == 2 &&
           bus.memory[0x00FF] == 0x33 && bus.memory[0x014F] == 0x20 &&
           opening.snapshot().transition_palette[15] == 0x20);
    bus.memory[0x0528] = 1;
    opening.import_legacy_state(bus);
    opening.advance_state(bus, calls, audio);
    expect(bus.memory[0x0500] == 0x4D && bus.memory[0x0526] == 2 &&
           bus.memory[0x06E0] == 0);

    bus.memory[0x0528] = 0;
    opening.import_legacy_state(bus);
    opening.advance_state(bus, calls, audio);
    expect(bus.memory[0x0500] == 0x4D && bus.memory[0x0526] == 1 &&
           bus.memory[0x0528] == 0x72 && bus.memory[0x0529] == 4 &&
           bus.memory[0x06E0] == 1 && bus.memory[0x06E1] == 0x1E &&
           bus.memory[0x0118] == 0x9A);
    bus.memory[0x0528] = bus.memory[0x0529] = 0;
    opening.import_legacy_state(bus);
    opening.advance_state(bus, calls, audio);
    expect(bus.memory[0x0500] == 0x4E && bus.memory[0x0526] == 0 &&
           bus.memory[0x06E0] == 1 && calls.addresses.empty());
}

void check_script_formation_state(const char* path) {
    for (const std::uint8_t stage : {std::uint8_t{0}, std::uint8_t{1},
                                     std::uint8_t{6}, std::uint8_t{0x0F}}) {
        OpeningBus bus;
        load_bank_five(bus, path);
        expect(bus.memory[0x8566] == 0x20 && bus.memory[0x9848] == 0xA9 &&
               bus.memory[0x8CC4] == 0xA2 && bus.memory[0x995D] == 0x51);
        bus.memory[0x00FB] = 5;
        bus.memory[0x0500] = 0x4A;
        bus.memory[0x052E] = stage;
        bus.memory[0x052F] = 1;
        OpeningEngineManager opening;
        opening.import_legacy_state(bus);
        AudioSequenceManager audio;
        Calls calls;
        opening.advance_state(bus, calls, audio);
        expect(calls.addresses.empty() &&
               bus.memory[0x0531] == (stage < 6 ? 0x59 : 0x58) &&
               bus.memory[0x0532] == 0x58);
        if (stage == 0) {
            expect(bus.memory[0x0500] == 0x4B && bus.memory[0x052E] == 0 &&
                   bus.memory[0x06E0] == 1 && bus.memory[0x06E1] == 0x11 &&
                   bus.memory[0x0526] == 0x3C && bus.memory[0x0200] == 0x7F &&
                   bus.memory[0x02C0] == 0xF0);
        } else if (stage == 1) {
            expect(bus.memory[0x0500] == 0x4A && bus.memory[0x052E] == 1 &&
                   bus.memory[0x06E0] == 1 && bus.memory[0x06E1] == 0x1E &&
                   bus.memory[0x0528] == 0x72 && bus.memory[0x0529] == 4 &&
                   bus.memory[0x02C0] == 0x6F && bus.memory[0x02C1] == 0xE0 &&
                   bus.memory[0x02C2] == 0x22 && bus.memory[0x02C3] == 0x70);
        } else if (stage == 6) {
            expect(bus.memory[0x0500] == 0x4A && bus.memory[0x052E] == 6 &&
                   bus.memory[0x06E0] == 1 && bus.memory[0x06E1] == 0x1E &&
                   bus.memory[0x0528] == 0x72 && bus.memory[0x0529] == 4 &&
                   bus.memory[0x02C0] == 0x7F &&
                   bus.memory[0x02C1] == 0xE8 && bus.memory[0x02C2] == 0x20 &&
                   bus.memory[0x02C3] == 0x64);
        } else {
            expect(bus.memory[0x0500] == 0x4B && bus.memory[0x052E] == 0 &&
                   bus.memory[0x0526] == 0x3C && bus.memory[0x0200] == 0x7F &&
                   bus.memory[0x0201] == 0xE8 && bus.memory[0x0202] == 0x20 &&
                   bus.memory[0x0203] == 0x64 && bus.memory[0x02C0] == 0xF0);
        }
        const OpeningState saved = opening.snapshot();
        OpeningEngineManager restored;
        restored.restore(saved);
        OpeningBus copy;
        restored.export_legacy_state(copy);
        expect(copy.memory[0x0500] == bus.memory[0x0500] &&
               copy.memory[0x052E] == bus.memory[0x052E] &&
               copy.memory[0x0200] == bus.memory[0x0200]);
    }
}

void check_script_scene_setup(const char* path) {
    OpeningBus bus;
    load_bank_five(bus, path);
    expect(bus.memory[0x8513] == 0x20 && bus.memory[0x849F] == 0xEE &&
           bus.memory[0x948C] == 0xA9 && bus.memory[0x94AF] == 0xE7);
    bus.memory[0x00FB] = 5;
    bus.memory[0x0500] = 0x46;
    OpeningEngineManager opening;
    opening.import_legacy_state(bus);
    AudioSequenceManager audio;
    Calls calls;
    opening.advance_state(bus, calls, audio);
    expect(calls.addresses.empty() && bus.memory[0x0500] == 0x47 &&
           bus.memory[0x00FF] == 0x30 && bus.memory[0x00FE] == 0x06 &&
           bus.memory[0x2001] == 0x06 && bus.memory[0x00F8] == 0x1E &&
           bus.memory[0x00F9] == 0x0F && bus.memory[0x00FA] == 0x0D &&
           bus.memory[0x0501] == 0 && bus.memory[0x0502] == 0xD0);
    expect(bus.ppu_data_writes.size() > 2048);
    for (unsigned i = 0; i < 1024; ++i)
        expect(bus.ppu_data_writes[i] == 0xFE &&
               bus.ppu_data_writes[1024 + i] == 0xFF);
    for (unsigned color = 0; color < 32; ++color)
        expect(bus.memory[0x0140 + color] == bus.memory[0x94C7 + color] &&
               opening.snapshot().transition_palette[color] ==
                   bus.memory[0x94C7 + color]);
    // $8513 returns from $849F before clearing OAM and drawing list five.
    expect(bus.memory[0x0200] == 0x6F && bus.memory[0x0201] == 0xEC &&
           bus.memory[0x0202] == 0x22 && bus.memory[0x0203] == 0x70 &&
           opening.snapshot().opening_oam[0] == 0x6F);
}

void check_script_scene_motion(const char* path) {
    OpeningBus bus;
    load_bank_five(bus, path);
    load_fixed_gameplay_bank(bus, path);
    expect(bus.memory[0x84B0] == 0x20 && bus.memory[0x9974] == 0xA0 &&
           bus.memory[0x9438] == 0xEE);
    bus.memory[0x00FB] = 5;
    bus.memory[0x0500] = 0x39;
    bus.memory[0x0501] = 0x74;
    bus.memory[0x0502] = 0x70;
    OpeningEngineManager opening;
    opening.import_legacy_state(bus);
    AudioSequenceManager audio;
    Calls calls;
    opening.advance_state(bus, calls, audio);
    expect(calls.addresses.empty() && bus.memory[0x0500] == 0x39 &&
           bus.memory[0x0503] == 1 && bus.memory[0x0108] == 1 &&
           bus.memory[0x0511] == 0x84);
    expect(bus.memory[0x0501] == 0x74 && bus.memory[0x0502] == 0x70);
    expect(bus.memory[0x0200] == 0x10 && bus.memory[0x0201] == 0x90 &&
           bus.memory[0x0202] == 0x20 && bus.memory[0x0203] == 0x80);
    expect(bus.memory[0x02B0] == 0xF0); // 44 records occupy $0200-$02AF.

    // With B newly pressed inside the ROM's rectangle, $9438 sets a two-
    // tick wait; $84B0 then advances and draws packed sprite lists zero/one.
    bus.memory[0x010D] = 2;
    opening.advance_state(bus, calls, audio);
    expect(calls.addresses.empty() && bus.memory[0x0500] == 0x3A &&
           bus.memory[0x0526] == 2 && bus.memory[0x0503] == 2 &&
           bus.memory[0x0108] == 2);
    expect(bus.memory[0x0200] == 0x57 && bus.memory[0x0201] == 0xD4 &&
           bus.memory[0x0202] == 0x21 && bus.memory[0x0203] == 0x68);
    const OpeningState saved = opening.snapshot();
    OpeningEngineManager restored;
    restored.restore(saved);
    OpeningBus copied;
    restored.export_legacy_state(copied);
    expect(copied.memory[0x0503] == 2 && copied.memory[0x0108] == 2 &&
           copied.memory[0x0200] == 0x57);

    // $0503 skips zero, and $C2A3 drops carry when its cursor wraps.
    OpeningBus wrapped;
    load_bank_five(wrapped, path);
    load_fixed_gameplay_bank(wrapped, path);
    wrapped.memory[0x00FB] = 5;
    wrapped.memory[0x0500] = 0x39;
    wrapped.memory[0x0501] = 0x74;
    wrapped.memory[0x0502] = 0x70;
    wrapped.memory[0x0503] = 0xFF;
    wrapped.memory[0x0108] = 0x1F;
    OpeningEngineManager wrap_opening;
    wrap_opening.import_legacy_state(wrapped);
    Calls wrap_calls;
    wrap_opening.advance_state(wrapped, wrap_calls, audio);
    expect(wrap_calls.addresses.empty() && wrapped.memory[0x0500] == 0x39);
    expect(wrapped.memory[0x0503] == 1 && wrapped.memory[0x0108] == 0);
    expect(wrapped.memory[0x0501] == 0x73 && wrapped.memory[0x0502] == 0x71);
}

void check_late_scene_transition(const char* path) {
    OpeningBus bus;
    load_bank_five(bus, path);
    constexpr std::array<std::uint8_t, 9> states = {
        0x58, 0x59, 0x5A, 0x5B, 0x5C, 0x5D, 0x68, 0x69, 0x6A
    };
    constexpr std::array<std::uint16_t, 9> targets = {
        0x869C, 0x86A2, 0x86BB, 0x86CC, 0x86D2,
        0x86DD, 0x86CC, 0x86D2, 0x86DD
    };
    for (unsigned i = 0; i < states.size(); ++i) {
        const std::uint16_t table = static_cast<std::uint16_t>(0x8061 + states[i] * 2);
        expect(static_cast<std::uint16_t>(bus.memory[table] |
               (bus.memory[table + 1] << 8)) == targets[i]);
    }
    bus.memory[0x00FB] = 5;
    bus.memory[0x0500] = 0x58;
    bus.memory[0x012A] = 0x77;
    bus.memory[0x00FE] = 0x1E;
    OpeningEngineManager opening;
    opening.import_legacy_state(bus);
    Calls calls;
    AudioSequenceManager audio;
    opening.advance_state(bus, calls, audio);
    expect(calls.addresses.empty() && bus.memory[0x0500] == 0x59 &&
           bus.memory[0x012A] == 0x77 && bus.memory[0x00FE] == 0x06 &&
           bus.ppu_data_writes.size() >= 2048);
    opening.advance_state(bus, calls, audio); // Unmarked $59 skips setup.
    expect(bus.memory[0x0500] == 0x5A && bus.memory[0x0547] == 0);
    opening.advance_state(bus, calls, audio); // Unmarked $5A skips scroll.
    expect(bus.memory[0x0500] == 0x5B && calls.addresses.empty());

    OpeningBus marked;
    load_bank_five(marked, path);
    load_bank_one(marked, path);
    marked.memory[0x00FB] = 5;
    marked.memory[0x0500] = 0x59;
    marked.memory[0x0507] = 1;
    marked.memory[0x00FE] = 0x06;
    OpeningEngineManager marked_opening;
    marked_opening.import_legacy_state(marked);
    Calls marked_calls;
    marked_opening.advance_state(marked, marked_calls, audio);
    expect(marked_calls.addresses.empty() && marked.memory[0x0500] == 0x5A &&
           marked.memory[0x0545] == 1 && marked.memory[0x0547] == 0x3C &&
           marked.memory[0x0513] == marked.memory[0x8F46] &&
           marked.memory[0x00FE] == 0x1E && marked.memory[0x2001] == 0);
    marked_opening.advance_state(marked, marked_calls, audio);
    expect(marked_calls.addresses.empty() && marked.memory[0x0500] == 0x5A &&
           marked.memory[0x0547] == 0x3B &&
           marked.prg_bank_commits == std::vector<std::uint8_t>({1, 5}));

    for (const std::uint8_t start : {std::uint8_t{0x5B}, std::uint8_t{0x68}}) {
        OpeningBus scene;
        load_bank_five(scene, path);
        scene.memory[0x0500] = start;
        scene.memory[0x00FE] = 0x1E;
        scene.memory[0x0140] = 0x27;
        scene.memory[0x0200] = 0x44;
        OpeningEngineManager scene_opening;
        scene_opening.import_legacy_state(scene);
        Calls scene_calls;
        scene_opening.advance_state(scene, scene_calls, audio);
        expect(scene_calls.addresses.empty() &&
               scene.memory[0x0500] == start + 1 &&
               scene.memory[0x00F8] == 0x1C && scene.memory[0x00F9] == 0x14 &&
               scene.memory[0x00FA] == 0x14 &&
               scene.memory[0x0140] == 0x0F && scene.memory[0x0200] == 0xF0);
        expect(scene.memory[0x00FF] == 0x30 && scene.memory[0x00FE] == 0x06 &&
               scene.memory[0x00FD] == 0 && scene.memory[0x00FC] == 0 &&
               scene.memory[0x2001] == 0x06 &&
               scene.ppu_data_writes.size() > 1024);
        for (unsigned i = 0; i < 1024; ++i)
            expect(scene.ppu_data_writes[i] == 0xFF);
        constexpr std::array<std::uint8_t, 16> inline_tiles = {
            0xA0, 0xA2, 0xA4, 0xA6, 0xA1, 0xA3, 0xA5, 0xA7,
            0xA8, 0xAA, 0xAC, 0xAE, 0xA9, 0xAB, 0xAD, 0xAF
        };
        expect(scene.ppu_data_writes.size() == 1024 + inline_tiles.size());
        for (unsigned i = 0; i < inline_tiles.size(); ++i)
            expect(scene.ppu_data_writes[1024 + i] == inline_tiles[i]);
    }

    for (const std::uint8_t start : {std::uint8_t{0x5C}, std::uint8_t{0x69}}) {
        OpeningBus palette;
        load_bank_five(palette, path);
        palette.memory[0x0500] = start;
        palette.memory[0x00FE] = 0x06;
        OpeningEngineManager palette_opening;
        palette_opening.import_legacy_state(palette);
        Calls palette_calls;
        palette_opening.advance_state(palette, palette_calls, audio);
        expect(palette_calls.addresses.empty() &&
               palette.memory[0x0500] == start + 1 &&
               palette.memory[0x052D] == 1 &&
               palette.memory[0x00FE] == 0x1E && palette.memory[0x2001] == 0);
        palette_opening.advance_state(palette, palette_calls, audio);
        expect(palette_calls.addresses.empty() &&
               palette.memory[0x0500] == start + 1 &&
               palette.memory[0x052C] == 1);
        palette.memory[0x052C] = 0x13; // Next $8AE1 tick completes kind one.
        palette_opening.import_legacy_state(palette);
        palette_opening.advance_state(palette, palette_calls, audio);
        expect(palette_calls.addresses.empty() &&
               palette.memory[0x0500] == start + 2 &&
               palette.memory[0x052C] == 0 && palette.memory[0x052D] == 0);
    }

    OpeningBus nested;
    load_bank_five(nested, path);
    expect(static_cast<std::uint16_t>(nested.memory[0x811F] |
           (nested.memory[0x8120] << 8)) == 0x86EA); // State $5F.
    nested.memory[0x0500] = 0x5F;
    nested.memory[0x00FE] = 0x1E;
    nested.memory[0x050F] = 0x32;
    OpeningEngineManager nested_opening;
    nested_opening.import_legacy_state(nested);
    Calls nested_calls;
    nested_opening.advance_state(nested, nested_calls, audio);
    expect(nested_calls.addresses.empty() && nested.memory[0x0500] == 0x60 &&
           nested.memory[0x012A] == 6 && nested.memory[0x050F] == 0x33 &&
           nested.memory[0x00F8] == 0x1C && nested.memory[0x00F9] == 0x0B &&
           nested.memory[0x00FA] == 0x0D && nested.memory[0x014F] == 0x20 &&
           nested.memory[0x0200] == 0xF0);
    expect(nested.memory[0x0038] == 0xC8 && nested.memory[0x0526] == 0x1E &&
           nested.memory[0x0528] == 0x80 && nested.memory[0x0529] == 2 &&
           nested.memory[0x00FF] == 0x30 && nested.memory[0x00FE] == 0x06 &&
           nested.memory[0x06E0] == 2 && nested.memory[0x06E1] == 0x0B &&
           nested.memory[0x06E2] == 0x29);
    constexpr std::array<std::uint8_t, 15> ending_tiles = {
        0x93, 0x8E, 0xFF, 0x81, 0x84, 0xFF, 0x82, 0x8E,
        0x8D, 0x93, 0x88, 0x8D, 0x94, 0x84, 0x83
    };
    expect(nested.ppu_data_writes.size() == 1024 + ending_tiles.size());
    for (unsigned i = 0; i < ending_tiles.size(); ++i)
        expect(nested.ppu_data_writes[1024 + i] == ending_tiles[i]);
}

void check_following_tableau_setup(const char* path) {
    OpeningBus bus;
    load_bank_five(bus, path);
    expect(bus.memory[0x8608] == 0xEE && bus.memory[0x9D4A] == 0x20 &&
           bus.memory[0x9D66] == 0x7A && bus.memory[0x9D7A] == 0x21);
    bus.memory[0x00FB] = 5;
    bus.memory[0x0500] = 0x4E;
    bus.memory[0x00FE] = 0x1E;
    bus.memory[0x0200] = 0x44;
    OpeningEngineManager opening;
    opening.import_legacy_state(bus);
    AudioSequenceManager audio;
    Calls calls;
    opening.advance_state(bus, calls, audio);
    expect(calls.addresses.empty() && bus.memory[0x0500] == 0x4F &&
           bus.memory[0x00F8] == 0x1C && bus.memory[0x00F9] == 0x1F &&
           bus.memory[0x00FA] == 0x0D && bus.memory[0x00FE] == 0x06 &&
           bus.memory[0x00FF] == 0x30 && bus.memory[0x00FD] == 0 &&
           bus.memory[0x00FC] == 0 && bus.memory[0x0140] == 0x0F &&
           bus.memory[0x014F] == 0x20 && bus.memory[0x0200] == 0xF0 &&
           bus.memory[0x0526] == 0x78 && bus.memory[0x06E0] == 1 &&
           bus.memory[0x06E1] == 0x0A && bus.memory[0x0118] == 0);
    expect(bus.ppu_data_writes.size() > 1024);
    for (unsigned i = 0; i < 1024; ++i)
        expect(bus.ppu_data_writes[i] == 0xFF);
}

void check_tableau_wait_states(const char* path) {
    OpeningBus bus;
    load_bank_five(bus, path);
    expect(bus.memory[0x860E] == 0xCE && bus.memory[0x861F] == 0xCE &&
           bus.memory[0x862D] == 0xCE);
    bus.memory[0x00FB] = 5;
    bus.memory[0x0500] = 0x4F;
    bus.memory[0x0526] = 1;
    bus.memory[0x00FE] = 0x06;
    OpeningEngineManager opening;
    opening.import_legacy_state(bus);
    AudioSequenceManager audio;
    Calls calls;
    opening.advance_state(bus, calls, audio);
    expect(bus.memory[0x0500] == 0x50 && bus.memory[0x0526] == 0x78 &&
           bus.memory[0x00FE] == 0x1E && bus.memory[0x2001] == 0);
    bus.memory[0x0526] = 1;
    opening.import_legacy_state(bus);
    opening.advance_state(bus, calls, audio);
    expect(bus.memory[0x0500] == 0x51 && bus.memory[0x0526] == 0x78 &&
           bus.memory[0x00FE] == 0x1E);
    bus.memory[0x0526] = 2;
    bus.memory[0x0512] = 9;
    opening.import_legacy_state(bus);
    opening.advance_state(bus, calls, audio);
    expect(bus.memory[0x0500] == 0x51 && bus.memory[0x0526] == 1 &&
           bus.memory[0x00FE] == 0x06 && bus.memory[0x2001] == 0x06 &&
           bus.memory[0x0512] == 9);
    opening.advance_state(bus, calls, audio);
    expect(bus.memory[0x0500] == 0x52 && bus.memory[0x0526] == 0 &&
           bus.memory[0x0512] == 0 && bus.memory[0x00F8] == 0x1C &&
           bus.memory[0x00F9] == 0x10 && bus.memory[0x00FA] == 0x0D &&
           opening.snapshot().tableau_step == 0 && calls.addresses.empty());
}

void check_tableau_loop_states(const char* path) {
    OpeningBus bus;
    load_bank_five(bus, path);
    expect(bus.memory[0x864C] == 0xAD && bus.memory[0x865D] == 0xAD);
    bus.memory[0x00FB] = 5;
    bus.memory[0x0500] = 0x53;
    bus.memory[0x0526] = 2;
    OpeningEngineManager opening;
    opening.import_legacy_state(bus);
    AudioSequenceManager audio;
    Calls calls;
    opening.advance_state(bus, calls, audio);
    expect(bus.memory[0x0500] == 0x54 && bus.memory[0x0526] == 2);
    bus.memory[0x0500] = 0x53;
    bus.memory[0x0512] = 1;
    bus.memory[0x00FE] = 0x06;
    opening.import_legacy_state(bus);
    opening.advance_state(bus, calls, audio);
    expect(bus.memory[0x0500] == 0x53 && bus.memory[0x0526] == 1 &&
           bus.memory[0x00FE] == 0x06);
    opening.advance_state(bus, calls, audio);
    expect(bus.memory[0x0500] == 0x54 && bus.memory[0x0526] == 0 &&
           bus.memory[0x00FE] == 0x1E && bus.memory[0x2001] == 0);
    bus.memory[0x0526] = 2;
    opening.import_legacy_state(bus);
    opening.advance_state(bus, calls, audio);
    expect(bus.memory[0x0500] == 0x54 && bus.memory[0x0526] == 1);
    opening.advance_state(bus, calls, audio);
    expect(bus.memory[0x0500] == 0x52 && bus.memory[0x0526] == 0 &&
           calls.addresses.empty());
    bus.memory[0x0500] = 0x54;
    bus.memory[0x0512] = 0;
    bus.memory[0x0526] = 9;
    opening.import_legacy_state(bus);
    opening.advance_state(bus, calls, audio);
    expect(bus.memory[0x0500] == 0x55 && bus.memory[0x0526] == 9 &&
           opening.snapshot().tableau_step == 0 && calls.addresses.empty());
}

void check_tableau_records(const char* path) {
    for (const std::uint8_t record : {std::uint8_t{0}, std::uint8_t{1},
                                      std::uint8_t{13}}) {
        OpeningBus bus;
        load_bank_five(bus, path);
        load_bank_two(bus, path);
        expect(bus.memory[0x8646] == 0xEE && bus.memory[0x9A2E] == 0x20 &&
               bus.memory[0x9CB8] == 0x4F && bus.memory[0x9CC5] == 0xFF);
        bus.memory[0x00FB] = 5;
        bus.memory[0x0500] = 0x52;
        bus.memory[0x0512] = record;
        bus.memory[0x0526] = 9;
        bus.memory[0x00FE] = 0x1E;
        OpeningEngineManager opening;
        opening.import_legacy_state(bus);
        AudioSequenceManager audio;
        Calls calls;
        opening.advance_state(bus, calls, audio);
        expect(calls.addresses.empty() && bus.memory[0x0500] == 0x53 &&
               bus.memory[0x00FE] == 0x06 &&
               bus.memory[0x051E] == bus.memory[0x8FD6] &&
               bus.ppu_data_writes.size() >= 1024);
        for (unsigned i = 0; i < 1024; ++i)
            expect(bus.ppu_data_writes[i] == 0xFF);
        if (record == 13) {
            expect(bus.memory[0x0512] == 0 && bus.memory[0x0526] == 9 &&
                   bus.prg_bank_commits.empty() && bus.memory[0x014F] == 0x0F);
            continue;
        }
        expect(bus.memory[0x0512] == record + 1 && bus.memory[0x0526] == 0x3C);
        expect(bus.memory[0x0017] == bus.memory[0x9CB8 + record]);
        expect(bus.memory[0x014F] == 0x20 && bus.memory[0x00F9] == 0x14);
        expect(bus.memory[0x00FB] == 5 && bus.prg_bank_commits.size() == 2);
        expect(bus.prg_bank_commits[0] == 2 && bus.prg_bank_commits[1] == 5);
        expect(bus.memory[0x0211] == (record == 0 ? 0x10 : 0x90));
        const std::uint8_t palette_index = bus.bank_two[0xBA6D - 0x8000 +
            2 * bus.memory[0x0017]];
        expect(bus.memory[0x0150] == bus.bank_two[0xBDA2 - 0x8000 +
            16 * palette_index]);
        if (record == 0)
            expect(bus.memory[0x0200] == 0xF0);
        else
            expect(bus.memory[0x0200] == 0x60 && bus.memory[0x0201] == 0xB0 &&
                   bus.memory[0x0203] == 0x35 && bus.memory[0x0207] == 0x44);
        OpeningEngineManager restored;
        restored.restore(opening.snapshot());
        OpeningBus copy;
        restored.export_legacy_state(copy);
        expect(copy.memory[0x0512] == bus.memory[0x0512] &&
               copy.memory[0x0150] == bus.memory[0x0150] &&
               copy.memory[0x0211] == bus.memory[0x0211]);
    }
}

void check_post_tableau_states(const char* path) {
    OpeningBus bus;
    load_bank_five(bus, path);
    expect(bus.memory[0x8672] == 0xEE && bus.memory[0x9D88] == 0x20 &&
           bus.memory[0x9DA4] == 0xAE && bus.memory[0x8678] == 0xCE &&
           bus.memory[0x868E] == 0xAD);
    bus.memory[0x00FB] = 5;
    bus.memory[0x0500] = 0x55;
    bus.memory[0x00FE] = 0x1E;
    OpeningEngineManager opening;
    opening.import_legacy_state(bus);
    AudioSequenceManager audio;
    Calls calls;
    opening.advance_state(bus, calls, audio);
    expect(bus.memory[0x0500] == 0x56 && bus.memory[0x00F8] == 0x1C &&
           bus.memory[0x00F9] == 0x1F && bus.memory[0x00FA] == 0x0D &&
           bus.memory[0x00FE] == 0x06 && bus.memory[0x00FF] == 0x30 &&
           bus.memory[0x0140] == 0x0F && bus.memory[0x014F] == 0x20 &&
           bus.memory[0x0200] == 0xF0 && bus.memory[0x06E0] == 0 &&
           bus.ppu_data_writes.size() > 1024 && calls.addresses.empty());
    for (unsigned i = 0; i < 1024; ++i)
        expect(bus.ppu_data_writes[i] == 0xFF);

    bus.memory[0x0526] = 1;
    opening.import_legacy_state(bus);
    opening.advance_state(bus, calls, audio);
    expect(bus.memory[0x0500] == 0x57 && bus.memory[0x0526] == 0 &&
           bus.memory[0x00FE] == 0x06);
    opening.advance_state(bus, calls, audio);
    expect(bus.memory[0x0500] == 0x58 && bus.memory[0x0526] == 0);

    bus.memory[0x0500] = 0x56;
    bus.memory[0x0507] = 1;
    bus.memory[0x0526] = 1;
    opening.import_legacy_state(bus);
    opening.advance_state(bus, calls, audio);
    expect(bus.memory[0x0500] == 0x57 && bus.memory[0x0526] == 0x78 &&
           bus.memory[0x00FE] == 0x1E && bus.memory[0x2001] == 0x06);
    bus.memory[0x0526] = 2;
    opening.import_legacy_state(bus);
    opening.advance_state(bus, calls, audio);
    expect(bus.memory[0x0500] == 0x57 && bus.memory[0x0526] == 1);
    opening.advance_state(bus, calls, audio);
    expect(bus.memory[0x0500] == 0x58 && bus.memory[0x0526] == 0 &&
           calls.addresses.empty());
}

void check_transition_handlers(const char* path) {
    constexpr std::array<std::uint16_t, 11> handlers{{
        0x8B09, 0x8B12, 0x8B29, 0x8B3F, 0x8B67, 0x8B92,
        0x8BCF, 0x8BF0, 0x8C48, 0x8C61, 0x8C8E
    }};
    constexpr std::array<std::uint8_t, 11> finish_ticks{{
        0, 20, 16, 16, 12, 16, 12, 16, 16, 20, 20
    }};
    for (std::uint8_t kind = 0; kind < handlers.size(); ++kind) {
        OpeningBus bus;
        load_bank_five(bus, path);
        const std::uint16_t entry = static_cast<std::uint16_t>(0x8AF3 + kind * 2);
        expect((bus.memory[entry] | (bus.memory[entry + 1] << 8)) == handlers[kind]);
        bus.memory[0x0500] = 0x27;
        bus.memory[0x052C] = 0;
        bus.memory[0x052D] = kind;
        for (std::uint16_t color = 0; color < 32; ++color)
            bus.memory[0x0140 + color] = 0x22;
        OpeningEngineManager opening;
        AudioSequenceManager audio;
        Calls calls;
        opening.import_legacy_state(bus);
        if (kind == 0) {
            opening.advance_state(bus, calls, audio);
            expect(bus.memory[0x0500] == 0x28 && bus.memory[0x052C] == 0 &&
                   bus.memory[0x052D] == 0 && calls.addresses.empty());
            continue;
        }
        for (std::uint8_t tick = 1; tick < finish_ticks[kind]; ++tick) {
            opening.advance_state(bus, calls, audio);
            expect(bus.memory[0x0500] == 0x27 && bus.memory[0x052C] == tick &&
                   bus.memory[0x052D] == kind && calls.addresses.empty());
            if (tick == 1) {
                if (kind == 1 || kind == 2 || kind == 3)
                    expect(bus.memory[0x014F] == bus.memory[kind == 1 ? 0x8B24 : 0x8B3B]);
                if (kind == 5)
                    expect(bus.memory[0x0141] == bus.memory[0x8BB7] &&
                           bus.memory[0x014D] == bus.memory[0x8BC3]);
                if (kind == 6)
                    expect(bus.memory[0x014D] == bus.memory[0x8BC9]);
                if (kind == 8)
                    expect(bus.memory[0x0141] == bus.memory[0x8C1A]);
                if (kind == 9 || kind == 10)
                    expect(bus.memory[0x014D] == bus.memory[kind == 9 ? 0x8C7F : 0x8CAC]);
            }
            if (kind == 8 && tick == 12) {
                for (std::uint16_t color = 0; color < 32; ++color)
                    expect(bus.memory[0x0140 + color] == 0x0F);
            }
        }
        opening.advance_state(bus, calls, audio);
        expect(bus.memory[0x0500] == 0x28 && bus.memory[0x052C] == 0 &&
               bus.memory[0x052D] == 0 && calls.addresses.empty());
        if (kind == 3 || kind == 4 || kind == 8) {
            for (std::uint16_t color = 0; color < 32; ++color)
                expect(bus.memory[0x0140 + color] == 0x0F);
        }
    }
    for (std::uint8_t kind = 0; kind < handlers.size(); ++kind) {
        OpeningBus bus;
        load_bank_five(bus, path);
        bus.memory[0x0500] = 0x27;
        bus.memory[0x052D] = static_cast<std::uint8_t>(kind | 0x80);
        OpeningEngineManager opening;
        AudioSequenceManager audio;
        Calls calls;
        opening.import_legacy_state(bus);
        opening.advance_state(bus, calls, audio);
        expect(calls.addresses.empty() &&
               bus.memory[0x052C] == (kind == 0 ? 0 : 1) &&
               bus.memory[0x052D] == (kind == 0 ? 0 : (kind | 0x80)));
    }
    {
        OpeningBus bus;
        load_bank_five(bus, path);
        bus.memory[0x0500] = 0x29;
        bus.memory[0x052C] = 15;
        bus.memory[0x052D] = 0x88; // ASL/TAX selects kind eight.
        OpeningEngineManager opening;
        AudioSequenceManager audio;
        Calls calls;
        opening.import_legacy_state(bus);
        opening.advance_state(bus, calls, audio);
        expect(calls.addresses.empty() && bus.memory[0x0500] == 0x2A &&
               bus.memory[0x052D] == 0 && bus.memory[0x0526] == 0x3C &&
               bus.memory[0x06E0] == 1 && bus.memory[0x06E1] == 0 &&
               bus.memory[0x0118] == 0x10);
    }
}

void check_transition_table_integrity(const char* path) {
    // Kind alone cannot justify the native palette body: $8AE1 jumps
    // through the mapped word even for the eleven ordinary table entries.
    for (std::uint8_t kind = 0; kind < 11; ++kind)
    for (const std::uint8_t state : {std::uint8_t{0x27}, std::uint8_t{0x29}}) {
        OpeningBus bus;
        load_bank_five(bus, path);
        bus.memory[0x0500] = state;
        bus.memory[0x052D] = kind;
        bus.memory[0x8AF3 + 2 * kind] ^= 1;
        OpeningEngineManager opening;
        opening.import_legacy_state(bus);
        AudioSequenceManager audio;
        Calls calls;
        const auto before=bus.memory;
        expect(opening.advance_state(bus,calls,audio)==OpeningFrameResult::UnsupportedPalette);
        expect(calls.addresses.empty() && bus.memory==before);
    }
}

void check_wrapped_frame_handlers(const char* path) {
    for (const std::uint8_t index : {std::uint8_t{0x6F},
                                     std::uint8_t{0xEF}}) {
        OpeningBus bus;
        load_bank_five(bus, path);
        bus.memory[0x0500] = index;
        bus.memory[0x050F] = 0x5A;
        bus.memory[0x0510] = 0xA1;
        bus.memory[0x05FF] = 0xB2;
        OpeningEngineManager opening;
        AudioSequenceManager audio;
        Calls calls;
        opening.import_legacy_state(bus);
        expect(opening.handler_address(bus) == 0x8966);
        opening.advance_state(bus, calls, audio);
        expect(calls.addresses.empty() && bus.memory[0x0500] == index &&
               bus.memory[0x050F] == 0x5A && bus.memory[0x0510] == 0 &&
               bus.memory[0x05FF] == 0);
    }
    for (const std::uint8_t index : {std::uint8_t{0x72},
                                     std::uint8_t{0xF2}}) {
        OpeningBus bus;
        load_bank_five(bus, path);
        bus.memory[0x0500] = index;
        bus.memory[0x0510] = 0xA1;
        OpeningEngineManager opening;
        AudioSequenceManager audio;
        Calls calls;
        opening.import_legacy_state(bus);
        expect(opening.handler_address(bus) == 0x90A0);
        opening.advance_state(bus, calls, audio);
        expect(calls.addresses.empty() && bus.memory[0x0500] == index &&
               bus.memory[0x0510] == 0xA1 && bus.memory[0x4010] == 0 &&
               bus.memory[0x4011] == 0 && bus.memory[0x4015] == 0x0F &&
               bus.memory[0x4017] == 0xC0);
    }
    for (const std::uint8_t index : {std::uint8_t{0x78},
                                     std::uint8_t{0xF8}}) {
        OpeningBus bus;
        load_bank_five(bus, path);
        bus.memory[0x0500] = index;
        bus.memory[0x00FE] = 0x18;
        OpeningEngineManager opening;
        AudioSequenceManager audio;
        Calls calls;
        opening.import_legacy_state(bus);
        expect(opening.handler_address(bus) == 0xC203);
        opening.advance_state(bus, calls, audio);
        expect(calls.addresses.empty() && bus.memory[0x0500] == index &&
               bus.memory[0x00FE] == 0xC2 && bus.memory[0x2001] == 0xC2);
    }
    for (const std::uint8_t index : {std::uint8_t{0x7D},
                                     std::uint8_t{0xFD}}) {
        OpeningBus bus;
        load_bank_five(bus, path);
        bus.memory[0x0500] = index;
        bus.memory[0x050F] = 0x5A;
        bus.memory[0x0510] = 0xA1;
        bus.memory[0x05FF] = 0xB2;
        OpeningEngineManager opening;
        AudioSequenceManager audio;
        Calls calls;
        opening.import_legacy_state(bus);
        expect(opening.handler_address(bus) == 0x813B);
        opening.advance_state(bus, calls, audio);
        expect(calls.addresses.empty() && bus.memory[0x0500] == 0x81 &&
               bus.memory[0x050F] == 0x5A && bus.memory[0x0510] == 0 &&
               bus.memory[0x05FF] == 0 && bus.memory[0x00FF] == 0x30 &&
               bus.memory[0x00FE] == 0x06 && bus.memory[0x4015] == 0x0F &&
               bus.memory[0x06E0] == 1 && bus.memory[0x06E1] == 0);
    }
    {
        OpeningBus bus;
        load_bank_five(bus, path);
        bus.memory[0x0500] = 0x6F;
        bus.memory[0x813F] = 0xFF; // Alter the out-of-table pointer word.
        bus.memory[0x8140] = 0xFF;
        OpeningEngineManager opening;
        AudioSequenceManager audio;
        Calls calls;
        opening.import_legacy_state(bus);
        const auto before=bus.memory;
        expect(opening.advance_state(bus,calls,audio)==OpeningFrameResult::UnsupportedFrame);
        expect(calls.addresses.empty() && bus.memory==before);
    }
    for (const std::array<std::uint8_t, 3> case_data : {
             std::array<std::uint8_t, 3>{0x80, 0, 0x04},
             std::array<std::uint8_t, 3>{0x81, 0, 0x2B},
             std::array<std::uint8_t, 3>{0x82, 0, 0x3D},
             std::array<std::uint8_t, 3>{0x83, 0, 0x5F},
             std::array<std::uint8_t, 3>{0x87, 2, 0x87},
             std::array<std::uint8_t, 3>{0xA3, 0, 0xA4},
             std::array<std::uint8_t, 3>{0xDE, 0, 0xDE},
             std::array<std::uint8_t, 3>{0xE0, 2, 0xE0}}) {
        auto bus = std::make_unique<OpeningBus>();
        load_bank_five(*bus, path);
        bus->memory[0x0500] = case_data[0];
        bus->memory[0x0526] = case_data[1];
        auto opening = std::make_unique<OpeningEngineManager>();
        AudioSequenceManager audio;
        Calls calls;
        opening->import_legacy_state(*bus);
        opening->advance_state(*bus, calls, audio);
        expect(calls.addresses.empty() &&
               bus->memory[0x0500] == case_data[2]);
        if (case_data[0] == 0x87 || case_data[0] == 0xE0)
            expect(bus->memory[0x0526] == 1);
    }
    {
        auto bus = std::make_unique<OpeningBus>();
        load_bank_five(*bus, path);
        bus->memory[0x0500] = 0xEB; // Aliases $6B's reset-vector handler.
        bus->memory[0x0526] = 1;
        OpeningEngineManager opening;
        AudioSequenceManager audio;
        Calls calls;
        opening.import_legacy_state(*bus);
        opening.advance_state(*bus, calls, audio);
        expect(calls.addresses.empty() && bus->memory[0x0500] == 0 &&
               bus->memory[0x0526] == 0);
        bus->memory[0x0500] = 0xEC; // First index beyond the ROM table.
        opening.import_legacy_state(*bus);
        calls.addresses.clear();
        const auto before=bus->memory;
        expect(opening.advance_state(*bus,calls,audio)==OpeningFrameResult::UnsupportedFrame);
        expect(calls.addresses.empty() && bus->memory==before);
    }
}

void check_early_opening_sequence(const char* path) {
    OpeningBus bus;
    load_bank_five(bus, path);
    constexpr std::array<std::uint16_t, 4> handlers{{
        0x819E, 0x81AC, 0x81BD, 0x81CB
    }};
    for (std::uint8_t state = 7; state <= 10; ++state) {
        const std::uint16_t entry = static_cast<std::uint16_t>(0x8061 + 2 * state);
        expect((bus.memory[entry] | (bus.memory[entry + 1] << 8)) ==
               handlers[state - 7]);
    }
    bus.memory[0x00FB] = 5;
    bus.memory[0x0500] = 7;
    bus.memory[0x0526] = 2;
    for (std::uint16_t i = 0; i < 32; ++i)
        bus.memory[0x0140 + i] = 0x22;
    for (std::uint16_t i = 0; i < 256; ++i)
        bus.memory[0x0200 + i] = 0x55;
    OpeningEngineManager opening;
    AudioSequenceManager audio;
    Calls calls;
    opening.import_legacy_state(bus);
    opening.advance_state(bus, calls, audio);
    expect(bus.memory[0x0500] == 7 && bus.memory[0x0526] == 1);
    opening.advance_state(bus, calls, audio);
    expect(bus.memory[0x0500] == 8 && bus.memory[0x0526] == 0 &&
           bus.memory[0x052D] == 1);
    for (std::uint8_t tick = 1; tick <= 20; ++tick) {
        opening.advance_state(bus, calls, audio);
        expect(bus.memory[0x0500] == (tick == 20 ? 9 : 8));
        expect(bus.memory[0x0526] == (tick == 20 ? 0xB4 : 0));
    }
    expect(bus.memory[0x052C] == 0 && bus.memory[0x052D] == 0);
    expect(bus.memory[0x0200] == 0x55 && bus.memory[0x02FF] == 0x55);
    bus.memory[0x0526] = 2; // Reach state $0A without 180 idle ticks.
    opening.import_legacy_state(bus);
    opening.advance_state(bus, calls, audio);
    opening.advance_state(bus, calls, audio);
    expect(bus.memory[0x0500] == 0x0A && bus.memory[0x052D] == 3);
    for (std::uint8_t tick = 1; tick <= 16; ++tick) {
        opening.advance_state(bus, calls, audio);
        expect(bus.memory[0x0500] == (tick == 16 ? 0x0B : 0x0A));
    }
    expect(bus.memory[0x0526] == 0x1E && bus.memory[0x052C] == 0 &&
           bus.memory[0x052D] == 0 && calls.addresses.empty());
    for (std::uint16_t i = 0; i < 32; ++i)
        expect(bus.memory[0x0140 + i] == 0x0F);
    for (std::uint16_t i = 0; i < 256; ++i)
        expect(bus.memory[0x0200 + i] == 0xF0);
    OpeningEngineManager resumed;
    resumed.restore(opening.snapshot());
    OpeningBus restored_bus;
    resumed.export_legacy_state(restored_bus);
    expect(restored_bus.memory[0x0500] == 0x0B &&
           restored_bus.memory[0x0526] == 0x1E);
    for (std::uint16_t i = 0; i < 32; ++i)
        expect(restored_bus.memory[0x0140 + i] == 0x0F);
    for (std::uint16_t i = 0; i < 256; ++i)
        expect(restored_bus.memory[0x0200 + i] == 0xF0);
}

void check_state_five(const char* path) {
    OpeningBus bus;
    load_bank_five(bus, path);
    expect(bus.memory[0x806B] == 0x76 && bus.memory[0x806C] == 0x81);
    expect(bus.memory[0x8176] == 0xCE && bus.memory[0x817E] == 0xA9);
    bus.memory[0x0500] = 5;
    bus.memory[0x0526] = 2;
    bus.memory[0x00FE] = 0x02;
    OpeningEngineManager opening;
    AudioSequenceManager audio;
    Calls calls;
    opening.import_legacy_state(bus);
    opening.advance_state(bus, calls, audio);
    expect(bus.memory[0x0500] == 5 && bus.memory[0x0526] == 1);
    expect(bus.memory[0x06E0] == 0 && bus.memory[0x00FE] == 0x02);
    opening.advance_state(bus, calls, audio);
    expect(bus.memory[0x0500] == 6 && bus.memory[0x0526] == 0);
    expect(bus.memory[0x06E0] == 1 && bus.memory[0x06E1] == 0x0E);
    expect(bus.memory[0x0118] == 0x0A && bus.memory[0x00FE] == 0x1A);
    expect(calls.addresses.empty());

    OpeningBus wrap;
    load_bank_five(wrap, path);
    wrap.memory[0x0500] = 5;
    OpeningEngineManager wrapped;
    wrapped.import_legacy_state(wrap);
    wrapped.advance_state(wrap, calls, audio);
    expect(wrap.memory[0x0500] == 5 && wrap.memory[0x0526] == 0xFF);
}

void check_state_four(const char* path) {
    OpeningBus bus;
    load_bank_five(bus, path);
    expect(bus.memory[0x8069] == 0x6B && bus.memory[0x806A] == 0x81);
    expect(bus.memory[0x8AAB] == 0xA9 && bus.memory[0x8AC1] == 0xDC &&
           bus.memory[0x8AC2] == 0x8A);
    bus.memory[0x0500] = 4;
    bus.memory[0x00FB] = 5;
    bus.memory[0x012A] = 3;
    OpeningEngineManager opening;
    AudioSequenceManager audio;
    Calls calls;
    opening.import_legacy_state(bus);
    opening.advance_state(bus, calls, audio);
    expect(calls.addresses.empty());
    expect(bus.memory[0x0500] == 5 && bus.memory[0x012A] == 0 &&
           bus.memory[0x0526] == 0x3C);
    expect(bus.memory[0x00F8] == 0x1C && bus.memory[0x00F9] == 0x0C &&
           bus.memory[0x00FA] == 0x08);
    // $8ADC uses repeat control $40: zero encodes 64 attribute bytes.
    expect(bus.ppu_data_writes.size() == 1088);
    for (unsigned i = 0; i < 1024; ++i)
        expect(bus.ppu_data_writes[i] == 0);
    for (unsigned i = 1024; i < 1088; ++i)
        expect(bus.ppu_data_writes[i] == 0xFF);
    for (std::uint16_t i = 0; i < 8; ++i) {
        expect(bus.memory[0x051E + i] == bus.memory[0x8FD6 + i]);
        expect(bus.memory[0x0150 + i] == bus.memory[0x8AD4 + i]);
    }
    OpeningEngineManager restored;
    restored.restore(opening.snapshot());
    OpeningBus copy;
    restored.export_legacy_state(copy);
    expect(copy.memory[0x00F8] == 0x1C && copy.memory[0x00F9] == 0x0C &&
           copy.memory[0x00FA] == 0x08);
    expect(copy.memory[0x0526] == 0x3C && copy.memory[0x0150] == 0x11 &&
           copy.memory[0x051E] == 0x20);
}

void check_state_twelve(const char* path) {
    OpeningBus bus;
    load_bank_five(bus, path);
    expect(bus.memory[0x8085] == 0x53 && bus.memory[0x8086] == 0x82);
    expect(bus.memory[0x8253] == 0xCE && bus.memory[0x825B] == 0x4C);
    bus.memory[0x0500] = 0x12;
    bus.memory[0x0526] = 2;
    bus.memory[0x00FE] = 1;
    OpeningEngineManager opening;
    AudioSequenceManager audio;
    Calls calls;
    opening.import_legacy_state(bus);
    opening.advance_state(bus, calls, audio);
    expect(bus.memory[0x0500] == 0x12 && bus.memory[0x0526] == 1 &&
           bus.memory[0x00FE] == 0x19);
    opening.advance_state(bus, calls, audio);
    expect(bus.memory[0x0500] == 0x13 && bus.memory[0x0526] == 0 &&
           calls.addresses.empty());
}

void check_state_six(const char* path) {
    OpeningBus bus;
    load_bank_five(bus, path);
    expect(bus.memory[0x806D] == 0x8A && bus.memory[0x806E] == 0x81);
    expect(bus.memory[0x9237] == 0xAD && bus.memory[0x92DB] == 0x20);
    bus.memory[0x0500] = 6;
    bus.memory[0x00FB] = 5;
    bus.memory[0x00FD] = 0x18;
    bus.memory[0x00FC] = 0x20;
    for (std::uint16_t i = 0; i < 8; ++i)
        bus.memory[0x051E + i] = bus.memory[0x8FD6 + i];
    OpeningEngineManager opening;
    AudioSequenceManager audio;
    Calls calls;
    opening.import_legacy_state(bus);
    opening.advance_state(bus, calls, audio);
    expect(calls.addresses.empty());
    expect(bus.memory[0x0521] == 0x71 && bus.memory[0x0522] == 0x92);
    expect(bus.memory[0x0540] == 1 && bus.memory[0x053F] == 1);
    expect(bus.memory[0x0000] == 0x3D && bus.memory[0x0001] == 0x93);
    expect(bus.memory[0x0200] == 0x77 && bus.memory[0x0201] == 0x7E &&
           bus.memory[0x0202] == 0x01 && bus.memory[0x0203] == 0x78);
    expect(bus.memory[0x0204] == 0x77 && bus.memory[0x0205] == 0x7E &&
           bus.memory[0x0206] == 0xC1 && bus.memory[0x0207] == 0x80);
    expect(bus.memory[0x0208] == 0xF0 && bus.memory[0x02FF] == 0xF0);
    expect(bus.memory[0x2005] == 0x20);
    expect(opening.snapshot().sprite_frame == 1 &&
           opening.snapshot().ppu_stream_frame == 1);
    OpeningEngineManager restored;
    restored.restore(opening.snapshot());
    OpeningBus copy;
    restored.export_legacy_state(copy);
    expect(copy.memory[0x053F] == 1 && copy.memory[0x0540] == 1 &&
           copy.memory[0x0200] == 0x77);

    bus.memory[0x053F] = 2;
    bus.memory[0x0540] = 2;
    opening.import_legacy_state(bus);
    bus.ppu_data_writes.clear();
    opening.advance_state(bus, calls, audio);
    expect(bus.memory[0x0521] == 0x72 && bus.memory[0x0522] == 0x92);
    expect(bus.ppu_data_writes ==
           std::vector<std::uint8_t>({0xED, 0xFA, 0xEF, 0xEF}));

    bus.memory[0x053F] = 13;
    bus.memory[0x0540] = 11;
    opening.import_legacy_state(bus);
    opening.advance_state(bus, calls, audio);
    expect(bus.memory[0x053F] == 0 && bus.memory[0x0540] == 0);
    expect(bus.memory[0x0521] == bus.memory[0x926F] &&
           bus.memory[0x0522] == bus.memory[0x9270]);
}

void check_scene_program(const char* path) {
    OpeningBus handoff;
    load_bank_five(handoff, path);
    expect(handoff.memory[0x81EB] == 0xEE &&
           handoff.memory[0x8EEF] == 0xAD &&
           handoff.memory[0x8EEF + 74] == 0x60);
    handoff.memory[0x0500] = 0x0C;
    handoff.memory[0x00FB] = 5;
    handoff.memory[0x00FE] = 0x1E;
    OpeningEngineManager opening;
    AudioSequenceManager audio;
    Calls calls;
    opening.import_legacy_state(handoff);
    opening.advance_state(handoff, calls, audio);
    expect(calls.addresses.empty());
    expect(handoff.memory[0x0500] == 0x0D && handoff.memory[0x012A] == 1);
    expect(handoff.memory[0x0600] == 0x60 && handoff.memory[0x0014] == 0 &&
           handoff.memory[0x0106] == 3);
    expect(handoff.memory[0x0028] == 1 && handoff.memory[0x0029] == 0x2E &&
           handoff.memory[0x002A] == 0 && handoff.memory[0x002B] == 0x64);
    expect(handoff.memory[0x0541] == 0xB0 && handoff.memory[0x0542] == 6 &&
           handoff.memory[0x0531] == 0xB0 && handoff.memory[0x0532] == 0x40);
    expect(handoff.memory[0x00F8] == 0x1F && handoff.memory[0x00F9] == 0x1A &&
           handoff.memory[0x00FA] == 8 && handoff.memory[0x0038] == 0xC8);
    expect(handoff.memory[0x06E0] == 1 && handoff.memory[0x06E1] == 0x15 &&
           handoff.memory[0x0118] == 0xFF);
    for (std::uint16_t i = 0; i < 75; ++i)
        expect(handoff.memory[0x0568 + i] == handoff.memory[0x8EEF + i]);
    const OpeningState saved = opening.snapshot();
    OpeningEngineManager restored;
    restored.restore(saved);
    OpeningBus copy;
    restored.export_legacy_state(copy);
    expect(copy.memory[0x0541] == 0xB0 && copy.memory[0x0542] == 6 &&
           copy.memory[0x0568] == handoff.memory[0x8EEF]);

    OpeningBus scene;
    load_bank_five(scene, path);
    scene.map_prg = true;
    scene.memory[0x00FB] = 5;
    scene.memory[0x0600] = 0x60;
    scene.memory[0x0541] = 0xB0;
    scene.memory[0x0542] = 6;
    scene.memory[0x010B] = 0x81;
    scene.memory[0x010C] = 0x42;
    scene.memory[0x010D] = 0x01;
    scene.memory[0x02DF] = 0x33;
    scene.memory[0x02E0] = 0x44;
    OpeningEngineManager program;
    program.import_legacy_state(scene);
    SceneTickProbe gameplay;
    const auto run_program_helpers = [&] {
        const auto saved_input=program.begin_scene_ram_program(scene);
        gameplay.advance(scene);
        program.finish_scene_ram_program(scene,saved_input);
    };
    run_program_helpers();
    expect(gameplay.ticks == 1);
    expect(scene.prg_bank_commits == std::vector<std::uint8_t>({0, 5}));
    expect(scene.memory[0x00FB] == 5 && scene.memory[0x0541] == 0xAF &&
           scene.memory[0x0542] == 6 && scene.memory[0x0600] == 0x60);
    expect(scene.memory[0x010B] == 0x81 && scene.memory[0x010C] == 0x42 &&
           scene.memory[0x010D] == 1);
    expect(scene.memory[0x02DF] == 0x33);
    for (std::uint16_t i = 0xE0; i < 0x100; ++i)
        expect(scene.memory[0x0200 + i] == 0xF0);
    expect(program.snapshot().scene_timer == 0x06AF &&
           program.snapshot().opening_oam[0xE0] == 0xF0);

    scene.memory[0x0541] = 1;
    scene.memory[0x0542] = 2;
    program.import_legacy_state(scene);
    run_program_helpers();
    expect(scene.memory[0x0541] == 0 && scene.memory[0x0542] == 1 &&
           scene.memory[0x0600] == 0x60);
    scene.memory[0x0541] = 1;
    scene.memory[0x0542] = 1;
    program.import_legacy_state(scene);
    run_program_helpers();
    expect(scene.memory[0x0541] == 0 && scene.memory[0x0542] == 0 &&
           scene.memory[0x0600] == 0 && scene.memory[0x0014] == 0x40);
    expect(gameplay.ticks == 3);

    OpeningBus interrupt_bus;
    load_bank_five(interrupt_bus, path);
    interrupt_bus.memory[0x0500] = 0x0D;
    interrupt_bus.memory[0x00FB] = 5;
    interrupt_bus.memory[0x0600] = 0x60;
    interrupt_bus.memory[0x0541] = 0xB0;
    interrupt_bus.memory[0x0542] = 6;
    OpeningEngineManager interrupt;
    interrupt.import_legacy_state(interrupt_bus);
    Calls interrupt_calls;
    AudioSequenceManager interrupt_audio;
    const auto untouched=interrupt_bus.memory;
    expect(!interrupt.advance_interrupt(interrupt_bus, interrupt_calls, interrupt_audio));
    expect(interrupt_calls.addresses.empty() && interrupt_bus.memory==untouched);

    auto native_tick = std::make_unique<OpeningBus>();
    load_bank_five(*native_tick, path);
    load_fixed_gameplay_bank(*native_tick, path);
    native_tick->bank_zero = std::make_unique<std::array<std::uint8_t, 16384>>();
    {
        std::ifstream rom(path, std::ios::binary);
        expect(static_cast<bool>(rom));
        rom.seekg(16);
        rom.read(reinterpret_cast<char*>(native_tick->bank_zero->data()), 16384);
        expect(rom.gcount() == 16384);
    }
    native_tick->map_prg = true;
    native_tick->memory[0x0500] = 0x0D;
    native_tick->memory[0x00FB] = 5;
    native_tick->memory[0x0600] = 0x60;
    native_tick->memory[0x0541] = 0xB0;
    native_tick->memory[0x0542] = 6;
    native_tick->memory[0x0014] = 1;
    native_tick->memory[0x000F] = 1;
    native_tick->memory[0x0019] = 0x20;
    native_tick->memory[0x0035] = 1;
    native_tick->memory[0x00FF] = 0xB0;
    native_tick->memory[0x00FE] = 0x18;
    native_tick->memory[0x0404] = 0xFF;
    SceneController native_scene;
    native_scene.import_legacy_state(*native_tick);
    Calls native_calls;
    const auto run_native_tick_helpers = [&] {
        OpeningEngineManager program;
        program.import_legacy_state(*native_tick);
        const auto saved_input=program.begin_scene_ram_program(*native_tick);
        native_scene.import_legacy_state(*native_tick);
        bool terminated=false;
        expect(native_scene.try_advance_fixed_opening_tick(*native_tick,native_calls,&terminated));
        expect(!terminated);
        program.finish_scene_ram_program(*native_tick,saved_input);
        native_scene.import_legacy_state(*native_tick);
    };
    run_native_tick_helpers();
    for (std::uint16_t address : native_calls.addresses)
        expect(address != 0xC0E3);
    expect(native_tick->memory[0x0010] == 0 && // Phase one aligns even.
           native_tick->memory[0x000F] == 0 &&
           native_tick->memory[0x0014] == 1 &&
           native_tick->memory[0x00FB] == 5);

    native_tick->memory[0x0014] = 2;
    native_tick->memory[0x0438] = 1; // Event search already in effect stage.
    native_tick->memory[0x0405] = 0;
    native_tick->memory[0x0500] = 0x0D;
    native_scene.import_legacy_state(*native_tick);
    native_calls.addresses.clear();
    const unsigned prior_dmas = native_tick->sprite_dmas;
    run_native_tick_helpers();
    for (std::uint16_t address : native_calls.addresses)
        expect(address != 0xC0E3);
    expect(native_tick->memory[0x0014] == 2 &&
           native_tick->sprite_dmas > prior_dmas);
}

void check_scene_formation(const char* path) {
    OpeningBus bus;
    load_bank_five(bus, path);
    expect(bus.memory[0x81F6] == 0xAD && bus.memory[0x8E22] == 0xA9 &&
           bus.memory[0x8F5D] == 0xA9);
    bus.memory[0x0500] = 0x0D;
    bus.memory[0x00FB] = 5;
    bus.memory[0x0600] = 0x60;
    bus.memory[0x0531] = 0xB0;
    bus.memory[0x0532] = 0x40;
    bus.memory[0x0156] = 0x0F;
    bus.memory[0x015B] = 0x0F;
    OpeningEngineManager opening;
    opening.import_legacy_state(bus);
    AudioSequenceManager audio;
    Calls calls;
    opening.advance_state(bus, calls, audio);
    expect(calls.addresses.empty() && bus.memory[0x0500] == 0x0D);
    expect(bus.memory[0x0531] == 0xB1 && bus.memory[0x0532] == 0x40 &&
           bus.memory[0x0533] == 0x10 && bus.memory[0x0536] == 1 &&
           bus.memory[0x0537] == 1);
    expect(bus.memory[0x0156] == 0x0C && bus.memory[0x015B] == 0x0C);
    constexpr std::array<std::uint8_t, 16> first_oam{{
        0xF0, 0x7E, 0x02, 0xE0, 0xF0, 0xB0, 0x01, 0xB0,
        0xF0, 0xB2, 0x00, 0xB8, 0xF0, 0xB4, 0x00, 0xC0
    }};
    for (std::uint16_t i = 0; i < first_oam.size(); ++i)
        expect(bus.memory[0x02C0 + i] == first_oam[i]);
    const OpeningState saved = opening.snapshot();
    OpeningEngineManager restored;
    restored.restore(saved);
    OpeningBus copy;
    restored.export_legacy_state(copy);
    expect(copy.memory[0x0531] == 0xB1 && copy.memory[0x0533] == 0x10 &&
           copy.memory[0x0536] == 1 && copy.memory[0x0156] == 0x0C &&
           copy.memory[0x02C3] == 0xE0);

    opening.advance_state(bus, calls, audio);
    expect(calls.addresses.empty() && bus.memory[0x0500] == 0x0D);
    expect(bus.memory[0x0531] == 0xB1 && bus.memory[0x0533] == 0x20 &&
           bus.memory[0x0536] == 2 && bus.memory[0x0537] == 2);
    expect(bus.memory[0x0156] == 0x08 && bus.memory[0x015B] == 0x01);

    OpeningBus ending;
    load_bank_five(ending, path);
    ending.memory[0x0500] = 0x0D;
    ending.memory[0x00FB] = 5;
    ending.memory[0x0600] = 0;
    ending.memory[0x0531] = 0x40;
    ending.memory[0x0534] = 0;
    ending.memory[0x0535] = 5;
    ending.memory[0x00FD] = 7;
    OpeningEngineManager next;
    next.import_legacy_state(ending);
    AudioSequenceManager next_audio;
    Calls next_calls;
    next.advance_state(ending, next_calls, next_audio);
    expect(next_calls.addresses.empty() && ending.memory[0x0500] == 0x0E);
    expect(ending.memory[0x06E0] == 1 && ending.memory[0x06E1] == 0x29 &&
           ending.memory[0x0118] == 0x1A);
    expect(ending.memory[0x0531] == 0x40 && ending.memory[0x0534] == 5 &&
           ending.memory[0x0535] == 7);

    OpeningBus wrap;
    load_bank_five(wrap, path);
    wrap.memory[0x0500] = 0x0D;
    wrap.memory[0x00FB] = 5;
    wrap.memory[0x0600] = 0x60;
    wrap.memory[0x0531] = 0xA0;
    wrap.memory[0x0536] = 0x18;
    wrap.memory[0x0537] = 0x18;
    OpeningEngineManager wrapped;
    wrapped.import_legacy_state(wrap);
    wrapped.advance_state(wrap, calls, audio);
    expect(wrap.memory[0x0531] == 0xA0 && wrap.memory[0x0533] == 0x10);
    expect(wrap.memory[0x0536] == 0xC0 && wrap.memory[0x0537] == 0xA0);
    expect(wrap.memory[0x0156] == wrap.memory[0x8FA1] &&
           wrap.memory[0x015B] == wrap.memory[0x8FA9]);
}

void check_scene_formation_records(const char* path) {
    OpeningBus bus;
    load_bank_five(bus, path);
    expect(bus.memory[0x820B] == 0x20 && bus.memory[0x8CC4] == 0xA2 &&
           bus.memory[0x8D3A] == 0x58 && bus.memory[0x8D3B] == 0x8D);
    bus.memory[0x0500] = 0x0E;
    bus.memory[0x00FB] = 5;
    bus.memory[0x0531] = 0x20;
    bus.memory[0x0532] = 0x40;
    bus.memory[0x0534] = 0xCD;
    bus.memory[0x0535] = 0xCE;
    bus.memory[0x00FD] = 0xCE;
    OpeningEngineManager opening;
    opening.import_legacy_state(bus);
    AudioSequenceManager audio;
    Calls calls;
    opening.advance_state(bus, calls, audio);
    expect(calls.addresses.empty() && bus.memory[0x0500] == 0x0E);
    expect(bus.memory[0x052E] == 1 && bus.memory[0x052F] == 7);
    expect(bus.memory[0x06E0] == 1 && bus.memory[0x06E1] == 0x11 &&
           bus.memory[0x0118] == 0);
    expect(bus.memory[0x0000] == 0x58 && bus.memory[0x0001] == 0x8D);
    constexpr std::array<std::uint8_t, 8> first_sprites{{
        0x58, 0xA0, 0x23, 0x40, 0x58, 0xA0, 0x63, 0x48
    }};
    for (std::uint16_t i = 0; i < first_sprites.size(); ++i)
        expect(bus.memory[0x0250 + i] == first_sprites[i]);
    expect(bus.memory[0x0258] == 0xF0 && bus.memory[0x0531] == 0x20 &&
           bus.memory[0x0533] == 0x10 && bus.memory[0x0534] == 0xCE &&
           bus.memory[0x0535] == 0xCE);
    const OpeningState saved = opening.snapshot();
    OpeningEngineManager restored;
    restored.restore(saved);
    OpeningBus copy;
    restored.export_legacy_state(copy);
    expect(copy.memory[0x052E] == 1 && copy.memory[0x052F] == 7 &&
           copy.memory[0x0250] == 0x58 && copy.memory[0x0253] == 0x40);

    opening.advance_state(bus, calls, audio);
    expect(bus.memory[0x052E] == 1 && bus.memory[0x052F] == 6);
    constexpr std::array<std::uint8_t, 16> second_sprites{{
        0x58, 0xA2, 0x23, 0x40, 0x58, 0xA2, 0x63, 0x48,
        0x58, 0xA0, 0x23, 0x48, 0x58, 0xA0, 0x63, 0x50
    }};
    for (std::uint16_t i = 0; i < second_sprites.size(); ++i)
        expect(bus.memory[0x0250 + i] == second_sprites[i]);
    expect(bus.memory[0x0533] == 0x20 && bus.memory[0x0531] == 0x20);

    OpeningBus ending;
    load_bank_five(ending, path);
    ending.memory[0x0500] = 0x0E;
    ending.memory[0x00FB] = 5;
    ending.memory[0x052E] = 0x0F;
    ending.memory[0x052F] = 3;
    ending.memory[0x0250] = 0x44;
    OpeningEngineManager final_frame;
    final_frame.import_legacy_state(ending);
    final_frame.advance_state(ending, calls, audio);
    expect(calls.addresses.empty() && ending.memory[0x0500] == 0x0F &&
           ending.memory[0x0526] == 0x3C && ending.memory[0x052E] == 0 &&
           ending.memory[0x052F] == 3 && ending.memory[0x0250] == 0xF0);
}

void check_state_eleven(const char* path) {
    OpeningBus bus;
    load_bank_five(bus, path);
    expect(bus.memory[0x8236] == 0xEE && bus.memory[0x897C] == 0x20 &&
           bus.memory[0x8997] == 0x20 && bus.memory[0x899A] == 0xD9 &&
           bus.memory[0x899B] == 0x89 && bus.memory[0x899C] == 0xA2);
    bus.memory[0x0500] = 0x11;
    bus.memory[0x00FB] = 5;
    bus.memory[0x00FE] = 0x18;
    bus.memory[0x0200] = 0x22;
    bus.memory[0x02FF] = 0x33;
    OpeningEngineManager opening;
    opening.import_legacy_state(bus);
    AudioSequenceManager audio;
    Calls calls;
    opening.advance_state(bus, calls, audio);
    expect(calls.addresses.empty());
    expect(bus.memory[0x0500] == 0x12 && bus.memory[0x012A] == 2 &&
           bus.memory[0x0526] == 0x1E);
    expect(bus.memory[0x00F8] == 0x1E && bus.memory[0x00F9] == 0x0F &&
           bus.memory[0x00FA] == 0x0E);
    expect(bus.memory[0x00FF] == 0x30 && bus.memory[0x00FE] == 0x06 &&
           bus.memory[0x00FD] == 0 && bus.memory[0x00FC] == 0);
    expect(bus.memory[0x0539] == 1 && bus.memory[0x053A] == 0x80 &&
           bus.memory[0x053B] == 3 && bus.memory[0x053C] == 0 &&
           bus.memory[0x053D] == 0x80 && bus.memory[0x053E] == 1);
    expect(bus.memory[0x0141] == 0x26 && bus.memory[0x0142] == 0x08 &&
           bus.memory[0x0143] == 0x01 && bus.memory[0x0151] == 0x10 &&
           bus.memory[0x0152] == 0x01 && bus.memory[0x0153] == 0x0F);
    for (std::uint16_t offset = 0; offset < 256; ++offset)
        expect(bus.memory[0x0200 + offset] == 0xF0);
    expect(bus.ppu_data_writes.size() >= 2048);
    for (std::size_t i = 0; i < 2048; ++i)
        expect(bus.ppu_data_writes[i] == 0xFF);
    expect(bus.memory[0x0528] == 0xE0 && bus.memory[0x0529] == 0x10 &&
           bus.memory[0x052A] == 1);
    expect(bus.memory[0x06E0] == 1 && bus.memory[0x06E1] == 1 &&
           bus.memory[0x0118] == 0);
    const OpeningState state = opening.snapshot();
    expect(state.scene_motion.horizontal_position == 0x0180 &&
           state.scene_motion.vertical_position == 0x0080);
    OpeningEngineManager restored;
    restored.restore(state);
    OpeningBus copy;
    restored.export_legacy_state(copy);
    expect(copy.memory[0x0539] == 1 && copy.memory[0x053A] == 0x80 &&
           copy.memory[0x053B] == 3 && copy.memory[0x053D] == 0x80 &&
           copy.memory[0x0141] == 0x26 && copy.memory[0x02FF] == 0xF0);
}

void check_states_fourteen_and_fifteen(const char* path) {
    OpeningBus bus;
    load_bank_five(bus, path);
    expect(bus.memory[0x828A] == 0x20 && bus.memory[0x829D] == 0xCE &&
           bus.memory[0x82E9] == 0xA9 && bus.memory[0x82EB] == 0x20);
    bus.memory[0x0500] = 0x14;
    bus.memory[0x052C] = 19; // Kind nine finishes when tick 20 yields step 5.
    bus.memory[0x052D] = 9;
    bus.memory[0x00FA] = 0x0E;
    OpeningEngineManager opening;
    opening.import_legacy_state(bus);
    AudioSequenceManager audio;
    Calls calls;
    opening.advance_state(bus, calls, audio);
    expect(calls.addresses.empty());
    expect(bus.memory[0x0500] == 0x15 && bus.memory[0x0526] == 0x96 &&
           bus.memory[0x052C] == 0 && bus.memory[0x052D] == 0);
    expect(bus.sprite_zero_waits == 1 && bus.chr_one_writes ==
           std::vector<std::uint8_t>({13, 6, 3, 1, 0, 14, 7, 3, 1, 0}));
    expect(bus.memory[0x00FA] == 0x0E);

    bus.memory[0x0526] = 2;
    opening.import_legacy_state(bus);
    opening.advance_state(bus, calls, audio);
    expect(bus.memory[0x0500] == 0x15 && bus.memory[0x0526] == 1 &&
           bus.sprite_zero_waits == 2);
    opening.advance_state(bus, calls, audio);
    expect(bus.memory[0x0500] == 0x16 && bus.memory[0x0526] == 0 &&
           bus.memory[0x053B] == 2 && bus.memory[0x053E] == 0 &&
           bus.memory[0x052D] == 10 && bus.sprite_zero_waits == 3);
    expect(opening.snapshot().scene_motion.horizontal_step == 2 &&
           opening.snapshot().scene_motion.vertical_step == 0);
    expect(calls.addresses.empty());

    OpeningBus wrapped;
    load_bank_five(wrapped, path);
    wrapped.memory[0x0500] = 0x15;
    wrapped.memory[0x0526] = 0;
    wrapped.memory[0x00FA] = 7;
    OpeningEngineManager wrap_opening;
    wrap_opening.import_legacy_state(wrapped);
    wrap_opening.advance_state(wrapped, calls, audio);
    expect(wrapped.memory[0x0526] == 0xFF && wrapped.memory[0x0500] == 0x15 &&
           wrapped.memory[0x052D] == 0 && wrapped.sprite_zero_waits == 1);
}

void check_state_thirteen(const char* path) {
    OpeningBus bus;
    load_bank_five(bus, path);
    expect(bus.memory[0x825E] == 0xE6 && bus.memory[0x8283] == 0x4C &&
           bus.memory[0x874E] == 0xA2 && bus.memory[0x8806] == 0xE8);
    bus.memory[0x0500] = 0x13;
    bus.memory[0x00FD] = 0xFC;
    bus.memory[0x0539] = 0;
    bus.memory[0x053A] = 6;
    bus.memory[0x053B] = 3;
    bus.memory[0x053C] = 0;
    bus.memory[0x053D] = 2;
    bus.memory[0x053E] = 1;
    for (std::uint16_t i = 0; i < 256; ++i)
        bus.memory[0x0200 + i] = 0x44;
    OpeningEngineManager opening;
    opening.import_legacy_state(bus);
    AudioSequenceManager audio;
    Calls calls;
    opening.advance_state(bus, calls, audio);
    expect(calls.addresses.empty());
    expect(bus.memory[0x0500] == 0x13 && bus.memory[0x00FD] == 0xFE &&
           bus.memory[0x0539] == 0 && bus.memory[0x053A] == 3 &&
           bus.memory[0x053C] == 0 && bus.memory[0x053D] == 1);
    // Native frame 2166, after the $874E sprite pass.
    constexpr std::array<std::uint8_t, 24> before_wrap{{
        0x44, 0x44, 0x44, 0x44, 0xC9, 0x00, 0x00, 0x43,
        0xC1, 0x02, 0x00, 0x4B, 0xA9, 0x04, 0x00, 0x53,
        0xB9, 0x06, 0x00, 0x53, 0xC9, 0x08, 0x00, 0x53
    }};
    for (std::size_t i = 0; i < before_wrap.size(); ++i)
        expect(bus.memory[0x0200 + i] == before_wrap[i]);

    opening.advance_state(bus, calls, audio);
    expect(bus.memory[0x0500] == 0x14 && bus.memory[0x00FD] == 0 &&
           bus.memory[0x00FF] == 0x33 && bus.memory[0x0526] == 0x5A &&
           bus.memory[0x052D] == 9 && bus.memory[0x053A] == 0 &&
           bus.memory[0x053D] == 0);
    // Native frame 2167 includes the new lead sprite and zero-origin layout.
    constexpr std::array<std::uint8_t, 24> after_wrap{{
        0x66, 0xB6, 0x21, 0xC0, 0xC8, 0x00, 0x00, 0x40,
        0xC0, 0x02, 0x00, 0x48, 0xA8, 0x04, 0x00, 0x50,
        0xB8, 0x06, 0x00, 0x50, 0xC8, 0x08, 0x00, 0x50
    }};
    for (std::size_t i = 0; i < after_wrap.size(); ++i)
        expect(bus.memory[0x0200 + i] == after_wrap[i]);
    expect(opening.snapshot().scene_motion.horizontal_position == 0 &&
           opening.snapshot().scene_motion.vertical_position == 0);

    // $874E returns after the clear when either high byte lies outside
    // the visible zero/negative-one pages.
    OpeningBus offscreen;
    load_bank_five(offscreen, path);
    offscreen.memory[0x0500] = 0x13;
    offscreen.memory[0x0539] = 1;
    offscreen.memory[0x053A] = 0;
    OpeningEngineManager hidden;
    hidden.import_legacy_state(offscreen);
    hidden.advance_state(offscreen, calls, audio);
    expect(offscreen.memory[0x0204] == 0xF0 &&
           offscreen.memory[0x02FF] == 0xF0);

    OpeningBus entering;
    load_bank_five(entering, path);
    entering.memory[0x0500] = 0x13;
    entering.memory[0x0539] = 0xFF;
    entering.memory[0x053A] = 0xFF;
    entering.memory[0x053C] = 0xFF;
    entering.memory[0x053D] = 0xFF;
    OpeningEngineManager entering_opening;
    entering_opening.import_legacy_state(entering);
    entering_opening.advance_state(entering, calls, audio);
    expect(entering.memory[0x0204] == 0xC7 &&
           entering.memory[0x0205] == 0 && entering.memory[0x0206] == 0 &&
           entering.memory[0x0207] == 0x3F);
}

void check_states_sixteen_through_eighteen(const char* path) {
    OpeningBus bus;
    load_bank_five(bus, path);
    expect(bus.memory[0x82B7] == 0x20 && bus.memory[0x82C5] == 0xE6 &&
           bus.memory[0x82E0] == 0xCE);
    bus.memory[0x0500] = 0x16;
    bus.memory[0x052C] = 19;
    bus.memory[0x052D] = 10;
    bus.memory[0x00FA] = 0x0E;
    OpeningEngineManager opening;
    opening.import_legacy_state(bus);
    AudioSequenceManager audio;
    Calls calls;
    opening.advance_state(bus, calls, audio);
    expect(calls.addresses.empty());
    expect(bus.memory[0x0500] == 0x17 && bus.memory[0x052C] == 0 &&
           bus.memory[0x052D] == 0 && bus.sprite_zero_waits == 1);
    expect(bus.chr_one_writes ==
           std::vector<std::uint8_t>({13, 6, 3, 1, 0, 14, 7, 3, 1, 0}));

    // Native frame 2358: $17 draws the first negative-page motion step.
    bus.memory[0x00FD] = 0;
    bus.memory[0x00FE] = 0x1E;
    bus.memory[0x0539] = 0;
    bus.memory[0x053A] = 0;
    bus.memory[0x053B] = 2;
    bus.memory[0x053C] = 0;
    bus.memory[0x053D] = 0;
    bus.memory[0x053E] = 0;
    opening.import_legacy_state(bus);
    opening.advance_state(bus, calls, audio);
    expect(bus.memory[0x0500] == 0x17 && bus.memory[0x00FD] == 2 &&
           bus.memory[0x0539] == 0xFF && bus.memory[0x053A] == 0xFE);
    expect(bus.memory[0x0204] == 0xC8 && bus.memory[0x0205] == 0 &&
           bus.memory[0x0206] == 0 && bus.memory[0x0207] == 0x3E);

    // $82C9's zero branch enters $18 and jumps to $814C. It does not
    // restore scroll or run $874E on this final $17 frame.
    bus.memory[0x00FD] = 0xFE;
    bus.memory[0x0204] = 0x55;
    opening.import_legacy_state(bus);
    opening.advance_state(bus, calls, audio);
    expect(bus.memory[0x0500] == 0x18 && bus.memory[0x00FD] == 0 &&
           bus.memory[0x00FF] == 0x30 && bus.memory[0x0526] == 0x3C &&
           bus.memory[0x00FE] == 0x06 && bus.memory[0x0204] == 0x55);
    expect(bus.memory[0x0539] == 0xFF && bus.memory[0x053A] == 0xFE);
    expect(opening.snapshot().scene_motion.horizontal_position == 0xFFFE);

    bus.memory[0x0526] = 2;
    opening.import_legacy_state(bus);
    opening.advance_state(bus, calls, audio);
    expect(bus.memory[0x0500] == 0x18 && bus.memory[0x0526] == 1);
    opening.advance_state(bus, calls, audio);
    expect(bus.memory[0x0500] == 0x19 && bus.memory[0x0526] == 0 &&
           calls.addresses.empty());
    bus.memory[0x0500] = 0x18;
    opening.import_legacy_state(bus);
    opening.advance_state(bus, calls, audio);
    expect(bus.memory[0x0500] == 0x18 && bus.memory[0x0526] == 0xFF);
}

void check_states_nineteen_through_one_c(const char* path) {
    OpeningBus bus;
    load_bank_five(bus, path);
    load_bank_one(bus, path);
    expect(bus.memory[0x82FB] == 0xEE && bus.memory[0x8306] == 0xEE &&
           bus.memory[0x8311] == 0x20 && bus.memory[0x8322] == 0xCE &&
           bus.memory[0x9206] == 0x20);
    bus.memory[0x0500] = 0x19;
    bus.memory[0x00FB] = 5;
    bus.memory[0x00FE] = 0x1E;
    bus.memory[0x050F] = 2;
    OpeningEngineManager opening;
    opening.import_legacy_state(bus);
    AudioSequenceManager audio;
    Calls calls;
    opening.advance_state(bus, calls, audio);
    expect(calls.addresses.empty());
    expect(bus.memory[0x0500] == 0x1A && bus.memory[0x012A] == 3 &&
           bus.memory[0x00F8] == 0x1C && bus.memory[0x00F9] == 0x0F &&
           bus.memory[0x00FA] == 0x0E);
    expect(bus.memory[0x00FF] == 0x30 && bus.memory[0x00FE] == 0x06 &&
           bus.memory[0x00FD] == 0 && bus.memory[0x00FC] == 0);
    expect(bus.memory[0x0151] == 0x27 && bus.memory[0x0153] == 0x20 &&
           bus.memory[0x0200] == 0xF0 && bus.memory[0x02FF] == 0xF0);
    expect(bus.mapped_prg_bank == 5 &&
           bus.prg_bank_commits == std::vector<std::uint8_t>({1, 5}));
    expect(bus.memory[0x0521] == 0xD2 && bus.memory[0x0522] == 0x84);
    expect(bus.ppu_data_writes.size() >= 1024);
    // $9206 stops after $90B9; the title-only $90C8 stream and number
    // renderer would instead leave $FD=$10 and $FC=$08.
    expect(opening.snapshot().opening_section == 3 &&
           opening.snapshot().chr_bank_one_shadow == 0x0E);

    opening.advance_state(bus, calls, audio);
    expect(bus.memory[0x0500] == 0x1B && bus.memory[0x052D] == 5 &&
           bus.memory[0x00FE] == 0x1E);
    bus.memory[0x052C] = 15;
    opening.import_legacy_state(bus);
    opening.advance_state(bus, calls, audio);
    expect(bus.memory[0x0500] == 0x1C && bus.memory[0x052C] == 0 &&
           bus.memory[0x052D] == 0 && bus.memory[0x0526] == 0x3C &&
           calls.addresses.empty());

    bus.memory[0x0526] = 2;
    bus.memory[0x0141] = 0x22;
    bus.memory[0x0142] = 0x33;
    opening.import_legacy_state(bus);
    opening.advance_state(bus, calls, audio);
    expect(bus.memory[0x0500] == 0x1C && bus.memory[0x0526] == 1 &&
           bus.memory[0x0141] == 0x22 && bus.memory[0x0142] == 0x33);
    opening.advance_state(bus, calls, audio);
    expect(bus.memory[0x0500] == 0x1D && bus.memory[0x0526] == 0 &&
           bus.memory[0x0141] == 0x0F && bus.memory[0x0142] == 0x0F &&
           bus.memory[0x0153] == 0x20 && calls.addresses.empty());
    expect(opening.snapshot().transition_palette[1] == 0x0F &&
           opening.snapshot().transition_palette[2] == 0x0F);
}

void check_state_one_d(const char* path) {
    OpeningBus bus;
    load_bank_five(bus, path);
    expect(bus.memory[0x8333] == 0x20 && bus.memory[0x887E] == 0x20 &&
           bus.memory[0x8885] == 0xE0 && bus.memory[0x88E3] == 0xEF &&
           bus.memory[0x8919] == 0);
    bus.memory[0x0500] = 0x1D;
    bus.memory[0x052B] = 0x12;
    bus.memory[0x00FB] = 5;
    OpeningEngineManager opening;
    opening.import_legacy_state(bus);
    AudioSequenceManager audio;
    Calls calls;
    opening.advance_state(bus, calls, audio);
    expect(bus.memory[0x052B] == 0x13 && bus.memory[0x0200] == 0xF0 &&
           bus.memory[0x0500] == 0x1D && calls.addresses.empty());
    opening.advance_state(bus, calls, audio);
    expect(bus.memory[0x052B] == 0x14 && bus.memory[0x0500] == 0x1D);
    // Native frame 2643: five sprites from the first $88EF layout.
    constexpr std::array<std::uint8_t, 24> first_layout{{
        0x67, 0x48, 0x00, 0x30, 0x77, 0x4A, 0x00, 0x30,
        0x87, 0x4C, 0x00, 0x30, 0x87, 0x4E, 0x00, 0x38,
        0x8F, 0x50, 0x00, 0x40, 0xF0, 0xF0, 0xF0, 0xF0
    }};
    for (std::size_t i = 0; i < first_layout.size(); ++i)
        expect(bus.memory[0x0200 + i] == first_layout[i]);
    expect(opening.snapshot().scene_animation_frame == 0x14 &&
           opening.snapshot().opening_oam[0] == 0x67);
    OpeningEngineManager restored;
    restored.restore(opening.snapshot());
    OpeningBus copy;
    restored.export_legacy_state(copy);
    expect(copy.memory[0x052B] == 0x14 && copy.memory[0x0200] == 0x67 &&
           copy.memory[0x0201] == 0x48);

    bus.memory[0x052B] = 0x37;
    opening.import_legacy_state(bus);
    opening.advance_state(bus, calls, audio);
    // Native frame 2679: last visible tick, layout five.
    expect(bus.memory[0x052B] == 0x38 && bus.memory[0x0200] == 0x67 &&
           bus.memory[0x0201] == 0x8C && bus.memory[0x0203] == 0x50 &&
           bus.memory[0x0204] == 0x67 && bus.memory[0x0205] == 0x8E &&
           bus.memory[0x0207] == 0x58);
    opening.advance_state(bus, calls, audio);
    expect(bus.memory[0x052B] == 0x39 && bus.memory[0x0200] == 0xF0 &&
           bus.memory[0x0500] == 0x1D);
    bus.memory[0x052B] = 0x58;
    opening.import_legacy_state(bus);
    opening.advance_state(bus, calls, audio);
    expect(bus.memory[0x052B] == 0 && bus.memory[0x0500] == 0x1E &&
           bus.memory[0x052D] == 6 && bus.memory[0x0200] == 0xF0 &&
           calls.addresses.empty());

    // $8344 completes kind six on tick twelve. Native frame 2724 first
    // enters $1F with rendering blanked and countdown $28.
    expect(bus.memory[0x8344] == 0x20 && bus.memory[0x8358] == 0xCE);
    bus.memory[0x052C] = 11;
    bus.memory[0x00FE] = 0x1E;
    opening.import_legacy_state(bus);
    opening.advance_state(bus, calls, audio);
    expect(bus.memory[0x0500] == 0x1F && bus.memory[0x052C] == 0 &&
           bus.memory[0x052D] == 0 && bus.memory[0x0526] == 0x28 &&
           bus.memory[0x00FE] == 0x06 && calls.addresses.empty());
    bus.memory[0x0526] = 2;
    opening.import_legacy_state(bus);
    opening.advance_state(bus, calls, audio);
    expect(bus.memory[0x0500] == 0x1F && bus.memory[0x0526] == 1);
    opening.advance_state(bus, calls, audio);
    expect(bus.memory[0x0500] == 0x20 && bus.memory[0x0526] == 0 &&
           calls.addresses.empty());
}

void check_states_twenty_and_twenty_one(const char* path) {
    OpeningBus bus;
    load_bank_five(bus, path);
    expect(bus.memory[0x8361] == 0xEE && bus.memory[0x836C] == 0xEE &&
           bus.memory[0x903F] == 0x20 && bus.memory[0x8F3A] == 0xA2);
    bus.memory[0x0500] = 0x20;
    bus.memory[0x00FB] = 5;
    bus.memory[0x00FE] = 0x1E;
    bus.memory[0x00FF] = 0xB0;
    bus.memory[0x0543] = 7;
    bus.memory[0x0545] = 8;
    bus.memory[0x0546] = 9;
    OpeningEngineManager opening;
    opening.import_legacy_state(bus);
    AudioSequenceManager audio;
    Calls calls;
    opening.advance_state(bus, calls, audio);
    expect(calls.addresses.empty());
    expect(bus.memory[0x0500] == 0x21 && bus.memory[0x012A] == 4 &&
           bus.memory[0x00F8] == 0x1F && bus.memory[0x00F9] == 0x0F &&
           bus.memory[0x00FA] == 0x0D);
    expect(bus.memory[0x00FE] == 0x06 && bus.memory[0x00FF] == 0xB0 &&
           bus.memory[0x00FD] == 0 && bus.memory[0x00FC] == 0 &&
           bus.memory[0x014F] == 0x20);
    expect(bus.memory[0x0543] == 0 && bus.memory[0x0545] == 0 &&
           bus.memory[0x0546] == 0 && bus.ppu_data_writes.size() >= 2048);
    for (std::size_t i = 0; i < 2048; ++i)
        expect(bus.ppu_data_writes[i] == 0xFF);
    expect(opening.snapshot().scene_stream_offset == 0 &&
           opening.snapshot().scene_stream_selector == 0 &&
           opening.snapshot().scene_upload_pending == 0);

    opening.advance_state(bus, calls, audio);
    expect(bus.memory[0x0500] == 0x22 && bus.memory[0x0547] == 0x3C &&
           bus.memory[0x00FE] == 0x1E && calls.addresses.empty());
    for (std::uint16_t i = 0; i < 11; ++i)
        expect(bus.memory[0x0513 + i] == bus.memory[0x8F46 + i]);
    OpeningEngineManager restored;
    restored.restore(opening.snapshot());
    OpeningBus copy;
    restored.export_legacy_state(copy);
    expect(copy.memory[0x0547] == 0x3C && copy.memory[0x0513] == 0xA9 &&
           copy.memory[0x051D] == 0xC5);

    OpeningBus finish;
    load_bank_five(finish, path);
    expect(finish.memory[0x8386] == 0xEE && finish.memory[0x838A] == 0xEE);
    finish.memory[0x0500] = 0x23;
    finish.memory[0x0526] = 0x55;
    OpeningEngineManager final_steps;
    final_steps.import_legacy_state(finish);
    final_steps.advance_state(finish, calls, audio);
    expect(finish.memory[0x0500] == 0x24 && finish.memory[0x0526] == 0x55);
    final_steps.advance_state(finish, calls, audio);
    expect(finish.memory[0x0500] == 0x25 && finish.memory[0x0526] == 0x55 &&
           calls.addresses.empty());
}

void check_state_twenty_two(const char* path) {
    OpeningBus bus;
    load_bank_five(bus, path);
    load_bank_one(bus, path);
    expect(bus.memory[0x837A] == 0x20 && bus.bank_one[0x0600] == 0xAD &&
           bus.bank_one[0x06B7] == 0xBB && bus.bank_one[0x08EF] == 0x5F);
    bus.memory[0x0500] = 0x22;
    bus.memory[0x00FB] = 5;
    bus.memory[0x00FF] = 0xB0;
    bus.memory[0x00FC] = 7;
    bus.memory[0x0547] = 1;
    OpeningEngineManager opening;
    opening.import_legacy_state(bus);
    AudioSequenceManager audio;
    Calls calls;
    opening.advance_state(bus, calls, audio);
    expect(calls.addresses.empty() && bus.mapped_prg_bank == 5 &&
           bus.prg_bank_commits.size() == 2 &&
           bus.prg_bank_commits[0] == 1 && bus.prg_bank_commits[1] == 5);
    expect(bus.memory[0x0500] == 0x22 && bus.memory[0x0547] == 3 &&
           bus.memory[0x00FC] == 8 && bus.memory[0x0543] == 1 &&
           bus.memory[0x0546] == 1);
    expect(bus.memory[0x0109] == 0x2C && bus.memory[0x010A] == 0x20);
    expect(bus.memory[0x0548] == 0xFF && bus.memory[0x054A] == 0xFF &&
           bus.memory[0x054B] == 0x8E && bus.memory[0x054C] == 0x95 &&
           bus.memory[0x0567] == 0xFF);
    const OpeningState saved = opening.snapshot();
    expect(saved.scene_upload_address == 0x2C20 && saved.scene_upload_pending == 1 &&
           saved.scene_upload_tiles[3] == 0x8E);
    OpeningEngineManager restored;
    restored.restore(saved);
    OpeningBus copy;
    restored.export_legacy_state(copy);
    expect(copy.memory[0x0109] == 0x2C && copy.memory[0x010A] == 0x20 &&
           copy.memory[0x054B] == 0x8E && copy.memory[0x0546] == 1);

    opening.advance_state(bus, calls, audio);
    expect(bus.memory[0x0547] == 2 && bus.memory[0x0546] == 0 &&
           bus.ppu_data_writes.size() == 32);
    for (std::size_t i = 0; i < 32; ++i)
        expect(bus.ppu_data_writes[i] == saved.scene_upload_tiles[i]);

    // The shipped stream has a zero terminator. On that row the bank-one
    // routine clears its timer and the bank-five handler advances to $23.
    std::uint8_t terminator = 0;
    while (terminator < 0x80 && bus.bank_one[0x06BB + terminator] != 0)
        ++terminator;
    expect(terminator < 0x80);
    OpeningState ending = opening.snapshot();
    ending.scene_stream_offset = terminator;
    ending.scene_scroll_delay = 1;
    ending.scene_upload_pending = 0;
    opening.restore(ending);
    opening.export_legacy_state(bus);
    bus.memory[0x00FC] = 0xEF;
    opening.advance_state(bus, calls, audio);
    expect(bus.memory[0x0500] == 0x23 && bus.memory[0x0547] == 0 &&
           bus.memory[0x00FC] == 0 && bus.memory[0x00FF] == 0xB2 &&
           bus.memory[0x0109] == 0x20 && bus.memory[0x010A] == 0 &&
           bus.memory[0x0546] == 0 && calls.addresses.empty());
}

void check_transition_finish_aliases(const char* path) {
    for (const std::uint8_t kind :
         {std::uint8_t{0x1F}, std::uint8_t{0x3E},
          std::uint8_t{0x72}, std::uint8_t{0x9F}}) {
        const std::uint8_t index = static_cast<std::uint8_t>(kind & 0x7F);
        const std::uint16_t entry = static_cast<std::uint16_t>(0x8AF3 + index * 2);
        for (const std::uint8_t state :
             {std::uint8_t{0x08}, std::uint8_t{0x27}, std::uint8_t{0x29}}) {
            OpeningBus bus;
            load_bank_five(bus, path);
            expect(bus.memory[entry] == 0x09 && bus.memory[entry + 1] == 0x8B);
            bus.memory[0x0500] = state;
            bus.memory[0x052C] = 7;
            bus.memory[0x052D] = kind;
            OpeningEngineManager opening;
            opening.import_legacy_state(bus);
            AudioSequenceManager audio;
            Calls calls;
            opening.advance_state(bus, calls, audio);
            expect(calls.addresses.empty());
            expect(bus.memory[0x052C] == 0 && bus.memory[0x052D] == 0);
            expect(bus.memory[0x0500] == static_cast<std::uint8_t>(state + 1));
            if (state == 0x08)
                expect(bus.memory[0x0526] == 0xB4);
            if (state == 0x29) {
                expect(bus.memory[0x0526] == 0x3C);
                expect(bus.memory[0x0118] == static_cast<std::uint8_t>(index << 1));
            }
        }
    }
    for (const std::uint8_t kind : {std::uint8_t{0x2A},
                                    std::uint8_t{0xAA}}) {
        const std::uint8_t index = kind & 0x7F;
        for (const std::uint8_t state : {std::uint8_t{0x08},
                                         std::uint8_t{0x27},
                                         std::uint8_t{0x29}}) {
            OpeningBus bus;
            load_bank_five(bus, path);
            const std::uint16_t entry = static_cast<std::uint16_t>(
                0x8AF3 + index * 2);
            expect(bus.memory[entry] == 0x5B && bus.memory[entry + 1] == 0x89);
            bus.memory[0x0500] = state;
            bus.memory[0x052C] = 0;
            bus.memory[0x052D] = kind;
            for (unsigned color = 0; color < 32; ++color)
                bus.memory[0x0140 + color] = 0x22;
            OpeningEngineManager opening;
            AudioSequenceManager audio;
            Calls calls;
            opening.import_legacy_state(bus);
            opening.advance_state(bus, calls, audio);
            expect(calls.addresses.empty() && bus.memory[0x0500] == state + 1 &&
                   bus.memory[0x052C] == 0 && bus.memory[0x052D] == kind);
            for (unsigned color = 0; color < 32; ++color)
                expect(bus.memory[0x0140 + color] == 0x0F);
            if (state == 0x29)
                expect(bus.memory[0x0118] == 0xFF);
        }
    }
    for (const std::uint8_t kind : {std::uint8_t{0x2D},
                                    std::uint8_t{0xAD}}) {
        const std::uint8_t index = kind & 0x7F;
        const std::uint16_t entry = static_cast<std::uint16_t>(
            0x8AF3 + index * 2);
        for (const std::uint8_t state : {std::uint8_t{0x08},
                                         std::uint8_t{0x27},
                                         std::uint8_t{0x29}}) {
            OpeningBus bus;
            load_bank_five(bus, path);
            expect(bus.memory[entry] == 0x33 && bus.memory[entry + 1] == 0x8B);
            bus.memory[0x0500] = state;
            bus.memory[0x052C] = 0;
            bus.memory[0x052D] = kind;
            bus.memory[0x014F] = 0x22;
            OpeningEngineManager opening;
            AudioSequenceManager audio;
            Calls calls;
            opening.import_legacy_state(bus);
            opening.advance_state(bus, calls, audio);
            expect(calls.addresses.empty() && bus.memory[0x0500] == state + 1 &&
                   bus.memory[0x052C] == 0 && bus.memory[0x052D] == kind &&
                   bus.memory[0x014F] == bus.memory[0x8BC6]);
            if (state == 0x29)
                expect(bus.memory[0x0118] == 0x8B);
        }
    }
    for (const std::uint8_t kind : {std::uint8_t{0x10},
                                    std::uint8_t{0x50},
                                    std::uint8_t{0x7F},
                                    std::uint8_t{0x90}}) {
        const std::uint8_t index = kind & 0x7F;
        const std::uint16_t entry = static_cast<std::uint16_t>(
            0x8AF3 + index * 2);
        for (const std::uint8_t state : {std::uint8_t{0x08},
                                         std::uint8_t{0x27},
                                         std::uint8_t{0x29}}) {
            OpeningBus bus;
            load_bank_five(bus, path);
            expect(bus.memory[entry] == 0xBB && bus.memory[entry + 1] == 0x8C);
            bus.memory[0x0500] = state;
            bus.memory[0x052C] = 7;
            bus.memory[0x052D] = kind;
            bus.memory[0x0140] = 0x22;
            OpeningEngineManager opening;
            AudioSequenceManager audio;
            Calls calls;
            opening.import_legacy_state(bus);
            opening.advance_state(bus, calls, audio);
            expect(calls.addresses.empty() && bus.memory[0x0500] == state &&
                   bus.memory[0x052C] == 8 && bus.memory[0x052D] == kind &&
                   bus.memory[0x0140] == 0x22);
            bus.memory[0x052C] = 0xFF;
            opening.import_legacy_state(bus);
            opening.advance_state(bus, calls, audio);
            expect(calls.addresses.empty() && bus.memory[0x052C] == 0 &&
                   bus.memory[0x0500] == state + 1);
            if (state == 0x29)
                expect(bus.memory[0x0118] == static_cast<std::uint8_t>(index << 1));
        }
    }
    // The native route depends on the mapped table word, not just the kind.
    OpeningBus altered;
    load_bank_five(altered, path);
    altered.memory[0x8AF3 + 0x1F * 2] = 0;
    altered.memory[0x0500] = 0x27;
    altered.memory[0x052D] = 0x1F;
    OpeningEngineManager opening;
    opening.import_legacy_state(altered);
    AudioSequenceManager audio;
    Calls calls;
    const auto before=altered.memory;
    expect(opening.advance_state(altered,calls,audio)==OpeningFrameResult::UnsupportedPalette);
    expect(calls.addresses.empty() && altered.memory==before);
}

void check_transition_scene_tail_aliases(const char* path) {
    // $8AE1's accidental $9004 target skips the normal LDA #$03 at
    // $9002. The pointer's high byte ($90) becomes the setup selector.
    for (const std::uint8_t kind :
         {std::uint8_t{0x1D}, std::uint8_t{0x28},
          std::uint8_t{0x49}, std::uint8_t{0x60},
          std::uint8_t{0x9D}}) {
        OpeningBus bus;
        load_bank_five(bus, path);
        const std::uint8_t index = kind & 0x7F;
        const std::uint16_t entry = static_cast<std::uint16_t>(
            0x8AF3 + index * 2);
        expect(bus.memory[entry] == 0x04 && bus.memory[entry + 1] == 0x90);
        bus.memory[0x0500] = 0x29;
        bus.memory[0x052D] = kind;
        bus.memory[0x052C] = 0;
        bus.memory[0x0600] = 0x55;
        bus.memory[0x0014] = 0x44;
        bus.memory[0x0106] = 0x22;
        OpeningEngineManager opening;
        opening.import_legacy_state(bus);
        AudioSequenceManager audio;
        Calls calls;
        opening.advance_state(bus, calls, audio);
        expect(calls.addresses.empty() && bus.memory[0x0600] == 0x55 &&
               bus.memory[0x0014] == 0x44 && bus.memory[0x0106] == 0x90 &&
               bus.memory[0x0028] == 1 && bus.memory[0x0029] == 0x2E &&
               bus.memory[0x002A] == 0 && bus.memory[0x002B] == 0x64 &&
               bus.memory[0x0500] == 0x2A && bus.memory[0x0526] == 0x3C &&
               bus.memory[0x0531] == 0xB0 && bus.memory[0x0532] == 0x40 &&
               bus.memory[0x06E0] == 2 && bus.memory[0x06E1] == 0x15 &&
               bus.memory[0x06E2] == 0 && bus.memory[0x0118] == 0xFF);
        for (unsigned i = 0; i < 75; ++i)
            expect(bus.memory[0x0568 + i] == bus.memory[0x8EEF + i]);
    }

    for (const std::uint8_t state :
         {std::uint8_t{0x08}, std::uint8_t{0x27}})
    for (const std::uint8_t wait :
         {std::uint8_t{0}, std::uint8_t{7}}) {
        OpeningBus bus;
        load_bank_five(bus, path);
        bus.memory[0x0500] = state;
        bus.memory[0x052D] = 0x1D;
        bus.memory[0x052C] = wait;
        bus.memory[0x0600] = 0x55;
        bus.memory[0x0014] = 0x44;
        OpeningEngineManager opening;
        opening.import_legacy_state(bus);
        AudioSequenceManager audio;
        Calls calls;
        opening.advance_state(bus, calls, audio);
        expect(calls.addresses.empty() && bus.memory[0x0106] == 0x90 &&
               bus.memory[0x0600] == 0x55 && bus.memory[0x0014] == 0x44 &&
               bus.memory[0x0500] == state + (wait == 0 ? 1 : 0) &&
               bus.memory[0x052C] == wait &&
               bus.memory[0x06E0] == 1 && bus.memory[0x06E1] == 0x15 &&
               bus.memory[0x0118] == 0xFF);
    }

    OpeningBus altered;
    load_bank_five(altered, path);
    altered.memory[0x8AF3 + 0x1D * 2] = 0x05;
    altered.memory[0x0500] = 0x29;
    altered.memory[0x052D] = 0x1D;
    OpeningEngineManager opening;
    opening.import_legacy_state(altered);
    AudioSequenceManager audio;
    Calls calls;
    const auto before=altered.memory;
    expect(opening.advance_state(altered,calls,audio)==OpeningFrameResult::UnsupportedPalette);
    expect(calls.addresses.empty() && altered.memory==before);
}

} // namespace

void check_final_reset_state(const char* path);

int main(int argc, char** argv) {
    expect(argc == 2);
    check_initial_states(argv[1]);
    check_reset_wait_states(argv[1]);
    check_reused_section_handlers(argv[1]);
    check_title_repeat_transition(argv[1]);
    check_later_handoff_handlers(argv[1]);
    check_state_two_d_scene(argv[1]);
    check_state_three_b_script(argv[1]);
    check_script_choice_states(argv[1]);
    check_script_pause_states(argv[1]);
    check_script_formation_state(argv[1]);
    check_script_scene_setup(argv[1]);
    check_script_scene_motion(argv[1]);
    check_late_scene_transition(argv[1]);
    check_following_tableau_setup(argv[1]);
    check_tableau_wait_states(argv[1]);
    check_tableau_loop_states(argv[1]);
    check_tableau_records(argv[1]);
    check_post_tableau_states(argv[1]);
    check_transition_handlers(argv[1]);
    check_transition_table_integrity(argv[1]);
    check_transition_finish_aliases(argv[1]);
    check_transition_scene_tail_aliases(argv[1]);
    check_wrapped_frame_handlers(argv[1]);
    check_early_opening_sequence(argv[1]);
    check_state_five(argv[1]);
    check_state_four(argv[1]);
    check_state_twelve(argv[1]);
    check_state_six(argv[1]);
    check_scene_program(argv[1]);
    check_scene_formation(argv[1]);
    check_scene_formation_records(argv[1]);
    check_state_eleven(argv[1]);
    check_state_thirteen(argv[1]);
    check_states_fourteen_and_fifteen(argv[1]);
    check_states_sixteen_through_eighteen(argv[1]);
    check_states_nineteen_through_one_c(argv[1]);
    check_state_one_d(argv[1]);
    check_states_twenty_and_twenty_one(argv[1]);
    check_state_twenty_two(argv[1]);
    OpeningBus bus;
    load_bank_five(bus, argv[1]);
    load_bank_one(bus, argv[1]);
    OpeningEngineManager opening;
    AudioSequenceManager audio;
    Calls calls;
    for (std::uint8_t state = 0x25; state <= 0x28; ++state) {
        bus.memory[0x0500] = state;
        opening.import_legacy_state(bus);
        constexpr std::uint16_t handlers[] = {0x83B3, 0x83C2, 0x83DB, 0x83EC};
        expect(opening.handler_address(bus) == handlers[state - 0x25]);
    }

    // States $0B/$0F select the short $81E2/$821C ROM countdown handlers.
    OpeningBus countdown_bus;
    load_bank_five(countdown_bus, argv[1]);
    OpeningEngineManager countdown_opening;
    Calls countdown_calls;
    for (std::uint8_t index : {std::uint8_t{0x0B}, std::uint8_t{0x0F}}) {
        countdown_bus.memory[0x0500] = index;
        countdown_bus.memory[0x0526] = 2;
        countdown_bus.memory[0x052D] = 0;
        countdown_opening.import_legacy_state(countdown_bus);
        expect(countdown_opening.handler_address(countdown_bus) ==
               (index == 0x0B ? 0x81E2 : 0x821C));
        countdown_opening.advance_state(countdown_bus, countdown_calls, audio);
        expect(countdown_bus.memory[0x0526] == 1 &&
               countdown_bus.memory[0x0500] == index &&
               countdown_calls.addresses.empty());
        countdown_opening.advance_state(countdown_bus, countdown_calls, audio);
        expect(countdown_bus.memory[0x0526] == 0 &&
               countdown_bus.memory[0x0500] == index + 1 &&
               countdown_bus.memory[0x052D] == (index == 0x0F ? 4 : 0));
        expect(countdown_calls.addresses.empty());
    }
    countdown_bus.memory[0x0500] = 0x0B;
    countdown_bus.memory[0x0526] = 0;
    countdown_opening.import_legacy_state(countdown_bus);
    countdown_opening.advance_state(countdown_bus, countdown_calls, audio);
    expect(countdown_bus.memory[0x0526] == 0xFF &&
           countdown_bus.memory[0x0500] == 0x0B);

    // State $10 runs kind four through $8B67: three four-tick palette
    // frames, then $895B clears the whole palette on tick twelve.
    OpeningBus three_color;
    load_bank_five(three_color, argv[1]);
    expect(three_color.memory[0x822A] == 0x20 &&
           three_color.memory[0x8B67] == 0x20 &&
           three_color.memory[0x8B89] != three_color.memory[0x8B8C]);
    three_color.memory[0x0500] = 0x10;
    three_color.memory[0x052C] = 0;
    three_color.memory[0x052D] = 4;
    three_color.memory[0x00FB] = 5;
    for (std::uint16_t color = 0; color < 32; ++color)
        three_color.memory[0x0140 + color] = 0x22;
    OpeningEngineManager three_color_opening;
    three_color_opening.import_legacy_state(three_color);
    Calls three_color_calls;
    OpeningState three_color_saved;
    for (std::uint8_t tick = 1; tick <= 11; ++tick) {
        three_color_opening.advance_state(three_color, three_color_calls, audio);
        expect(three_color.memory[0x0500] == 0x10 &&
               three_color.memory[0x052C] == tick &&
               three_color.memory[0x052D] == 4);
        expect(three_color.memory[0x0000] == tick / 4 &&
               three_color.memory[0x0001] == 0x8B);
        expect(three_color.memory[0x0140] == 0x22 &&
               three_color.memory[0x0144] == 0x22);
        for (std::uint16_t color = 0; color < 3; ++color)
            expect(three_color.memory[0x0141 + color] ==
                   three_color.memory[0x8B89 + 3 * (tick / 4) + color]);
        expect(three_color_calls.addresses.empty());
        if (tick == 8)
            three_color_saved = three_color_opening.snapshot();
    }
    OpeningEngineManager three_color_restored;
    three_color_restored.restore(three_color_saved);
    OpeningBus three_color_copy;
    three_color_restored.export_legacy_state(three_color_copy);
    expect(three_color_copy.memory[0x052C] == 8 &&
           three_color_copy.memory[0x0140] == 0x22 &&
           three_color_copy.memory[0x0144] == 0x22);
    for (std::uint16_t color = 0; color < 3; ++color)
        expect(three_color_copy.memory[0x0141 + color] ==
               three_color.memory[0x8B89 + 6 + color]);
    three_color_opening.advance_state(three_color, three_color_calls, audio);
    expect(three_color.memory[0x0500] == 0x11 &&
           three_color.memory[0x052C] == 0 &&
           three_color.memory[0x052D] == 0 &&
           three_color_calls.addresses.empty());
    for (std::uint16_t color = 0; color < 32; ++color)
        expect(three_color.memory[0x0140 + color] == 0x0F);

    bus.memory[0x0500] = 0x25;
    bus.memory[0x00FB] = 5;
    bus.memory[0x052A] = 1; // Avoid unresolved X-dependent queue call.
    opening.import_legacy_state(bus);
    opening.advance_state(bus, calls, audio);
    expect(bus.memory[0x0500] == 0x26 && calls.addresses.empty());
    expect(bus.mapped_prg_bank == 5 &&
           bus.prg_bank_commits == std::vector<std::uint8_t>({1, 5}));
    expect(bus.memory[0x00F8] == 0x1C && bus.memory[0x00F9] == 0x0F &&
           bus.memory[0x00FA] == 0x0E);
    expect(bus.memory[0x00FD] == 0x10 && bus.memory[0x00FC] == 0x08);
    expect(bus.memory[0x0000] == 1 && bus.memory[0x0001] == 0 &&
           bus.memory[0x0002] == 0);
    expect(bus.memory[0x0521] == 0xD2 && bus.memory[0x0522] == 0x84);
    for (std::uint16_t i = 0; i < 26; ++i)
        expect(bus.memory[0x05B8 + i] == bus.memory[0x8734 + i]);
    expect(bus.memory[0x051E] == bus.memory[0x8FD6] &&
           bus.memory[0x0525] == bus.memory[0x8FDD]);
    expect(bus.memory[0x0200] == bus.memory[0x911A] &&
           bus.memory[0x0203] == bus.memory[0x911D]);
    expect(bus.ppu_data_writes.size() >= 1026);
    for (std::size_t i = 0; i < 1024; ++i)
        expect(bus.ppu_data_writes[i] == 0xFF);
    expect(bus.ppu_data_writes[bus.ppu_data_writes.size() - 2] == 0xFF &&
           bus.ppu_data_writes.back() == 0xA1);

    OpeningBus numbered;
    load_bank_five(numbered, argv[1]);
    load_bank_one(numbered, argv[1]);
    numbered.memory[0x00FB] = 5;
    numbered.memory[0x0500] = 0x25;
    numbered.memory[0x050F] = 25; // $90D8 displays ($050F & $3F)+1 = 26.
    numbered.memory[0x052A] = 1;
    OpeningEngineManager numbered_opening;
    numbered_opening.import_legacy_state(numbered);
    Calls numbered_calls;
    numbered_opening.advance_state(numbered, numbered_calls, audio);
    expect(numbered_calls.addresses.empty() && numbered.memory[0x0000] == 6 &&
           numbered.memory[0x0001] == 2 && numbered.memory[0x0003] == 0xFC);
    const std::size_t digits = numbered.ppu_data_writes.size();
    expect(numbered.ppu_data_writes[digits - 3] == 0xA2 &&
           numbered.ppu_data_writes[digits - 2] == 0xFF &&
           numbered.ppu_data_writes[digits - 1] == 0xA6);

    OpeningBus first_transition;
    load_bank_five(first_transition, argv[1]);
    load_bank_one(first_transition, argv[1]);
    expect(first_transition.memory[0x83BE] == 0x4C &&
           first_transition.memory[0x83BF] == 0x2C);
    expect(first_transition.memory[0x895B] == 0xA9 &&
           first_transition.memory[0x8962] == 0xCA);
    first_transition.memory[0x0500] = 0x25;
    first_transition.memory[0x00FB] = 5;
    OpeningEngineManager first_opening;
    first_opening.import_legacy_state(first_transition);
    AudioSequenceManager first_audio;
    Calls first_calls;
    first_opening.advance_state(first_transition, first_calls, first_audio);
    expect(first_calls.addresses.empty());
    expect(first_transition.memory[0x0500] == 0x26);
    expect(first_transition.memory[0x06E0] == 1 && first_transition.memory[0x06E1] == 0);
    expect(first_transition.memory[0x0118] == 0xFF);
    expect(first_audio.snapshot().queue_count == 1);

    bus.memory[0x00FB] = 5;
    opening.import_legacy_state(bus);
    calls.addresses.clear();
    expect(bus.memory[0x8241] == 0xA9 && bus.memory[0x8242] == 0xE0);
    bus.memory[0x052A] = 0;
    opening.import_legacy_state(bus);
    opening.advance_state(bus, calls, audio);
    expect(bus.memory[0x0500] == 0x27 && bus.memory[0x052C] == 0);
    expect(bus.memory[0x052D] == 7 && (bus.memory[0x00FE] & 0x18) == 0x18);
    expect(bus.memory[0x0528] == 0xE0 && bus.memory[0x0529] == 0x10);
    expect(bus.memory[0x052A] == 1 && bus.memory[0x06E0] == 1);
    expect(bus.memory[0x06E1] == 1 && bus.memory[0x0118] == 0x4C);
    expect(calls.addresses.empty());

    OpeningBus already_started;
    load_bank_five(already_started, argv[1]);
    already_started.memory[0x0500] = 0x26;
    already_started.memory[0x052A] = 1;
    OpeningEngineManager skipped_audio;
    skipped_audio.import_legacy_state(already_started);
    skipped_audio.advance_state(already_started, calls, audio);
    expect(already_started.memory[0x0500] == 0x27);
    expect(already_started.memory[0x0528] == 0 && already_started.memory[0x06E0] == 0);
    expect(calls.addresses.empty());

    OpeningBus gated;
    load_bank_five(gated, argv[1]);
    expect(gated.memory[0x8467] == 0xA5 && gated.memory[0x8468] == 0xFB);
    gated.memory[0x00FB] = 5;
    gated.memory[0x00FE] = 0x10;
    gated.memory[0x00FA] = 0x22;
    OpeningEngineManager transition;
    transition.import_legacy_state(gated);
    transition.advance_title_sprite_split(gated);
    expect(gated.sprite_zero_waits == 0 && gated.idle_cpu_cycles == 0 &&
           gated.chr_one_writes.empty());
    gated.memory[0x00FE] = 0x18;
    transition.advance_title_sprite_split(gated);
    expect(gated.sprite_zero_waits == 1);
    expect(gated.idle_cpu_cycles == 1001);
    expect(gated.chr_one_writes ==
           std::vector<std::uint8_t>({0x0D, 0x06, 0x03, 0x01, 0}));
    expect(gated.memory[0x00FA] == 0x22);
    gated.memory[0x00FB] = 0;
    transition.import_legacy_state(gated);
    transition.advance_title_sprite_split(gated);
    expect(gated.sprite_zero_waits == 1 && gated.idle_cpu_cycles == 1001 &&
           gated.chr_one_writes.size() == 5);

    calls.addresses.clear();
    expect(bus.memory[0x8AE1] == 0xAD && bus.memory[0x8BF0] == 0x20 &&
           bus.memory[0x8C0C] == 0xBD && bus.memory[0x8CBB] == 0xEE);
    opening.advance_state(bus, calls, audio);
    expect(bus.memory[0x0500] == 0x27 && bus.memory[0x052C] == 1);
    expect(bus.memory[0x0000] == 0xF0 && bus.memory[0x0001] == 0x8B);
    expect(calls.addresses.empty());
    for (std::uint16_t color = 0; color < 12; ++color)
        expect(bus.memory[0x0141 + color + color / 3] == bus.memory[0x8C18 + color * 4]);
    OpeningState palette_saved;
    for (std::uint8_t tick = 2; tick <= 15; ++tick) {
        opening.advance_state(bus, calls, audio);
        expect(bus.memory[0x0500] == 0x27 && bus.memory[0x052C] == tick);
        expect(calls.addresses.empty());
        for (std::uint16_t color = 0; color < 12; ++color)
            expect(bus.memory[0x0141 + color + color / 3] ==
                   bus.memory[0x8C18 + color * 4 + tick / 4]);
        if (tick == 12)
            palette_saved = opening.snapshot();
    }
    OpeningEngineManager restored_palette;
    restored_palette.restore(palette_saved);
    OpeningBus palette_copy;
    restored_palette.export_legacy_state(palette_copy);
    expect(palette_copy.memory[0x052C] == 12 &&
           palette_copy.memory[0x052D] == 7);
    for (std::uint16_t color = 0; color < 12; ++color)
        expect(palette_copy.memory[0x0141 + color + color / 3] ==
               bus.memory[0x8C18 + color * 4 + 3]);
    opening.advance_state(bus, calls, audio);
    expect(bus.memory[0x0500] == 0x28 && bus.memory[0x052C] == 0 &&
           bus.memory[0x052D] == 0 && calls.addresses.empty());
    for (std::uint16_t color = 0; color < 12; ++color)
        expect(bus.memory[0x0141 + color + color / 3] ==
               bus.memory[0x8C18 + color * 4 + 3]);

    OpeningBus other_transition;
    load_bank_five(other_transition, argv[1]);
    other_transition.memory[0x0500] = 0x27;
    other_transition.memory[0x052D] = 11;
    OpeningEngineManager other_opening;
    other_opening.import_legacy_state(other_transition);
    Calls other_calls;
    expect(other_opening.advance_state(other_transition,other_calls,audio)==OpeningFrameResult::UnsupportedPalette);
    expect(other_calls.addresses.empty());
    other_transition.memory[0x0500] = 0x27;
    other_transition.memory[0x052D] = 0x8B;
    other_opening.import_legacy_state(other_transition);
    other_calls.addresses.clear();
    expect(other_opening.advance_state(other_transition,other_calls,audio)==OpeningFrameResult::UnsupportedPalette);
    expect(other_calls.addresses.empty());

    bus.memory[0x010D] = 0x08;
    bus.memory[0x0528] = 1; // Keep $28 active as on the observed route.
    bus.memory[0x050F] = 1;
    bus.memory[0x0200] = 0x11;
    bus.memory[0x02FF] = 0x22;
    opening.import_legacy_state(bus);
    calls.addresses.clear();
    expect(bus.memory[0x814C] == 0xA5 && bus.memory[0x814D] == 0xFE);
    expect(bus.memory[0x8971] == 0xA2 && bus.memory[0x8972] == 0);
    opening.advance_state(bus, calls, audio);
    expect(bus.memory[0x00FB] == 0 && bus.memory[0x0014] == 0);
    expect(bus.memory[0x0038] == 0xC8 && bus.memory[0x013E] == 1);
    expect(bus.memory[0x0106] == 3 && bus.memory[0x0500] == 0x28);
    expect((bus.memory[0x00FE] & 0x18) == 0 && bus.memory[0x2001] == bus.memory[0x00FE]);
    for (std::uint16_t offset = 0; offset < 256; ++offset)
        expect(bus.memory[0x0200 + offset] == 0xF0);
    expect(calls.addresses.empty());

    SceneController scene;
    scene.import_legacy_state(bus);
    const SceneSnapshot saved = scene.snapshot();
    expect(saved.opening.frame_index == 0x28 && saved.opening.work_low == 1);
    SceneController restored;
    restored.restore(saved);
    OpeningBus resumed;
    restored.export_legacy_state(resumed);
    expect(resumed.memory[0x0500] == 0x28 && resumed.memory[0x0528] == 1);
    expect(resumed.memory[0x013E] == 1 && resumed.memory[0x0038] == 0xC8);

    OpeningBus skip;
    load_bank_five(skip, argv[1]);
    skip.memory[0x0500] = 0x18;
    skip.memory[0x00FF] = 0x30;
    OpeningEngineManager interrupt;
    interrupt.import_legacy_state(skip);
    StartInput input;
    Calls interrupt_calls;
    interrupt.advance_interrupt(skip, interrupt_calls, audio, &input);
    expect(skip.memory[0x0500] == 0x25 && skip.memory[0x0600] == 0);
    expect(skip.sprite_dmas == 1 && skip.memory[0x2000] == 0xB0);
    expect(skip.memory[0x0105] == 5 && skip.memory[0x00FB] == 0);
    for (std::uint16_t address : interrupt_calls.addresses)
        expect(address != 0x9082);

    // Bank-five table entries $37/$38 and $5E/$60-$67 now run without the
    // generic handler callback. Verify both ROM targets and edge behavior.
    constexpr std::array<std::uint8_t, 10> translated_states = {
        0x37, 0x38, 0x5E, 0x60, 0x61, 0x62, 0x63, 0x64, 0x65, 0x66
    };
    constexpr std::array<std::uint16_t, 10> rom_targets = {
        0x849F, 0x84A5, 0x86E9, 0x86F5, 0x8701,
        0x870D, 0x8713, 0x8717, 0x871B, 0x8721
    };
    for (unsigned i = 0; i < translated_states.size(); ++i) {
        OpeningBus late;
        load_bank_five(late, argv[1]);
        const std::uint8_t current = translated_states[i];
        const std::uint16_t table = static_cast<std::uint16_t>(0x8061 + current * 2);
        expect(static_cast<std::uint16_t>(late.memory[table] |
               (late.memory[table + 1] << 8)) == rom_targets[i]);
        late.memory[0x0500] = current;
        late.memory[0x0526] = 1;
        late.memory[0x00FE] = current == 0x38 ? 0x06 : 0x1E;
        OpeningEngineManager late_opening;
        late_opening.import_legacy_state(late);
        AudioSequenceManager late_audio;
        Calls late_calls;
        late_opening.advance_state(late, late_calls, late_audio);
        expect(late_calls.addresses.empty());
        const std::uint8_t next = current == 0x5E ? current :
            static_cast<std::uint8_t>(current + 1);
        expect(late_opening.state().frame_index == next);
        expect(late.memory[0x0500] == next);
        if (current == 0x37) {
            expect(late.memory[0x00F8] == 0x1E &&
                   late.memory[0x00F9] == 0x0F &&
                   late.memory[0x00FA] == 0x0D &&
                   late.memory[0x0502] == 0xD0);
            expect(late.ppu_data_writes.size() >= 2048);
            expect(late.memory[0x0200] == 0); // $37 ends before $8971.
        } else if (current == 0x38) {
            expect(late.memory[0x00FE] == 0x1E &&
                   late.memory[0x2001] == 0 &&
                   late.memory[0x06E0] == 1 && late.memory[0x06E1] == 0x15);
        } else if (current == 0x60) {
            expect(late.memory[0x0526] == 0 && late.memory[0x00FE] == 0x1E);
        } else if (current == 0x62 || current == 0x65) {
            expect(late.memory[0x00FE] == 0x06 && late.memory[0x2001] == 0x06);
        }
    }
    OpeningBus last_late;
    load_bank_five(last_late, argv[1]);
    expect(static_cast<std::uint16_t>(last_late.memory[0x812F] |
           (last_late.memory[0x8130] << 8)) == 0x8725); // State $67.
    last_late.memory[0x0500] = 0x67;
    OpeningEngineManager last_opening;
    last_opening.import_legacy_state(last_late);
    Calls last_calls;
    AudioSequenceManager last_audio;
    last_opening.advance_state(last_late, last_calls, last_audio);
    expect(last_calls.addresses.empty() && last_late.memory[0x0500] == 0x25);

    OpeningBus delayed;
    load_bank_five(delayed, argv[1]);
    delayed.memory[0x0500] = 0x60;
    delayed.memory[0x0526] = 2;
    OpeningEngineManager delayed_opening;
    delayed_opening.import_legacy_state(delayed);
    Calls delayed_calls;
    delayed_opening.advance_state(delayed, delayed_calls, last_audio);
    expect(delayed_calls.addresses.empty() && delayed.memory[0x0500] == 0x60 &&
           delayed.memory[0x0526] == 1);
    delayed.memory[0x0526] = 0;
    delayed_opening.import_legacy_state(delayed);
    delayed_opening.advance_state(delayed, delayed_calls, last_audio);
    expect(delayed.memory[0x0500] == 0x60 && delayed.memory[0x0526] == 0xFF);
    delayed.memory[0x0500] = 0x61;
    delayed.memory[0x0528] = 1;
    delayed.memory[0x0529] = 0;
    delayed_opening.import_legacy_state(delayed);
    delayed_opening.advance_state(delayed, delayed_calls, last_audio);
    expect(delayed.memory[0x0500] == 0x61 && delayed_calls.addresses.empty());
    delayed.memory[0x0528] = 0;
    delayed.memory[0x0529] = 1;
    delayed_opening.import_legacy_state(delayed);
    delayed_opening.advance_state(delayed, delayed_calls, last_audio);
    expect(delayed.memory[0x0500] == 0x61 && delayed_calls.addresses.empty());

    check_final_reset_state(argv[1]);
}

void check_final_reset_state(const char* path) {
    // $6B is the final bank-five table entry. $872B decrements the wait;
    // zero branches to JMP ($FFFC), whose shipped vector is $C000.
    auto restart_storage = std::make_unique<OpeningBus>();
    OpeningBus& restart = *restart_storage;
    load_bank_five(restart, path);
    const std::uint16_t final_entry = 0x8061 + 0x6B * 2;
    expect(static_cast<std::uint16_t>(restart.memory[final_entry] |
           (restart.memory[final_entry + 1] << 8)) == 0x872B);
    constexpr std::array<std::uint8_t, 9> reset_handler{{
        0xCE, 0x26, 0x05, 0xF0, 0x01, 0x60, 0x6C, 0xFC, 0xFF}};
    for (std::size_t i = 0; i < reset_handler.size(); ++i)
        expect(restart.memory[0x872B + i] == reset_handler[i]);
    std::ifstream reset_vector(path, std::ios::binary);
    reset_vector.seekg(16 + 0x1F * 4096 + 0xFFC);
    std::array<char, 2> vector_bytes{};
    reset_vector.read(vector_bytes.data(), vector_bytes.size());
    expect(reset_vector.gcount() == 2 &&
           static_cast<std::uint8_t>(vector_bytes[0]) == 0 &&
           static_cast<std::uint8_t>(vector_bytes[1]) == 0xC0);

    restart.memory[0x0500] = 0x6B;
    restart.memory[0x0526] = 2;
    restart.memory[0x00FB] = 5;
    OpeningEngineManager restart_opening;
    restart_opening.import_legacy_state(restart);
    Calls restart_calls;
    AudioSequenceManager last_audio;
    restart_opening.advance_state(restart, restart_calls, last_audio);
    expect(restart.memory[0x0526] == 1 && restart.memory[0x0500] == 0x6B);
    expect(restart_calls.addresses.empty());
    auto wrapped_storage = std::make_unique<OpeningBus>();
    OpeningBus& wrapped_restart = *wrapped_storage;
    load_bank_five(wrapped_restart, path);
    wrapped_restart.memory[0x0500] = 0x6B;
    OpeningEngineManager wrapped_opening;
    wrapped_opening.import_legacy_state(wrapped_restart);
    wrapped_opening.advance_state(wrapped_restart, restart_calls, last_audio);
    expect(wrapped_restart.memory[0x0526] == 0xFF &&
           wrapped_restart.memory[0x0500] == 0x6B);
    expect(restart_calls.addresses.empty());
    StartInput restart_input;
    restart_opening.advance_interrupt(restart, restart_calls, last_audio,
                                      &restart_input);
    expect(restart_calls.addresses.empty());
    expect(restart.vblank_waits == 2 && restart.sprite_dmas == 1);
    expect(restart.memory[0x0500] == 0 && restart.memory[0x0526] == 0);
    expect(restart.memory[0x0014] == 0x30 && restart.memory[0x00FB] == 5);
    expect(restart.memory[0x010B] == 0 && restart.memory[0x010D] == 0);
    expect(restart.memory[0x2000] == 0xB0 && restart.memory[0x0038] == 0xC8);
    expect(restart_opening.state().frame_index == 0 &&
           restart_opening.state().countdown == 0);
}
