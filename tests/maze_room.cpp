#include "scene_controller.hpp"
#include <algorithm>
#include "gameplay.hpp"
#include "frame_flow.hpp"
#include "maze_preview_bus.hpp"
#include "banked_preview_bus.hpp"
#include "ppu_stream_oracle.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using namespace golgo13::decomp;

namespace {

void expect_at(bool condition, int line) {
    if (!condition)
        throw std::runtime_error("maze room setup differs at line " +
                                 std::to_string(line));
}
#define expect(condition) expect_at((condition), __LINE__)

class MemoryBus : public BootBus {
public:
    std::array<std::uint8_t, 65536> memory{};
    std::vector<std::uint16_t> writes;
    std::vector<std::uint8_t> write_values;
    unsigned ppu_data_reads = 0;
    unsigned ppu_status_reads = 0;
    unsigned controller_reads = 0;
    std::uint8_t read(std::uint16_t address) override {
        if (address == 0x2007)
            ++ppu_data_reads;
        if (address == 0x2002)
            ++ppu_status_reads;
        if (address == 0x4016 || address == 0x4017)
            ++controller_reads;
        return memory[address];
    }
    void write(std::uint16_t address, std::uint8_t value) override {
        memory[address] = value;
        writes.push_back(address);
        write_values.push_back(value);
    }
    void wait_for_vblank() override {}
    void set_interrupts_enabled(bool) override {}
    void set_stack_pointer(std::uint8_t) override {}
};

class BufferedPpuBus final : public MemoryBus {
public:
    std::array<std::uint8_t, 0x4000> vram{};
    std::uint16_t ppu_address = 0;
    std::uint8_t read_buffer = 0;
    bool next_address_is_high = true;
    bool expose_ppu_memory = false;
    std::optional<std::uint16_t> unavailable_ppu_byte;
    std::optional<std::uint8_t> peek_ppu_memory(std::uint16_t address) const override {
        if (!expose_ppu_memory || unavailable_ppu_byte == (address & 0x3FFF)) return std::nullopt;
        return vram[address & 0x3FFF];
    }

    std::uint8_t read(std::uint16_t address) override {
        if (address == 0x2002) {
            next_address_is_high = true;
            return memory[address];
        }
        if (address == 0x2007) {
            ++ppu_data_reads;
            const std::uint8_t result = read_buffer;
            read_buffer = vram[ppu_address & 0x3FFF];
            ppu_address = static_cast<std::uint16_t>(
                ppu_address + ((memory[0x2000] & 4) ? 32 : 1));
            return result;
        }
        return MemoryBus::read(address);
    }

    void write(std::uint16_t address, std::uint8_t value) override {
        MemoryBus::write(address, value);
        if (address == 0x2006) {
            if (next_address_is_high)
                ppu_address = static_cast<std::uint16_t>(value << 8);
            else
                ppu_address = static_cast<std::uint16_t>(
                    (ppu_address & 0xFF00) | value);
            next_address_is_high = !next_address_is_high;
        } else if (address == 0x2007) {
            vram[ppu_address & 0x3FFF] = value;
            ppu_address = static_cast<std::uint16_t>(
                ppu_address + ((memory[0x2000] & 4) ? 32 : 1));
        }
    }
};

class MappedMazeBus : public BootBus {
public:
    std::array<std::uint8_t, 65536> memory{};
    std::array<std::uint8_t, 16384> maze_bank{};
    std::array<std::uint8_t, 16384> bank_five{};
    std::vector<std::uint16_t> writes;
    std::vector<std::uint8_t> values;
    std::uint8_t mapped_bank = 4;
    std::uint8_t serial_value = 0;
    std::uint8_t serial_bits = 0;
    std::optional<std::uint8_t> read_prg_bank(std::uint8_t bank,
                                            std::uint16_t address) const override {
        if (address<0x8000 || address>=0xC000) return std::nullopt;
        if (bank==4) return maze_bank[address-0x8000];
        if (bank==5) return bank_five[address-0x8000];
        return std::nullopt;
    }
    std::uint8_t read(std::uint16_t address) override {
        if (address >= 0x8000 && address < 0xC000)
            return (mapped_bank == 5 ? bank_five : maze_bank)[address - 0x8000];
        return memory[address];
    }
    void write(std::uint16_t address, std::uint8_t value) override {
        writes.push_back(address);
        values.push_back(value);
        if (address == 0xFFFF) {
            serial_value = static_cast<std::uint8_t>(
                serial_value | ((value & 1) << serial_bits));
            if (++serial_bits == 5) {
                mapped_bank = static_cast<std::uint8_t>(serial_value & 0x0F);
                serial_value = serial_bits = 0;
            }
        } else
            memory[address] = value;
    }
    void wait_for_vblank() override {}
    void set_interrupts_enabled(bool) override {}
    void set_stack_pointer(std::uint8_t) override {}
};

class RasterMazeBus final : public MappedMazeBus {
public:
    unsigned sprite_hit_waits = 0, ppu_status_reads = 0;
    std::vector<std::pair<std::uint16_t, std::uint16_t>> events;
    std::uint8_t read(std::uint16_t address) override {
        if (address == 0x2002) ++ppu_status_reads;
        return MappedMazeBus::read(address);
    }
    void write(std::uint16_t address, std::uint8_t value) override {
        events.emplace_back(address, value);
        MappedMazeBus::write(address, value);
    }
    void wait_for_sprite_zero_hit() override {
        ++sprite_hit_waits;
        events.emplace_back(0xFFFC, 0);
    }
    void elapse_cpu_cycles(std::uint16_t cycles) override {
        events.emplace_back(0xFFFD, cycles);
    }
};

class UnexpectedGameplayCall final : public GameplayCall {
public:
    unsigned count = 0;
    void call(BootBus&, std::uint16_t) override { ++count; }
};

void load_maze_and_bank_five(MappedMazeBus& bus, const char* path) {
    std::ifstream rom(path, std::ios::binary);
    if (!rom)
        throw std::runtime_error("cannot open ROM");
    rom.seekg(16 + 4 * 16384);
    rom.read(reinterpret_cast<char*>(bus.maze_bank.data()), 16384);
    expect(rom.gcount() == 16384);
    rom.read(reinterpret_cast<char*>(bus.bank_five.data()), 16384);
    expect(rom.gcount() == 16384);
    expect(bus.maze_bank[0x1F2F] == 0xA5 &&
           bus.bank_five[0x3D80] == 0x20);
}

class FixedInput final : public InputSource {
public:
    std::uint8_t pressed = 0;
    unsigned samples = 0;
    InputFrame sample() override {
        ++samples;
        return {pressed, 0, pressed};
    }
};

void load_maze_bank(MemoryBus& bus, const char* path) {
    std::ifstream rom(path, std::ios::binary);
    if (!rom)
        throw std::runtime_error("cannot open ROM");
    rom.seekg(16 + 4 * 16384);
    rom.read(reinterpret_cast<char*>(bus.memory.data() + 0x8000), 16384);
    expect(rom.gcount() == 16384);
    expect(bus.memory[0x915B] == 0xAE && bus.memory[0x9589] == 0x20);
}

template <class Bus>
void load_fixed_bank(Bus& bus, const char* path) {
    std::ifstream rom(path, std::ios::binary);
    if (!rom)
        throw std::runtime_error("cannot open ROM");
    rom.seekg(16 + 7 * 16384);
    rom.read(reinterpret_cast<char*>(bus.memory.data() + 0xC000), 16384);
    expect(rom.gcount() == 16384);
}

void check_room_setup(const char* path) {
    for (std::uint8_t selector = 0; selector < 18; ++selector)
    for (const std::uint8_t overlay : {std::uint8_t{0}, std::uint8_t{1}}) {
        MemoryBus bus;
        load_maze_bank(bus, path);
        bus.memory[0x00FB] = 4;
        bus.memory[0x0014] = 0x20;
        bus.memory[0x0501] = selector;
        bus.memory[0x0502] = 0;
        bus.memory[0x0508] = overlay;
        bus.memory[0x051F] = 3;
        SceneController scene;
        scene.import_legacy_state(bus);
        bus.writes.clear();
        expect(scene.initialize_bank_four_maze_room(bus));

        const std::uint16_t descriptor = static_cast<std::uint16_t>(
            0x91CB + 4 * selector);
        const std::uint16_t map = static_cast<std::uint16_t>(
            bus.memory[descriptor] | (bus.memory[descriptor + 1] << 8));
        const MazeRoomState& state = scene.maze().state();
        expect(state.selector == selector && state.stage == 5 &&
               state.grid_x == bus.memory[0x9195 + selector] &&
               state.grid_y == bus.memory[0x91A7 + selector] &&
               state.facing == bus.memory[0x91B9 + selector] &&
               state.map_address == map &&
               state.width == bus.memory[descriptor + 2] &&
               state.height == bus.memory[descriptor + 3] &&
               state.draw_palette_index == bus.memory[0x95E0 + selector]);
        expect(bus.memory[0x0514] == static_cast<std::uint8_t>(map) &&
               bus.memory[0x0515] == static_cast<std::uint8_t>(map >> 8) &&
               bus.memory[0x0518] == state.grid_x &&
               bus.memory[0x0519] == state.grid_y &&
               bus.memory[0x051A] == state.facing &&
               bus.memory[0x0502] == 5 && bus.memory[0x051F] == 3);
        expect(bus.memory[0x0526] == 0x3F &&
               bus.memory[0x0527] == 0 &&
               bus.memory[0x0528] == 0x20 &&
               bus.memory[0x0549] == 0xFF);
        const std::uint8_t palette = bus.memory[0x95F4 + state.draw_palette_index];
        expect(bus.memory[0x052E] == palette &&
               bus.memory[0x052B] == (palette & 0x1F) &&
               bus.memory[0x052F] == (palette & 0x1F) &&
               bus.memory[0x052C] == static_cast<std::uint8_t>(
                   (palette & 0x1F) + 0x10) &&
               bus.memory[0x0530] == bus.memory[0x052C]);
        for (std::uint16_t i = 0; i < 3; ++i) {
            const std::uint8_t first = overlay && i == 0 ? 0x0F :
                overlay && i == 1 ? 0 :
                overlay && i == 2 ? 0x10 : bus.memory[0x95FD + i];
            expect(bus.memory[0x0532 + i] == first &&
                   bus.memory[0x0542 + i] == bus.memory[0x95FD + i] &&
                   bus.memory[0x0536 + i] == bus.memory[0x9600 + i] &&
                   bus.memory[0x0546 + i] == bus.memory[0x9600 + i]);
        }
        expect(!bus.writes.empty() && bus.writes.back() == 0x0502);
        if (selector == 0x0E) // The supplied $86 FCEUX maze snapshots.
            expect(state.grid_x == 7 && state.grid_y == 7 &&
                   state.facing == 0 && state.map_address == 0x9503 &&
                   state.width == 8 && state.height == 8);

        SceneController restored;
        restored.restore(scene.snapshot());
        MemoryBus copy;
        restored.export_legacy_state(copy);
        expect(copy.memory[0x0501] == selector &&
               copy.memory[0x0502] == 5 &&
               copy.memory[0x0514] == static_cast<std::uint8_t>(map) &&
               copy.memory[0x0515] == static_cast<std::uint8_t>(map >> 8) &&
               copy.memory[0x0518] == state.grid_x &&
               copy.memory[0x0519] == state.grid_y);
        for (std::uint16_t i = 0; i < state.draw_work.size(); ++i)
            expect(copy.memory[0x0526 + i] == bus.memory[0x0526 + i]);
    }

    for (const std::uint8_t invalid :
         {std::uint8_t{0x12}, std::uint8_t{0xFF}}) {
        MemoryBus bus;
        load_maze_bank(bus, path);
        bus.memory[0x00FB] = 4;
        bus.memory[0x0014] = 0x20;
        bus.memory[0x0501] = invalid;
        bus.memory[0x0502] = 8;
        bus.memory[0x0503] = 0xAA;
        bus.memory[0x0518] = 0xCC;
        SceneController scene;
        scene.import_legacy_state(bus);
        bus.writes.clear();
        expect(!scene.initialize_bank_four_maze_room(bus));
        expect(bus.memory[0x00FB] == 0 && bus.memory[0x0014] == 0 &&
               bus.memory[0x0503] == 0 && bus.memory[0x0502] == 8 &&
               bus.memory[0x0518] == 0xCC && bus.writes.size() == 3 &&
               bus.writes[0] == 0x00FB && bus.writes[1] == 0x0014 &&
               bus.writes[2] == 0x0503);
    }
}

void check_navigation(const char* path) {
    for (std::uint8_t facing = 0; facing < 4; ++facing)
    for (const std::uint8_t pressed :
         {std::uint8_t{0x80}, std::uint8_t{0x40},
          std::uint8_t{0x20}, std::uint8_t{0x10}}) {
        MemoryBus bus;
        load_maze_bank(bus, path);
        bus.memory[0x00FB] = 4;
        bus.memory[0x0516] = 8;
        bus.memory[0x0517] = 8;
        bus.memory[0x0518] = 3;
        bus.memory[0x0519] = 3;
        bus.memory[0x051A] = facing;
        bus.memory[0x0072] = 0xAA;
        bus.memory[0x0084] = 0xBB;
        SceneController scene;
        scene.import_legacy_state(bus);
        bus.writes.clear();
        expect(scene.advance_bank_four_maze_navigation(bus, pressed));
        const std::uint8_t expected_facing = pressed == 0x80 ?
            static_cast<std::uint8_t>((facing + 1) & 3) :
            pressed == 0x40 ?
            static_cast<std::uint8_t>((facing - 1) & 3) :
            pressed == 0x20 ?
            static_cast<std::uint8_t>((facing + 2) & 3) : facing;
        expect(bus.memory[0x051A] == expected_facing &&
               bus.memory[0x0071] == 0 && bus.memory[0x007C] == 1);
        if (pressed == 0x10) {
            expect(bus.memory[0x0518] == static_cast<std::uint8_t>(
                       facing == 1 ? 4 : facing == 3 ? 2 : 3) &&
                   bus.memory[0x0519] == static_cast<std::uint8_t>(
                       facing == 0 ? 2 : facing == 2 ? 4 : 3) &&
                   bus.memory[0x0072] == 0 && bus.memory[0x0084] == 0);
        } else {
            expect(bus.memory[0x0518] == 3 && bus.memory[0x0519] == 3 &&
                   bus.memory[0x0072] == static_cast<std::uint8_t>(
                       pressed == 0x80 ? 2 : pressed == 0x40 ? 1 : 3) &&
                   bus.memory[0x0084] == 0xBB);
        }
        expect(scene.maze().state().facing == expected_facing &&
               bus.writes.front() == 0x0071);
    }

    // The ROM tests equality with the upper bound and zero for the lower
    // bound. None of these four edge presses changes its coordinate.
    for (std::uint8_t facing = 0; facing < 4; ++facing) {
        MemoryBus bus;
        load_maze_bank(bus, path);
        bus.memory[0x00FB] = 4;
        bus.memory[0x0516] = 8;
        bus.memory[0x0517] = 8;
        bus.memory[0x0518] = facing == 1 ? 7 : 0;
        bus.memory[0x0519] = facing == 2 ? 7 : 0;
        bus.memory[0x051A] = facing;
        bus.memory[0x0072] = 0xAA;
        SceneController scene;
        scene.import_legacy_state(bus);
        const std::uint8_t x = bus.memory[0x0518];
        const std::uint8_t y = bus.memory[0x0519];
        bus.writes.clear();
        expect(scene.advance_bank_four_maze_navigation(bus, 0x10));
        expect(bus.memory[0x0518] == x && bus.memory[0x0519] == y &&
               bus.memory[0x0072] == 0xAA && bus.writes.size() == 1 &&
               bus.writes[0] == 0x0071);
    }

    for (const std::uint8_t blockers :
         {std::uint8_t{0x20}, std::uint8_t{0x40},
          std::uint8_t{0x80}}) {
        MemoryBus bus;
        load_maze_bank(bus, path);
        bus.memory[0x00FB] = 4;
        bus.memory[0x0301] = 1;
        bus.memory[0x031A] = blockers;
        bus.memory[0x0518] = 3;
        bus.memory[0x0519] = 3;
        bus.memory[0x0516] = 8;
        bus.memory[0x0517] = 8;
        SceneController scene;
        scene.import_legacy_state(bus);
        const std::uint8_t press = blockers == 0x20 ? 0x20 :
            blockers == 0x40 ? 0x80 : 0x10;
        bus.writes.clear();
        expect(scene.advance_bank_four_maze_navigation(bus, press));
        expect(bus.memory[0x0071] == blockers &&
               bus.memory[0x051A] == 0 && bus.memory[0x0519] == 3 &&
               bus.writes.size() == 1);
    }

    for (const std::uint8_t variant : {std::uint8_t{1}}) {
        MemoryBus bus;
        load_maze_bank(bus, path);
        bus.memory[0x00FB] = 4;
        bus.memory[0x0516] = 8;
        bus.memory[0x0517] = 8;
        bus.memory[0x0519] = 3;
        bus.memory[0x009B] = variant;
        SceneController scene;
        scene.import_legacy_state(bus);
        bus.writes.clear();
        expect(scene.advance_bank_four_maze_navigation(bus, 0x10));
        expect(bus.memory[0x0519] == 3 && bus.writes.size() == 1);
    }

    // $96EA's $86 room has three high-bit event IDs. Other cells take
    // facing+1 through the short $85A8 movement table (actions one-four).
    for (std::uint8_t facing = 0; facing < 4; ++facing) {
        MemoryBus bus;
        load_maze_bank(bus, path);
        bus.memory[0x00FB] = 4;
        bus.memory[0x0501] = 0x0E;
        bus.memory[0x009B] = 3;
        bus.memory[0x0518] = 7;
        bus.memory[0x0519] = 6;
        bus.memory[0x051A] = facing;
        bus.memory[0x007C] = 0xAA;
        SceneController scene;
        scene.import_legacy_state(bus);
        bus.writes.clear();
        expect(scene.advance_bank_four_maze_navigation(bus, 0x10));
        const MazeRoomState& result = scene.maze().state();
        expect(result.event_cell_list == 0x9853 &&
               result.event_facing_list == 0x9857 &&
               result.event_payload_list == 0x985A &&
               result.event_cell_key == 0x76 &&
               result.event_action == facing + 1 &&
               result.indirect_handler == static_cast<std::uint16_t>(
                   bus.memory[0x85B7 + 2 * (facing + 1)] |
                   (bus.memory[0x85B8 + 2 * (facing + 1)] << 8)) &&
               bus.memory[0x007C] == 2 && bus.memory[0x0084] == 0);
        expect(bus.memory[0x007E] == (facing == 1 ? 1 :
               facing == 3 ? 0xFF : 0) &&
               bus.memory[0x007F] == (facing == 0 ? 0xFF :
               facing == 2 ? 1 : 0));
        SceneController restored;
        restored.restore(scene.snapshot());
        MemoryBus copy;
        restored.export_legacy_state(copy);
        expect(copy.memory[0x0060] == 0x53 &&
               copy.memory[0x0061] == 0x98 &&
               copy.memory[0x006A] == 0x76 &&
               copy.memory[0x007D] == facing + 1 &&
               copy.memory[0x007E] == bus.memory[0x007E] &&
               copy.memory[0x007F] == bus.memory[0x007F]);
    }

    // The annotated door-facing save is at $77 facing north. Its cell
    // record requires south, so scanning continues to the $FF sentinel
    // and selects default action one, leaving a -1 view Y offset.
    MemoryBus door_view;
    load_maze_bank(door_view, path);
    door_view.memory[0x00FB] = 4;
    door_view.memory[0x0501] = 0x0E;
    door_view.memory[0x009B] = 3;
    door_view.memory[0x0518] = 7;
    door_view.memory[0x0519] = 7;
    door_view.memory[0x051A] = 0;
    SceneController door_scene;
    door_scene.import_legacy_state(door_view);
    expect(door_scene.advance_bank_four_maze_navigation(door_view, 0x10));
    expect(door_view.memory[0x0060] == 0x53 &&
           door_view.memory[0x0061] == 0x98 &&
           door_view.memory[0x006A] == 0x77 &&
           door_view.memory[0x007D] == 1 &&
           door_view.memory[0x007E] == 0 &&
           door_view.memory[0x007F] == 0xFF &&
           door_view.memory[0x007C] == 2);

    for (const std::uint8_t event_x :
         {std::uint8_t{0}, std::uint8_t{2}, std::uint8_t{7}}) {
        MemoryBus bus;
        load_maze_bank(bus, path);
        bus.memory[0x00FB] = 4;
        bus.memory[0x0501] = 0x0E;
        bus.memory[0x009B] = 3;
        bus.memory[0x0518] = event_x;
        bus.memory[0x0519] = event_x == 2 ? 6 : 7;
        bus.memory[0x051A] = event_x == 2 ? 0 : 2;
        bus.memory[0x007C] = 0xAA;
        SceneController scene;
        scene.import_legacy_state(bus);
        expect(scene.advance_bank_four_maze_navigation(bus, 0x10));
        expect(bus.memory[0x0082] == static_cast<std::uint8_t>(
                   event_x == 0 ? 0x10 : event_x == 2 ? 0x11 : 0x12) &&
               bus.memory[0x007C] == 0xAA &&
               bus.memory[0x007E] == 0 && bus.memory[0x007F] == 0);
    }

    // Selector $0B has a matched action zero at cell $73 facing north.
    MemoryBus zero_action;
    load_maze_bank(zero_action, path);
    zero_action.memory[0x00FB] = 4;
    zero_action.memory[0x0501] = 0x0B;
    zero_action.memory[0x009B] = 3;
    zero_action.memory[0x0518] = 7;
    zero_action.memory[0x0519] = 3;
    zero_action.memory[0x007C] = 0xAA;
    SceneController zero_scene;
    zero_scene.import_legacy_state(zero_action);
    expect(zero_scene.advance_bank_four_maze_navigation(zero_action, 0x10));
    expect(zero_action.memory[0x007D] == 0 &&
           zero_action.memory[0x006D] == 0xD3 &&
           zero_action.memory[0x006E] == 0x85 &&
           zero_action.memory[0x007C] == 0);

    // Selector one at cell $00 facing north enters action five. When
    // either $0508 or $050B is set, $85F4 skips $B402 and $8BC9 queues
    // room $30.
    for (const std::uint16_t gate : {0x0508, 0x050B}) {
        MemoryBus gated_route;
        load_maze_bank(gated_route, path);
        gated_route.memory[0x00FB] = 4;
        gated_route.memory[0x0501] = 1;
        gated_route.memory[0x009B] = 3;
        gated_route.memory[gate] = 1;
        gated_route.memory[0x0518] = 0;
        gated_route.memory[0x0519] = 0;
        SceneController gated_scene;
        gated_scene.import_legacy_state(gated_route);
        expect(gated_scene.advance_bank_four_maze_navigation(gated_route, 0x10));
        expect(gated_route.memory[0x007D] == 5 &&
               gated_route.memory[0x006D] == 0xF4 &&
               gated_route.memory[0x006E] == 0x85 &&
               gated_route.memory[0x0503] == 0 &&
               gated_route.memory[0x007C] == 3 &&
               gated_route.memory[0x0028] == 1 &&
               gated_route.memory[0x0029] == 0x30 &&
               gated_route.memory[0x002A] == 0 &&
               gated_route.memory[0x002B] == 0xA7 &&
               gated_route.memory[0x0035] == 0 &&
               gated_scene.rooms().state().pending_room == 0x30);
    }

    // With neither gate set, $85F4 calls $B402 to append type $EA,
    // then enters action zero. Exercise both an empty list and its last
    // bounded slot, which writes at $03F0 before count reaches fifteen.
    for (const std::uint8_t count : {std::uint8_t{0}, std::uint8_t{14}}) {
        MemoryBus appended;
        load_maze_bank(appended, path);
        appended.memory[0x00FB] = 4;
        appended.memory[0x0501] = 1;
        appended.memory[0x009B] = 3;
        appended.memory[0x0301] = count;
        appended.memory[0x007C] = 0xAA;
        SceneController scene;
        scene.import_legacy_state(appended);
        expect(scene.advance_bank_four_maze_navigation(appended, 0x10));
        expect(appended.memory[0x0301] == count + 1 &&
               appended.memory[0x0310 + 16 * count] == 0xEA &&
               appended.memory[0x007D] == 5 &&
               appended.memory[0x007C] == 0 &&
               scene.maze().state().active_object_count == count + 1 &&
               scene.snapshot().encounter.active_object_count == count + 1);
        SceneController restored;
        restored.restore(scene.snapshot());
        MemoryBus copy;
        restored.export_legacy_state(copy);
        expect(copy.memory[0x0301] == count + 1 &&
               copy.memory[0x0310 + 16 * count] == 0xEA);
    }

    for (const std::uint8_t kind :
         {std::uint8_t{0x77}, std::uint8_t{0x78}, std::uint8_t{0x79}}) {
        MemoryBus full;
        load_maze_bank(full, path);
        full.memory[0x00FB] = 4;
        full.memory[0x0501] = 1;
        full.memory[0x009B] = 3;
        full.memory[0x0301] = 15;
        full.memory[0x0000] = 0x10;
        full.memory[0x0001] = 0x03; // ($00) points at object record zero.
        full.memory[0x0312] = kind;
        full.memory[0x031C] = 0xA5;
        SceneController scene;
        scene.import_legacy_state(full);
        expect(scene.advance_bank_four_maze_navigation(full, 0x10));
        expect(full.memory[0x0301] == 15 &&
               full.memory[0x031C] == 0xA5 && full.memory[0x007C] == 0);
        for (const auto address : full.writes)
            expect(address != 0x031C);
        SceneController restored;
        restored.restore(scene.snapshot());
        MemoryBus copy;
        restored.export_legacy_state(copy);
        expect(copy.memory[0x031C] == 0xA5);
    }

    // Selector one has action six at cell $12 facing west and action
    // seven at cell $40 facing north. Both are exact ROM table matches.
    for (const bool route_gate : {false, true}) {
        MemoryBus side_event;
        load_maze_bank(side_event, path);
        side_event.memory[0x00FB] = 4;
        side_event.memory[0x0501] = 1;
        side_event.memory[0x009B] = 3;
        side_event.memory[0x0518] = 1;
        side_event.memory[0x0519] = 2;
        side_event.memory[0x051A] = 3;
        side_event.memory[0x050C] = route_gate ? 1 : 0;
        SceneController scene;
        scene.import_legacy_state(side_event);
        expect(scene.advance_bank_four_maze_navigation(side_event, 0x10));
        expect(side_event.memory[0x007D] == 6 &&
               side_event.memory[0x0301] == (route_gate ? 0 : 1) &&
               side_event.memory[0x007C] == (route_gate ? 2 : 0));
        if (route_gate)
            expect(side_event.memory[0x007E] == 0xFF);
        else
            expect(side_event.memory[0x0310] == 0xE9 &&
                   scene.snapshot().encounter.active_object_count == 1);
    }
    MemoryBus route_seven;
    load_maze_bank(route_seven, path);
    route_seven.memory[0x00FB] = 4;
    route_seven.memory[0x0501] = 1;
    route_seven.memory[0x009B] = 3;
    route_seven.memory[0x0518] = 4;
    SceneController seven_scene;
    seven_scene.import_legacy_state(route_seven);
    expect(seven_scene.advance_bank_four_maze_navigation(route_seven, 0x10));
    expect(route_seven.memory[0x007D] == 7 &&
           route_seven.memory[0x050C] == 1 &&
           route_seven.memory[0x0503] == 1 &&
           route_seven.memory[0x007C] == 4 &&
           route_seven.memory[0x0028] == 1 &&
           route_seven.memory[0x0029] == 0x2C &&
           route_seven.memory[0x002A] == 0 &&
           route_seven.memory[0x002B] == 0xA7 &&
           seven_scene.rooms().state().pending_room == 0x2C);

    // Unsafe event sources and altered dispatch words stay with the
    // original routine before any native writes, even with raw count 16.
    for (const bool alter_handler : {false, true}) {
        MemoryBus unsupported;
        load_maze_bank(unsupported, path);
        unsupported.memory[0x00FB] = 4;
        unsupported.memory[0x0501] = alter_handler ? 0x0E : 1;
        unsupported.memory[0x009B] = 3;
        unsupported.memory[0x0518] = alter_handler ? 7 : 0;
        unsupported.memory[0x0519] = alter_handler ? 6 : 0;
        unsupported.memory[0x0301] = alter_handler ? 0 : 16;
        if (alter_handler)
            unsupported.memory[0x85B9] ^= 1;
        else {
            unsupported.memory[0x9770] = 0;
            unsupported.memory[0x9771] = 0x20; // Actual cell source is PPU I/O.
        }
        SceneController scene;
        scene.import_legacy_state(unsupported);
        unsupported.writes.clear();
        expect(!scene.advance_bank_four_maze_navigation(unsupported, 0x10));
        expect(unsupported.writes.empty());
    }

    // $9B=2's short interaction branch uses the retained $82 index and
    // the low two bits of $83. Zero flags return after the $71 scratch
    // write; nonzero flags write $81 then the ROM display byte to $7C.
    for (const std::uint8_t flags :
         {std::uint8_t{0}, std::uint8_t{1},
          std::uint8_t{2}, std::uint8_t{0xFF}})
    for (const std::uint8_t index :
         {std::uint8_t{0}, std::uint8_t{3},
          std::uint8_t{0x10}, std::uint8_t{0xFF}}) {
        MemoryBus bus;
        load_maze_bank(bus, path);
        bus.memory[0x00FB] = 4;
        bus.memory[0x009B] = 2;
        bus.memory[0x0083] = flags;
        bus.memory[0x0082] = index;
        bus.memory[0x0081] = 0xEE;
        bus.memory[0x007C] = 0xDD;
        bus.memory[0x0518] = 3;
        bus.memory[0x0519] = 3;
        const std::uint8_t expected = bus.memory[0x9758 + index];
        SceneController scene;
        scene.import_legacy_state(bus);
        bus.writes.clear();
        expect(scene.advance_bank_four_maze_navigation(bus, 0x10));
        expect(bus.memory[0x0518] == 3 && bus.memory[0x0519] == 3 &&
               bus.memory[0x0081] == (flags & 3 ? flags & 3 : 0xEE) &&
               bus.memory[0x007C] == (flags & 3 ? expected : 0xDD) &&
               bus.writes.size() == (flags & 3 ? 3u : 1u));
        if (flags & 3)
            expect(bus.writes[1] == 0x0081 && bus.writes[2] == 0x007C);
        SceneController restored;
        restored.restore(scene.snapshot());
        MemoryBus copy;
        restored.export_legacy_state(copy);
        expect(copy.memory[0x0081] == bus.memory[0x0081] &&
               copy.memory[0x0082] == index &&
               copy.memory[0x0083] == flags &&
               copy.memory[0x007C] == bus.memory[0x007C]);
    }

    MemoryBus precedence;
    load_maze_bank(precedence, path);
    precedence.memory[0x00FB] = 4;
    precedence.memory[0x051A] = 0;
    SceneController scene;
    scene.import_legacy_state(precedence);
    expect(scene.advance_bank_four_maze_navigation(precedence, 0xF0));
    expect(precedence.memory[0x051A] == 1 &&
           precedence.memory[0x0072] == 2);
    precedence.memory[0x006F] = 1;
    precedence.memory[0x007C] = 0;
    scene.import_legacy_state(precedence);
    expect(scene.advance_bank_four_maze_navigation(precedence, 0x20));
    expect(precedence.memory[0x051A] == 3 &&
           precedence.memory[0x007C] == 1); // Reverse ignores $006F.
}

void check_later_room_events(const char* path) {
    struct EventCase {
        std::uint8_t selector, x, y, facing, action;
    };
    constexpr EventCase cases[] = {
        {4, 4, 0, 0, 8}, {4, 5, 0, 3, 9},
        {6, 1, 0, 0, 10}, {6, 0, 7, 2, 11},
        {9, 0, 7, 2, 12}, {10, 7, 3, 2, 13}
    };
    for (const EventCase event : cases)
    for (const bool gate : {false, true}) {
        MemoryBus bus;
        load_maze_bank(bus, path);
        bus.memory[0x00FB] = 4;
        bus.memory[0x0501] = event.selector;
        bus.memory[0x009B] = 3;
        bus.memory[0x0518] = event.x;
        bus.memory[0x0519] = event.y;
        bus.memory[0x051A] = event.facing;
        if (gate)
            bus.memory[event.action == 10 ? 0x0508 : 0x050C] = 1;
        SceneController scene;
        scene.import_legacy_state(bus);
        expect(scene.advance_bank_four_maze_navigation(bus, 0x10));
        expect(bus.memory[0x007D] == event.action);
        if (!gate && event.action >= 8 && event.action <= 11) {
            expect(bus.memory[0x0301] == 1 &&
                   bus.memory[0x0310] == (event.action == 10 ? 0xEB : 0xE9) &&
                   bus.memory[0x007C] == 0 &&
                   scene.snapshot().encounter.active_object_count == 1);
        } else if (event.action == 8 || event.action == 11) {
            const std::uint8_t expected[] = {event.action == 8 ?
                std::uint8_t{6} : std::uint8_t{4},
                event.action == 8 ? std::uint8_t{1} :
                    static_cast<std::uint8_t>(event.x + 3),
                event.action == 8 ? std::uint8_t{7} : std::uint8_t{0},
                event.action == 8 ? std::uint8_t{0} : std::uint8_t{2}};
            for (std::uint16_t i = 0; i < 4; ++i)
                expect(bus.memory[0x0510 + i] == expected[i]);
            expect(bus.memory[0x0503] == 1 && bus.memory[0x007C] == 8);
        } else if (event.action == 9) {
            expect(bus.memory[0x007E] == 0xFF &&
                   bus.memory[0x007C] == 2);
        } else {
            const std::uint8_t index = event.action == 10 ? 0x0B :
                event.action == 12 ? 0x11 : 0x0E;
            expect(bus.memory[0x0028] == 1 &&
                   bus.memory[0x0029] == (event.action == 10 ? 0x33 :
                       event.action == 12 ? 0x45 : 0x43) &&
                   bus.memory[0x0029] == bus.memory[0x8BE0 + index - 2] &&
                   bus.memory[0x002A] == bus.memory[0x8BE0 + index - 1] &&
                   bus.memory[0x002B] == bus.memory[0x8BE0 + index] &&
                   bus.memory[0x0503] == (event.action == 13 ? 1 : 0) &&
                   bus.memory[0x007C] == (event.action == 13 ? 7 : 3) &&
                   scene.rooms().state().pending_room == bus.memory[0x0029]);
            if (event.action == 13)
                expect(bus.memory[0x0510] == 0x0B &&
                       bus.memory[0x0511] == 7 &&
                       bus.memory[0x0512] == 0 &&
                       bus.memory[0x0513] == 2);
        }
    }
}

void check_frame_dispatch(const char* path) {
    MemoryBus bus;
    load_maze_bank(bus, path);
    MazeRoomManager room;
    for (std::uint8_t frame = 0; frame < 33; ++frame) {
        bus.memory[0x0500] = frame;
        room.import_legacy_state(bus);
        const std::uint16_t entry = static_cast<std::uint16_t>(
            0x80C5 + 2 * frame);
        const std::uint16_t target = static_cast<std::uint16_t>(
            bus.memory[entry] | (bus.memory[entry + 1] << 8));
        bus.writes.clear();
        expect(room.select_frame_handler(bus));
        expect(room.state().frame_state == frame &&
               room.state().indirect_handler == target &&
               bus.memory[0x006D] == static_cast<std::uint8_t>(target) &&
               bus.memory[0x006E] == static_cast<std::uint8_t>(target >> 8) &&
               bus.writes.size() == 2);
        if (frame == 8)
            expect(target == 0x8188); // Six maze saves have $0500=$08.
        if (frame == 0x10)
            expect(target == 0x826D); // Door-facing save has $0500=$10.
    }
    bus.memory[0x0500] = 33;
    room.import_legacy_state(bus);
    bus.writes.clear();
    expect(!room.select_frame_handler(bus) && bus.writes.empty());

    bus.memory[0x0500] = 8;
    room.import_legacy_state(bus);
    expect(room.select_frame_handler(bus));
    MazeRoomManager restored;
    restored.restore(room.state());
    MemoryBus copy;
    restored.export_legacy_state(copy);
    expect(copy.memory[0x0500] == 8 && copy.memory[0x006D] == 0x88 &&
           copy.memory[0x006E] == 0x81);
}

void check_frame_state_10(const char* path) {
    for (const std::uint8_t pressed :
         {std::uint8_t{0}, std::uint8_t{0x10}, std::uint8_t{0x01},
          std::uint8_t{0x20}, std::uint8_t{0x21}}) {
        MemoryBus bus;
        load_maze_bank(bus, path);
        const std::uint8_t original[] = {
            0x20, 0xD9, 0xC2, 0xAD, 0x0D, 0x01, 0x4A, 0x90,
            0x04, 0xEE, 0x00, 0x05, 0x60, 0x29, 0x10, 0xF0,
            0x05, 0xA9, 0x1B, 0x8D, 0x00, 0x05, 0x60};
        for (std::uint16_t i = 0; i < sizeof(original); ++i)
            expect(bus.memory[0x826D + i] == original[i]);
        bus.memory[0x00FB] = 4;
        bus.memory[0x0500] = 0x10;
        FixedInput input;
        input.pressed = pressed;
        SceneController scene;
        scene.import_legacy_state(bus);
        bus.writes.clear();
        expect(scene.advance_bank_four_maze_frame_10(bus, &input));
        const std::uint8_t expected = (pressed & 1) != 0 ? 0x11 :
            (pressed & 0x20) != 0 ? 0x1B : 0x10;
        expect(input.samples == 1 && bus.memory[0x010D] == pressed &&
               bus.memory[0x0500] == expected &&
               scene.maze().state().frame_state == expected);
        expect((bus.writes.size() == 4) == (expected != 0x10));
        if (expected != 0x10)
            expect(bus.writes.back() == 0x0500);
        SceneController restored;
        restored.restore(scene.snapshot());
        MemoryBus copy;
        restored.export_legacy_state(copy);
        expect(copy.memory[0x0500] == expected);
    }

    MemoryBus bus;
    load_maze_bank(bus, path);
    bus.memory[0x00FB] = 4;
    bus.memory[0x0500] = 8;
    FixedInput input;
    SceneController scene;
    scene.import_legacy_state(bus);
    bus.writes.clear();
    expect(!scene.advance_bank_four_maze_frame_10(bus, &input));
    expect(input.samples == 0 && bus.writes.empty());
}

void check_frame_state_16(const char* path) {
    for (const std::uint8_t redraw :
         {std::uint8_t{0}, std::uint8_t{4}, std::uint8_t{5},
          std::uint8_t{6}, std::uint8_t{0xFF}})
    for (const std::uint8_t pressed :
         {std::uint8_t{0}, std::uint8_t{1}, std::uint8_t{0x20},
          std::uint8_t{0x21}}) {
        MemoryBus bus;
        load_maze_bank(bus, path);
        const std::uint8_t original[] = {
            0x20, 0xD9, 0xC2, 0xAD, 0x0D, 0x01, 0x4A, 0x90,
            0x0F, 0xA5, 0x7C, 0x38, 0xE9, 0x05, 0x29, 0x01,
            0xAA, 0xBD, 0x5F, 0x83, 0x8D, 0x00, 0x05, 0x60,
            0x29, 0x10, 0xF0, 0x05, 0xA9, 0x1B, 0x8D,
            0x00, 0x05, 0x60, 0x17, 0x19};
        for (std::uint16_t i = 0; i < sizeof(original); ++i)
            expect(bus.memory[0x833D + i] == original[i]);
        bus.memory[0x00FB] = 4;
        bus.memory[0x0500] = 0x16;
        bus.memory[0x007C] = redraw;
        FixedInput input;
        input.pressed = pressed;
        SceneController scene;
        scene.import_legacy_state(bus);
        bus.writes.clear();
        expect(scene.advance_bank_four_maze_frame(bus, &input));
        const std::uint8_t index = static_cast<std::uint8_t>(redraw - 5) & 1;
        const std::uint8_t expected = (pressed & 1) != 0 ?
            bus.memory[0x835F + index] : (pressed & 0x20) != 0 ? 0x1B : 0x16;
        expect(input.samples == 1 && bus.memory[0x010D] == pressed &&
               bus.memory[0x0500] == expected &&
               scene.maze().state().frame_state == expected);
        expect(bus.memory[0x006D] == 0x3D && bus.memory[0x006E] == 0x83 &&
               bus.writes.size() == (expected != 0x16 ? 6u : 5u) &&
               bus.writes[0] == 0x006D && bus.writes[1] == 0x006E);
        SceneController restored;
        restored.restore(scene.snapshot());
        MemoryBus copy;
        restored.export_legacy_state(copy);
        expect(copy.memory[0x0500] == expected);
    }

    MemoryBus bus;
    load_maze_bank(bus, path);
    bus.memory[0x00FB] = 4;
    bus.memory[0x0500] = 0x10;
    FixedInput input;
    SceneController scene;
    scene.import_legacy_state(bus);
    bus.writes.clear();
    expect(!scene.advance_bank_four_maze_frame_16(bus, &input));
    expect(input.samples == 0 && bus.writes.empty());

    bus.memory[0x0500] = 0x16;
    scene.import_legacy_state(bus);
    input.pressed = 1;
    expect(scene.advance_bank_four_maze_frame_16(bus, &input));
    expect(input.samples == 1 && bus.memory[0x0500] == 0x19);
}

void check_frame_state_0e(const char* path) {
    MemoryBus bus;
    load_maze_bank(bus, path);
    expect(bus.memory[0x8260] == 0xEE &&
           bus.memory[0x8261] == 0x00 &&
           bus.memory[0x8262] == 0x05 &&
           bus.memory[0x8263] == 0x60);
    bus.memory[0x00FB] = 4;
    bus.memory[0x0500] = 0x0E;
    FixedInput input;
    input.pressed = 1;
    SceneController scene;
    scene.import_legacy_state(bus);
    bus.writes.clear();
    expect(scene.advance_bank_four_maze_frame(bus, &input));
    expect(input.samples == 0 && bus.memory[0x0500] == 0x0F &&
           scene.maze().state().frame_state == 0x0F &&
           bus.memory[0x006D] == 0x60 && bus.memory[0x006E] == 0x82 &&
           bus.writes == std::vector<std::uint16_t>({0x006D, 0x006E, 0x0500}));
    SceneController restored;
    restored.restore(scene.snapshot());
    MemoryBus copy;
    restored.export_legacy_state(copy);
    expect(copy.memory[0x0500] == 0x0F);

    // $8264 increments $0500, sets $0502 through $95C2, then enters
    // $90B7's PPUMASK OR path without polling the controller.
    const std::uint8_t state_0f[] =
        {0xEE, 0x00, 0x05, 0x20, 0xC2, 0x95, 0x4C, 0xB7, 0x90};
    for (std::uint16_t i = 0; i < sizeof(state_0f); ++i)
        expect(bus.memory[0x8264 + i] == state_0f[i]);
    expect(bus.memory[0x95C2] == 0xA9 && bus.memory[0x95C3] == 0x05 &&
           bus.memory[0x95C4] == 0x8D && bus.memory[0x95C5] == 0x02 &&
           bus.memory[0x95C6] == 0x05 && bus.memory[0x95C7] == 0x60 &&
           bus.memory[0x90B7] == 0xA5 && bus.memory[0x90B8] == 0xFE &&
           bus.memory[0x90B9] == 0x09 && bus.memory[0x90BA] == 0x18);
    bus.memory[0x00FE] = 0xA1;
    bus.writes.clear();
    expect(scene.advance_bank_four_maze_frame(bus, &input));
    expect(input.samples == 0 && bus.memory[0x0500] == 0x10 &&
           scene.maze().state().frame_state == 0x10 &&
           scene.maze().state().stage == 5 &&
           bus.memory[0x0502] == 5 && bus.memory[0x00FE] == 0xB9 &&
           bus.memory[0x2001] == 0xB9 &&
           bus.memory[0x006D] == 0x64 && bus.memory[0x006E] == 0x82 &&
           bus.writes == std::vector<std::uint16_t>(
               {0x006D, 0x006E, 0x0500, 0x0502, 0x00FE, 0x2001}));
    SceneController stage_restored;
    stage_restored.restore(scene.snapshot());
    MemoryBus stage_copy;
    stage_restored.export_legacy_state(stage_copy);
    expect(stage_copy.memory[0x0500] == 0x10 &&
           stage_copy.memory[0x0502] == 5);

    bus.memory[0x0500] = 0x05; // The room-initialization frame is still separate.
    scene.import_legacy_state(bus);
    bus.writes.clear();
    expect(!scene.advance_bank_four_maze_frame(bus, &input));
    expect(input.samples == 0 && bus.writes.empty());

    // A changed ROM handler word must not run the shipped $8260 body.
    bus.memory[0x0500] = 0x0E;
    bus.memory[0x80C5 + 2 * 0x0E] = 0x61;
    scene.import_legacy_state(bus);
    bus.writes.clear();
    expect(!scene.advance_bank_four_maze_frame(bus, &input));
    expect(bus.memory[0x0500] == 0x0E && input.samples == 0 &&
           bus.writes.empty());
}

void check_render_disable_frames(const char* path) {
    struct Case { std::uint8_t frame; std::uint16_t handler; };
    constexpr Case cases[] = {
        {0x04, 0x8133}, {0x0C, 0x8233}, {0x11, 0x8284},
        {0x13, 0x830E}, {0x17, 0x8361}, {0x19, 0x838D},
        {0x1C, 0x83B6}};
    for (const Case item : cases) {
        MemoryBus bus;
        load_maze_bank(bus, path);
        const std::uint16_t entry = static_cast<std::uint16_t>(
            0x80C5 + 2 * item.frame);
        expect(bus.memory[entry] == static_cast<std::uint8_t>(item.handler) &&
               bus.memory[entry + 1] == item.handler >> 8);
        const std::uint8_t body[] = {0xEE, 0x00, 0x05, 0x4C, 0xBE, 0x90};
        for (std::uint16_t i = 0; i < sizeof(body); ++i)
            expect(bus.memory[item.handler + i] == body[i]);
        const std::uint8_t tail[] =
            {0xA5, 0xFE, 0x29, 0xE7, 0x4C, 0x03, 0xC2};
        for (std::uint16_t i = 0; i < sizeof(tail); ++i)
            expect(bus.memory[0x90BE + i] == tail[i]);
        bus.memory[0x00FB] = 4;
        bus.memory[0x0500] = item.frame;
        bus.memory[0x00FE] = 0xFF;
        FixedInput input;
        input.pressed = 1;
        SceneController scene;
        scene.import_legacy_state(bus);
        bus.writes.clear();
        expect(scene.advance_bank_four_maze_frame(bus, &input));
        expect(input.samples == 0 &&
               scene.maze().state().frame_state == item.frame + 1 &&
               bus.memory[0x0500] == item.frame + 1 &&
               bus.memory[0x006D] == static_cast<std::uint8_t>(item.handler) &&
               bus.memory[0x006E] == item.handler >> 8 &&
               bus.memory[0x00FE] == 0xE7 &&
               bus.memory[0x2001] == 0xE7 &&
               bus.writes == std::vector<std::uint16_t>(
                   {0x006D, 0x006E, 0x0500, 0x00FE, 0x2001}));
    }

    MemoryBus changed;
    load_maze_bank(changed, path);
    changed.memory[0x00FB] = 4;
    changed.memory[0x0500] = 0x11;
    changed.memory[0x00FE] = 0xFF;
    changed.memory[0x80C5 + 2 * 0x11] = 0x85;
    SceneController scene;
    scene.import_legacy_state(changed);
    changed.writes.clear();
    FixedInput input;
    expect(!scene.advance_bank_four_maze_frame(changed, &input));
    expect(input.samples == 0 && changed.writes.empty() &&
           changed.memory[0x0500] == 0x11 && changed.memory[0x00FE] == 0xFF);
}

void check_maze_view_oam_helpers(const char* path) {
    MemoryBus clear_bus;
    load_maze_bank(clear_bus, path);
    load_fixed_bank(clear_bus, path);
    expect(clear_bus.memory[0xC34D] == 0x20 &&
           clear_bus.memory[0x846E] == 0xAE &&
           clear_bus.memory[0x8475] == 0xA9 &&
           clear_bus.memory[0x8480] == 0x60);
    clear_bus.memory[0x00FB] = 4;
    for (std::uint16_t i = 0; i < 56; ++i)
        clear_bus.memory[0x0220 + 4 * i] = static_cast<std::uint8_t>(i);
    MazeRoomManager clear_room;
    clear_room.import_legacy_state(clear_bus);
    clear_bus.writes.clear();
    expect(clear_room.clear_view_sprites(clear_bus));
    expect(clear_bus.writes.size() == 56);
    for (std::uint16_t i = 0; i < 56; ++i)
        expect(clear_bus.writes[i] == 0x0220 + 4 * i &&
               clear_bus.memory[0x0220 + 4 * i] == 0xF0 &&
               clear_room.state().view_sprites[i].y == 0xF0);
    clear_bus.memory[0xC34D] = 0x24;
    clear_bus.writes.clear();
    expect(!clear_room.clear_view_sprites(clear_bus) &&
           clear_bus.writes.empty());

    for (std::uint8_t facing = 0; facing < 4; ++facing) {
        MemoryBus bus;
        load_maze_bank(bus, path);
        expect(bus.memory[0x8546] == 0xA9 &&
               bus.memory[0x8568] == 0xAE &&
               bus.memory[0x8583] == 0xA2 &&
               bus.memory[0x85A0] == 0x60);
        bus.memory[0x00FB] = 4;
        bus.memory[0x051A] = facing;
        MazeRoomManager room;
        room.import_legacy_state(bus);
        bus.writes.clear();
        expect(room.draw_facing_marker(bus));
        expect(bus.writes.size() == 16);
        for (std::uint16_t i = 0; i < 4; ++i) {
            const std::uint8_t x = bus.memory[0x85A4 + facing - i];
            const std::uint8_t y = x >= 0x5A && x < 0x9F ? 0xCA : 0xF0;
            const MazeSpriteRecord& sprite =
                room.state().facing_marker_sprites[i];
            expect(bus.memory[0x0210 + 4 * i] == y &&
                   bus.memory[0x0211 + 4 * i] == 2 * i &&
                   bus.memory[0x0212 + 4 * i] == 3 &&
                   bus.memory[0x0213 + 4 * i] == x &&
                   sprite.y == y && sprite.tile == 2 * i &&
                   sprite.attributes == 3 && sprite.x == x &&
                   bus.writes[i] == 0x0211 + 4 * i &&
                   bus.writes[4 + i] == 0x0212 + 4 * i &&
                   bus.writes[8 + i] == 0x0213 + 4 * i &&
                   bus.writes[12 + i] == 0x0210 + 4 * (3 - i));
        }
        MazeRoomManager restored;
        restored.restore(room.state());
        MemoryBus copy;
        restored.export_legacy_state(copy);
        for (std::uint16_t i = 0; i < 16; ++i)
            expect(copy.memory[0x0210 + i] == bus.memory[0x0210 + i]);
    }

    MemoryBus invalid;
    load_maze_bank(invalid, path);
    invalid.memory[0x051A] = 4;
    MazeRoomManager room;
    room.import_legacy_state(invalid);
    invalid.writes.clear();
    expect(!room.draw_facing_marker(invalid) && invalid.writes.empty());
}

void check_maze_map_view(const char* path) {
    // Exercise every shipped descriptor and all facings, including the
    // edge positions where the ROM's eight-bit offset arithmetic wraps.
    for (std::uint8_t selector = 0; selector < 18; ++selector)
    for (std::uint8_t facing = 0; facing < 4; ++facing)
    for (std::uint8_t position = 0; position < 2; ++position) {
        MemoryBus bus;
        load_maze_bank(bus, path);
        const std::uint16_t descriptor = static_cast<std::uint16_t>(
            0x91CB + 4 * selector);
        const std::uint16_t map = static_cast<std::uint16_t>(
            bus.memory[descriptor] | (bus.memory[descriptor + 1] << 8));
        const std::uint8_t width = bus.memory[descriptor + 2];
        const std::uint8_t height = bus.memory[descriptor + 3];
        const std::uint8_t x = position == 0 ? bus.memory[0x9195 + selector] : 0;
        const std::uint8_t y = position == 0 ? bus.memory[0x91A7 + selector] :
            static_cast<std::uint8_t>(height - 1);
        bus.memory[0x00FB] = 4;
        bus.memory[0x0514] = static_cast<std::uint8_t>(map);
        bus.memory[0x0515] = static_cast<std::uint8_t>(map >> 8);
        bus.memory[0x0516] = width;
        bus.memory[0x0517] = height;
        bus.memory[0x0518] = x;
        bus.memory[0x0519] = y;
        bus.memory[0x051A] = facing;
        SceneController scene;
        scene.sample_bank_four_maze_view(bus);
        const auto& view = scene.maze().state().map_view;

        const std::uint8_t forward = facing == 0 ?
            static_cast<std::uint8_t>(-width) : facing == 1 ? 1 :
            facing == 2 ? width : 0xFF;
        const std::uint8_t side = facing == 0 ? 0xFF : facing == 1 ?
            static_cast<std::uint8_t>(-width) : facing == 2 ? 1 : width;
        const std::uint8_t base = static_cast<std::uint8_t>(y * width + x);
        const std::array<std::uint8_t, 3> starts{
            base, static_cast<std::uint8_t>(base + side),
            static_cast<std::uint8_t>(base - side)};
        expect(view.forward_step == forward && view.side_step == side &&
               bus.memory[0] == forward && bus.memory[1] == side &&
               bus.memory[0x60] == static_cast<std::uint8_t>(map) &&
               bus.memory[0x61] == static_cast<std::uint8_t>(map >> 8));
        const std::uint8_t orientation = facing == 0 ? 3 : facing - 1;
        for (std::uint8_t i = 0; i < 3; ++i)
            expect(view.field_selectors[i] ==
                       bus.memory[0x98F0 + orientation + i] &&
                   bus.memory[0x8C + i] == view.field_selectors[i]);
        for (std::uint8_t lane = 0; lane < 3; ++lane)
        for (std::uint8_t depth = 0; depth < 4; ++depth) {
            const std::size_t index = 4 * lane + depth;
            const std::uint8_t offset = static_cast<std::uint8_t>(
                starts[lane] + depth * forward);
            const std::uint8_t cell = bus.memory[
                static_cast<std::uint16_t>(map + offset)];
            expect(view.cell_bytes[index] == cell &&
                   bus.memory[0x8F + index] == cell);
        }
        const auto extract = [](std::uint8_t cell, std::uint8_t selector_byte) {
            return static_cast<std::uint8_t>((cell >> (2 * selector_byte)) & 3);
        };
        for (std::uint8_t group = 0; group < 3; ++group)
        for (std::uint8_t depth = 0; depth < 4; ++depth) {
            const std::size_t index = 4 * group + depth;
            const auto selected = view.field_selectors[
                group == 0 ? 1 : group == 1 ? 0 : 2];
            const std::uint8_t expected = extract(view.cell_bytes[depth], selected);
            expect(view.near_fields[index] == expected &&
                   bus.memory[0x9B + index] == expected);
        }
        for (std::uint8_t i = 0; i < 8; ++i) {
            const std::uint8_t expected = extract(view.cell_bytes[i + 4],
                                                      view.field_selectors[1]);
            expect(view.far_fields[i] == expected &&
                   bus.memory[0xA7 + i] == expected);
        }
        expect(scene.maze().state().forward_path_selector ==
               view.near_fields[0]);
        SceneController restored;
        restored.restore(scene.snapshot());
        MemoryBus copy;
        restored.export_legacy_state(copy);
        for (std::uint16_t address = 0x8C; address <= 0xAE; ++address)
            if (copy.memory[address] != bus.memory[address])
                throw std::runtime_error("maze map snapshot mismatch at RAM offset " +
                                         std::to_string(address) +
                                         " selector " + std::to_string(selector) +
                                         " facing " + std::to_string(facing) +
                                         " copy " + std::to_string(copy.memory[address]) +
                                         " bus " + std::to_string(bus.memory[address]) +
                                         " bank " + std::to_string(restored.snapshot().opening.prg_bank_shadow));
        expect(copy.memory[0] == forward && copy.memory[1] == side &&
               copy.memory[0x60] == static_cast<std::uint8_t>(map) &&
               copy.memory[0x61] == static_cast<std::uint8_t>(map >> 8));
    }

    // These exact $8C-$AE bytes occur in the annotated FCEUX room-$86
    // captures. They independently check the ROM-derived lane/field order.
    struct CapturedView {
        std::uint8_t x, y, facing;
        std::array<std::uint8_t, 35> scratch;
    };
    const std::array<CapturedView, 3> captures{{
        {7, 7, 0, {0x03,0x00,0x01, 0x67,0x74,0x44,0x04,
                    0x14,0x04,0x05,0x11, 0x41,0x67,0x74,0x44,
                    0x03,0x00,0x00,0x00, 0x01,0x01,0x01,0x00,
                    0x01,0x01,0x01,0x01, 0x00,0x00,0x01,0x01,
                    0x01,0x03,0x00,0x00}},
        {6, 2, 2, {0x01,0x02,0x03, 0x43,0x54,0x11,0x05,
                    0x04,0x44,0x04,0x44, 0x44,0x44,0x10,0x51,
                    0x00,0x01,0x01,0x00, 0x00,0x01,0x00,0x01,
                    0x01,0x01,0x00,0x00, 0x00,0x00,0x00,0x00,
                    0x00,0x00,0x01,0x01}},
        {6, 4, 3, {0x02,0x03,0x00, 0x11,0x10,0x01,0x01,
                    0x05,0x51,0x44,0x44, 0x54,0x44,0x14,0x51,
                    0x00,0x00,0x00,0x00, 0x01,0x01,0x00,0x00,
                    0x01,0x00,0x01,0x01, 0x00,0x01,0x01,0x01,
                    0x01,0x01,0x00,0x01}}
    }};
    for (const CapturedView& capture : captures) {
        MemoryBus bus;
        load_maze_bank(bus, path);
        bus.memory[0x00FB] = 4;
        bus.memory[0x0514] = 0x03;
        bus.memory[0x0515] = 0x95;
        bus.memory[0x0516] = 8;
        bus.memory[0x0517] = 8;
        bus.memory[0x0518] = capture.x;
        bus.memory[0x0519] = capture.y;
        bus.memory[0x051A] = capture.facing;
        SceneController scene;
        scene.sample_bank_four_maze_view(bus);
        for (std::size_t i = 0; i < capture.scratch.size(); ++i)
            if (bus.memory[0x008C + i] != capture.scratch[i])
                throw std::runtime_error("FCEUX maze scratch mismatch at " +
                                         std::to_string(0x008C + i) +
                                         " position " + std::to_string(capture.x) +
                                         "," + std::to_string(capture.y) +
                                         " facing " + std::to_string(capture.facing) +
                                         " actual " + std::to_string(bus.memory[0x008C + i]) +
                                         " expected " + std::to_string(capture.scratch[i]));
    }
}

void check_maze_view_object_spawn(const char* path) {
    struct Case {
        std::uint8_t x, y, facing, expected_type;
    };
    // Room $86's ROM list agrees with the three labeled FCEUX objects:
    // north/west trap walls ($43) and the south-facing enemy ($D1).
    const std::array<Case, 7> cases{{
        {7, 6, 0, 0x43}, {6, 2, 2, 0xD1}, {6, 4, 3, 0x43},
        {3, 5, 0, 0x45}, {3, 5, 2, 0x45}, // $FF facing wildcard
        {7, 6, 2, 0}, {7, 7, 0, 0}
    }};
    for (const Case& fixture : cases) {
        MemoryBus bus;
        load_maze_bank(bus, path);
        bus.memory[0x00FB] = 4;
        bus.memory[0x0501] = 0x0E;
        bus.memory[0x0518] = fixture.x;
        bus.memory[0x0519] = fixture.y;
        bus.memory[0x051A] = fixture.facing;
        SceneController scene;
        bus.writes.clear();
        expect(scene.spawn_bank_four_maze_view_object(bus));
        const auto& state = scene.maze().state();
        expect(state.event_cell_list == 0x8A61 &&
               state.event_facing_list == 0x8A7D &&
               state.event_payload_list == 0x8A98 &&
               state.event_cell_key ==
                   static_cast<std::uint8_t>((fixture.x << 4) | fixture.y));
        expect(bus.memory[0x60] == 0x61 && bus.memory[0x61] == 0x8A &&
               bus.memory[0x62] == 0x7D && bus.memory[0x63] == 0x8A &&
               bus.memory[0x64] == 0x98 && bus.memory[0x65] == 0x8A &&
               bus.memory[0x6A] == state.event_cell_key);
        if (fixture.expected_type != 0) {
            expect(state.active_object_count == 1 &&
                   state.object_cursor == 0x0310 &&
                   state.objects[0].type == fixture.expected_type &&
                   bus.memory[0x0301] == 1 &&
                   bus.memory[0x0310] == fixture.expected_type &&
                   bus.memory[0] == 0x10 && bus.memory[1] == 0x03);
        } else {
            expect(state.active_object_count == 0 &&
                   bus.memory[0x0301] == 0 && bus.memory[0x0310] == 0);
        }
        SceneController restored;
        restored.restore(scene.snapshot());
        MemoryBus copy;
        restored.export_legacy_state(copy);
        expect(copy.memory[0x0301] == bus.memory[0x0301] &&
               copy.memory[0x0310] == bus.memory[0x0310] &&
               copy.memory[0x60] == bus.memory[0x60] &&
               copy.memory[0x6A] == bus.memory[0x6A] &&
               copy.memory[0] == bus.memory[0] &&
               copy.memory[1] == bus.memory[1]);
    }

    MemoryBus busy;
    load_maze_bank(busy, path);
    busy.memory[0x0501] = 0x0E;
    busy.memory[0x0301] = 1;
    MazeRoomManager manager;
    manager.import_legacy_state(busy);
    busy.writes.clear();
    expect(manager.spawn_object_for_view(busy) && busy.writes.empty());

    MemoryBus invalid;
    load_maze_bank(invalid, path);
    invalid.memory[0x0501] = 18;
    // The raw selector is valid byte-indexed input. Reject an actually
    // consumed I/O source rather than imposing the shipped-room census.
    invalid.memory[0x86DF + 2*18] = 0;
    invalid.memory[0x86E0 + 2*18] = 0x20;
    manager.import_legacy_state(invalid);
    invalid.writes.clear();
    expect(!manager.spawn_object_for_view(invalid) && invalid.writes.empty());

    MemoryBus unterminated;
    load_maze_bank(unterminated, path);
    unterminated.memory[0x0501] = 0x0E;
    unterminated.memory[0x0518] = 7;
    unterminated.memory[0x0519] = 6;
    unterminated.memory[0x86DF + 2 * 0x0E] = 0x00;
    unterminated.memory[0x86E0 + 2 * 0x0E] = 0x40;
    manager.import_legacy_state(unterminated);
    unterminated.writes.clear();
    expect(!manager.spawn_object_for_view(unterminated) &&
           unterminated.writes.empty());
}

void check_maze_grenade_display_slot(const char* path) {
    for (std::uint8_t count = 0; count < 8; ++count) {
        MemoryBus bus;
        load_maze_bank(bus, path);
        bus.memory[0x00FB] = 4;
        bus.memory[0x051F] = count;
        bus.memory[0x0502] = 0xBB;
        for (std::uint16_t i = 0; i < 11; ++i)
            bus.memory[0x054A + i] = 0xAA;
        SceneController scene;
        bus.writes.clear();
        scene.prepare_bank_four_maze_grenade_slot(bus);
        const auto& state = scene.maze().state();
        expect(state.remaining_grenade_charges == count &&
               bus.memory[0x051F] == count);
        const std::uint8_t slots = count & 3;
        if (slots == 0) {
            expect(bus.writes.empty() && state.stage == 0xBB &&
                   bus.memory[0x0502] == 0xBB);
            for (std::uint16_t i = 0; i < 11; ++i)
                expect(bus.memory[0x054A + i] == 0xAA);
        } else {
            const std::uint8_t low = bus.memory[0x9FE9 + slots - 1];
            expect(low == static_cast<std::uint8_t>(0x40 + 2 * slots));
            expect(state.stage == 1 && bus.memory[0x0502] == 1 &&
                   bus.writes.size() == 14);
            for (std::uint16_t i = 0; i < 11; ++i) {
                const std::uint8_t expected = i == 1 ? low : i == 6 ?
                    static_cast<std::uint8_t>(low + 0x20) :
                    bus.memory[0x9FEC + i];
                expect(state.ppu_work_stream[i] == expected &&
                       bus.memory[0x054A + i] == expected &&
                       bus.writes[i] == 0x0554 - i);
            }
            expect(bus.writes[11] == 0x054B &&
                   bus.writes[12] == 0x0550 &&
                   bus.writes[13] == 0x0502);
        }
        SceneController restored;
        restored.restore(scene.snapshot());
        MemoryBus copy;
        restored.export_legacy_state(copy);
        expect(copy.memory[0x051F] == count &&
               copy.memory[0x0502] == bus.memory[0x0502]);
        for (std::uint16_t i = 0; i < 11; ++i)
            expect(copy.memory[0x054A + i] == bus.memory[0x054A + i]);
    }
}

void check_maze_grenade_icon_upload(const char* path) {
    for (std::uint8_t count = 0; count < 8; ++count) {
        MemoryBus bus;
        load_maze_bank(bus, path);
        bus.memory[0x00FB] = 4;
        bus.memory[0x00FF] = 0xB6; // $C100 clears the PPU increment bit.
        bus.memory[0x051F] = count;
        bus.memory[0x0502] = 0xA5;
        for (std::uint16_t i = 0; i < 11; ++i)
            bus.memory[0x054A + i] = 0xCC;
        SceneController scene;
        bus.writes.clear();
        bus.write_values.clear();
        scene.draw_bank_four_maze_grenade_icons(bus);
        const std::uint8_t slots = count & 3;
        const auto& state = scene.maze().state();
        expect(state.remaining_grenade_charges == slots &&
               bus.memory[0x051F] == slots &&
               state.stage == 0xA5 && bus.memory[0x0502] == 0xA5);

        std::vector<std::uint8_t> ppu_addresses;
        std::vector<std::uint8_t> ppu_tiles;
        std::vector<std::uint8_t> ppu_controls;
        for (std::size_t i = 0; i < bus.writes.size(); ++i) {
            if (bus.writes[i] == 0x2006)
                ppu_addresses.push_back(bus.write_values[i]);
            if (bus.writes[i] == 0x2007)
                ppu_tiles.push_back(bus.write_values[i]);
            if (bus.writes[i] == 0x2000)
                ppu_controls.push_back(bus.write_values[i]);
        }
        expect(bus.writes.front() == 0x051F &&
               bus.write_values.front() == slots &&
               ppu_addresses.size() == 4 * slots &&
               ppu_tiles.size() == 4 * slots &&
               ppu_controls.size() == 2 * slots);
        for (std::uint8_t draw = 0; draw < slots; ++draw) {
            const std::uint8_t low = static_cast<std::uint8_t>(
                0x40 + 2 * (slots - draw));
            const std::size_t base = 4 * draw;
            expect(ppu_addresses[base] == 0x23 &&
                   ppu_addresses[base + 1] == low &&
                   ppu_addresses[base + 2] == 0x23 &&
                   ppu_addresses[base + 3] == low + 0x20 &&
                   ppu_tiles[base] == 0x80 &&
                   ppu_tiles[base + 1] == 0x82 &&
                   ppu_tiles[base + 2] == 0x81 &&
                   ppu_tiles[base + 3] == 0x83 &&
                   ppu_controls[2 * draw] == 0xB2 &&
                   ppu_controls[2 * draw + 1] == 0xB2);
        }
        if (slots == 0) {
            expect(bus.writes.size() == 1 && bus.memory[0x00FF] == 0xB6);
            for (std::uint16_t i = 0; i < 11; ++i)
                expect(bus.memory[0x054A + i] == 0xCC);
        } else {
            expect(bus.memory[0x00FF] == 0xB2 &&
                   state.object_cursor == 0x0554 &&
                   state.ppu_inline_return_address == 0x9076 &&
                   bus.memory[0] == 0x54 && bus.memory[1] == 0x05 &&
                   bus.memory[5] == 0x76 && bus.memory[6] == 0x90 &&
                   state.ppu_work_stream[1] == 0x42 &&
                   state.ppu_work_stream[6] == 0x62);
        }
        SceneController restored;
        restored.restore(scene.snapshot());
        MemoryBus copy;
        restored.export_legacy_state(copy);
        expect(copy.memory[0x051F] == slots &&
               copy.memory[0x0502] == 0xA5);
        for (std::uint16_t i = 0; i < 11; ++i)
            expect(copy.memory[0x054A + i] == bus.memory[0x054A + i]);
    }
}

void check_maze_grenade_new_a_action(const char* path) {
    MemoryBus wall;
    load_maze_bank(wall, path);
    wall.memory[0x00FB] = 4;
    wall.memory[0x0301] = 1;
    wall.memory[0x0310] = 0x43;
    wall.memory[0x0319] = 0x20;
    wall.memory[0x051F] = 3;
    SceneController wall_scene;
    expect(wall_scene.try_advance_bank_four_maze_grenade_input(wall, 1));
    expect(wall.memory[0x0319] == 0xA0 &&
           wall.memory[0x051F] == 2 && wall.memory[0x0502] == 1 &&
           wall.memory[0x054A] == 0x23 && wall.memory[0x054B] == 0x46 &&
           wall.memory[0x054F] == 0x23 && wall.memory[0x0550] == 0x66);
    for (const std::uint16_t address :
         std::array<std::uint16_t, 4>{0x054D, 0x054E, 0x0552, 0x0553})
        expect(wall.memory[address] == 0);
    expect(wall.writes.front() == 0x0319 &&
           wall.writes[1] == 0x051F &&
           wall_scene.maze().state().objects[0].action_flags == 0xA0 &&
           wall_scene.maze().state().remaining_grenade_charges == 2);
    SceneController restored;
    restored.restore(wall_scene.snapshot());
    MemoryBus exported;
    restored.export_legacy_state(exported);
    expect(exported.memory[0x0319] == 0xA0 &&
           exported.memory[0x051F] == 2 &&
           exported.memory[0x054D] == 0);

    MemoryBus two;
    load_maze_bank(two, path);
    two.memory[0x00FB] = 4;
    two.memory[0x0301] = 2;
    two.memory[0x0319] = 0x20;
    two.memory[0x0329] = 0x20;
    two.memory[0x051F] = 1;
    SceneController two_scene;
    expect(two_scene.try_advance_bank_four_maze_grenade_input(two, 1));
    expect(two.memory[0x0319] == 0x20 && two.memory[0x0329] == 0xA0 &&
           two.memory[0x051F] == 0 && two.memory[0x054B] == 0x42);

    for (const std::uint8_t action :
         std::array<std::uint8_t, 2>{0, 0x60}) {
        MemoryBus unchanged;
        load_maze_bank(unchanged, path);
        unchanged.memory[0x0301] = 1;
        unchanged.memory[0x0319] = action;
        unchanged.memory[0x051F] = 3;
        SceneController scene;
        const bool handled = scene.try_advance_bank_four_maze_grenade_input(
            unchanged, 1);
        expect(handled == (action == 0) && unchanged.writes.empty());
    }
    MemoryBus no_charges;
    load_maze_bank(no_charges, path);
    no_charges.memory[0x0301] = 1;
    no_charges.memory[0x0319] = 0x20;
    SceneController no_charges_scene;
    expect(no_charges_scene.try_advance_bank_four_maze_grenade_input(
        no_charges, 1));
    expect(no_charges.writes.empty());
}

void check_maze_idle_input(const char* path) {
    const auto setup = [path](MemoryBus& bus) {
        load_maze_bank(bus, path);
        bus.memory[0x00FB] = 4;
        bus.memory[0x0038] = 0xC2;
        bus.memory[0x0301] = 1;
        bus.memory[0x0310] = 0xD1;
        bus.memory[0x0319] = 0x40;
    };

    MemoryBus attack;
    setup(attack);
    attack.memory[0x003A] = 0x90;
    attack.memory[0x003B] = 1;
    SceneController attack_scene;
    expect(attack_scene.try_advance_bank_four_maze_idle_input(attack, 1));
    const std::array<std::uint8_t, 8> enemy_save_oam{
        0x70, 0xF8, 0x03, 0x78, 0x70, 0xF8, 0x43, 0x80};
    expect(attack.memory[0x006F] == 1 && attack.writes.size() == 9 &&
           attack.writes[0] == 0x006F);
    for (std::size_t i = 0; i < enemy_save_oam.size(); ++i) {
        expect(attack.memory[0x0204 + i] == enemy_save_oam[i] &&
               attack_scene.maze().state().attack_setup_oam[i] == enemy_save_oam[i] &&
               attack.writes[8 - i] == 0x0204 + i);
    }
    SceneController restored;
    restored.restore(attack_scene.snapshot());
    MemoryBus exported;
    restored.export_legacy_state(exported);
    expect(exported.memory[0x006F] == 1 &&
           exported.memory[0x0204] == 0x70 &&
           exported.memory[0x020B] == 0x80);

    MemoryBus priority;
    setup(priority);
    priority.memory[0x0319] = 0x60;
    priority.memory[0x003A] = 1;
    priority.memory[0x051F] = 3;
    SceneController priority_scene;
    expect(priority_scene.try_advance_bank_four_maze_idle_input(priority, 1));
    expect(priority.memory[0x006F] == 1 && priority.memory[0x051F] == 3 &&
           priority.memory[0x0319] == 0x60);

    MemoryBus empty;
    setup(empty);
    SceneController empty_scene;
    expect(empty_scene.try_advance_bank_four_maze_idle_input(empty, 1));
    expect(empty.writes.empty());

    MemoryBus bought;
    setup(bought);
    bought.memory[0x003A] = 9;
    SceneController bought_scene;
    expect(bought_scene.try_advance_bank_four_maze_idle_input(bought, 4));
    expect(bought.memory[0x0038] == 0xC1 && bought.memory[0x003A] == 10 &&
           (bought.writes == std::vector<std::uint16_t>{0x0038, 0x003A}) &&
           bought_scene.vitals().state().health == 0x00C1 &&
           bought_scene.sprites().state().ammo_low == 10);

    MemoryBus capped;
    setup(capped);
    capped.memory[0x003A] = 0x91;
    capped.memory[0x003B] = 1;
    SceneController capped_scene;
    expect(capped_scene.try_advance_bank_four_maze_idle_input(capped, 0));
    expect(capped.memory[0x003A] == 0x90 && capped.memory[0x003B] == 1 &&
           (capped.writes == std::vector<std::uint16_t>{0x003A, 0x003B}));
    capped.writes.clear();
    expect(capped_scene.try_advance_bank_four_maze_idle_input(capped, 0));
    expect(capped.writes.empty());

    MemoryBus busy;
    setup(busy);
    busy.memory[0x006F] = 1;
    SceneController busy_scene;
    expect(!busy_scene.try_advance_bank_four_maze_idle_input(busy, 1));
    expect(busy.writes.empty());

    MemoryBus grenade;
    setup(grenade);
    grenade.memory[0x0319] = 0x20;
    grenade.memory[0x051F] = 3;
    SceneController grenade_scene;
    expect(grenade_scene.try_advance_bank_four_maze_idle_input(grenade, 1));
    expect(grenade.memory[0x0319] == 0xA0 &&
           grenade.memory[0x051F] == 2);

    // DEC low health never borrows, and the ammo exchange stops at ten.
    MemoryBus low_wrap;
    setup(low_wrap);
    low_wrap.memory[0x0038] = 0;
    low_wrap.memory[0x0039] = 1;
    SceneController low_wrap_scene;
    expect(low_wrap_scene.try_advance_bank_four_maze_idle_input(low_wrap, 4));
    expect(low_wrap.memory[0x0038] == 0xFF && low_wrap.memory[0x0039] == 1 &&
           low_wrap.memory[0x003A] == 1);
    SceneController low_restored;
    low_restored.restore(low_wrap_scene.snapshot());
    MemoryBus low_exported;
    low_restored.export_legacy_state(low_exported);
    expect(low_exported.memory[0x0038] == 0xFF &&
           low_exported.memory[0x0039] == 1 && low_exported.memory[0x003A] == 1);

    for (const std::uint16_t ammo :
         std::array<std::uint16_t, 5>{10, 0x100, 0x18F, 0x190, 0x200}) {
        MemoryBus limit;
        setup(limit);
        limit.memory[0x003A] = static_cast<std::uint8_t>(ammo);
        limit.memory[0x003B] = static_cast<std::uint8_t>(ammo >> 8);
        SceneController limit_scene;
        expect(limit_scene.try_advance_bank_four_maze_idle_input(limit, 4));
        expect(limit.memory[0x0038] == 0xC2);
        const bool clamps = ammo > 0x190;
        expect(limit.writes.size() == (clamps ? 2 : 0));
        expect(limit.memory[0x003A] == (clamps ? 0x90 : (ammo & 0xFF)));
    }

    // Idle A reads $0319 even at count zero; stale later records do not
    // start an attack. Grenade selection subsequently uses the header.
    MemoryBus stale;
    setup(stale);
    stale.memory[0x0301] = 0;
    stale.memory[0x0319] = 0;
    stale.memory[0x03F9] = 0x40;
    stale.memory[0x003A] = 1;
    SceneController stale_scene;
    expect(stale_scene.try_advance_bank_four_maze_idle_input(stale, 1));
    expect(stale.memory[0x006F] == 0 && stale.writes.empty());
    MemoryBus alias;
    setup(alias);
    alias.memory[0x0301] = 0;
    alias.memory[0x0309] = 0x20;
    alias.memory[0x0319] = 0x20;
    alias.memory[0x051F] = 1;
    SceneController alias_scene;
    expect(alias_scene.try_advance_bank_four_maze_idle_input(alias, 1));
    expect(alias.memory[0x0309] == 0xA0 && alias.memory[0x051F] == 0 &&
           alias.writes.front() == 0x0309);
}

void check_maze_active_attack_input(const char* path) {
    const auto setup = [path](MemoryBus& bus) {
        load_maze_bank(bus, path);
        bus.memory[0x00FB] = 4;
        bus.memory[0x006F] = 1;
        bus.memory[0x003A] = 1;
        const std::array<std::uint8_t, 8> oam{
            0x70, 0xF8, 3, 0x78, 0x70, 0xF8, 0x43, 0x80};
        for (std::size_t i = 0; i < oam.size(); ++i)
            bus.memory[0x0204 + i] = oam[i];
        bus.memory[0x0301] = 1;
        bus.memory[0x0319] = 0x40;
    };
    struct TargetCase {
        std::uint8_t type, y, x, byte05;
        bool hit;
    };
    // All six distinct ROM handler forms, with both sides of each gate.
    const std::array<TargetCase, 13> targets{{
        {0, 0x80, 0x78, 0, false},
        {1, 0, 0x78, 0, true}, {1, 0, 0x40, 0, false},
        {2, 0, 0x40, 1, true},
        {3, 0, 0x40, 1, true},
        {6, 0x44, 0x78, 0, true}, {6, 0x43, 0x78, 0, false},
        {6, 0x80, 0x40, 0, false},
        {10, 0, 0x78, 0, true}, {10, 0, 0x78, 1, false},
        {10, 0, 0x40, 0, false},
        {17, 0, 0x78, 0, true}, {17, 0, 0x40, 0, false}
    }};
    for (const auto& target : targets) {
        MemoryBus bus;
        setup(bus);
        bus.memory[0x0310] = static_cast<std::uint8_t>(target.type | 0xC0);
        bus.memory[0x0311] = target.y;
        bus.memory[0x0312] = target.x;
        bus.memory[0x0315] = target.byte05;
        SceneController scene;
        expect(scene.try_advance_bank_four_maze_input(bus, 1, 0x5A));
        expect(bus.memory[0x0319] == (target.hit ? 0xC0 : 0x40) &&
               bus.memory[0x006F] == 0 && bus.memory[0x0204] == 0xF0 &&
               bus.memory[0x0208] == 0xF0 && bus.memory[0x003A] == 0 &&
               bus.memory[0x0118] == 0x5A && bus.memory[0x06E0] == 1 &&
               bus.memory[0x06E1] == 0x0E && bus.memory[0x006B] == 0x10);
        const std::vector<std::uint16_t> prefix{
            0x0118, 0x06E0, 0x06E1, 0x006F, 0x0204, 0x0208,
            0x006B, 0x006D, 0x006E};
        for (std::size_t i = 0; i < prefix.size(); ++i)
            expect(bus.writes[i] == prefix[i]);
        expect(bus.writes.back() == 0x003A);
        SceneController restored;
        restored.restore(scene.snapshot());
        MemoryBus copy;
        restored.export_legacy_state(copy);
        expect(copy.memory[0x0319] == bus.memory[0x0319] &&
               copy.memory[0x006D] == bus.memory[0x006D] &&
               copy.memory[0x0204] == 0xF0 && copy.memory[0x003A] == 0);
    }

    MemoryBus reverse;
    setup(reverse);
    reverse.memory[0x0301] = 2;
    reverse.memory[0x0310] = reverse.memory[0x0320] = 2;
    reverse.memory[0x0329] = 0x40;
    reverse.memory[0x003A] = 0;
    reverse.memory[0x003B] = 1;
    SceneController reverse_scene;
    expect(reverse_scene.try_advance_bank_four_maze_input(reverse, 3, 1));
    expect(reverse.memory[0x0319] == 0x40 && reverse.memory[0x0329] == 0xC0 &&
           reverse.memory[0x003A] == 0xFF && reverse.memory[0x003B] == 0 &&
           reverse.memory[0x006B] == 0x20);
    expect(reverse.writes[reverse.writes.size() - 2] == 0x003B &&
           reverse.writes.back() == 0x003A);

    MemoryBus miss_then_hit;
    setup(miss_then_hit);
    miss_then_hit.memory[0x0301] = 2;
    miss_then_hit.memory[0x0310] = 2;
    miss_then_hit.memory[0x0320] = 1;
    miss_then_hit.memory[0x0322] = 0x40; // Last record misses this lane.
    miss_then_hit.memory[0x0329] = 0x40;
    SceneController miss_scene;
    expect(miss_scene.try_advance_bank_four_maze_input(miss_then_hit, 1, 1));
    expect(miss_then_hit.memory[0x0329] == 0x40 &&
           miss_then_hit.memory[0x0319] == 0xC0 &&
           miss_then_hit.memory[0x006B] == 0x10);

    MemoryBus no_objects;
    setup(no_objects);
    no_objects.memory[0x0301] = 0;
    no_objects.memory[0x003A] = 0;
    SceneController no_objects_scene;
    expect(no_objects_scene.try_advance_bank_four_maze_input(no_objects, 1, 1));
    expect(no_objects.memory[0x003A] == 0xFF &&
           no_objects.memory[0x003B] == 0xFF &&
           no_objects.memory[0x006B] == 0 && no_objects.writes.size() == 8);

    struct AimCase { std::uint8_t pressed, x, expected; bool moved; };
    for (const auto aim : std::array<AimCase, 7>{{
        {0x80, 0x78, 0xB0, true}, {0xC0, 0x78, 0xB0, true},
        {0x80, 0x90, 0x90, false}, {0x40, 0x78, 0x40, true},
        {0x40, 0x50, 0x18, true}, {0x40, 0x4F, 0x4F, false},
        {0, 0x78, 0x78, false}
    }}) {
        MemoryBus bus;
        setup(bus);
        bus.memory[0x0207] = aim.x;
        SceneController scene;
        expect(scene.try_advance_bank_four_maze_input(bus, aim.pressed, 1));
        expect(bus.memory[0x0207] == aim.expected &&
               bus.memory[0x006F] == 1 && bus.memory[0x003A] == 1 &&
               bus.writes.size() == (aim.moved ? 2 : 0));
        if (aim.moved)
            expect(bus.memory[0x020B] == static_cast<std::uint8_t>(aim.expected + 8));
    }
    MemoryBus cancel;
    setup(cancel);
    SceneController cancel_scene;
    expect(cancel_scene.try_advance_bank_four_maze_input(cancel, 0x82, 1));
    expect((cancel.writes == std::vector<std::uint16_t>{0x006F, 0x0204, 0x0208}));
    expect(cancel.memory[0x003A] == 1 && cancel.memory[0x0207] == 0x78);

    MemoryBus changed;
    setup(changed);
    changed.memory[0x0310] = 1;
    changed.memory[0x8E38] = 0;
    SceneController changed_scene;
    expect(!changed_scene.try_advance_bank_four_maze_input(changed, 1, 1));
    expect(changed.writes.empty());
    changed.memory[0x0301] = 16;
    expect(!changed_scene.try_advance_bank_four_maze_input(changed, 1, 1));
    expect(changed.writes.empty());
}

void check_maze_object_updates(const char* path) {
    const auto setup = [path](MemoryBus& bus) {
        load_maze_bank(bus, path);
        load_fixed_bank(bus, path);
        bus.memory[0x00FB] = 4;
        bus.memory[0x0014] = 0x20;
        bus.memory[0x0301] = 1;
        bus.memory[0x0310] = 0x43;
    };

    MemoryBus wall;
    setup(wall);
    wall.memory[0x00FF] = 0xB4;
    SceneController scene;
    expect(scene.advance_bank_four_maze_objects(wall));
    expect(wall.memory[0x0311] == 0xB8 && wall.memory[0x0312] == 0xC0 &&
           wall.memory[0x0318] == 1 && wall.memory[0x031B] == 15 &&
           wall.memory[0x0314] == 2 && wall.memory[0x0319] == 0 &&
           wall.memory[0x031A] == 0xE0 && wall.memory[0x00FF] == 0xB2);
    expect(wall.writes[0] == 0x0302 && wall.writes[1] == 0 &&
           wall.writes[2] == 1 && wall.writes[3] == 2 && wall.writes[4] == 3);
    for (unsigned i = 0; i < 15; ++i)
        expect(scene.advance_bank_four_maze_objects(wall));
    expect(wall.memory[0x0318] == 2 && wall.memory[0x031B] == 0 &&
           wall.memory[0x06E1] == 0x18 && wall.memory[0x0118] == 2);
    for (unsigned step = 1; step <= 16; ++step) {
        wall.writes.clear();
        expect(scene.advance_bank_four_maze_objects(wall));
        const unsigned address = 0x28A4 + step * 32;
        expect(wall.memory[0x054A] == address >> 8 &&
               wall.memory[0x054B] == (address & 255) &&
               wall.memory[0x054C] == 0x58 && wall.memory[0x054D] == 3 &&
               wall.memory[0x054E] == 0xFF && wall.memory[0x0502] == 1);
        unsigned high_stores = 0;
        for (const auto address_written : wall.writes)
            high_stores += address_written == 0x054A;
        expect(high_stores == 4); // STX, ROL, ROL, final high-byte STA.
    }
    expect(scene.advance_bank_four_maze_objects(wall));
    // Complete record from both supplied intact trap-wall snapshots.
    const std::array<std::uint8_t, 16> intact{
        0x43, 0xB8, 0xC0, 0, 2, 0, 0, 0, 3, 0x20, 0x80, 0, 0, 0, 0, 0};
    for (std::size_t i = 0; i < intact.size(); ++i)
        expect(wall.memory[0x0310 + i] == intact[i]);

    wall.memory[0x051F] = 3;
    expect(scene.try_advance_bank_four_maze_input(wall, 1, 1));
    expect(wall.memory[0x0319] == 0xA0 && wall.memory[0x051F] == 2);
    unsigned ticks = 0;
    while (wall.memory[0x0318] != 7 && ticks < 200) {
        expect(scene.advance_bank_four_maze_objects(wall));
        ++ticks;
    }
    expect(ticks == 164);
    // Bytes 0-14 of the annotated blasted-wall save. Byte 15 belongs to
    // subsequent rendering work and is outside this object-update fixture.
    const std::array<std::uint8_t, 15> blasted{
        0xC3, 0x2F, 0x40, 0x20, 0x14, 0x0B, 0, 0, 7, 0, 0, 0xFF, 0x12, 0, 0};
    for (std::size_t i = 0; i < blasted.size(); ++i)
        expect(wall.memory[0x0310 + i] == blasted[i]);
    expect(wall.memory[0x054A] == 0x2A && wall.memory[0x054B] == 0xAE &&
           wall.memory[0x054C] == 4 && wall.memory[0x0502] == 2);
    const auto& object = scene.maze().state().objects[0];
    expect(object.type == 0xC3 && object.stage == 7 && object.timer == 0xFF &&
           object.work_0c == 0x12 && object.oam_offset == 0x20);
    SceneController restored;
    restored.restore(scene.snapshot());
    MemoryBus exported;
    restored.export_legacy_state(exported);
    for (std::size_t i = 0; i < blasted.size(); ++i)
        expect(exported.memory[0x0310 + i] == blasted[i]);
    expect(exported.memory[2] == wall.memory[2] &&
           exported.memory[3] == wall.memory[3] &&
           exported.memory[0x054B] == 0xAE);

    // Reuse the translated fixed-bank renderer with bank-four templates.
    // $C370/$C372 copies the image's second byte to record byte 15.
    RoomCodeZeroActionManager renderer;
    renderer.import_legacy_state(wall);
    renderer.render_bank_six_objects(wall, 3, 0x20);
    expect(wall.memory[0x031F] == 0x12);
    const std::array<std::uint8_t, 80> saved_blasted_oam{
        0x4F,0x66,0x80,0x68, 0x4F,0x68,0x80,0x70, 0x4F,0x6A,0x80,0x78,
        0x4F,0x6C,0xC0,0x80, 0x4F,0x6C,0x80,0x88, 0x57,0x68,0x80,0x90,
        0x5F,0x6E,0x80,0x98, 0x6F,0x60,0x40,0xA0, 0x7F,0x62,0x40,0xA0,
        0x8F,0x6E,0x00,0x98, 0x97,0x68,0x40,0x90, 0x9F,0x6C,0x00,0x88,
        0x9F,0x6A,0x00,0x80, 0x9F,0x68,0x00,0x78, 0x9F,0x66,0x00,0x70,
        0x97,0x64,0x00,0x68, 0x8F,0x62,0x00,0x60, 0x7F,0x60,0x80,0x58,
        0x6F,0x60,0x00,0x58, 0x5F,0x60,0x00,0x60};
    for (std::size_t i = 0; i < saved_blasted_oam.size(); ++i)
        expect(wall.memory[0x0220 + i] == saved_blasted_oam[i]);

    // Reverse allocation reserves the last visible record first; the
    // second ASL contributes carry when sprite-count bit six is set.
    for (const auto sprite_count : std::array<std::uint8_t, 3>{2, 0x40, 0x3F}) {
        MemoryBus inert;
        setup(inert);
        inert.memory[0x0301] = 0xF2; // $B4B2 masks the count to four bits.
        inert.memory[0x0310] = inert.memory[0x0320] = 0x80;
        inert.memory[0x0314] = 1;
        inert.memory[0x0324] = sprite_count;
        SceneController inert_scene;
        expect(inert_scene.advance_bank_four_maze_objects(inert));
        const bool overflow = sprite_count == 0x3F;
        const unsigned used = sprite_count == 0x40 ? 1 : unsigned(sprite_count) * 4;
        expect(inert.memory[0x0323] == (overflow ? 0 : 0x20) &&
               inert.memory[0x0313] == (overflow ? 0x20 : 0x20 + used));
        expect(inert.memory[0x0302] == 0 && inert.memory[0] == 0x10 &&
               inert.memory[1] == 3);
    }
    MemoryBus empty;
    setup(empty);
    empty.memory[0x0301] = 0x10;
    SceneController empty_scene;
    expect(empty_scene.advance_bank_four_maze_objects(empty));
    expect(empty.writes.size() == 1 && empty.writes[0] == 0x0302);

    // A later unsupported record must reject before updating any earlier
    // record or queuing sounds. Preview runs on a private RAM overlay.
    MemoryBus unsupported;
    setup(unsupported);
    unsupported.memory[0x0301] = 2;
    unsupported.memory[0x0310] = 0xFF;
    unsupported.memory[0x0320] = 0x43;
    SceneController unsupported_scene;
    expect(!unsupported_scene.advance_bank_four_maze_objects(unsupported));
    expect(unsupported.writes.empty());
    unsupported.memory[0x0301] = 1;
    unsupported.memory[0x0310] = 0x43;
    unsupported.memory[0xA284] = 0;
    expect(!unsupported_scene.advance_bank_four_maze_objects(unsupported));
    expect(unsupported.writes.empty());
}

void check_maze_pickup_objects(const char* path) {
    const auto setup = [path](MemoryBus& bus) {
        load_maze_bank(bus, path);
        load_fixed_bank(bus, path);
        bus.memory[0x00FB] = 4;
        bus.memory[0x0014] = 0x20;
        bus.memory[0x0301] = 1;
        bus.memory[0x0038] = 1;
        bus.memory[0x0039] = 0x12;
        bus.memory[0x003A] = 7;
        bus.memory[0x003B] = 2;
    };
    const auto index_of = [](const MemoryBus& bus, std::uint16_t address) {
        for (std::size_t i = 0; i < bus.writes.size(); ++i)
            if (bus.writes[i] == address)
                return i;
        return bus.writes.size();
    };
    for (unsigned group = 0; group < 2; ++group)
    for (unsigned pickup = 0; pickup < 5; ++pickup) {
        const bool ammo = group == 0;
        const auto mask = static_cast<std::uint8_t>(1 << pickup);
        const std::uint16_t flags = ammo ? 0x051B : 0x051D;
        MemoryBus bus;
        setup(bus);
        bus.memory[0x0310] = static_cast<std::uint8_t>(
            0x40 | ((ammo ? 0x1C : 0x21) + pickup));
        bus.memory[flags] = 0x80;
        SceneController scene;
        expect(scene.advance_bank_four_maze_objects(bus));
        expect(bus.memory[0x0310] == (ammo ? 0xC4 : 0xCE) &&
               bus.memory[0x0311] == 0xAE && bus.memory[0x0312] == 0x80 &&
               bus.memory[0x0318] == 1 && bus.memory[0x031B] == 10 &&
               bus.memory[0x031C] == mask && bus.memory[flags] == 0x80);
        for (unsigned tick = 0; tick < 10; ++tick)
            expect(scene.advance_bank_four_maze_objects(bus));
        expect(bus.memory[0x0318] == 2 && bus.memory[0x031B] == 0);
        bus.memory[0x010D] = 2; // Only a new A accepts the pickup.
        expect(scene.advance_bank_four_maze_objects(bus));
        expect(bus.memory[0x0301] == 1 && bus.memory[0x0038] == 1 &&
               bus.memory[0x003A] == 7 && bus.memory[0x003B] == 2);
        bus.memory[0x010D] = 1;
        bus.writes.clear();
        bus.write_values.clear();
        expect(scene.advance_bank_four_maze_objects(bus));
        expect(bus.memory[0x0301] == 0 && bus.memory[flags] == (0x80 | mask));
        for (unsigned i = 0; i < 16; ++i)
            expect(bus.memory[0x0310 + i] == 0);
        expect(bus.memory[0x0038] == (ammo ? 1 : 0xC8) &&
               bus.memory[0x0039] == 0x12 &&
               bus.memory[0x003A] == (ammo ? 0x90 : 7) &&
               bus.memory[0x003B] == (ammo ? 1 : 2));
        expect(index_of(bus, flags) < index_of(bus, 0x0301));
        expect(index_of(bus, 0x0301) < index_of(bus, ammo ? 0x003A : 0x0038));
        if (ammo)
            expect(index_of(bus, 0x003A) < index_of(bus, 0x003B));
        expect(index_of(bus, 0x0039) == bus.writes.size());
        SceneController restored;
        restored.restore(scene.snapshot());
        MemoryBus copy;
        restored.export_legacy_state(copy);
        expect(copy.memory[flags] == (0x80 | mask) && copy.memory[0x0301] == 0 &&
               copy.memory[0x0038] == bus.memory[0x0038] &&
               copy.memory[0x0039] == 0x12 &&
               copy.memory[0x003A] == bus.memory[0x003A] &&
               copy.memory[0x003B] == bus.memory[0x003B]);

        MemoryBus collected;
        setup(collected);
        collected.memory[0x0310] = static_cast<std::uint8_t>(
            0x40 | ((ammo ? 0x1C : 0x21) + pickup));
        collected.memory[flags] = mask;
        SceneController collected_scene;
        expect(collected_scene.advance_bank_four_maze_objects(collected));
        expect(collected.memory[0x0301] == 0 &&
               collected.memory[0x0038] == 1 && collected.memory[0x003A] == 7 &&
               index_of(collected, 0x053A) == collected.writes.size());
    }
    // Objects emitted by $A114/$A144 use the one-time $B0C9 visual setup.
    for (const bool alternate : {false, true}) {
        MemoryBus bus;
        setup(bus);
        bus.memory[0x0301] = 0;
        SceneController scene;
        scene.show_bank_four_maze_interaction_graphic(bus, alternate);
        expect(scene.advance_bank_four_maze_objects(bus));
        expect(bus.memory[0x0310] == (alternate ? 0xD5 : 0xD4) &&
               bus.memory[0x0311] == 0x80 && bus.memory[0x0312] == 0x80 &&
               bus.memory[0x0318] == 1 && bus.memory[0x0313] == 0x20);
        const auto record = scene.maze().state().objects[0].encode();
        bus.memory[0x010D] = 1;
        expect(scene.advance_bank_four_maze_objects(bus));
        expect(scene.maze().state().objects[0].encode() == record);
    }

    MemoryBus compact;
    setup(compact);
    compact.memory[0x0301] = 3;
    compact.memory[0x0310] = 0x80;
    compact.memory[0x0314] = 1;
    compact.memory[0x0320] = 0xC4;
    compact.memory[0x0328] = 2;
    compact.memory[0x032C] = 2;
    compact.memory[0x0330] = 0xD4;
    compact.memory[0x0331] = compact.memory[0x0332] = 0x80;
    compact.memory[0x0334] = 2;
    compact.memory[0x0338] = 1;
    compact.memory[0x033F] = 0xAB;
    compact.memory[0x010D] = 1;
    SceneController compact_scene;
    expect(compact_scene.advance_bank_four_maze_objects(compact));
    expect(compact.memory[0x0301] == 2 && compact.memory[0x051B] == 2 &&
           compact.memory[0x0320] == 0xD4 && compact.memory[0x032F] == 0xAB &&
           compact.memory[0x0323] == 0x20 && compact.memory[0x0313] == 0x28);
    for (unsigned i = 0; i < 16; ++i)
        expect(compact.memory[0x0330 + i] == 0);
    const auto source_clear = index_of(compact, 0x033F);
    expect(source_clear + 15 < compact.writes.size());
    for (unsigned i = 0; i < 16; ++i)
        expect(compact.writes[source_clear + i] == 0x033F - i &&
               compact.write_values[source_clear + i] == 0);
    expect(compact.memory[4] == 0x30 && compact.memory[5] == 3);
    SceneController restored;
    restored.restore(compact_scene.snapshot());
    MemoryBus copy;
    restored.export_legacy_state(copy);
    expect(copy.memory[0x0320] == 0xD4 && copy.memory[0x032F] == 0xAB &&
           copy.memory[4] == 0x30 && copy.memory[5] == 3);

    MemoryBus consecutive;
    setup(consecutive);
    consecutive.memory[0x0301] = 2;
    consecutive.memory[0x0310] = 0xC4;
    consecutive.memory[0x0318] = 2;
    consecutive.memory[0x031C] = 1;
    consecutive.memory[0x0320] = 0xCE;
    consecutive.memory[0x0328] = 2;
    consecutive.memory[0x032C] = 0x10;
    consecutive.memory[0x010D] = 1;
    SceneController consecutive_scene;
    expect(consecutive_scene.advance_bank_four_maze_objects(consecutive));
    expect(consecutive.memory[0x0301] == 0 && consecutive.memory[0x051B] == 1 &&
           consecutive.memory[0x051D] == 0x10 &&
           consecutive.memory[0x0038] == 0xC8 && consecutive.memory[0x0039] == 0x12 &&
           consecutive.memory[0x003A] == 0x90 && consecutive.memory[0x003B] == 1);
    expect(index_of(consecutive, 0x051D) < index_of(consecutive, 0x051B) &&
           index_of(consecutive, 0x0038) < index_of(consecutive, 0x003A));
    for (unsigned i = 0; i < 32; ++i)
        expect(consecutive.memory[0x0310 + i] == 0);

    MemoryBus rejected;
    setup(rejected);
    rejected.memory[0x0301] = 2;
    rejected.memory[0x0310] = 0xFF; // Unsupported handler after reverse pickup.
    rejected.memory[0x0320] = 0xC4;
    rejected.memory[0x0328] = 2;
    rejected.memory[0x032C] = 1;
    rejected.memory[0x010D] = 1;
    SceneController rejected_scene;
    expect(!rejected_scene.advance_bank_four_maze_objects(rejected));
    expect(rejected.writes.empty() && rejected.memory[0x003A] == 7 &&
           rejected.memory[0x051B] == 0);
}

void check_maze_enemy_objects(const char* path) {
    const auto setup = [path](MemoryBus& bus) {
        load_maze_bank(bus, path);
        load_fixed_bank(bus, path);
        bus.memory[0x00FB] = 4;
        bus.memory[0x0014] = 0x20;
        bus.memory[0x0300] = 3;
        bus.memory[0x0301] = 1;
        bus.memory[0x0310] = 0xD1;
        bus.memory[0x0501] = 0x0E;
        bus.memory[0x0038] = 0xC2;
        bus.memory[0x003A] = 0x90;
        bus.memory[0x003B] = 1;
        bus.memory[0x0087] = 3;
    };
    const std::array<std::uint8_t, 16> enemy_save{
        0xD1,0x68,0x78,0x20,9,1,0,0,1,0x40,0xC0,0x30,0,0,0,0x24};
    MemoryBus captured;
    setup(captured);
    for (std::size_t i = 0; i < enemy_save.size(); ++i)
        captured.memory[0x0310 + i] = enemy_save[i];
    SceneController captured_scene;
    expect(captured_scene.advance_bank_four_maze_objects(captured));
    for (std::size_t i = 0; i < enemy_save.size(); ++i)
        expect(captured.memory[0x0310 + i] == (i == 11 ? 0x2F : enemy_save[i]));

    MemoryBus frame;
    setup(frame);
    frame.memory[0x0500] = 6;
    for (std::size_t i = 0; i < enemy_save.size(); ++i)
        frame.memory[0x0310 + i] = enemy_save[i];
    SceneController frame_scene;
    UnexpectedGameplayCall frame_callbacks;
    expect(frame_scene.advance_bank_four_maze_frame(frame, frame_callbacks));
    const std::array<std::uint8_t, 36> enemy_save_oam{
        0x78,0x20,0x01,0x7A, 0x68,0x10,0,0x78, 0x68,0x12,0,0x80,
        0x78,0x14,0,0x78, 0x78,0x16,0,0x80, 0x88,0x18,0,0x78,
        0x88,0x1A,0,0x80, 0x97,0x1E,0,0x82, 0x97,0x1C,0,0x76};
    for (std::size_t i = 0; i < enemy_save_oam.size(); ++i)
        expect(frame.memory[0x0220 + i] == enemy_save_oam[i]);
    expect(frame.memory[0x031B] == 0x2E && frame_callbacks.count == 0);

    MemoryBus initialized;
    setup(initialized);
    SceneController init_scene;
    expect(init_scene.advance_bank_four_maze_objects(initialized));
    expect(initialized.memory[0x0311] == 0x68 && initialized.memory[0x0312] == 0x78 &&
           initialized.memory[0x0318] == 1 && initialized.memory[0x031B] == 13 &&
           initialized.memory[0x0319] == 0x40 && initialized.memory[0x031A] == 0xC0 &&
           initialized.memory[0x0085] == 1 && initialized.memory[0x0108] == 1);
    for (unsigned i = 0; i < 13; ++i)
        expect(init_scene.advance_bank_four_maze_objects(initialized));
    expect(initialized.memory[0x0318] == 2 && initialized.memory[0x031B] == 13 &&
           initialized.memory[0x0315] == 1);
    for (unsigned i = 0; i < 13; ++i)
        expect(init_scene.advance_bank_four_maze_objects(initialized));
    expect(initialized.memory[0x0318] == 3 && initialized.memory[0x06E1] == 0x40 &&
           initialized.memory[0x0118] == 4);
    expect(init_scene.advance_bank_four_maze_objects(initialized));
    expect(initialized.memory[0x031B] == 1 && initialized.memory[0x0502] == 5 &&
           initialized.memory[0x0088] == 1 && initialized.memory[0x0089] == 1 &&
           initialized.memory[0x00FD] == 3 && initialized.memory[0x00FC] == 0xED &&
           initialized.memory[0x052A] == 0x15 && initialized.memory[0x052E] == 0x29);

    MemoryBus rng_wrap;
    setup(rng_wrap);
    rng_wrap.memory[0x0085] = 1;
    rng_wrap.memory[0x0108] = 31;
    SceneController rng_scene;
    expect(rng_scene.advance_bank_four_maze_objects(rng_wrap));
    expect(rng_wrap.memory[0x0108] == 0 && rng_wrap.memory[0x0085] == 2 &&
           rng_wrap.memory[0x0312] == 0xB0);
    std::vector<std::uint8_t> rng_stores;
    for (std::size_t i = 0; i < rng_wrap.writes.size(); ++i)
        if (rng_wrap.writes[i] == 0x0108)
            rng_stores.push_back(rng_wrap.write_values[i]);
    expect((rng_stores == std::vector<std::uint8_t>{32,0}));
    MemoryBus phase_wrap;
    setup(phase_wrap);
    phase_wrap.memory[0x0085] = 0xFF;
    SceneController phase_scene;
    expect(phase_scene.advance_bank_four_maze_objects(phase_wrap));
    expect(phase_wrap.memory[0x0085] == 1);
    unsigned phase_stores = 0;
    for (const auto address : phase_wrap.writes)
        phase_stores += address == 0x0085;
    expect(phase_stores == 2);

    MemoryBus defeated;
    setup(defeated);
    for (std::size_t i = 0; i < enemy_save.size(); ++i)
        defeated.memory[0x0310 + i] = enemy_save[i];
    defeated.memory[0x006F] = 1;
    defeated.memory[0x0207] = 0x78;
    defeated.memory[0x051F] = 2;
    SceneController defeat_scene;
    expect(defeat_scene.try_advance_bank_four_maze_input(defeated, 1, 1));
    expect(defeated.memory[0x0319] == 0xC0 && defeated.memory[0x003A] == 0x8F);
    expect(defeat_scene.advance_bank_four_maze_objects(defeated));
    expect(defeated.memory[0x031B] == 0x2F && defeated.memory[0x0318] == 4 &&
           defeated.memory[0x0319] == 0 && defeated.memory[0x031A] == 0xE0);
    expect(defeat_scene.advance_bank_four_maze_objects(defeated));
    expect(defeated.memory[0x0318] == 5 && defeated.memory[0x051F] == 3 &&
           defeated.memory[0x0502] == 1);
    expect(defeat_scene.advance_bank_four_maze_objects(defeated));
    expect(defeated.memory[0x0318] == 6 && defeated.memory[0x031B] == 0 &&
           defeated.memory[0x031D] == 0xFF && defeated.memory[0x0084] == 1 &&
           defeated.memory[0x0118] == 3 && defeated.memory[0x06E2] == 0x45);
    expect(defeat_scene.advance_bank_four_maze_objects(defeated));
    expect(defeated.memory[0x0318] == 7 && defeated.memory[0x0315] == 4 &&
           defeated.memory[0x0038] == 0xC7 && defeated.memory[0x003A] == 0x90 &&
           defeated.memory[0x003B] == 1 && defeated.memory[0x0118] == 8);
    expect(defeat_scene.advance_bank_four_maze_objects(defeated));
    expect(defeated.memory[0x0311] == 0x67 && defeated.memory[0x031E] == 0x1C);
    for (unsigned i = 1; i < 31; ++i)
        expect(defeat_scene.advance_bank_four_maze_objects(defeated));
    expect(defeated.memory[0x0301] == 0);

    MemoryBus high_stage;
    setup(high_stage);
    high_stage.memory[0x0318] = 0x87;
    high_stage.memory[0x031D] = 0xFF;
    high_stage.memory[0x0311] = 0x68;
    SceneController high_stage_scene;
    expect(high_stage_scene.advance_bank_four_maze_objects(high_stage));
    expect(high_stage.memory[0x031E] == 0x1D); // Carry from ASL $87.

    struct RewardCase { std::uint16_t health, ammo, expected_health, expected_ammo; };
    for (const auto reward : std::array<RewardCase, 4>{{
        {0,0,5,5}, {0x00C7,0x018E,0x00C8,0x0190},
        {0x12FF,0x00FF,0x12C8,0x0104}, {0x1201,0xFFFF,0x1206,4}
    }}) {
        MemoryBus bus;
        setup(bus);
        bus.memory[0x0318] = 6;
        bus.memory[0x0313] = 0xF0;
        bus.memory[0x0038] = static_cast<std::uint8_t>(reward.health);
        bus.memory[0x0039] = static_cast<std::uint8_t>(reward.health >> 8);
        bus.memory[0x003A] = static_cast<std::uint8_t>(reward.ammo);
        bus.memory[0x003B] = static_cast<std::uint8_t>(reward.ammo >> 8);
        SceneController scene;
        expect(scene.advance_bank_four_maze_objects(bus));
        expect((bus.memory[0x0038] | (bus.memory[0x0039] << 8)) == reward.expected_health &&
               (bus.memory[0x003A] | (bus.memory[0x003B] << 8)) == reward.expected_ammo &&
               bus.memory[0x0118] == 0x10);
        std::vector<std::uint16_t> resource_writes;
        for (const auto address : bus.writes)
            if (address >= 0x0038 && address <= 0x003B)
                resource_writes.push_back(address);
        expect((resource_writes == std::vector<std::uint16_t>{0x0038,0x003B,0x003A}));
    }

    MemoryBus timeout;
    setup(timeout);
    timeout.memory[0x0318] = 3;
    timeout.memory[0x031B] = 0x7F;
    timeout.memory[0x00FC] = 7;
    timeout.memory[0x00FD] = 8;
    SceneController timeout_scene;
    expect(timeout_scene.advance_bank_four_maze_objects(timeout));
    expect(timeout.memory[0x0318] == 1 && timeout.memory[0x031B] == 0x80 &&
           timeout.memory[0x00FC] == 0 && timeout.memory[0x00FD] == 0 &&
           timeout.memory[0x06E1] == 0x45 && timeout.memory[0x0118] == 6);

    MemoryBus spawn;
    setup(spawn);
    spawn.memory[0x0318] = 3;
    spawn.memory[0x031B] = 7;
    spawn.memory[0x0312] = 0x78;
    SceneController spawn_scene;
    expect(spawn_scene.advance_bank_four_maze_objects(spawn));
    expect(spawn.memory[0x0301] == 2 && spawn.memory[0x0320] == 0xD2 &&
           spawn.memory[0x0322] == 0x78 && spawn.memory[0x0328] == 0 &&
           spawn.memory[0x0038] == 0xC2);
    expect(spawn_scene.advance_bank_four_maze_objects(spawn));
    expect(spawn.memory[0x0328] == 1 && spawn.memory[0x0321] == 0x68 &&
           spawn.memory[0x032D] == 0xFE && spawn.memory[0x032C] == 0xFF &&
           spawn.memory[0x0038] == 0xBA);

    MemoryBus full;
    setup(full);
    full.memory[0x0301] = 15;
    full.memory[0x0318] = 3;
    full.memory[0x031B] = 7;
    full.memory[0x031C] = 0xA5;
    SceneController full_scene;
    expect(full_scene.advance_bank_four_maze_objects(full));
    expect(full.memory[0x0301] == 15 && full.memory[0x031C] == 0xA5);

    MemoryBus projectile;
    setup(projectile);
    projectile.memory[0x0310] = 0xD2;
    projectile.memory[0x0312] = 0x20;
    projectile.memory[0x0038] = 4;
    projectile.memory[0x0039] = 1;
    SceneController projectile_scene;
    expect(projectile_scene.advance_bank_four_maze_objects(projectile));
    expect(projectile.memory[0x0038] == 0xFC && projectile.memory[0x0039] == 0 &&
           projectile.memory[0x006A] == 8 && projectile.memory[0x0318] == 1);
    expect(projectile_scene.advance_bank_four_maze_objects(projectile));
    expect(projectile.memory[0x0311] == 0x66 && projectile.memory[0x0312] == 0x1F &&
           projectile.memory[0x031C] == 1 && projectile.memory[0x031E] == 0x1C);
    projectile.memory[0x031B] = 15;
    expect(projectile_scene.advance_bank_four_maze_objects(projectile));
    expect(projectile.memory[0x031B] == 17);
    projectile.memory[0x0311] = 0x90;
    projectile.memory[0x031D] = 2;
    expect(projectile_scene.advance_bank_four_maze_objects(projectile));
    expect(projectile.memory[0x0301] == 0);

    MemoryBus alias;
    setup(alias);
    alias.memory[0x0084] = 1;
    alias.memory[0x0309] = 0x80;
    alias.memory[0x030A] = 1;
    SceneController alias_scene;
    expect(alias_scene.advance_bank_four_maze_objects(alias));
    expect(alias.memory[0x0301] == 0 && alias.memory[0x0308] == 4 &&
           alias.memory[0x0309] == 0 && alias.memory[0x030A] == 0xE1);
    SceneController restored;
    restored.restore(alias_scene.snapshot());
    MemoryBus copy;
    restored.export_legacy_state(copy);
    expect(copy.memory[0x0308] == 4 && copy.memory[0x030A] == 0xE1);

    MemoryBus changed;
    setup(changed);
    changed.memory[0xAEDE] = 0;
    SceneController changed_scene;
    expect(!changed_scene.advance_bank_four_maze_objects(changed));
    expect(changed.writes.empty());
}

void check_maze_drawing_requests(const char* path) {
    const auto setup = [path](MemoryBus& bus, std::uint8_t request) {
        load_maze_bank(bus, path);
        load_fixed_bank(bus, path);
        bus.memory[0x00FB] = 4;
        bus.memory[0x0502] = request;
        bus.memory[0x00FF] = 0xB6;
        bus.memory[0x2002] = 0x80;
    };
    const auto data_writes = [](const MemoryBus& bus) {
        unsigned count = 0;
        for (const auto address : bus.writes)
            count += address == 0x2007;
        return count;
    };
    for (const std::uint8_t request : std::array<std::uint8_t, 2>{1, 0x81}) {
        BufferedPpuBus bus;
        setup(bus, request);
        const std::array<std::uint8_t, 9> command{
            0x23,0x46,0x42,0, 0x23,0x66,0x42,0, 0xFF};
        for (std::size_t i = 0; i < command.size(); ++i)
            bus.memory[0x054A + i] = command[i];
        bus.vram.fill(0xAB);
        SceneController scene;
        expect(scene.advance_bank_four_maze_drawing_request(bus));
        expect(bus.memory[0x0502] == 0 && data_writes(bus) == 4 &&
               bus.vram[0x2346] == 0 && bus.vram[0x2347] == 0 &&
               bus.vram[0x2366] == 0 && bus.vram[0x2367] == 0 &&
               bus.memory[5] == 0x76 && bus.memory[6] == 0x90 &&
               scene.maze().state().drawing_cpu_x == 0x80);
        expect(bus.writes[0] == 0x0502 && bus.writes[1] == 0x006D &&
               bus.writes[2] == 0x006E);
        SceneController restored;
        restored.restore(scene.snapshot());
        MemoryBus copy;
        restored.export_legacy_state(copy);
        expect(copy.memory[0x0502] == 0 && copy.memory[0] == 0x52 &&
               copy.memory[1] == 5 && copy.memory[5] == 0x76 &&
               copy.memory[6] == 0x90);
    }

    for (const std::uint8_t control : std::array<std::uint8_t, 3>{4, 0x84, 0}) {
        BufferedPpuBus bus;
        setup(bus, 2);
        bus.memory[0x054A] = 0x2A;
        bus.memory[0x054B] = 0xAE;
        bus.memory[0x054C] = control;
        const unsigned count = control == 0 ? 64 : 4;
        const unsigned step = (control & 0x80) != 0 ? 32 : 1;
        for (unsigned i = 0; i < count; ++i)
            bus.vram[(0x22AE + i * step) & 0x3FFF] = static_cast<std::uint8_t>(i + 7);
        bus.read_buffer = 0xEF;
        SceneController scene;
        expect(scene.advance_bank_four_maze_drawing_request(bus));
        expect(bus.ppu_data_reads == count + 1 && data_writes(bus) == count &&
               bus.memory[0x054D + count] == 0xFF && bus.memory[0x0502] == 0);
        for (unsigned i = 0; i < count; ++i)
            expect(bus.memory[0x054D + i] == static_cast<std::uint8_t>(i + 7) &&
                   bus.vram[(0x2AAE + i * step) & 0x3FFF] == static_cast<std::uint8_t>(i + 7));
        expect(bus.memory[0x00FF] == ((control & 0x80) != 0 ? 0xB6 : 0xB2));
        expect(bus.memory[0] == static_cast<std::uint8_t>(0x054D + count) &&
               bus.memory[1] == ((0x054D + count) >> 8));
    }

    for (const std::uint8_t control : std::array<std::uint8_t, 2>{0x42, 0xC2}) {
        BufferedPpuBus bus;
        setup(bus, 3);
        bus.memory[0x054A] = 0x21;
        bus.memory[0x054B] = 0xFE;
        bus.memory[0x054C] = control;
        bus.memory[0x054D] = 0xAB;
        bus.memory[0x054E] = 0xFF;
        bus.memory[0x054F] = 3;
        SceneController scene;
        expect(scene.advance_bank_four_maze_drawing_request(bus));
        const unsigned between = (control & 0x80) != 0 ? 1 : 32;
        const unsigned within = (control & 0x80) != 0 ? 32 : 1;
        for (unsigned i = 0; i < 3; ++i) {
            expect(bus.vram[0x21FE + i * between] == 0xAB &&
                   bus.vram[0x21FE + i * between + within] == 0xAB);
        }
        const unsigned end = 0x21FE + 3 * between;
        expect(data_writes(bus) == 6 && bus.memory[0x054F] == 0 &&
               bus.memory[0x054A] == (end >> 8) &&
               bus.memory[0x054B] == (end & 255) &&
               scene.maze().state().drawing_cpu_x == between &&
               bus.memory[5] == 0x7C && bus.memory[6] == 0x90);
    }
    MemoryBus wrap;
    setup(wrap, 3);
    wrap.memory[0x054A] = 0x20;
    wrap.memory[0x054C] = 0x41;
    wrap.memory[0x054D] = 0x55;
    wrap.memory[0x054E] = 0xFF;
    SceneController wrap_scene;
    expect(wrap_scene.advance_bank_four_maze_drawing_request(wrap));
    expect(data_writes(wrap) == 256 && wrap.memory[0x054A] == 0x40 &&
           wrap.memory[0x054B] == 0 && wrap.memory[0x054F] == 0);

    BufferedPpuBus stub;
    setup(stub, 4);
    const std::array<std::uint8_t, 6> ram_stub{0x20,0,0xC1,0,7,0x60};
    for (std::size_t i = 0; i < ram_stub.size(); ++i)
        stub.memory[0x0520 + i] = ram_stub[i];
    const std::array<std::uint8_t, 5> ram_stream{0x20,0x80,1,0x55,0xFF};
    for (std::size_t i = 0; i < ram_stream.size(); ++i)
        stub.memory[0x0700 + i] = ram_stream[i];
    SceneController stub_scene;
    expect(stub_scene.advance_bank_four_maze_drawing_request(stub));
    expect(stub.vram[0x2080] == 0x55 && stub.memory[5] == 0x22 &&
           stub.memory[6] == 5);

    BufferedPpuBus palette;
    setup(palette, 5);
    const std::array<std::uint8_t, 5> palette_stream{0x3F,0,0x41,0x0F,0xFF};
    for (std::size_t i = 0; i < palette_stream.size(); ++i)
        palette.memory[0x0526 + i] = palette_stream[i];
    SceneController palette_scene;
    expect(palette_scene.advance_bank_four_maze_drawing_request(palette));
    expect(palette.vram[0x3F00] == 0x0F && palette.memory[5] == 0xAC &&
           palette.memory[6] == 0x90 && data_writes(palette) == 1);

    for (const std::uint8_t request :
         std::array<std::uint8_t, 6>{0,6,7,0x80,0x86,0x87}) {
        MemoryBus bus;
        setup(bus, request);
        bus.memory[0x00FE] = 1;
        SceneController scene;
        expect(scene.advance_bank_four_maze_drawing_request(bus));
        const unsigned kind = request & 0x7F;
        expect(bus.writes.size() == (kind == 0 ? 3 : kind == 6 ? 5 : 4));
        expect(bus.memory[0x00FE] == (kind == 0 ? 1 : kind == 6 ? 0x19 : 9));
        if (kind == 6)
            expect(bus.memory[0x2001] == 0x19);
    }
    // Decrementing the shared $054F terminator exposes another packet.
    // Its own terminator keeps every later upload finite; the dedicated
    // PPU test executes the complete original repeated job.
    MemoryBus shared_counter;
    setup(shared_counter, 3);
    const std::array<std::uint8_t, 10> commands{0x20,0,2,0xAA,0xBB,0x80,0xFF,0x41,0x33,0xFF};
    for (std::size_t i = 0; i < commands.size(); ++i)
        shared_counter.memory[0x054A + i] = commands[i];
    SceneController shared_scene;
    expect(shared_scene.advance_bank_four_maze_drawing_request(shared_counter));
    expect(!shared_counter.writes.empty() && shared_counter.ppu_data_reads == 0 &&
           shared_counter.memory[0x0502] == 0 && shared_counter.memory[0x054F] == 0);
    MemoryBus repeat_read;
    setup(repeat_read, 2);
    repeat_read.memory[0x054C] = 0x40;
    SceneController repeat_scene;
    expect(!repeat_scene.advance_bank_four_maze_drawing_request(repeat_read));
    expect(repeat_read.writes.empty() && repeat_read.ppu_data_reads == 0);
    stub.writes.clear();
    stub.memory[0x0502] = 4;
    stub.memory[0x0525] = 0;
    expect(!stub_scene.advance_bank_four_maze_drawing_request(stub));
    expect(stub.writes.empty());
}

void check_maze_object_frame(const char* path) {
    const auto setup = [path](MemoryBus& bus) {
        load_maze_bank(bus, path);
        load_fixed_bank(bus, path);
        bus.memory[0x00FB] = 4;
        bus.memory[0x0014] = 0x20;
        bus.memory[0x0300] = 3;
        bus.memory[0x0301] = 1;
        bus.memory[0x0500] = 6;
        bus.memory[0x00FF] = 0xB6;
        bus.memory[0x00FD] = 7;
        bus.memory[0x00FC] = 9;
    };
    BufferedPpuBus rising;
    setup(rising);
    const std::array<std::uint8_t, 16> wall_before_last_strip{
        0x43,0xB8,0xC0,0,2,0,0,0,2,0,0xE0,15,0,0,0,0};
    for (std::size_t i = 0; i < wall_before_last_strip.size(); ++i)
        rising.memory[0x0310 + i] = wall_before_last_strip[i];
    SceneController rising_scene;
    FixedInput untouched_input;
    untouched_input.pressed = 0xFF;
    UnexpectedGameplayCall callbacks;
    expect(rising_scene.advance_bank_four_maze_frame(rising, callbacks, &untouched_input));
    expect(callbacks.count == 0 && untouched_input.samples == 0 &&
           rising.memory[0x0500] == 7 && rising.memory[0x0502] == 0 &&
           rising.memory[0x0318] == 3 && rising.memory[0x031B] == 0 &&
           rising.memory[0x0319] == 0x20 && rising.memory[0x031A] == 0x80);
    expect(rising.writes[0] == 0x006D && rising.writes[1] == 0x006E &&
           rising.writes[2] == 0x0500);
    for (unsigned i = 0; i < 24; ++i)
        expect(rising.vram[0x2AA4 + i] == 3);
    expect(rising.writes[rising.writes.size() - 3] == 0x2005 &&
           rising.write_values[rising.write_values.size() - 3] == 7 &&
           rising.writes[rising.writes.size() - 2] == 0x2005 &&
           rising.write_values[rising.write_values.size() - 2] == 9 &&
           rising.writes.back() == 0x2000 && rising.memory[0x2000] == 0xB2);

    BufferedPpuBus blasted;
    setup(blasted);
    const std::array<std::uint8_t, 16> wall_before_last_descriptor{
        0xC3,0x2F,0x40,0x20,0x12,0x0A,0,0,6,0,0xE0,17,17,0,0,0};
    for (std::size_t i = 0; i < wall_before_last_descriptor.size(); ++i)
        blasted.memory[0x0310 + i] = wall_before_last_descriptor[i];
    for (unsigned i = 0; i < 4; ++i)
        blasted.vram[0x22AE + i] = static_cast<std::uint8_t>(0x10 + i);
    SceneController blasted_scene;
    expect(blasted_scene.advance_bank_four_maze_frame(blasted, callbacks));
    expect(blasted.memory[0x0500] == 7 && blasted.memory[0x0502] == 0 &&
           blasted.memory[0x0318] == 7 && blasted.memory[0x0315] == 0x0B &&
           blasted.memory[0x0314] == 0x14 && blasted.memory[0x031F] == 0x12 &&
           blasted.memory[0x031A] == 0 && blasted.ppu_data_reads == 5);
    for (unsigned i = 0; i < 4; ++i)
        expect(blasted.vram[0x2AAE + i] == 0x10 + i);
    SceneController restored;
    restored.restore(blasted_scene.snapshot());
    MemoryBus exported;
    restored.export_legacy_state(exported);
    for (unsigned i = 0; i < 16; ++i)
        expect(exported.memory[0x0310 + i] == blasted.memory[0x0310 + i]);
    for (unsigned i = 0; i < 224; ++i)
        expect(exported.memory[0x0220 + i] == blasted.memory[0x0220 + i]);
    expect(exported.memory[0x0500] == 7 && exported.memory[0x0502] == 0);

    MemoryBus interaction;
    setup(interaction);
    interaction.memory[0x0310] = 0xD4;
    SceneController interaction_scene;
    expect(interaction_scene.advance_bank_four_maze_frame(interaction));
    expect(interaction.memory[0x0318] == 1 && interaction.memory[0x0311] == 0x80 &&
           interaction.memory[0x0312] == 0x80 && interaction.memory[0x0313] == 0x20);
    for (unsigned kind = 0; kind < 4; ++kind) {
        MemoryBus rejected;
        setup(rejected);
        rejected.memory[0x0310] = kind == 0 ? 0xFF : 0xD4;
        if (kind == 1)
            rejected.memory[0x8172] = 0; // Alter $9049 call operand.
        if (kind == 2) {
            rejected.memory[0x0318] = 1;
            rejected.memory[0x0314] = 1;
            rejected.memory[0xB5A8] = 0; rejected.memory[0xB5A9] = 0x20; // Type $14 list.
        }
        if (kind == 3) {
            rejected.memory[0x0502] = 2;
            rejected.memory[0x054C] = 0x40;
            // A repeat flag alone no longer implies rejection. Redirect
            // its inline source into I/O to make this fixture unsupported.
            rejected.memory[0x9077] = 0;
            rejected.memory[0x9078] = 0x20;
        }
        SceneController rejected_scene;
        expect(!rejected_scene.advance_bank_four_maze_frame(rejected, callbacks));
        expect(rejected.writes.empty() && rejected.ppu_data_reads == 0 &&
               rejected.memory[0x0500] == 6);
    }
    expect(callbacks.count == 0);
}

void check_maze_standard_frame(const char* path) {
    const auto setup = [path](MemoryBus& bus) {
        load_maze_bank(bus, path);
        load_fixed_bank(bus, path);
        bus.memory[0x00FB] = 4;
        bus.memory[0x0014] = 0x20;
        bus.memory[0x0300] = 3;
        bus.memory[0x0500] = 8;
        bus.memory[0x0501] = 0x0E;
        bus.memory[0x0516] = bus.memory[0x0517] = 8;
        bus.memory[0x0518] = bus.memory[0x0519] = 7;
        bus.memory[0x0038] = 0xC2;
        bus.memory[0x003A] = 0x90;
        bus.memory[0x003B] = 1;
    };
    UnexpectedGameplayCall callbacks;
    struct MovementCase { std::uint8_t pressed, facing, x, y, frame; };
    for (const auto action : std::array<MovementCase, 7>{{
        {0,0,7,7,8}, {0x80,1,7,7,9}, {0x40,3,7,7,9},
        {0x20,2,7,7,9}, {0x10,0,7,6,9}, {0x11,0,7,6,9},
        {0xC0,1,7,7,9}
    }}) {
        MemoryBus bus;
        setup(bus);
        FixedInput input;
        input.pressed = action.pressed;
        SceneController scene;
        expect(scene.advance_bank_four_maze_frame(bus, callbacks, &input));
        expect(input.samples == 1 && bus.controller_reads == 0 &&
               bus.ppu_status_reads == 1 && bus.memory[0x051A] == action.facing &&
               bus.memory[0x0518] == action.x && bus.memory[0x0519] == action.y &&
               bus.memory[0x0500] == action.frame && bus.memory[0x0038] == 0xC2);
        expect(bus.writes[0] == 0x006D && bus.writes[1] == 0x006E &&
               bus.writes.back() == 0x0500);
        SceneController restored;
        restored.restore(scene.snapshot());
        MemoryBus copy;
        restored.export_legacy_state(copy);
        expect(copy.memory[0x0500] == action.frame &&
               copy.memory[0x0518] == action.x && copy.memory[0x0519] == action.y &&
               copy.memory[0x051A] == action.facing &&
               copy.memory[0x010D] == action.pressed);
        for (unsigned i = 0; i < 224; ++i)
            expect(copy.memory[0x0220 + i] == bus.memory[0x0220 + i]);
    }
    const std::array<std::uint8_t, 9> next_frames{8,9,12,12,12,19,19,12,12};
    MemoryBus serial;
    setup(serial);
    SceneController serial_scene;
    expect(serial_scene.advance_bank_four_maze_standard_frame(serial));
    expect(serial.controller_reads == 16 && serial.ppu_status_reads == 1 &&
           serial.memory[0x010D] == 0 && serial.memory[0x0500] == 8);

    MemoryBus doorway;
    setup(doorway);
    doorway.memory[0x009B] = 3;
    FixedInput forward;
    forward.pressed = 0x10;
    SceneController doorway_scene;
    expect(doorway_scene.advance_bank_four_maze_standard_frame(doorway, &forward));
    expect(doorway.memory[0x0518] == 7 && doorway.memory[0x0519] == 7 &&
           doorway.memory[0x007F] == 0xFF && doorway.memory[0x007C] == 2 &&
           doorway.memory[0x0500] == 0x0C);
    for (unsigned redraw = 0; redraw < next_frames.size(); ++redraw) {
        MemoryBus bus;
        setup(bus);
        bus.memory[0x007C] = static_cast<std::uint8_t>(redraw);
        FixedInput input;
        SceneController scene;
        expect(scene.advance_bank_four_maze_standard_frame(bus, &input));
        expect(bus.memory[0x0500] == next_frames[redraw]);
    }
    for (const std::uint16_t health :
         std::array<std::uint16_t, 7>{0,1,0xC8,0xC9,0xFF,0x100,0xFFFF}) {
        MemoryBus bus;
        setup(bus);
        bus.memory[0x0038] = static_cast<std::uint8_t>(health);
        bus.memory[0x0039] = static_cast<std::uint8_t>(health >> 8);
        FixedInput input;
        SceneController scene;
        expect(scene.advance_bank_four_maze_standard_frame(bus, &input));
        const bool invalid = health > 0xC8;
        expect(bus.memory[0x0500] == (invalid ? 0x1F : 8) &&
               bus.memory[0x0038] == (invalid ? 0 : health) &&
               bus.memory[0x0039] == 0);
        if (invalid) {
            const auto end = bus.writes.size();
            expect(bus.writes[end - 4] == 0x0500 && bus.write_values[end - 4] == 8 &&
                   bus.writes[end - 3] == 0x0038 && bus.writes[end - 2] == 0x0039 &&
                   bus.writes[end - 1] == 0x0500 && bus.write_values[end - 1] == 0x1F);
        }
    }

    MemoryBus wall;
    setup(wall);
    wall.memory[0x0301] = 1;
    const std::array<std::uint8_t, 16> intact{
        0x43,0xB8,0xC0,0,2,0,0,0,3,0x20,0x80,0,0,0,0,0};
    for (std::size_t i = 0; i < intact.size(); ++i)
        wall.memory[0x0310 + i] = intact[i];
    wall.memory[0x051F] = 3;
    FixedInput grenade_and_right;
    grenade_and_right.pressed = 0x81;
    SceneController wall_scene;
    expect(wall_scene.advance_bank_four_maze_standard_frame(wall, &grenade_and_right));
    // The grenade mark is consumed by the wall before navigation folds its
    // new $E0 blockers, preventing the simultaneous right turn.
    expect(wall.memory[0x0310] == 0xC3 && wall.memory[0x0318] == 4 &&
           wall.memory[0x0319] == 0 && wall.memory[0x031A] == 0xE0 &&
           wall.memory[0x0071] == 0xE0 && wall.memory[0x051A] == 0 &&
           wall.memory[0x051F] == 2 && wall.memory[0x0502] == 1 &&
           wall.memory[0x0500] == 8 && wall.ppu_data_reads == 0);
    for (const auto address : wall.writes)
        expect(address != 0x2007); // Queued uploads belong to the outer interrupt.

    MemoryBus enemy;
    setup(enemy);
    enemy.memory[0x0301] = 1;
    const std::array<std::uint8_t, 16> saved_enemy{
        0xD1,0x68,0x78,0x20,9,1,0,0,1,0x40,0xC0,0x30,0,0,0,0x24};
    for (std::size_t i = 0; i < saved_enemy.size(); ++i)
        enemy.memory[0x0310 + i] = saved_enemy[i];
    enemy.memory[0x006F] = 1;
    enemy.memory[0x0207] = 0x78;
    FixedInput shot;
    shot.pressed = 1;
    SceneController enemy_scene;
    expect(enemy_scene.advance_bank_four_maze_frame(enemy, callbacks, &shot));
    expect(enemy.memory[0x006F] == 0 && enemy.memory[0x031B] == 0x2F &&
           enemy.memory[0x0318] == 4 && enemy.memory[0x031A] == 0xE0 &&
           enemy.memory[0x003A] == 0x8F && enemy.memory[0x003B] == 1 &&
           enemy.memory[0x0118] == 1 && enemy.memory[0x06E1] == 0x0E);

    MemoryBus pickup;
    setup(pickup);
    pickup.memory[0x0301] = 1;
    pickup.memory[0x0310] = 0xC4;
    pickup.memory[0x0318] = 2;
    pickup.memory[0x031C] = 4;
    FixedInput accept;
    accept.pressed = 1;
    SceneController pickup_scene;
    expect(pickup_scene.advance_bank_four_maze_standard_frame(pickup, &accept));
    expect(pickup.memory[0x0301] == 0 && pickup.memory[0x051B] == 4 &&
           pickup.memory[0x0500] == 8);

    MemoryBus pending;
    setup(pending);
    pending.memory[0x0502] = 3; // Invalid upload, but outside this frame's body.
    FixedInput idle;
    SceneController pending_scene;
    expect(pending_scene.advance_bank_four_maze_standard_frame(pending, &idle));
    expect(pending.memory[0x0502] == 3 && pending.ppu_data_reads == 0);

    for (unsigned kind = 0; kind < 5; ++kind) {
        MemoryBus rejected;
        setup(rejected);
        if (kind == 0) {
            rejected.memory[0x0301] = 1;
            rejected.memory[0x0310] = 0xFF;
        } else if (kind == 1) {
            rejected.memory[0x8192] = 0;
        } else if (kind == 2) {
            rejected.memory[0x0501] = 0xFF;
            rejected.memory[0x009B] = 3;
            // Raw selector $FF is legal at $96EA. Its consumed cell
            // pointer, rather than the selector itself, is unsafe here.
            rejected.memory[0x986C] = 0; rejected.memory[0x986D] = 0x20;
        } else if (kind == 3) {
            rejected.memory[0x0301] = 1;
            rejected.memory[0x0310] = 0xD4;
            rejected.memory[0x0318] = 1;
            rejected.memory[0x0314] = 1;
            rejected.memory[0xB5A8] = 0; rejected.memory[0xB5A9] = 0x20;
        } else {
            rejected.memory[0x0301] = 1;
            rejected.memory[0x0310] = 0xD1;
            rejected.memory[0x0318] = 1;
            rejected.memory[0x0319] = 0x40;
            rejected.memory[0x006F] = 1;
            rejected.memory[0x8E58] = 0; // Unsupported new-A branch.
        }
        SceneController rejected_scene;
        FixedInput not_consumed;
        expect(!rejected_scene.advance_bank_four_maze_frame(rejected, callbacks, &not_consumed));
        expect(rejected.writes.empty() && rejected.ppu_status_reads == 0 &&
               rejected.controller_reads == 0 && not_consumed.samples == 0 &&
               rejected.memory[0x0500] == 8);
    }
    expect(callbacks.count == 0);
}

void check_maze_ready_and_turn_frames(const char* path) {
    const auto setup = [path](MemoryBus& bus, std::uint8_t frame) {
        load_maze_bank(bus, path);
        load_fixed_bank(bus, path);
        bus.memory[0x00FB] = 4;
        bus.memory[0x0014] = 0x20;
        bus.memory[0x0500] = frame;
        bus.memory[0x0087] = 3;
    };
    MemoryBus ready;
    setup(ready, 7);
    ready.memory[0x00FE] = 6;
    ready.memory[0x007C] = 0xFF;
    ready.memory[0x008A] = 0xFF;
    SceneController ready_scene;
    FixedInput ignored_input;
    expect(ready_scene.advance_bank_four_maze_frame(ready, &ignored_input));
    expect(ready.memory[0x0500] == 8 && ready.memory[0x0502] == 5 &&
           ready.memory[0x007C] == 0 && ready.memory[0x008A] == 0x11 &&
           ready.memory[0x00FE] == 0x1E && ready.memory[0x2001] == 0x1E &&
           ignored_input.samples == 0);
    expect((ready.writes == std::vector<std::uint16_t>{
        0x006D,0x006E,0x0500,0x0502,0x007C,0x008A,0x00FE,0x2001}));
    SceneController restored;
    restored.restore(ready_scene.snapshot());
    MemoryBus copy;
    restored.export_legacy_state(copy);
    expect(copy.memory[0x008A] == 0x11 && copy.memory[0x0500] == 8 &&
           copy.memory[0x0502] == 5);

    struct TurnCase {
        std::uint8_t remaining, kind, next_remaining, next_frame;
        std::array<std::uint8_t, 4> before, after;
        bool moved;
    };
    const std::array<TurnCase, 6> turns{{
        {17,1,16,9,{0x2A,0xAA,0x58,0x9E},{0xAC,0x2C,0x5A,0xA0},true},
        {17,2,16,9,{0x2E,0xAE,0x5C,0xA0},{0xAC,0x2C,0x5A,0x9E},true},
        {17,1,16,10,{0x7A,0x60,0x80,0xA0},{0x7C,0x62,0x82,0xA2},true},
        {1,1,0,10,{0x60,0x70,0x80,0x90},{0x60,0x70,0x80,0x90},false},
        {17,0,16,10,{0x60,0x70,0x80,0x90},{0x60,0x70,0x80,0x90},false},
        {0,1,255,9,{0x60,0x70,0x80,0x90},{0x62,0x72,0x82,0x92},true}
    }};
    for (const auto& turn : turns) {
        MemoryBus bus;
        setup(bus, 9);
        bus.memory[0x008A] = turn.remaining;
        bus.memory[0x0072] = turn.kind;
        for (unsigned i = 0; i < 4; ++i) {
            bus.memory[0x0213 + 4 * i] = turn.before[i];
            bus.memory[0x0210 + 4 * i] = 0xAB;
        }
        SceneController scene;
        expect(scene.advance_bank_four_maze_frame(bus, &ignored_input));
        expect(bus.memory[0x0500] == turn.next_frame &&
               bus.memory[0x008A] == turn.next_remaining &&
               bus.memory[0x0502] == 5 && bus.memory[0x06E1] == 0x45 &&
               bus.memory[0x0118] == 0x12 && bus.memory[0x052A] == 0x0F &&
               ignored_input.samples == 0);
        for (unsigned i = 0; i < 4; ++i) {
            expect(bus.memory[0x0213 + 4 * i] == turn.after[i]);
            const auto y = turn.after[i] >= 0x5A && turn.after[i] < 0x9F ? 0xCA : 0xF0;
            expect(bus.memory[0x0210 + 4 * i] == (turn.moved ? y : 0xAB));
        }
        std::vector<std::uint16_t> marker_writes;
        for (const auto address : bus.writes)
            if (address >= 0x0210 && address <= 0x021F)
                marker_writes.push_back(address);
        if (turn.moved)
            expect((marker_writes == std::vector<std::uint16_t>{
                0x021F,0x021B,0x0217,0x0213,0x021C,0x0218,0x0214,0x0210}));
        else
            expect(marker_writes.empty());
        SceneController resumed;
        resumed.restore(scene.snapshot());
        MemoryBus exported;
        resumed.export_legacy_state(exported);
        expect(exported.memory[0x008A] == turn.next_remaining &&
               exported.memory[0x0213] == turn.after[0] &&
               exported.memory[0x0500] == turn.next_frame);
    }
    MemoryBus altered;
    setup(altered, 9);
    altered.memory[0x81C7] = 0;
    SceneController altered_scene;
    expect(!altered_scene.advance_bank_four_maze_frame(altered, &ignored_input));
    expect(altered.writes.empty() && ignored_input.samples == 0);

    for (unsigned condition = 0; condition < 4; ++condition) {
        MemoryBus bus;
        setup(bus, 0x0A);
        bus.memory[0x0501] = condition == 1 ? 0x0D : 0x0C;
        bus.memory[0x0519] = condition == 2 ? 3 : 2;
        bus.memory[0x051A] = condition == 3 ? 2 : 1;
        bus.memory[0x00FE] = 0x1F;
        bus.memory[0x0072] = 2;
        for (unsigned i = 0; i < 9; ++i)
            bus.memory[0x0073 + i] = static_cast<std::uint8_t>(0xA0 + i);
        SceneController scene;
        expect(scene.advance_bank_four_maze_frame(bus, &ignored_input));
        expect(bus.memory[0x0500] == 0x0B && bus.memory[0x00FE] == 7 &&
               bus.memory[0x2001] == 7 && ignored_input.samples == 0);
        if (condition == 0) {
            expect(bus.memory[0x00FB] == 0 && bus.memory[0x0014] == 0 &&
                   bus.memory[0x0028] == 1 &&
                   bus.memory[0x0029] == 0x2D &&
                   bus.memory[0x002A] == 0 && bus.memory[0x002B] == 0xA7 &&
                   bus.memory[0x0073] == 0xA0 && bus.memory[0x007B] == 0xA8);
            std::vector<std::uint16_t> route_writes;
            for (const auto address : bus.writes)
                if (address >= 0x0028 && address <= 0x002B)
                    route_writes.push_back(address);
            expect((route_writes == std::vector<std::uint16_t>{0x2B,0x2A,0x29,0x28}));
        } else {
            expect(bus.memory[0x00FB] == 4 && bus.memory[0x0014] == 0x20 &&
                   bus.memory[0x0073] == 2);
            for (unsigned i = 1; i < 9; ++i)
                expect(bus.memory[0x0073 + i] == 0xA0 + i - 1);
            for (unsigned i = 0; i < 9; ++i)
                expect(bus.writes[bus.writes.size() - 9 + i] == 0x007B - i);
            SceneController restored_history;
            restored_history.restore(scene.snapshot());
            MemoryBus history_copy;
            restored_history.export_legacy_state(history_copy);
            expect(history_copy.memory[0x0073] == 2 && history_copy.memory[0x007B] == 0xA7);
        }
    }
}

void check_maze_alert_and_blank_hud(const char* path) {
    struct AlertCase { std::uint16_t health; std::uint8_t latch, expected, command; };
    const std::array<AlertCase, 8> cases{{
        {0,0,0x42,0x42}, {49,0,0x42,0x42}, {50,0,0,0},
        {200,0x42,0,0x44}, {200,0xFF,0,0x44},
        {0x0101,0x42,0x42,0}, {49,1,1,0}, {0,0x80,0x80,0}
    }};
    for (const auto test : cases) {
        MemoryBus bus;
        load_maze_bank(bus, path);
        bus.memory[0x00FB] = 4;
        bus.memory[0x0014] = 0x20;
        bus.memory[0x0038] = static_cast<std::uint8_t>(test.health);
        bus.memory[0x0039] = static_cast<std::uint8_t>(test.health >> 8);
        bus.memory[0x008B] = test.latch;
        SceneController scene;
        scene.advance_bank_four_maze_health_alert(bus);
        expect(bus.memory[0x008B] == test.expected);
        if (test.command != 0) {
            expect(bus.memory[0x06E0] == 1 && bus.memory[0x06E1] == test.command &&
                   bus.memory[0x0118] == test.latch);
            expect((bus.writes == std::vector<std::uint16_t>{0x008B,0x0118,0x06E0,0x06E1}));
        } else {
            expect(bus.writes.empty());
        }
        SceneController restored;
        restored.restore(scene.snapshot());
        MemoryBus copy;
        restored.export_legacy_state(copy);
        expect(copy.memory[0x008B] == test.expected &&
               copy.memory[0x0038] == (test.health & 255) &&
               copy.memory[0x0039] == (test.health >> 8));
    }
    MemoryBus hud;
    load_maze_bank(hud, path);
    hud.memory[0x00FB] = 4;
    hud.memory[0x0014] = 0x20;
    for (unsigned i = 0; i < 8; ++i) {
        hud.memory[0x02E0 + 4 * i] = static_cast<std::uint8_t>(0x10 + i);
        hud.memory[0x02E1 + 4 * i] = i % 2 == 0 ? 0xFE : 0xFD;
        hud.memory[0x02E2 + 4 * i] = 0xFE;
        hud.memory[0x02E3 + 4 * i] = static_cast<std::uint8_t>(i);
    }
    SceneController hud_scene;
    hud_scene.hide_bank_four_maze_blank_hud_digits(hud);
    expect((hud.writes == std::vector<std::uint16_t>{0x02F8,0x02F0,0x02E8,0x02E0}));
    for (unsigned i = 0; i < 8; ++i) {
        const auto y = i % 2 == 0 ? 0xF0 : 0x10 + i;
        expect(hud.memory[0x02E0 + 4 * i] == y &&
               hud_scene.hud().state().sprites[i].y == y &&
               hud_scene.maze().state().view_sprites[48 + i].y == y);
    }
    SceneController resumed;
    resumed.restore(hud_scene.snapshot());
    MemoryBus exported;
    resumed.export_legacy_state(exported);
    for (unsigned i = 0; i < 32; ++i)
        expect(exported.memory[0x02E0 + i] == hud.memory[0x02E0 + i]);
}

void check_maze_view_overlay_upload(const char* path) {
    const std::array<std::uint16_t, 4> streams{
        0xA058, 0xA073, 0xA08E, 0xA0A9};
    const std::array<std::uint16_t, 4> ends{
        0xA062, 0xA07D, 0xA098, 0xA0BF};
    const std::array<std::vector<std::uint8_t>, 4> addresses{{
        {0x23,0x58,0x23,0x78},
        {0x23,0x5A,0x23,0x7A},
        {0x23,0x5C,0x23,0x7C},
        {0x23,0x58,0x23,0x78,0x23,0xF6}
    }};
    const std::array<std::vector<std::uint8_t>, 4> tiles{{
        {0x84,0x86,0x85,0x87},
        {0x88,0x8A,0x89,0x8B},
        {0x8C,0x8E,0x8D,0x8F},
        {0x94,0x96,0x98,0x9A,0x9C,0x9E,
         0x95,0x97,0x99,0x9B,0x9D,0x9F,0xAF}
    }};
    for (std::uint8_t mask = 0; mask < 16; ++mask) {
        MemoryBus bus;
        load_maze_bank(bus, path);
        bus.memory[0x00FB] = 4;
        bus.memory[0x00FF] = 0xB6;
        bus.memory[0x050C] = mask & 1;
        bus.memory[0x050B] = mask & 2;
        bus.memory[0x050A] = mask & 4;
        bus.memory[0x0508] = mask & 8;
        bus.memory[0x0520] = 0x20;
        bus.memory[0x0521] = 0x00;
        bus.memory[0x0522] = 0xC1;
        bus.memory[0x0523] = 0xBD;
        bus.memory[0x0524] = 0x9D;
        bus.memory[0x0525] = 0x60;
        SceneController scene;
        bus.writes.clear();
        bus.write_values.clear();
        expect(scene.upload_bank_four_maze_view_overlays(bus));

        std::vector<std::uint8_t> expected_addresses;
        std::vector<std::uint8_t> expected_tiles;
        std::vector<std::uint8_t> actual_addresses;
        std::vector<std::uint8_t> actual_tiles;
        std::vector<std::uint8_t> expected_pointer_bytes;
        std::vector<std::uint8_t> actual_pointer_bytes;
        std::size_t expected_packets = 0;
        std::size_t actual_packets = 0;
        std::uint16_t final_stream = 0x9DBD;
        std::uint16_t final_end = 0;
        for (std::uint8_t i = 0; i < 4; ++i) {
            if ((mask & (1 << i)) == 0)
                continue;
            expected_addresses.insert(expected_addresses.end(),
                addresses[i].begin(), addresses[i].end());
            expected_tiles.insert(expected_tiles.end(),
                tiles[i].begin(), tiles[i].end());
            expected_packets += addresses[i].size() / 2;
            expected_pointer_bytes.push_back(static_cast<std::uint8_t>(streams[i]));
            expected_pointer_bytes.push_back(static_cast<std::uint8_t>(streams[i] >> 8));
            final_stream = streams[i];
            final_end = ends[i];
        }
        for (std::size_t i = 0; i < bus.writes.size(); ++i) {
            if (bus.writes[i] == 0x2006)
                actual_addresses.push_back(bus.write_values[i]);
            if (bus.writes[i] == 0x2007)
                actual_tiles.push_back(bus.write_values[i]);
            if (bus.writes[i] == 0x0523 || bus.writes[i] == 0x0524)
                actual_pointer_bytes.push_back(bus.write_values[i]);
            if (bus.writes[i] == 0x2000) {
                expect(bus.write_values[i] == 0xB2);
                ++actual_packets;
            }
        }
        expect(actual_addresses == expected_addresses &&
               actual_tiles == expected_tiles &&
               actual_pointer_bytes == expected_pointer_bytes &&
               actual_packets == expected_packets);
        const auto& state = scene.maze().state();
        expect(state.ppu_upload_stub.stream == final_stream &&
               bus.memory[0x0523] == static_cast<std::uint8_t>(final_stream) &&
               bus.memory[0x0524] == static_cast<std::uint8_t>(final_stream >> 8));
        if (mask == 0) {
            expect(bus.writes.empty() && bus.memory[0x00FF] == 0xB6);
        } else {
            expect(bus.memory[0x00FF] == 0xB2 &&
                   state.object_cursor == final_end &&
                   state.ppu_inline_return_address == 0x0522 &&
                   bus.memory[0] == static_cast<std::uint8_t>(final_end) &&
                   bus.memory[1] == static_cast<std::uint8_t>(final_end >> 8));
        }
        SceneController restored;
        restored.restore(scene.snapshot());
        MemoryBus copy;
        restored.export_legacy_state(copy);
        expect(copy.memory[0x0523] == bus.memory[0x0523] &&
               copy.memory[0x0524] == bus.memory[0x0524] &&
               copy.memory[0x050A] == bus.memory[0x050A]);
    }

    MemoryBus altered;
    load_maze_bank(altered, path);
    altered.memory[0x050C] = 1;
    altered.memory[0x0520] = 0x4C; // no longer JSR $C100
    MazeRoomManager manager;
    manager.import_legacy_state(altered);
    altered.writes.clear();
    expect(!manager.upload_view_overlays(altered) && altered.writes.empty());

    MemoryBus changed_helper;
    load_maze_bank(changed_helper, path);
    changed_helper.memory[0x050C] = 1;
    changed_helper.memory[0x0520] = 0x20;
    changed_helper.memory[0x0521] = 0x00;
    changed_helper.memory[0x0522] = 0xC1;
    changed_helper.memory[0x0525] = 0x60;
    changed_helper.memory[0xA04D] = 0xEA; // not LDA #stream-low
    manager.import_legacy_state(changed_helper);
    changed_helper.writes.clear();
    expect(!manager.upload_view_overlays(changed_helper) &&
           changed_helper.writes.empty());
}

void check_maze_interaction_graphics(const char* path) {
    for (const bool alternate : {false, true})
    for (const std::uint8_t initial_count :
         {std::uint8_t{0}, std::uint8_t{1}, std::uint8_t{14},
          std::uint8_t{15}, std::uint8_t{255}}) {
        MemoryBus bus;
        load_maze_bank(bus, path);
        bus.memory[0x00FB] = 4;
        bus.memory[0x00FF] = 0xB2;
        bus.memory[0x0300] = 0xA9;
        bus.memory[0x0301] = initial_count;
        const std::uint16_t call = alternate ? 0xA144 : 0xA114;
        const std::uint16_t stream = alternate ? 0xA153 : 0xA123;
        const std::uint8_t type = alternate ? 0xD5 : 0xD4;
        expect(bus.memory[call] == 0x20 &&
               bus.memory[call + 1] == 0x00 &&
               bus.memory[call + 2] == 0xC1 &&
               bus.memory[call + 3] == static_cast<std::uint8_t>(stream) &&
               bus.memory[call + 4] == static_cast<std::uint8_t>(stream >> 8) &&
               bus.memory[call + 8] == 0xA9 &&
               bus.memory[call + 9] == type);
        SceneController scene;
        bus.writes.clear();
        bus.write_values.clear();
        scene.show_bank_four_maze_interaction_graphic(bus, alternate);
        const std::uint8_t count = static_cast<std::uint8_t>(initial_count + 1);
        const std::uint16_t object_address = static_cast<std::uint16_t>(
            0x0300 | static_cast<std::uint8_t>(count << 4));
        const auto& state = scene.maze().state();
        expect(state.active_object_count == count &&
               state.object_cursor == object_address &&
               state.ppu_inline_return_address == call + 2 &&
               bus.memory[0x0301] == count &&
               bus.memory[object_address] == type &&
               bus.memory[0] == static_cast<std::uint8_t>(object_address) &&
               bus.memory[1] == 0x03);
        if (object_address == 0x0300)
            expect(state.object_page_header == type);
        else
            expect(state.objects[(object_address - 0x0310) / 16].type == type);

        std::vector<std::uint8_t> ppu_addresses;
        std::vector<std::uint8_t> ppu_tiles;
        std::vector<std::uint8_t> ppu_controls;
        for (std::size_t i = 0; i < bus.writes.size(); ++i) {
            if (bus.writes[i] == 0x2006)
                ppu_addresses.push_back(bus.write_values[i]);
            if (bus.writes[i] == 0x2007)
                ppu_tiles.push_back(bus.write_values[i]);
            if (bus.writes[i] == 0x2000)
                ppu_controls.push_back(bus.write_values[i]);
        }
        if (alternate) {
            expect(ppu_addresses == std::vector<std::uint8_t>({0x22,0xED}) &&
                   ppu_tiles == std::vector<std::uint8_t>({
                       0x38,0x39,0x39,0x39,0x39,0x39,0x39,0x3A}) &&
                   ppu_controls == std::vector<std::uint8_t>({0xB2}));
        } else {
            expect(ppu_addresses == std::vector<std::uint8_t>({
                       0x20,0x2C,0x20,0x2D,0x20,0x34,0x20,0x35,
                       0x20,0x6E,0x20,0x8E}));
            const std::vector<std::uint8_t> expected{
                0x72,0x73, 0x70,0x71,0x72,0x73,
                0x74,0x75,0x76,0x77, 0x76,0x77,
                0x03,0x03,0x03,0x03,0x03,0x03,
                0x03,0x03,0x03,0x03,0x03,0x03};
            expect(ppu_tiles == expected &&
                   ppu_controls == std::vector<std::uint8_t>({
                       0xB6,0xB6,0xB6,0xB6,0xB2,0xB2}));
        }
        SceneController restored;
        restored.restore(scene.snapshot());
        MemoryBus copy;
        restored.export_legacy_state(copy);
        expect(copy.memory[0x0301] == count &&
               copy.memory[object_address] == type &&
               copy.memory[0] == bus.memory[0] &&
               copy.memory[1] == bus.memory[1] &&
               copy.memory[5] == bus.memory[5] &&
               copy.memory[6] == bus.memory[6]);
    }
}

void check_maze_interaction_selector(const char* path) {
    // $A0FE is a 22-byte ROM table. Room $78's (2,7,E) event $83
    // selects its D4 branch; room $86's (7,7,S) event $92 selects D5.
    struct Case {
        std::uint8_t selector, x, y, facing, id, flag, type;
    };
    for (const Case scenario : {
        Case{0, 2, 7, 1, 3, 1, 0xD4},
        Case{0x0E, 7, 7, 2, 18, 2, 0xD5}}) {
        MemoryBus bus;
        load_maze_bank(bus, path);
        load_fixed_bank(bus, path);
        expect(bus.memory[0xA0D9] == 0xA5 &&
               bus.memory[0xA0E4] == 0x20 &&
               bus.memory[0xA0FE + scenario.id] == scenario.flag);
        bus.memory[0x00FB] = 4;
        bus.memory[0x0501] = scenario.selector;
        bus.memory[0x0518] = scenario.x;
        bus.memory[0x0519] = scenario.y;
        bus.memory[0x051A] = scenario.facing;
        bus.memory[0x009B] = 2;
        bus.memory[0x0083] = 0xA5;
        SceneController scene;
        expect(scene.update_bank_four_maze_view_interaction(bus));
        const auto& maze = scene.maze().state();
        expect(maze.interaction_index == scenario.id &&
               maze.interaction_flags == scenario.flag &&
               maze.event_cell_key == static_cast<std::uint8_t>(
                   (scenario.x << 4) | scenario.y) &&
               maze.active_object_count == 1 &&
               maze.objects[0].type == scenario.type &&
               bus.memory[0x0082] == scenario.id &&
               bus.memory[0x0083] == scenario.flag &&
               bus.memory[0x0310] == scenario.type);
        SceneController restored;
        restored.restore(scene.snapshot());
        MemoryBus copy;
        restored.export_legacy_state(copy);
        expect(copy.memory[0x0082] == scenario.id &&
               copy.memory[0x0083] == scenario.flag &&
               copy.memory[0x0310] == scenario.type);
    }

    // A normal action leaves $82 intact; $A0D9 still looks that index up.
    MemoryBus ordinary;
    load_maze_bank(ordinary, path);
    load_fixed_bank(ordinary, path);
    ordinary.memory[0x0501] = 0x0E;
    ordinary.memory[0x0518] = 7;
    ordinary.memory[0x0519] = 7;
    ordinary.memory[0x051A] = 0; // The $77 event faces south.
    ordinary.memory[0x009B] = 2;
    ordinary.memory[0x0082] = 1; // $A0FE[1] is D5.
    SceneController ordinary_scene;
    expect(ordinary_scene.update_bank_four_maze_view_interaction(ordinary));
    expect(ordinary.memory[0x007D] == 1 &&
           ordinary.memory[0x007F] == 0xFF &&
           ordinary.memory[0x0082] == 1 &&
           ordinary.memory[0x0083] == 2 &&
           ordinary.memory[0x0310] == 0xD5);

    MemoryBus other_field;
    load_maze_bank(other_field, path);
    other_field.memory[0x009B] = 3;
    other_field.memory[0x0083] = 2;
    other_field.memory[0x0501] = 0xFF;
    SceneController other_scene;
    expect(other_scene.update_bank_four_maze_view_interaction(other_field));
    expect(other_field.memory[0x0083] == 0 &&
           other_field.memory[0x0301] == 0);

    MemoryBus invalid;
    load_maze_bank(invalid, path);
    invalid.memory[0x009B] = 2;
    invalid.memory[0x0501] = 0xFF;
    invalid.memory[0x986C] = 0; invalid.memory[0x986D] = 0x20;
    SceneController invalid_scene;
    expect(!invalid_scene.update_bank_four_maze_view_interaction(invalid));
    expect(invalid.writes.empty());
}

void check_maze_background_template(const char* path) {
    MemoryBus bus;
    load_maze_bank(bus, path);
    expect(bus.memory[0x9975] == 0xAD &&
           bus.memory[0x99AE] == 0x80);
    SceneController scene;
    expect(scene.upload_bank_four_maze_background_template(bus));
    expect(bus.writes.size() == 1026 &&
           bus.writes[0] == 0x2006 && bus.write_values[0] == 0x20 &&
           bus.writes[1] == 0x2006 && bus.write_values[1] == 0);
    for (std::size_t i = 2; i < bus.writes.size(); ++i)
        expect(bus.writes[i] == 0x2007);
    const auto tile = [&bus](std::size_t index) {
        return bus.write_values[index + 2];
    };
    // The shipped stream fills the full 960-tile area plus 64 attribute
    // bytes. These boundaries cross both literal and repeat commands.
    expect(tile(0) == 1 && tile(319) == 1 &&
           tile(320) == 0x10 && tile(324) == 0x14 &&
           tile(325) == 1 && tile(351) == 1 &&
           tile(352) == 2 && tile(356) == 2 &&
           tile(959) == 0 && tile(960) == 0 &&
           tile(983) == 0 && tile(984) == 0x50 &&
           tile(999) == 0x55 && tile(1023) == 0xFF);

    // Immediate zero is an empty finite stream: it still establishes the
    // PPU address, but does not emit a tile.
    MemoryBus altered;
    load_maze_bank(altered, path);
    altered.memory[0x99AE] = 0;
    expect(scene.upload_bank_four_maze_background_template(altered));
    expect(altered.writes.size() == 2 && altered.writes[0] == 0x2006 &&
           altered.write_values[0] == 0x20 && altered.write_values[1] == 0);
}

void check_maze_view_decoration(const char* path) {
    MemoryBus bus;
    load_maze_bank(bus, path);
    expect(bus.memory[0x9A2C] == 0x20 &&
           bus.memory[0x9A2F] == 0x32 &&
           bus.memory[0x9A30] == 0x9A);
    SceneController scene;
    scene.upload_bank_four_maze_view_decoration(bus);
    std::vector<std::uint8_t> address_lows;
    std::vector<std::uint8_t> tiles;
    for (std::size_t i = 0; i < bus.writes.size(); ++i) {
        if (bus.writes[i] == 0x2006 && i > 0 &&
            bus.writes[i - 1] == 0x2006)
            address_lows.push_back(bus.write_values[i]);
        if (bus.writes[i] == 0x2007)
            tiles.push_back(bus.write_values[i]);
    }
    expect(address_lows == std::vector<std::uint8_t>({
               0x2A, 0x4A, 0x6A, 0x8A, 0xF6}) &&
           tiles.size() == 50 &&
           tiles[0] == 0x64 && tiles[11] == 0x68 &&
           tiles[12] == 0x69 && tiles[47] == 0x6F &&
           tiles[48] == 0xEF && tiles[49] == 0xEF &&
           scene.maze().state().object_cursor == 0x9A72 &&
           scene.maze().state().ppu_inline_return_address == 0x9A2E);
}

void check_maze_view_edge_details(const char* path) {
    struct Scenario {
        std::uint8_t facing;
        std::uint8_t branch;
        std::vector<std::uint8_t> return_lows;
    };
    for (const Scenario scenario : {
        Scenario{0, 0, {}},
        Scenario{2, 0, {}},
        Scenario{0, 1, {0x41, 0x52}},
        Scenario{0, 2, {0x67, 0x78}}}) {
        MappedMazeBus bus;
        load_maze_and_bank_five(bus, path);
        bus.memory[0x00FB] = 4;
        bus.memory[0x051A] = scenario.facing;
        if (scenario.branch == 1) {
            bus.memory[0x00A0] = 1;
            bus.memory[0x00A4] = 1;
        } else if (scenario.branch == 2) {
            bus.memory[0x00A1] = 1;
            bus.memory[0x00A5] = 1;
        }
        SceneController scene;
        scene.upload_bank_four_maze_edge_details(bus);
        std::vector<std::uint8_t> return_lows;
        std::vector<std::uint8_t> serial;
        std::vector<std::uint8_t> ppu_address_bytes;
        for (std::size_t i = 0; i < bus.writes.size(); ++i) {
            if (bus.writes[i] == 0x0005 && bus.values[i] != 0x20)
                return_lows.push_back(bus.values[i]);
            if (bus.writes[i] == 0xFFFF)
                serial.push_back(bus.values[i]);
            if (bus.writes[i] == 0x2006)
                ppu_address_bytes.push_back(bus.values[i]);
        }
        expect(return_lows == scenario.return_lows);
        expect(serial.empty()); // $9F7B returns before the separate $9F7C entry.
        expect(bus.mapped_bank == 4 && bus.memory[0x00FB] == 4);
        expect(bus.memory[8] == 0 && bus.memory[9] == 0 && bus.memory[10] == 0);
        if (scenario.branch != 0) {
            expect(ppu_address_bytes.size() >= 2);
            expect(ppu_address_bytes[0] == (scenario.branch == 1 ? 0x20 : 0x21));
        } else
            expect(ppu_address_bytes.empty());
        expect(!scene.maze().state().view_bank_program_written);
        SceneController restored;
        restored.restore(scene.snapshot());
        MemoryBus copy;
        restored.export_legacy_state(copy);
        for (const std::uint8_t index : {
            std::uint8_t{2}, std::uint8_t{3}, std::uint8_t{4},
            std::uint8_t{7}, std::uint8_t{8}, std::uint8_t{9},
            std::uint8_t{10}})
            expect(copy.memory[index] == bus.memory[index]);
    }
}

void check_maze_view_builder(const char* path) {
    MappedMazeBus bus;
    load_maze_and_bank_five(bus, path);
    bus.memory[0x00FB] = 4;
    UnexpectedGameplayCall callbacks;
    SceneController scene;
    expect(scene.build_bank_four_maze_view(bus, callbacks));
    expect(callbacks.count == 0 && bus.mapped_bank == 4 &&
           bus.memory[0x00FB] == 4 && bus.memory[0x0105] == 4);
    std::vector<std::uint8_t> tiles;
    unsigned mapper_writes = 0;
    for (std::size_t i = 0; i < bus.writes.size(); ++i) {
        if (bus.writes[i] == 0x2007)
            tiles.push_back(bus.values[i]);
        if (bus.writes[i] == 0xFFFF)
            ++mapper_writes;
    }
    expect(tiles.size() == 1074); // Empty map fields add no edge/common streams.
    expect(mapper_writes == 20); // Two mapped audio ticks; no $9F7C upload here.
    expect(tiles[0] == 1 && tiles[319] == 1 &&
           tiles[320] == 0x10 && tiles[1023] == 0xFF);
    expect(tiles[1024] == 0x64 && tiles[1073] == 0xEF);

    // An empty finite background still runs the remaining graphics/audio.
    MappedMazeBus empty_template;
    load_maze_and_bank_five(empty_template, path);
    empty_template.memory[0xFB] = 4;
    empty_template.maze_bank[0x19AE] = 0;
    SceneController empty_scene;
    expect(empty_scene.build_bank_four_maze_view(empty_template, callbacks));
    expect(std::count(empty_template.writes.begin(),empty_template.writes.end(),0x2007) == 50);

    // A genuine repeated command cursor rejects before any PPU upload.
    MappedMazeBus cyclic_template;
    load_maze_and_bank_five(cyclic_template, path);
    std::fill(cyclic_template.maze_bank.begin()+0x19AE,
              cyclic_template.maze_bank.begin()+0x1AAE,0x80);
    SceneController cyclic_scene;
    expect(!cyclic_scene.build_bank_four_maze_view(cyclic_template, callbacks));
    expect(cyclic_template.writes.empty());

    MappedMazeBus bad_field_table;
    load_maze_and_bank_five(bad_field_table, path);
    // A raw permutation index $FF is legal zero-page,X addressing. Use
    // an actually unsafe selected stream for this atomic rejection test.
    bad_field_table.memory[0x9B] = 1;
    bad_field_table.memory[0x520] = 0x20;
    bad_field_table.memory[0x521] = 0;
    bad_field_table.memory[0x522] = 0xC1;
    bad_field_table.memory[0x525] = 0x60;
    bad_field_table.maze_bank[0x1B2F] = 0;
    bad_field_table.maze_bank[0x1B30] = 0x20;
    SceneController bad_field_scene;
    expect(!bad_field_scene.build_bank_four_maze_view(
        bad_field_table, callbacks));
    expect(bad_field_table.writes.empty());

    MappedMazeBus unrelated_helper;
    load_maze_and_bank_five(unrelated_helper, path);
    unrelated_helper.memory[0x00FB] = 4;
    unrelated_helper.maze_bank[0x1F89] = 0; // $9F7C is not called by $9963.
    SceneController unrelated_scene;
    expect(unrelated_scene.build_bank_four_maze_view(unrelated_helper, callbacks));
    expect(callbacks.count == 0);
}

void check_maze_map_field_graphics(const char* path) {
    const auto prepare_stub = [](MemoryBus& bus) {
        bus.memory[0x0520] = 0x20;
        bus.memory[0x0521] = 0;
        bus.memory[0x0522] = 0xC1;
        bus.memory[0x0525] = 0x60;
    };
    MemoryBus empty;
    load_maze_bank(empty, path);
    SceneController empty_scene;
    expect(empty_scene.upload_bank_four_maze_map_field_graphics(empty));
    expect(empty.memory[0x006C] == 20 && empty.memory[0x006A] == 0);
    expect(empty.writes.size() == 21);
    for (const std::uint16_t address : empty.writes)
        expect(address == 0x006C);

    // The $9AF9 permutation visits map field $9B at slot 17. Its value
    // one selects only the primary pointer at $9B0D + 2*17.
    MemoryBus one;
    load_maze_bank(one, path);
    one.memory[0x00FB] = 4;
    prepare_stub(one);
    one.memory[0x009B] = 1;
    const std::uint16_t primary = static_cast<std::uint16_t>(
        one.memory[0x9B2F] | (one.memory[0x9B30] << 8));
    SceneController one_scene;
    expect(one_scene.upload_bank_four_maze_map_field_graphics(one));
    expect(one.memory[0x006C] == 20 && one.memory[0x006A] == 1 &&
           one.memory[0x0523] == static_cast<std::uint8_t>(primary) &&
           one.memory[0x0524] == static_cast<std::uint8_t>(primary >> 8) &&
           one_scene.maze().state().ppu_upload_stub.stream == primary);
    expect(one_scene.maze().state().ppu_inline_return_address == 0x0522);

    // Field three runs primary, secondary, and the slot's facing-dependent
    // third stream, then the $9AE6/$9AEC final inline stream.
    for (const std::uint8_t facing : {std::uint8_t{0}, std::uint8_t{2}}) {
        MemoryBus three;
        load_maze_bank(three, path);
        three.memory[0x00FB] = 4;
        prepare_stub(three);
        three.memory[0x009B] = 3;
        three.memory[0x051A] = facing;
        expect(three.memory[0x9B6E] == 0x18); // Slot 17's third offset.
        SceneController scene;
        scene.import_legacy_state(three);
        expect(scene.upload_bank_four_maze_map_field_graphics(three));
        const std::uint16_t third = static_cast<std::uint16_t>(
            three.memory[0x9B89 + facing] |
            (three.memory[0x9B8A + facing] << 8));
        expect(three.memory[0x0060] == 0x18 &&
               three.memory[0x006A] == 3 &&
               three.memory[0x006C] == 20 &&
               scene.maze().state().ppu_upload_stub.stream == third &&
               scene.maze().state().ppu_inline_return_address ==
                   (facing == 0 ? 0x9AE5 : 0x9AEB));
        SceneController restored;
        restored.restore(scene.snapshot());
        MemoryBus copy;
        restored.export_legacy_state(copy);
        expect(copy.memory[0x006A] == 3 && copy.memory[0x006C] == 20 &&
               copy.memory[0x0523] == static_cast<std::uint8_t>(third));
    }

    MemoryBus bad_stub;
    load_maze_bank(bad_stub, path);
    bad_stub.memory[0x009B] = 1;
    SceneController bad_scene;
    expect(!bad_scene.upload_bank_four_maze_map_field_graphics(bad_stub));
    expect(bad_stub.writes.empty());
}

void check_maze_view_palette_clear() {
    MemoryBus bus;
    bus.memory[0x00FF] = 0xB4;
    clear_palette(bus);
    expect(bus.memory[0x00FF] == 0xB0);
    expect(bus.writes.size() == 40);
    expect(bus.writes[0] == 0x00FF && bus.write_values[0] == 0xB0);
    expect(bus.writes[1] == 0x2000 && bus.write_values[1] == 0xB0);
    expect(bus.writes[2] == 0x2006 && bus.write_values[2] == 0x3F);
    expect(bus.writes[3] == 0x2006 && bus.write_values[3] == 0);
    for (std::size_t i = 4; i < 36; ++i)
        expect(bus.writes[i] == 0x2007 && bus.write_values[i] == 0x0F);
    for (std::size_t i = 36; i < 40; ++i)
        expect(bus.writes[i] == 0x2006 &&
               bus.write_values[i] == (i == 36 ? 0x3F : 0));
}

void check_maze_nametable_strip_copy(const char* path) {
    MemoryBus bus;
    load_maze_bank(bus, path);
    bus.memory[0x00FF] = 0xB6;
    bus.memory[0x2002] = 0x42; // $C163 leaves this PPUSTATUS byte in X.
    bus.memory[0x2007] = 0x6A; // Fixed buffered-read fixture.
    SceneController scene;
    expect(scene.copy_bank_four_maze_nametable_strips(bus));
    expect(bus.memory[0x00FF] == 0xB0 &&
           bus.memory[0x054A] == 0x2C && bus.memory[0x054B] == 0 &&
           bus.memory[0x054C] == 0 && bus.memory[0x058D] == 0xFF &&
           bus.memory[0x058E] == 0 && bus.memory[0x0000] == 0x8D &&
           bus.memory[0x0001] == 0x05 &&
           bus.memory[0x0005] == 0x26 && bus.memory[0x0006] == 0x90);
    for (std::uint16_t i = 0; i < 64; ++i)
        expect(bus.memory[0x054D + i] == 0x6A);
    std::vector<std::uint8_t> ppu_data;
    std::vector<std::uint8_t> address_bytes;
    unsigned direct_ppu_controls = 0;
    for (std::size_t i = 0; i < bus.writes.size(); ++i) {
        if (bus.writes[i] == 0x2007)
            ppu_data.push_back(bus.write_values[i]);
        if (bus.writes[i] == 0x2006)
            address_bytes.push_back(bus.write_values[i]);
        if (bus.writes[i] == 0x2000 && bus.write_values[i] == 0)
            ++direct_ppu_controls;
    }
    expect(ppu_data.size() == 1024 && bus.ppu_data_reads == 1040 &&
           direct_ppu_controls == 16 &&
           address_bytes.size() == 64);
    for (std::size_t i = 0; i < ppu_data.size(); ++i)
        expect(ppu_data[i] == 0x6A);
    for (std::uint8_t strip = 0; strip < 16; ++strip) {
        const std::uint8_t high = static_cast<std::uint8_t>(0x28 + strip / 4);
        const std::uint8_t low = static_cast<std::uint8_t>((strip % 4) * 0x40);
        expect(address_bytes[4 * strip] == (high & 0x23) &&
               address_bytes[4 * strip + 1] == low &&
               address_bytes[4 * strip + 2] == high &&
               address_bytes[4 * strip + 3] == low);
    }
    expect(scene.maze().state().tile_strip_countdown == 0 &&
           scene.maze().state().ppu_work_stream[0] == 0x2C &&
           scene.maze().state().ppu_work_stream[67] == 0xFF &&
           scene.maze().state().ppu_inline_return_address == 0x9026 &&
           scene.maze().state().view_audio_cpu_x == 0x42);

    // $8AD3 preserves that X when an object is already active. Its empty
    // list path instead sets X to twice the room selector ($0E -> $1C).
    bus.memory[0x0301] = 1;
    expect(scene.spawn_bank_four_maze_view_object(bus));
    expect(scene.maze().state().view_audio_cpu_x == 0x42);
    scene.queue_bank_four_maze_view_sound(bus);
    expect(bus.memory[0x0118] == 0x42 &&
           bus.memory[0x06E0] == 1 && bus.memory[0x06E1] == 0x1C);
    bus.memory[0x0301] = 0;
    bus.memory[0x0501] = 0x0E;
    expect(scene.spawn_bank_four_maze_view_object(bus));
    expect(scene.maze().state().view_audio_cpu_x == 0x1C);
    scene.queue_bank_four_maze_view_sound(bus);
    expect(bus.memory[0x0118] == 0x1C &&
           bus.memory[0x06E0] == 2 && bus.memory[0x06E2] == 0x1C);

    BufferedPpuBus modeled;
    load_maze_bank(modeled, path);
    for (std::uint16_t i = 0; i < 1024; ++i)
        modeled.vram[0x2000 + i] = static_cast<std::uint8_t>(i ^ (i >> 3));
    SceneController modeled_scene;
    expect(modeled_scene.copy_bank_four_maze_nametable_strips(modeled));
    expect(modeled.ppu_data_reads == 1040);
    for (std::uint16_t i = 0; i < 1024; ++i)
        expect(modeled.vram[0x2800 + i] == modeled.vram[0x2000 + i]);

    // A changed inline pointer is rejected before any PPU or RAM writes.
    MemoryBus changed;
    load_maze_bank(changed, path);
    changed.memory[0x9027] = 0;
    SceneController changed_scene;
    expect(!changed_scene.copy_bank_four_maze_nametable_strips(changed));
    expect(changed.writes.empty());
}

// Instruction oracle for $8B2D and its $C1F1/$C43D callees, and the $8051
// raster tail with its $C1FD call. Execute ROM
// opcodes rather than reproducing the native record-transform algorithm.
// JSR/RTS use a host return stack; CPU-stack bookkeeping is outside the
// semantic bus contract and omitted from the compared write trace.
void run_maze_fixture_rom(BootBus& bus, std::uint16_t entry = 0x8B2D,
                          std::vector<std::uint16_t>* delay_counts = nullptr,
                          std::uint8_t* final_cpu_x = nullptr) {
    std::uint16_t pc = entry;
    std::uint8_t a = 0, x = 0, y = 0;
    bool carry = false, zero = false, negative = false, overflow = false, measuring_delay = false;
    unsigned elapsed_delay = 0;
    std::vector<std::uint16_t> returns;
    std::vector<std::uint8_t> pushed_values; // PHA/PLA, excluding CPU-stack bookkeeping.
    const auto fetch = [&]() { return bus.read(pc++); };
    const auto word = [&]() {
        const auto lo = fetch();
        return static_cast<std::uint16_t>(lo | (fetch() << 8));
    };
    const auto indirect = [&](std::uint8_t zp) {
        return static_cast<std::uint16_t>(bus.read(zp) |
            (bus.read(static_cast<std::uint8_t>(zp + 1)) << 8));
    };
    const auto branch = [&](bool take) {
        const int offset = fetch();
        const auto before = pc;
        if (take) pc = static_cast<std::uint16_t>(pc + (offset < 128 ? offset : offset - 256));
        if (measuring_delay)
            elapsed_delay += take ? 3 + ((before & 0xFF00) != (pc & 0xFF00)) : 2;
    };
    const auto load = [&](std::uint8_t value) {
        a = value; zero = a == 0; negative = (a & 0x80) != 0;
    };
    const auto add = [&](std::uint8_t value) {
        const unsigned sum = unsigned(a) + value + carry;
        carry = sum > 255;
        load(static_cast<std::uint8_t>(sum));
    };
    const auto subtract = [&](std::uint8_t value) {
        const int difference = int(a) - value - !carry;
        carry = difference >= 0;
        load(static_cast<std::uint8_t>(difference));
    };
    for (unsigned steps = 0; steps < 200000; ++steps) {
        if (pc == 0xC596) {
            // The $9F7C RAM program tail-jumps to the already-tested MMC1
            // primitive. Run that primitive, then return to its host caller.
            write_mmc1_prg_bank(bus, bus.read(0x00FB));
            if (returns.empty()) return;
            pc = returns.back(); returns.pop_back();
            continue;
        }
        if (delay_counts != nullptr && (pc == 0x8075 || pc == 0x808A)) {
            elapsed_delay = 0;
            measuring_delay = true;
        }
        if (measuring_delay && (pc == 0x807F || pc == 0x808F)) {
            delay_counts->push_back(static_cast<std::uint16_t>(elapsed_delay));
            measuring_delay = false;
        }
        const auto opcode = fetch();
        if (measuring_delay) {
            if (opcode == 0xA2 || opcode == 0xA0 || opcode == 0x88 || opcode == 0xCA)
                elapsed_delay += 2;
            else
                expect(opcode == 0xD0); // Branch cycles are counted when resolved.
        }
        switch (opcode) {
        case 0x48: pushed_values.push_back(a); break;
        case 0x68: expect(!pushed_values.empty()); load(pushed_values.back()); pushed_values.pop_back(); break;
        case 0xAD: load(bus.read(word())); break;
        case 0xA5: load(bus.read(fetch())); break;
        case 0xB5: load(bus.read(static_cast<std::uint8_t>(fetch()+x))); break;
        case 0xA9: load(fetch()); break;
        case 0xB1: load(bus.read(static_cast<std::uint16_t>(indirect(fetch()) + y))); break;
        case 0xBD: load(bus.read(static_cast<std::uint16_t>(word() + x))); break;
        case 0xB9: load(bus.read(static_cast<std::uint16_t>(word() + y))); break;
        case 0x85: bus.write(fetch(), a); break;
        case 0x86: bus.write(fetch(), x); break;
        case 0x84: bus.write(fetch(), y); break;
        case 0x95: bus.write(static_cast<std::uint8_t>(fetch() + x), a); break;
        case 0x9D: bus.write(static_cast<std::uint16_t>(word() + x), a); break;
        case 0x99: bus.write(static_cast<std::uint16_t>(word() + y), a); break;
        case 0x8D: bus.write(word(), a); break;
        case 0x8E: bus.write(word(), x); break;
        case 0x8C: bus.write(word(), y); break;
        case 0x91: bus.write(static_cast<std::uint16_t>(indirect(fetch()) + y), a); break;
        case 0xA0: y = fetch(); zero = y == 0; negative = (y & 0x80) != 0; break;
        case 0xA4: y = bus.read(fetch()); zero = y == 0; negative = (y & 0x80) != 0; break;
        case 0xB4: y = bus.read(static_cast<std::uint8_t>(fetch()+x)); zero = y == 0; negative = (y & 0x80) != 0; break;
        case 0xA2: x = fetch(); zero = x == 0; negative = (x & 0x80) != 0; break;
        case 0xAE: x = bus.read(word()); zero = x == 0; negative = (x & 0x80) != 0; break;
        case 0xA6: x = bus.read(fetch()); zero = x == 0; negative = (x & 0x80) != 0; break;
        case 0xAC: y = bus.read(word()); zero = y == 0; negative = (y & 0x80) != 0; break;
        case 0xBC: y = bus.read(static_cast<std::uint16_t>(word()+x));
            zero = y == 0; negative = (y & 0x80) != 0; break;
        case 0xBE: x = bus.read(static_cast<std::uint16_t>(word()+y));
            zero = x == 0; negative = (x & 0x80) != 0; break;
        case 0xAA: x = a; zero = x == 0; negative = (x & 0x80) != 0; break;
        case 0x98: load(y); break;
        case 0x8A: load(x); break;
        case 0xA8: y = a; zero = y == 0; negative = (y & 0x80) != 0; break;
        case 0x29: load(static_cast<std::uint8_t>(a & fetch())); break;
        case 0x49: load(static_cast<std::uint8_t>(a ^ fetch())); break;
        case 0x09: load(static_cast<std::uint8_t>(a | fetch())); break;
        case 0x0D: load(static_cast<std::uint8_t>(a | bus.read(word()))); break;
        case 0x2C: { const auto value = bus.read(word());
            zero = (a & value) == 0; overflow = (value & 0x40) != 0; break; }
        case 0xC9: { const auto value = fetch(); carry = a >= value; zero = a == value; break; }
        case 0xC5: { const auto value = bus.read(fetch()); carry = a >= value; zero = a == value;
            negative = (static_cast<std::uint8_t>(a-value) & 0x80) != 0; break; }
        case 0xCD: { const auto value = bus.read(word()); carry = a >= value; zero = a == value;
            negative = (static_cast<std::uint8_t>(a-value) & 0x80) != 0; break; }
        case 0xDD: { const auto value = bus.read(static_cast<std::uint16_t>(word()+x));
            carry = a >= value; zero = a == value;
            negative = (static_cast<std::uint8_t>(a-value) & 0x80) != 0; break; }
        case 0xE0: { const auto value = fetch(); carry = x >= value; zero = x == value;
            negative = (static_cast<std::uint8_t>(x-value) & 0x80) != 0; break; }
        case 0xC0: { const auto value = fetch(); carry = y >= value; zero = y == value;
            negative = (static_cast<std::uint8_t>(y-value) & 0x80) != 0; break; }
        case 0x0A: carry = (a & 0x80) != 0; load(static_cast<std::uint8_t>(a << 1)); break;
        case 0x4A: carry = (a & 1) != 0; load(static_cast<std::uint8_t>(a >> 1)); break;
        case 0x65: add(bus.read(fetch())); break;
        case 0x6D: add(bus.read(word())); break;
        case 0x71: add(bus.read(static_cast<std::uint16_t>(indirect(fetch()) + y))); break;
        case 0x7D: add(bus.read(static_cast<std::uint16_t>(word()+x))); break;
        case 0x69: add(fetch()); break;
        case 0xE5: subtract(bus.read(fetch())); break;
        case 0xE9: subtract(fetch()); break;
        case 0x38: carry = true; break;
        case 0x18: carry = false; break;
        case 0xC8: ++y; zero = y == 0; break;
        case 0x88: --y; zero = y == 0; break;
        case 0xCA: --x; zero = x == 0; negative = (x & 0x80) != 0; break;
        case 0xE8: ++x; zero = x == 0; negative = (x & 0x80) != 0; break;
        case 0xCE: { const auto address = word(); const auto value =
            static_cast<std::uint8_t>(bus.read(address) - 1);
            bus.write(address, value); zero = value == 0; break; }
        case 0xC6: { const auto address = fetch(); const auto value =
            static_cast<std::uint8_t>(bus.read(address) - 1);
            bus.write(address, value); zero = value == 0; negative = (value & 0x80) != 0; break; }
        case 0xE6: { const auto address = fetch(); const auto value =
            static_cast<std::uint8_t>(bus.read(address) + 1);
            bus.write(address, value); zero = value == 0; negative = (value & 0x80) != 0; break; }
        case 0xEE: { const auto address = word(); const auto value =
            static_cast<std::uint8_t>(bus.read(address) + 1);
            bus.write(address, value); zero = value == 0; negative = (value & 0x80) != 0; break; }
        case 0xF0: branch(zero); break;
        case 0xD0: branch(!zero); break;
        case 0xB0: branch(carry); break;
        case 0x90: branch(!carry); break;
        case 0x10: branch(!negative); break;
        case 0x30: branch(negative); break;
        case 0x70: branch(overflow); break;
        case 0x50: branch(!overflow); break;
        case 0x4C: pc = word(); break;
        case 0x6C: { const auto pointer = word();
            pc = static_cast<std::uint16_t>(bus.read(pointer) |
                (bus.read(static_cast<std::uint16_t>((pointer & 0xFF00) |
                    ((pointer + 1) & 0xFF))) << 8)); break; }
        case 0x20: {
            const auto target = word();
            if (target == 0xC100) {
                // Lower-level PPU packet parsing is independently tested;
                // this fixture proves ROM control flow between those calls.
                upload_ppu_command_stream(bus, pc);
                pc = static_cast<std::uint16_t>(pc + 2);
            } else if (target == 0xC598) {
                write_mmc1_prg_bank(bus, a);
                load(static_cast<std::uint8_t>(a >> 4));
            } else {
                returns.push_back(pc); pc = target;
            }
            break;
        }
        case 0x60:
            if (returns.empty()) return;
            pc = returns.back(); returns.pop_back(); break;
        case 0x40:
            if (final_cpu_x) *final_cpu_x=x;
            return; // Raster fixture ends at the interrupt return.
        default: throw std::runtime_error("unexpected opcode " + std::to_string(opcode) +
            " at decimal address " + std::to_string(pc-1) + " in maze fixture oracle");
        }
    }
    throw std::runtime_error("maze fixture ROM oracle did not terminate");
}

void check_ppu_readback_view(const char* path) {
    unsigned compared = 0, formerly_rejected = 0;
    BufferedPpuBus seed;
    load_maze_bank(seed,path); load_fixed_bank(seed,path);
    for (unsigned control = 0; control < 256; ++control)
    for (const std::uint16_t destination : {0x20FE,0x21FF,0x2AAE,0x0000})
    for (unsigned pattern = 0; pattern < 3; ++pattern) {
        auto native = std::make_unique<BufferedPpuBus>(seed);
        native->expose_ppu_memory = true;
        native->memory[0x502] = 2; native->memory[0xFB] = 4;
        native->memory[0xFF] = 0xB6; native->memory[0x2002] = 0x80;
        native->memory[0x54A] = static_cast<std::uint8_t>(destination >> 8);
        native->memory[0x54B] = static_cast<std::uint8_t>(destination);
        native->memory[0x54C] = static_cast<std::uint8_t>(control);
        native->read_buffer = 0xEF;
        const unsigned count = (control & 63) == 0 ? 64 : control & 63;
        const unsigned step = (control & 0x80) != 0 ? 32 : 1;
        const unsigned source = destination & 0x23FF;
        native->vram.fill(0xFF);
        for (unsigned i = 0; i < count; ++i) {
            auto tile = static_cast<std::uint8_t>(pattern == 0 ? 0xFF : 0x80 | ((i*17+count)&127));
            if (pattern == 2 && count >= 5) {
                constexpr std::uint8_t packet[]{0x37,0x20,0x70,0x41,0x29};
                tile = i < 5 ? packet[i] : 0xFF;
            }
            native->vram[(source+i*step)&0x3FFF] = tile;
        }
        auto reference = std::make_unique<BufferedPpuBus>(*native);
        auto old_context = std::make_unique<BufferedPpuBus>(*native);
        old_context->expose_ppu_memory = false;
        MazeRoomManager previous; previous.import_legacy_state(*old_context);
        formerly_rejected += !previous.advance_drawing_request(*old_context);
        SceneController scene;
        if (!scene.advance_bank_four_maze_drawing_request(*native))
            throw std::runtime_error("PPU readback declined control " + std::to_string(control));
        const auto expected_x = golgo13::test::run_original_ppu(*reference,0xFFF0,0x9049);
        if (native->memory != reference->memory || native->writes != reference->writes ||
            native->write_values != reference->write_values || native->vram != reference->vram ||
            native->ppu_address != reference->ppu_address || native->read_buffer != reference->read_buffer ||
            native->next_address_is_high != reference->next_address_is_high ||
            native->ppu_data_reads != reference->ppu_data_reads ||
            scene.maze().state().drawing_cpu_x != expected_x)
            throw std::runtime_error("PPU readback ROM mismatch control/destination/pattern " +
                std::to_string(control) + "/" + std::to_string(destination) + "/" + std::to_string(pattern));
        expect(native->ppu_data_reads == count+1);
        ++compared;
    }
    expect(formerly_rejected != 0);
    // Unknown/missing memory keeps the conservative proof. Speculative
    // writes cannot reuse a stale mapped memory view through either overlay.
    for (unsigned reason = 0; reason < 4; ++reason) {
        BufferedPpuBus bus = seed; bus.expose_ppu_memory = true; bus.vram.fill(0xFF);
        bus.memory[0x502] = 2; bus.memory[0x54C] = 0x40;
        if (reason == 0) bus.expose_ppu_memory = false;
        if (reason == 1) bus.unavailable_ppu_byte = 3;
        const auto before = bus.memory;
        MazeRoomManager maze; maze.import_legacy_state(bus);
        bool accepted = false;
        if (reason < 2) accepted = maze.advance_drawing_request(bus);
        else if (reason == 2) {
            detail::MazePreviewBus outer(bus); outer.write(0x2007,0x37);
            accepted = maze.advance_drawing_request(outer);
        } else {
            detail::BankedPreviewBus outer(bus,4); outer.write(0xA000,1);
            accepted = maze.advance_drawing_request(outer);
        }
        expect(!accepted && bus.memory == before && bus.writes.empty() && bus.ppu_data_reads == 0);
    }
    std::printf("PPU readback ROM comparisons: %u; formerly rejected: %u; unavailable/stale views: 4\n",
        compared,formerly_rejected);
}

void check_maze_descending_hazard_rom(const char* path) {
    MemoryBus source;
    load_maze_bank(source, path); load_fixed_bank(source, path);
    for (unsigned address = 0; address < 0x800; ++address)
        source.memory[address] = static_cast<std::uint8_t>(address*17 + 31);
    source.memory[0x00FB] = 4; source.memory[0x0014] = 0x20;
    source.memory[0x0301] = 1;
    const auto compare = [](MemoryBus& native) {
        MemoryBus reference;
        reference.memory = native.memory;
        SceneController scene;
        expect(scene.advance_bank_four_maze_objects(native));
        run_maze_fixture_rom(reference, 0xB474);
        expect(native.memory == reference.memory && native.writes == reference.writes &&
               native.write_values == reference.write_values);
        MemoryBus exported;
        scene.export_legacy_state(exported);
        for (unsigned address = 0x0310; address < 0x0400; ++address)
            expect(exported.memory[address] == native.memory[address]);
        expect(scene.vitals().state().health ==
               static_cast<std::uint16_t>(native.memory[0x38] | native.memory[0x39]<<8));
    };
    // Type two initialization: all X positions and queue counts, all type
    // flag combinations, and varying preexisting OAM offsets.
    for (const std::uint8_t type : {2,0x42,0x82,0xC2})
    for (unsigned x = 0; x < 256; ++x) {
        MemoryBus bus; bus.memory = source.memory;
        bus.memory[0x0310] = type; bus.memory[0x0318] = 0;
        bus.memory[0x0312] = static_cast<std::uint8_t>(x);
        bus.memory[0x0313] = static_cast<std::uint8_t>(x);
        bus.memory[0x06E0] = static_cast<std::uint8_t>(x);
        compare(bus);
        expect(bus.memory[0x0311] == 0x78 && bus.memory[0x0318] == 1 &&
               bus.memory[0x031C] == (x < 0x78 ? 2 : x == 0x78 ? 1 : 0xFF) &&
               bus.memory[0x0118] == 4);
    }
    // Every incoming Y, horizontal step, and wrapping X; representative
    // nonzero stages ensure the direct stage test has no table aliases.
    for (const std::uint8_t stage : {1,2,0x7F,0x80,0xFF})
    for (unsigned value = 0; value < 256; ++value) {
        MemoryBus bus; bus.memory = source.memory;
        bus.memory[0x0310] = 0xC2; bus.memory[0x0318] = stage;
        bus.memory[0x0311] = static_cast<std::uint8_t>(value);
        bus.memory[0x0312] = static_cast<std::uint8_t>(value*3);
        bus.memory[0x031C] = static_cast<std::uint8_t>(value);
        compare(bus);
        const auto y = static_cast<std::uint8_t>(value+1);
        expect(bus.memory[0x0310] == (y > 0x90 ? 0x53 : 0xC2));
    }
    for (const std::uint8_t high : {0,1,0xFF})
    for (unsigned low = 0; low < 256; ++low) {
        MemoryBus bus; bus.memory = source.memory;
        bus.memory[0x0310] = 0xC2; bus.memory[0x0318] = 1;
        bus.memory[0x0311] = 0x8F;
        bus.memory[0x0038] = static_cast<std::uint8_t>(low); bus.memory[0x0039] = high;
        compare(bus);
        expect(bus.memory[0x0311] == 0x90 && bus.memory[0x0310] == 0xC2 &&
               bus.memory[0x006A] == 0x1E);
    }
    // Type thirteen: all normal stages and their high-bit aliases. Each
    // active timer byte and flash phase occurs across these ROM fixtures.
    for (const std::uint8_t stage : {0,1,2,0x80,0x81,0x82})
    for (unsigned value = 0; value < 256; ++value) {
        MemoryBus bus; bus.memory = source.memory;
        bus.memory[0x0310] = 0x53; bus.memory[0x0318] = stage;
        bus.memory[0x031B] = static_cast<std::uint8_t>(value);
        bus.memory[0x0088] = static_cast<std::uint8_t>(value*17);
        bus.memory[0x0087] = static_cast<std::uint8_t>(value);
        bus.memory[0x0038] = static_cast<std::uint8_t>(value);
        compare(bus);
    }
    // Removal must preserve reverse traversal, including shifted survivors
    // and the final record/page-header pointer, at every normal slot.
    for (unsigned slot = 0; slot < 15; ++slot)
    for (unsigned low = 0; low < 8; ++low) {
        MemoryBus bus; bus.memory = source.memory;
        bus.memory[0x0301] = 15;
        for (unsigned i = 0; i < 15; ++i) bus.memory[0x0310+16*i] = 0;
        const unsigned address = 0x0310+16*slot;
        bus.memory[address] = 0x53; bus.memory[address+8] = 2; bus.memory[address+11] = 0x3F;
        bus.memory[0x0038] = static_cast<std::uint8_t>(low);
        compare(bus);
        expect(bus.memory[0x0301] == 14);
    }
    // Neither an unsupported stage nor bad image data may expose writes
    // from a supported object that was visited earlier in reverse order.
    for (unsigned reason = 0; reason < 3; ++reason) {
        MemoryBus bus; bus.memory = source.memory;
        bus.memory[0x0301] = 2;
        bus.memory[0x0310] = 0x53; bus.memory[0x0318] = 3;
        bus.memory[0x0320] = 0xC2; bus.memory[0x0328] = 0;
        if (reason == 1) {
            bus.memory[0x0310] = 0;
            bus.memory[0xB584] = 0; bus.memory[0xB585] = 0x20;
        }
        if (reason == 2) {
            bus.memory[0x0318] = 2; bus.memory[0x031B] = 0x3F;
            bus.memory[0xB502] = 0; bus.memory[0xB503] = 0;
        }
        const auto before = bus.memory;
        SceneController scene;
        expect(!scene.advance_bank_four_maze_objects(bus));
        expect(bus.writes.empty() && bus.memory == before);
    }
}

void check_maze_throwing_enemy_rom(const char* path) {
    MemoryBus source;
    load_maze_bank(source, path); load_fixed_bank(source, path);
    for (unsigned address = 0; address < 0x800; ++address)
        source.memory[address] = static_cast<std::uint8_t>(address*13+7);
    source.memory[0xFB] = 4; source.memory[0x14] = 0x20;
    source.memory[0x0301] = 1; source.memory[0x0310] = 0xC1;
    source.memory[0x0084] = 0; source.memory[0x0315] = 0;
    const auto compare = [](MemoryBus& bus) {
        MemoryBus reference; reference.memory = bus.memory;
        SceneController scene;
        if (!scene.advance_bank_four_maze_objects(bus))
            throw std::runtime_error("throwing object rejected stage " + std::to_string(bus.memory[0x318]));
        run_maze_fixture_rom(reference, 0xB474);
        if (bus.memory != reference.memory || bus.writes != reference.writes ||
            bus.write_values != reference.write_values)
            throw std::runtime_error("throwing object ROM comparison differs");
        MemoryBus exported; scene.export_legacy_state(exported);
        for (unsigned address = 0x310; address < 0x400; ++address)
            expect(exported.memory[address] == bus.memory[address]);
        expect(scene.vitals().state().health ==
               static_cast<std::uint16_t>(bus.memory[0x38] | bus.memory[0x39]<<8));
    };
    // Full-byte selectors include adjacent-ROM table reads. Exercise the
    // RNG phase wrap and both ordinary and wrapped cursor CMP carries.
    for (unsigned selector = 0; selector < 256; ++selector)
    for (const std::uint8_t phase : {0,0xFF})
    for (const std::uint8_t cursor : {0,31,0xFF})
    for (const std::uint8_t stage : {0,0x80}) {
        MemoryBus bus; bus.memory = source.memory;
        bus.memory[0x501] = static_cast<std::uint8_t>(selector);
        bus.memory[0x85] = phase; bus.memory[0x108] = cursor; bus.memory[0x318] = stage;
        compare(bus);
        expect(bus.memory[0x318] == stage+1 && bus.memory[0x311] == 0x68);
    }
    // Every delay value, type flags, and stage-one alias. Graphic changes,
    // zero reload/random reposition, and delayed child creation run in ROM.
    for (unsigned timer = 0; timer < 256; ++timer)
    for (const std::uint8_t type : {1,0x41,0x81,0xC1})
    for (const std::uint8_t stage : {1,0x81}) {
        MemoryBus bus; bus.memory = source.memory;
        bus.memory[0x318] = stage; bus.memory[0x310] = type;
        bus.memory[0x319] = 0x40; bus.memory[0x31B] = static_cast<std::uint8_t>(timer);
        bus.memory[0x501] = 0x0E;
        compare(bus);
        expect(bus.memory[0x301] == (timer == 0x31 ? 2 : 1));
    }
    // All action flags and low resource bytes. The hit branch must clear
    // high action bits, retain low bits, and still clamp ammo with reward 0.
    for (unsigned value = 0; value < 256; ++value)
    for (const std::uint8_t stage : {1,0x81}) {
        MemoryBus bus; bus.memory = source.memory;
        bus.memory[0x318] = stage; bus.memory[0x319] = static_cast<std::uint8_t>(value);
        bus.memory[0x38] = static_cast<std::uint8_t>(value); bus.memory[0x3A] = static_cast<std::uint8_t>(value);
        bus.memory[0x501] = 0x0E; bus.memory[0x31B] = 2;
        compare(bus);
    }
    for (unsigned low = 0; low < 256; ++low)
    for (const std::uint8_t high : {0,1,0xFF}) {
        MemoryBus bus; bus.memory = source.memory;
        bus.memory[0x318] = 1; bus.memory[0x319] = 0x80;
        bus.memory[0x38] = static_cast<std::uint8_t>(low); bus.memory[0x39] = high;
        bus.memory[0x3A] = static_cast<std::uint8_t>(low); bus.memory[0x3B] = high;
        bus.memory[0x84] = 0xFF;
        compare(bus);
    }
    // Grenade reward is capped at three, with no modulo reduction of the
    // stored count. Its RAM icon packet is part of the exact write trace.
    for (unsigned charges = 0; charges < 256; ++charges)
    for (const std::uint8_t stage : {2,0x82}) {
        MemoryBus bus; bus.memory = source.memory;
        bus.memory[0x318] = stage; bus.memory[0x51F] = static_cast<std::uint8_t>(charges);
        compare(bus);
    }
    // Both ASL carry values in the shared defeated-object arc, including
    // graphic advancement, timer wrap, and the removal threshold.
    for (unsigned value = 0; value < 256; ++value)
    for (const std::uint8_t stage : {3,0x83}) {
        MemoryBus bus; bus.memory = source.memory;
        bus.memory[0x318] = stage; bus.memory[0x31B] = static_cast<std::uint8_t>(value);
        bus.memory[0x31E] = static_cast<std::uint8_t>(value); bus.memory[0x31D] = 0xFF;
        compare(bus);
    }
    // Full-list spawn rejection and removal at every normal list position.
    for (unsigned slot = 0; slot < 15; ++slot)
    for (const bool remove : {false,true}) {
        MemoryBus bus; bus.memory = source.memory;
        bus.memory[0x301] = 15;
        for (unsigned i = 0; i < 15; ++i) bus.memory[0x310+16*i] = 0;
        bus.memory[0x310+16*slot] = 0xC1;
        bus.memory[0x318+16*slot] = remove ? 0 : 1;
        bus.memory[0x319+16*slot] = 0;
        bus.memory[0x31B+16*slot] = 0x31;
        bus.memory[0x84] = remove ? 1 : 0;
        compare(bus);
        expect(bus.memory[0x301] == (remove ? 14 : 15));
    }
    for (unsigned reason = 0; reason < 3; ++reason) {
        MemoryBus bus; bus.memory = source.memory;
        bus.memory[0x301] = 2;
        bus.memory[0x310] = 0xC1; bus.memory[0x318] = 0; bus.memory[0x84] = 0;
        bus.memory[0x320] = 0xC2; bus.memory[0x328] = 0;
        if (reason == 0) bus.memory[0xB4DE] = 0;
        if (reason == 1) bus.memory[0xA18A] = 0;
        if (reason == 2) { bus.memory[0xB582] = 0; bus.memory[0xB583] = 0x20; }
        const auto before = bus.memory;
        SceneController scene;
        expect(!scene.advance_bank_four_maze_objects(bus));
        expect(bus.writes.empty() && bus.memory == before);
    }
}

void check_maze_effect_family_rom(const char* path) {
    MemoryBus source;
    load_maze_bank(source, path); load_fixed_bank(source, path);
    for (unsigned address = 0; address < 0x800; ++address)
        source.memory[address] = static_cast<std::uint8_t>(address*19+11);
    for (unsigned slot = 0; slot < 15; ++slot) source.memory[0x310+16*slot] = 0;
    source.memory[0xFB] = 4; source.memory[0x14] = 0x20;
    source.memory[0x301] = 1;
    const auto compare = [](MemoryBus& bus) {
        MemoryBus reference; reference.memory = bus.memory;
        const auto type = bus.memory[0x310], stage = bus.memory[0x318], timer = bus.memory[0x31B];
        SceneController scene;
        if (!scene.advance_bank_four_maze_objects(bus))
            throw std::runtime_error("effect family rejected type/stage/timer " +
                std::to_string(type)+"/"+std::to_string(stage)+"/"+std::to_string(timer));
        run_maze_fixture_rom(reference, 0xB474);
        if (bus.memory != reference.memory || bus.writes != reference.writes ||
            bus.write_values != reference.write_values) {
            unsigned first = 0;
            while (first < 65536 && bus.memory[first] == reference.memory[first]) ++first;
            throw std::runtime_error("effect family ROM differs type/stage/timer/address " +
                std::to_string(type)+"/"+std::to_string(stage)+"/"+std::to_string(timer)+"/"+std::to_string(first));
        }
        MemoryBus exported; scene.export_legacy_state(exported);
        for (unsigned address = 0x310; address < 0x400; ++address)
            expect(exported.memory[address] == bus.memory[address]);
        expect(exported.memory[0x86] == bus.memory[0x86] && exported.memory[0x0A] == bus.memory[0x0A]);
        expect(scene.vitals().state().health ==
               static_cast<std::uint16_t>(bus.memory[0x38] | bus.memory[0x39]<<8));
    };
    for (unsigned palette = 0; palette < 256; ++palette)
    for (const std::uint8_t stage : {0,0x80}) {
        MemoryBus bus; bus.memory = source.memory;
        bus.memory[0x310] = 0x56; bus.memory[0x318] = stage;
        bus.memory[0x87] = static_cast<std::uint8_t>(palette);
        compare(bus);
        expect(bus.memory[0x523] == 0x12 && bus.memory[0x524] == 0xB1 && bus.memory[0x502] == 4);
    }
    for (unsigned value = 0; value < 256; ++value)
    for (const std::uint8_t stage : {1,2,0x81,0x82})
    for (const std::uint8_t count : {1,2})
    for (const std::uint8_t gate : {0,1}) {
        MemoryBus bus; bus.memory = source.memory;
        bus.memory[0x310] = 0x56; bus.memory[0x318] = stage; bus.memory[0x301] = count;
        bus.memory[0x31B] = static_cast<std::uint8_t>(value);
        bus.memory[0x85] = static_cast<std::uint8_t>(value);
        bus.memory[0x108] = static_cast<std::uint8_t>(value);
        bus.memory[0x0A] = static_cast<std::uint8_t>(value*7);
        bus.memory[0x508] = gate; bus.memory[0x50A] = 0;
        compare(bus);
        expect(bus.memory[0x301] <= 6);
    }
    for (unsigned timer = 0; timer < 256; ++timer)
    for (const std::uint8_t stage : {0,0x80})
    for (const std::uint8_t gate : {0,1}) {
        MemoryBus bus; bus.memory = source.memory;
        bus.memory[0x310] = 0xD7; bus.memory[0x318] = stage;
        bus.memory[0x31B] = static_cast<std::uint8_t>(timer);
        bus.memory[0x508] = gate; bus.memory[0x50A] = 0;
        compare(bus);
    }
    for (unsigned value = 0; value < 256; ++value)
    for (const std::uint8_t stage : {1,0x81})
    for (const std::uint8_t count : {1,15}) {
        MemoryBus bus; bus.memory = source.memory;
        bus.memory[0x310] = 0xD7; bus.memory[0x318] = stage; bus.memory[0x301] = count;
        bus.memory[0x31B] = static_cast<std::uint8_t>(value);
        bus.memory[0x31C] = static_cast<std::uint8_t>(value*13);
        compare(bus);
    }
    for (unsigned value = 0; value < 256; ++value)
    for (const std::uint8_t stage : {2,0x82})
    for (const std::uint8_t type : {0x57,0xD7}) {
        MemoryBus bus; bus.memory = source.memory;
        bus.memory[0x310] = type; bus.memory[0x318] = stage;
        bus.memory[0x31B] = static_cast<std::uint8_t>(value);
        bus.memory[0x315] = (value&1) ? 7 : 8;
        compare(bus);
    }
    for (unsigned timer = 1; timer <= 8; ++timer)
    for (const std::uint8_t stage : {3,0x83}) {
        MemoryBus bus; bus.memory = source.memory;
        bus.memory[0x310] = 0xD7; bus.memory[0x318] = stage;
        bus.memory[0x31B] = static_cast<std::uint8_t>(timer);
        compare(bus);
    }
    for (unsigned timer = 0; timer < 256; ++timer)
    for (const std::uint8_t stage : {0,1,0x80,0xFF})
    for (const std::uint8_t gate : {0,1}) {
        MemoryBus bus; bus.memory = source.memory;
        bus.memory[0x310] = 0xD9; bus.memory[0x318] = stage;
        bus.memory[0x31B] = static_cast<std::uint8_t>(timer);
        bus.memory[0x508] = gate; bus.memory[0x50A] = 0;
        compare(bus);
    }
    for (unsigned value = 0; value < 256; ++value)
    for (const std::uint8_t stage : {0,1,2,0x80,0x81,0x82}) {
        MemoryBus bus; bus.memory = source.memory;
        bus.memory[0x310] = 0x58; bus.memory[0x318] = stage;
        bus.memory[0x31B] = static_cast<std::uint8_t>(value);
        bus.memory[0x38] = static_cast<std::uint8_t>(value);
        bus.memory[0x88] = static_cast<std::uint8_t>(value*11);
        compare(bus);
    }
    for (unsigned low = 0; low < 16; ++low)
    for (const std::uint8_t high : {0,0xFF}) {
        MemoryBus bus; bus.memory = source.memory;
        bus.memory[0x310] = 0x58; bus.memory[0x318] = 2; bus.memory[0x31B] = 15;
        bus.memory[0x38] = static_cast<std::uint8_t>(low); bus.memory[0x39] = high;
        compare(bus);
    }
    for (const std::uint8_t type : {0x56,0xD7,0x58,0xD9})
    for (const bool changed_image : {false,true}) {
        MemoryBus bus; bus.memory = source.memory;
        bus.memory[0x310] = type; bus.memory[0x318] = 0;
        bus.memory[0x31B] = 1;
        if (changed_image && (type == 0xD7 || type == 0xD9)) {
            const unsigned table = 0xB580 + 2*(type&0x3F);
            bus.memory[table] = bus.memory[table+1] = 0;
            // CPU RAM zero is a live image list, not an invalid ROM pointer.
            // Compare the complete update against original instructions.
            compare(bus);
            continue;
        } else {
            const unsigned table = 0xB4DC + 2*(type&0x3F);
            bus.memory[table] = bus.memory[table+1] = 0;
        }
        const auto before = bus.memory;
        SceneController scene;
        expect(!scene.advance_bank_four_maze_objects(bus));
        expect(bus.memory == before && bus.writes.empty());
    }
}

void check_maze_supply_and_indicators_rom(const char* path) {
    MemoryBus source;
    load_maze_bank(source, path); load_fixed_bank(source, path);
    for (unsigned address = 0; address < 0x800; ++address)
        source.memory[address] = static_cast<std::uint8_t>(address*23+19);
    for (unsigned slot = 0; slot < 15; ++slot) source.memory[0x310+16*slot] = 0;
    source.memory[0xFB] = 4; source.memory[0x14] = 0x20; source.memory[0x301] = 1;
    const auto compare = [](MemoryBus& bus) {
        MemoryBus reference; reference.memory = bus.memory;
        SceneController scene;
        expect(scene.advance_bank_four_maze_objects(bus));
        run_maze_fixture_rom(reference, 0xB474);
        expect(bus.memory == reference.memory && bus.writes == reference.writes &&
               bus.write_values == reference.write_values);
        MemoryBus exported; scene.export_legacy_state(exported);
        for (unsigned address = 0x310; address < 0x400; ++address)
            expect(exported.memory[address] == bus.memory[address]);
        for (const unsigned address : {0x38,0x39,0x3A,0x3B,0x508,0x51F,0x523,0x524,0x532,0x533,0x534})
            expect(exported.memory[address] == bus.memory[address]);
    };
    for (const std::uint8_t stage : {0,0x80})
    for (unsigned gate = 0; gate < 256; ++gate) {
        MemoryBus bus; bus.memory = source.memory;
        bus.memory[0x310] = 0xDB; bus.memory[0x318] = stage;
        bus.memory[0x508] = static_cast<std::uint8_t>(gate);
        compare(bus);
    }
    for (const std::uint8_t stage : {1,0x81})
    for (unsigned timer = 0; timer < 256; ++timer) {
        MemoryBus bus; bus.memory = source.memory;
        bus.memory[0x310] = 0xDB; bus.memory[0x318] = stage;
        bus.memory[0x31B] = static_cast<std::uint8_t>(timer);
        compare(bus);
    }
    for (const std::uint8_t stage : {2,0x82})
    for (unsigned value = 0; value < 256; ++value)
    for (const bool vary_queue : {false,true}) {
        MemoryBus bus; bus.memory = source.memory;
        bus.memory[0x310] = 0xDB; bus.memory[0x318] = stage;
        bus.memory[0x10D] = vary_queue ? 1 : static_cast<std::uint8_t>(value);
        bus.memory[0x6E0] = vary_queue ? static_cast<std::uint8_t>(value) : 0;
        bus.memory[0x39] = static_cast<std::uint8_t>(value);
        compare(bus);
        if ((bus.memory[0x10D]&1) != 0)
            expect(bus.memory[0x38] == 0xC8 && bus.memory[0x3A] == 0x90 && bus.memory[0x3B] == 1 &&
                   bus.memory[0x39] == value && bus.memory[0x508] == 1 && bus.memory[0x310] == 0x5B &&
                   bus.memory[0x118] == 4 && bus.memory[0x523] == 0xD0 && bus.memory[0x524] == 0xA0);
    }
    for (const std::uint8_t stage : {3,4,5,6,7,0x83,0x84,0x85,0x86,0x87})
    for (unsigned charges = 0; charges < 256; ++charges) {
        MemoryBus bus; bus.memory = source.memory;
        bus.memory[0x310] = 0x5B; bus.memory[0x318] = stage;
        bus.memory[0x51F] = static_cast<std::uint8_t>(charges);
        compare(bus);
    }
    for (const std::uint8_t type : {0xE9,0xEA,0xEB})
    for (unsigned request = 0; request < 256; ++request) {
        MemoryBus bus; bus.memory = source.memory;
        bus.memory[0x310] = type; bus.memory[0x318] = 0;
        bus.memory[0x502] = static_cast<std::uint8_t>(request);
        compare(bus);
        if (type == 0xEB && request != 0)
            expect(bus.memory[0x318] == 0);
        else
            expect(bus.memory[0x318] == 1 && bus.memory[0x311] == 0xC7 &&
                   bus.memory[0x312] == (type == 0xE9 ? 0xC0 : 0xD0));
    }
    for (const std::uint8_t type : {0xE9,0xEA,0xEB})
    for (const std::uint8_t stage : {1,0x80,0xFF})
    for (unsigned timer = 0; timer < 256; ++timer) {
        MemoryBus bus; bus.memory = source.memory;
        bus.memory[0x310] = type; bus.memory[0x318] = stage;
        bus.memory[0x31B] = static_cast<std::uint8_t>(timer);
        compare(bus);
        const auto expected_timer = static_cast<std::uint8_t>(timer+1);
        expect(bus.memory[0x311] == ((expected_timer&0x10) ? 0xF0 : 0xC7));
    }
    // Rejection is atomic even after a supported later record queues sound.
    for (const std::uint8_t type : {0xDB,0xE9,0xEA,0xEB})
    for (const bool changed_image : {false,true}) {
        MemoryBus bus; bus.memory = source.memory;
        bus.memory[0x301] = 2;
        bus.memory[0x310] = type; bus.memory[0x318] = 0;
        bus.memory[0x508] = 0; bus.memory[0x502] = 0;
        bus.memory[0x320] = 0xC2; bus.memory[0x328] = 0;
        const unsigned table = (changed_image ? 0xB580 : 0xB4DC) + 2*(type&0x3F);
        bus.memory[table] = bus.memory[table+1] = 0;
        if (changed_image) {
            // A supported handler can follow this safe RAM list even after
            // the later record has changed shared scratch and queued sound.
            compare(bus);
            continue;
        }
        const auto before = bus.memory;
        SceneController scene;
        expect(!scene.advance_bank_four_maze_objects(bus));
        expect(bus.writes.empty() && bus.memory == before);
    }
}

void check_maze_periodic_hazards_and_route_gates_rom(const char* path) {
    MemoryBus source;
    load_maze_bank(source, path); load_fixed_bank(source, path);
    for (unsigned address = 0; address < 0x800; ++address)
        source.memory[address] = static_cast<std::uint8_t>(address*29+17);
    for (unsigned slot = 0; slot < 15; ++slot) source.memory[0x310+16*slot] = 0;
    source.memory[0xFB] = 4; source.memory[0x14] = 0x20; source.memory[0x301] = 1;
    const auto compare = [](MemoryBus& bus) {
        MemoryBus reference; reference.memory = bus.memory;
        SceneController scene;
        expect(scene.advance_bank_four_maze_objects(bus));
        run_maze_fixture_rom(reference, 0xB474);
        expect(bus.memory == reference.memory && bus.writes == reference.writes &&
               bus.write_values == reference.write_values);
        MemoryBus exported; scene.export_legacy_state(exported);
        for (unsigned address = 0x310; address < 0x400; ++address)
            expect(exported.memory[address] == bus.memory[address]);
        for (const unsigned address : {0x38,0x39,0x508,0x50A,0x50C,0x502,0x523,0x524})
            expect(exported.memory[address] == bus.memory[address]);
    };
    for (const std::uint8_t type : {7,8,9,0x0B,0x0C,0x0D})
    for (unsigned movement = 0; movement < 256; ++movement)
    for (const std::uint8_t flags : {0,0x40,0x80,0xC0}) {
        MemoryBus bus; bus.memory = source.memory;
        bus.memory[0x310] = static_cast<std::uint8_t>(type|flags); bus.memory[0x318] = 0;
        bus.memory[0x72] = static_cast<std::uint8_t>(movement);
        bus.memory[0x38] = static_cast<std::uint8_t>(movement);
        bus.memory[0x39] = flags;
        compare(bus);
        expect(bus.memory[0x318] == 1);
    }
    for (const std::uint8_t type : {7,8,9,0x0B,0x0C,0x0D})
    for (const std::uint8_t stage : {1,2,0x80,0xFF})
    for (const std::uint8_t count : {1,15})
    for (unsigned timer = 0; timer < 256; ++timer) {
        MemoryBus bus; bus.memory = source.memory;
        bus.memory[0x310] = type; bus.memory[0x318] = stage; bus.memory[0x301] = count;
        bus.memory[0x31B] = static_cast<std::uint8_t>(timer);
        bus.memory[0x38] = static_cast<std::uint8_t>(timer);
        compare(bus);
        if (timer == 0xFF) {
            expect(bus.memory[0x31B] == 0x80 && bus.memory[0x301] == (count == 1 ? 2 : 15));
            if (count == 1) expect(bus.memory[0x320] == 0x53);
        }
    }
    for (const std::uint8_t type : {0xCF,0xD0})
    for (unsigned value = 0; value < 256; ++value)
    for (unsigned variant = 0; variant < 4; ++variant) {
        MemoryBus bus; bus.memory = source.memory;
        bus.memory[0x310] = type;
        bus.memory[0x318] = static_cast<std::uint8_t>(variant == 0 ? 0 : variant == 1 ? 1 : value);
        bus.memory[0x31B] = static_cast<std::uint8_t>(value);
        bus.memory[0x508] = 0; bus.memory[0x50A] = 0; bus.memory[0x50C] = 0;
        bus.memory[0x10D] = variant == 3 ? static_cast<std::uint8_t>(value) : 1;
        compare(bus);
    }
    // Direct nonzero stage classification (no aliases), every input byte,
    // and full-byte gate increment including $FF -> zero.
    for (const std::uint8_t type : {0xCF,0xD0})
    for (unsigned value = 0; value < 256; ++value)
    for (const bool input_variation : {false,true}) {
        MemoryBus bus; bus.memory = source.memory;
        bus.memory[0x310] = type; bus.memory[0x318] = 0x80;
        bus.memory[0x508] = 1;
        bus.memory[type == 0xCF ? 0x50A : 0x50C] = static_cast<std::uint8_t>(value);
        bus.memory[0x10D] = input_variation ? static_cast<std::uint8_t>(value) : 1;
        compare(bus);
        const bool accepted = (bus.memory[0x10D]&1) != 0;
        expect(bus.memory[0x301] == (accepted ? 0 : 1));
        if (accepted) expect(bus.memory[type == 0xCF ? 0x50A : 0x50C] == static_cast<std::uint8_t>(value+1));
    }
    for (const std::uint8_t type : {0xCF,0xD0})
    for (const unsigned gate_address : {0x508u,0x50Au,0x50Cu})
    for (unsigned value = 0; value < 256; ++value) {
        MemoryBus bus; bus.memory = source.memory;
        bus.memory[0x310] = type; bus.memory[0x318] = 0;
        bus.memory[0x508] = bus.memory[0x50A] = bus.memory[0x50C] = 0;
        bus.memory[gate_address] = static_cast<std::uint8_t>(value);
        compare(bus);
    }
    for (const std::uint8_t type : {7,8,9,0x0B,0x0C,0x0D,0x0F,0x10}) {
        MemoryBus bus; bus.memory = source.memory;
        bus.memory[0x301] = 2;
        bus.memory[0x310] = type; bus.memory[0x318] = 0;
        bus.memory[0x320] = 0xC2; bus.memory[0x328] = 0;
        const unsigned table = 0xB4DC + 2*type;
        bus.memory[table] = bus.memory[table+1] = 0;
        const auto before = bus.memory;
        SceneController scene;
        expect(!scene.advance_bank_four_maze_objects(bus));
        expect(bus.memory == before && bus.writes.empty());
    }
}

void check_maze_multi_stage_opponent_rom(const char* path) {
    MemoryBus source;
    load_maze_bank(source, path); load_fixed_bank(source, path);
    for (unsigned address = 0; address < 0x800; ++address)
        source.memory[address] = static_cast<std::uint8_t>(address*31+5);
    source.memory[0xFB] = 4; source.memory[0x14] = 0x20; source.memory[0x301] = 1;
    source.memory[0x309] = 0;
    const auto compare = [](MemoryBus& bus) {
        MemoryBus reference; reference.memory = bus.memory;
        const auto type = bus.memory[0x310], stage = bus.memory[0x318], timer = bus.memory[0x31B];
        SceneController scene;
        if (!scene.advance_bank_four_maze_objects(bus))
            throw std::runtime_error("opponent rejected type/stage/timer " + std::to_string(type)+"/"+
                std::to_string(stage)+"/"+std::to_string(timer));
        run_maze_fixture_rom(reference, 0xB474);
        if (bus.memory != reference.memory || bus.writes != reference.writes ||
            bus.write_values != reference.write_values) {
            unsigned first = 0;
            while (first < 65536 && bus.memory[first] == reference.memory[first]) ++first;
            throw std::runtime_error("opponent ROM differs type/stage/timer/address " + std::to_string(type)+"/"+
                std::to_string(stage)+"/"+std::to_string(timer)+"/"+std::to_string(first));
        }
        MemoryBus exported; scene.export_legacy_state(exported);
        for (unsigned address = 0x310; address < 0x400; ++address)
            expect(exported.memory[address] == bus.memory[address]);
        for (const unsigned address : {0x38,0x39,0x3A,0x3B,0x508,0x509,0x50D,0x51C,0x51E})
            expect(exported.memory[address] == bus.memory[address]);
        SceneController restored; restored.restore(scene.snapshot());
        MemoryBus saved; restored.export_legacy_state(saved);
        for (const unsigned address : {0x300,0x303,0x304,0x305,0x308,0x309,0x30A,0x30B,0x30D,0x30E})
            expect(saved.memory[address] == bus.memory[address]);
    };
    for (unsigned stage = 0; stage < 23; ++stage)
    for (const unsigned alias : {0u,0x80u})
    for (unsigned timer = 0; timer < 256; ++timer) {
        MemoryBus bus; bus.memory = source.memory;
        bus.memory[0x310] = 0xCA; bus.memory[0x318] = static_cast<std::uint8_t>(stage+alias);
        bus.memory[0x31B] = static_cast<std::uint8_t>(timer);
        bus.memory[0x319] = 0x40; bus.memory[0x31E] = static_cast<std::uint8_t>(timer);
        bus.memory[0x315] = 0; bus.memory[0x312] = (timer&1) ? 0 : 0x80;
        bus.memory[0x88] = static_cast<std::uint8_t>(timer*3); bus.memory[0x89] = static_cast<std::uint8_t>(timer*7);
        compare(bus);
    }
    for (const std::uint8_t stage : {1,2,3,4,5,7,8,9,10,11,12,14,15,16,17,18,20,22})
    for (const unsigned alias : {0u,0x80u})
    for (unsigned hits = 0; hits < 256; ++hits) {
        MemoryBus bus; bus.memory = source.memory;
        bus.memory[0x310] = 0xCA; bus.memory[0x318] = static_cast<std::uint8_t>(stage+alias);
        bus.memory[0x31B] = 3; bus.memory[0x319] = 0xC0;
        bus.memory[0x31E] = static_cast<std::uint8_t>(hits); bus.memory[0x315] = 0;
        compare(bus);
        expect((bus.memory[0x319]&0x80) == 0 && bus.memory[0x31E] == static_cast<std::uint8_t>(hits-1));
    }
    for (const std::uint8_t type : {0xE7,0xE8})
    for (const std::uint8_t completion : {0,1,0xFF})
    for (const std::uint8_t variant : {0,1,0xFF})
    for (const std::uint8_t x : {0,0x80})
    for (const std::uint8_t stage : {0,1,0x80,0x81,20,22})
    for (const std::uint8_t timer : {0,1,0xFF}) {
        MemoryBus bus; bus.memory = source.memory;
        bus.memory[0x310] = type; bus.memory[0x318] = stage; bus.memory[0x31B] = timer;
        bus.memory[0x312] = x; bus.memory[0x315] = 0; bus.memory[0x319] = 0x40;
        bus.memory[0x509] = bus.memory[0x50D] = completion;
        bus.memory[0x51C] = bus.memory[0x51E] = variant;
        compare(bus);
    }
    // Victory must preserve low-byte health saturation, high-byte health,
    // wrapped ammo reward arithmetic, and command-one queue overflow.
    for (unsigned value = 0; value < 256; ++value)
    for (const std::uint8_t variant : {0,1}) {
        MemoryBus bus; bus.memory = source.memory;
        bus.memory[0x310] = 0xCA; bus.memory[0x318] = 20; bus.memory[0x319] = 0;
        bus.memory[0x38] = bus.memory[0x3A] = static_cast<std::uint8_t>(value);
        bus.memory[0x3B] = static_cast<std::uint8_t>(value);
        bus.memory[0x6E0] = static_cast<std::uint8_t>(value);
        bus.memory[0x51E] = variant;
        compare(bus);
    }
    // Removal changes the shared pointer before the unconditional hit
    // tail: it can hit the preceding record, which is updated again later.
    for (const std::uint8_t hits : {0,1,2,0xFF}) {
        MemoryBus bus; bus.memory = source.memory;
        bus.memory[0x301] = 2;
        bus.memory[0x310] = bus.memory[0x320] = 0xCA;
        bus.memory[0x318] = 1; bus.memory[0x31B] = 5;
        bus.memory[0x319] = 0xC0; bus.memory[0x31E] = hits; bus.memory[0x315] = 0;
        bus.memory[0x328] = 21; bus.memory[0x32B] = 0x1E; bus.memory[0x329] = 0;
        compare(bus);
    }
    for (const std::uint8_t type : {0xCA,0xE7,0xE8})
    for (unsigned reason = 0; reason < 3; ++reason) {
        MemoryBus bus; bus.memory = source.memory;
        bus.memory[0x310] = type; bus.memory[0x318] = 0; bus.memory[0x312] = 0;
        bus.memory[0x509] = bus.memory[0x50D] = 0;
        if (reason == 0) bus.memory[0xB4DC + 2*(type&0x3F)] = 0;
        if (reason == 1) bus.memory[0xAA1A] = 0;
        if (reason == 2) { bus.memory[0xB594] = 0; bus.memory[0xB595] = 0x20; }
        const auto before = bus.memory;
        SceneController scene;
        expect(!scene.advance_bank_four_maze_objects(bus));
        expect(bus.memory == before && bus.writes.empty());
    }
    // Slot-zero removal makes the unconditional hit tail address $0300.
    // Exercise every hit-count byte (including wrap), retained type flags,
    // and OAM carry boundaries against the complete original object pass.
    for (const std::uint8_t type : {0,3,6,10})
    for (const unsigned alias : {0u,0x80u})
    for (unsigned hits = 0; hits < 256; ++hits)
    for (const std::uint8_t oam : {0,0xE0,0xFC,0xFF}) {
        MemoryBus bus; bus.memory = source.memory;
        bus.memory[0x310] = 0xCA; bus.memory[0x318] = 21 + alias;
        bus.memory[0x31B] = 0x1E;
        bus.memory[0x300] = type | ((hits & 3) << 6);
        bus.memory[0x303] = oam;
        bus.memory[0x309] = 0x80 | (hits & 0x7F);
        bus.memory[0x30A] = static_cast<std::uint8_t>(hits ^ 0x55);
        bus.memory[0x30E] = static_cast<std::uint8_t>(hits);
        compare(bus);
    }
    for (const bool ram_image : {false,true}) {
        MemoryBus bus; bus.memory = source.memory;
        bus.memory[0x310] = 0xCA; bus.memory[0x318] = 21;
        bus.memory[0x31B] = 0x1E; bus.memory[0x309] = 0x80;
        bus.memory[0x300] = 3; bus.memory[0x30E] = 1;
        const auto list = unsigned(bus.memory[0xB586]) | (unsigned(bus.memory[0xB587]) << 8);
        if (ram_image) bus.memory[list+12] = bus.memory[list+13] = 0;
        else { bus.memory[0xB586] = 0; bus.memory[0xB587] = 0x20; }
        if (ram_image) {
            // Post-removal header selection can read an image at RAM zero.
            compare(bus);
            continue;
        }
        const auto before = bus.memory;
        SceneController scene;
        expect(!scene.advance_bank_four_maze_objects(bus));
        expect(bus.memory == before && bus.writes.empty());
    }
}

void check_maze_diving_enemy_rom(const char* path) {
    MemoryBus source;
    load_maze_bank(source, path); load_fixed_bank(source, path);
    for (unsigned address = 0; address < 0x800; ++address)
        source.memory[address] = static_cast<std::uint8_t>(address*37+9);
    source.memory[0xFB] = 4; source.memory[0x14] = 0x20; source.memory[0x301] = 1;
    source.memory[0x309] = 0;
    const auto compare = [](MemoryBus& bus) {
        MemoryBus reference; reference.memory = bus.memory;
        const auto stage = bus.memory[0x318], timer = bus.memory[0x31B];
        SceneController scene;
        if (!scene.advance_bank_four_maze_objects(bus))
            throw std::runtime_error("diving enemy rejected stage/timer " + std::to_string(stage)+"/"+std::to_string(timer));
        run_maze_fixture_rom(reference, 0xB474);
        if (bus.memory != reference.memory || bus.writes != reference.writes || bus.write_values != reference.write_values)
            throw std::runtime_error("diving enemy ROM differs stage/timer " + std::to_string(stage)+"/"+std::to_string(timer));
        MemoryBus exported; scene.export_legacy_state(exported);
        for (unsigned address = 0x310; address < 0x400; ++address)
            expect(exported.memory[address] == bus.memory[address]);
        for (const unsigned address : {0x38,0x39,0x3A,0x3B,0x84,0x85,0x108})
            expect(exported.memory[address] == bus.memory[address]);
        SceneController restored; restored.restore(scene.snapshot());
        MemoryBus saved; restored.export_legacy_state(saved);
        for (const unsigned address : {0x300,0x303,0x304,0x305,0x308,0x309,0x30A,0x30B,0x30D,0x30E})
            expect(saved.memory[address] == bus.memory[address]);
    };
    for (unsigned selector = 0; selector < 256; ++selector)
    for (const std::uint8_t phase : {0,0xFF})
    for (const std::uint8_t cursor : {0,31})
    for (const std::uint8_t x : {0,0x80})
    for (const std::uint8_t busy : {0,1}) {
        MemoryBus bus; bus.memory = source.memory;
        bus.memory[0x310] = 0xC6; bus.memory[0x318] = 0;
        bus.memory[0x312] = x; bus.memory[0x84] = busy;
        bus.memory[0x85] = phase; bus.memory[0x108] = cursor;
        bus.memory[0x501] = static_cast<std::uint8_t>(selector);
        compare(bus);
        expect(bus.memory[0x301] == (x == 0 && busy != 0 ? 0 : 1));
    }
    for (unsigned stage = 1; stage <= 7; ++stage)
    for (const unsigned alias : {0u,0x80u})
    for (unsigned value = 0; value < 256; ++value) {
        MemoryBus bus; bus.memory = source.memory;
        bus.memory[0x310] = 0xC6; bus.memory[0x318] = static_cast<std::uint8_t>(stage+alias);
        bus.memory[0x31B] = static_cast<std::uint8_t>(value);
        bus.memory[0x319] = 0x40; bus.memory[0x315] = stage == 7 ? 4 : 0;
        bus.memory[0x311] = static_cast<std::uint8_t>(value*3);
        bus.memory[0x31E] = static_cast<std::uint8_t>(value);
        bus.memory[0x38] = static_cast<std::uint8_t>(value);
        compare(bus);
    }
    for (unsigned stage = 1; stage <= 6; ++stage)
    for (unsigned flags = 0; flags < 256; ++flags) {
        MemoryBus bus; bus.memory = source.memory;
        bus.memory[0x310] = 0xC6; bus.memory[0x318] = static_cast<std::uint8_t>(stage);
        bus.memory[0x31B] = 2; bus.memory[0x319] = static_cast<std::uint8_t>(flags);
        bus.memory[0x315] = 0;
        bus.memory[0x38] = bus.memory[0x3A] = bus.memory[0x3B] = static_cast<std::uint8_t>(flags);
        compare(bus);
        if ((flags&0x80) != 0)
            expect(bus.memory[0x318] == 7 && bus.memory[0x319] == (flags&0x1F) &&
                   bus.memory[0x31B] == 0 && bus.memory[0x31D] == 0xFF);
    }
    for (unsigned value = 0; value < 256; ++value) {
        MemoryBus bus; bus.memory = source.memory;
        bus.memory[0x310] = 0xC6; bus.memory[0x318] = 1;
        bus.memory[0x31B] = 1; bus.memory[0x315] = 0; bus.memory[0x319] = 0;
        bus.memory[0x313] = static_cast<std::uint8_t>(value);
        bus.memory[0x6E0] = static_cast<std::uint8_t>(value);
        compare(bus);
    }
    for (const std::uint8_t flags : {0x40,0xC0})
    for (const std::uint8_t count : {1,15}) {
        MemoryBus bus; bus.memory = source.memory;
        bus.memory[0x301] = count;
        for (unsigned i = 0; i < count; ++i) bus.memory[0x310+16*i] = 0;
        bus.memory[0x310] = 0xC6; bus.memory[0x318] = 6;
        bus.memory[0x31B] = 1; bus.memory[0x315] = 3; bus.memory[0x319] = flags;
        compare(bus);
    }
    MemoryBus preceding; preceding.memory = source.memory;
    preceding.memory[0x301] = 2;
    preceding.memory[0x310] = preceding.memory[0x320] = 0xC6;
    preceding.memory[0x318] = 1; preceding.memory[0x31B] = 5;
    preceding.memory[0x319] = 0xC0; preceding.memory[0x315] = 0;
    preceding.memory[0x328] = 7; preceding.memory[0x32B] = 0x1E;
    compare(preceding);
    for (const std::uint8_t type : {0,3,6,10})
    for (const unsigned removal : {0u,1u})
    for (unsigned flags = 0; flags < 256; ++flags)
    for (const std::uint8_t oam : {0,0xE0,0xFC,0xFF}) {
        MemoryBus bus; bus.memory = source.memory;
        bus.memory[0x310] = 0xC6; bus.memory[0x318] = removal == 0 ? 0 : 7;
        bus.memory[0x312] = 0; bus.memory[0x84] = 1;
        bus.memory[0x31B] = 0x1E;
        bus.memory[0x300] = type | ((flags & 3) << 6);
        bus.memory[0x303] = oam; bus.memory[0x309] = static_cast<std::uint8_t>(flags);
        bus.memory[0x30A] = static_cast<std::uint8_t>(flags ^ 0x55);
        compare(bus);
    }
    for (const bool ram_image : {false,true}) {
        MemoryBus bus; bus.memory = source.memory;
        bus.memory[0x310] = 0xC6; bus.memory[0x318] = 7;
        bus.memory[0x31B] = 0x1E; bus.memory[0x309] = 0x80; bus.memory[0x300] = 3;
        const auto list = unsigned(bus.memory[0xB586]) | (unsigned(bus.memory[0xB587]) << 8);
        if (ram_image) bus.memory[list+8] = bus.memory[list+9] = 0;
        else { bus.memory[0xB586] = 0; bus.memory[0xB587] = 0x20; }
        if (ram_image) {
            // Post-removal header selection can read an image at RAM zero.
            compare(bus);
            continue;
        }
        const auto before = bus.memory;
        SceneController scene;
        expect(!scene.advance_bank_four_maze_objects(bus));
        expect(bus.memory == before && bus.writes.empty());
    }
    for (unsigned reason = 0; reason < 3; ++reason) {
        MemoryBus bus; bus.memory = source.memory;
        bus.memory[0x310] = 0xC6; bus.memory[0x318] = 0;
        bus.memory[0x312] = 0x80;
        if (reason == 0) bus.memory[0xB4E8] = 0;
        if (reason == 1) bus.memory[0xA8A7] = 0;
        if (reason == 2) { bus.memory[0xB58C] = 0; bus.memory[0xB58D] = 0x20; }
        const auto before = bus.memory;
        SceneController scene;
        expect(!scene.advance_bank_four_maze_objects(bus));
        expect(bus.memory == before && bus.writes.empty());
    }
}

void check_maze_text_interaction_rom(const char* path) {
    MemoryBus source;
    load_maze_bank(source, path); load_fixed_bank(source, path);
    for (unsigned address = 0; address < 0x800; ++address)
        source.memory[address] = static_cast<std::uint8_t>(address*41+13);
    for (unsigned slot = 0; slot < 15; ++slot) source.memory[0x310+16*slot] = 0;
    source.memory[0xFB] = 4; source.memory[0x14] = 0x20; source.memory[0x301] = 1;
    const auto compare = [](MemoryBus& bus) {
        MemoryBus reference; reference.memory = bus.memory;
        const auto stage = bus.memory[0x318], timer = bus.memory[0x31B];
        SceneController scene;
        expect(scene.advance_bank_four_maze_objects(bus));
        run_maze_fixture_rom(reference, 0xB474);
        if (bus.memory != reference.memory || bus.writes != reference.writes || bus.write_values != reference.write_values)
            throw std::runtime_error("text interaction differs at stage/timer " +
                std::to_string(stage)+"/"+std::to_string(timer));
        MemoryBus exported; scene.export_legacy_state(exported);
        for (unsigned address = 0x310; address < 0x400; ++address)
            expect(exported.memory[address] == bus.memory[address]);
        for (const unsigned address : {0,1,5,6,0x50B,0x502,0xFA})
            if (exported.memory[address] != bus.memory[address])
                throw std::runtime_error("text snapshot differs at decimal address " + std::to_string(address) +
                    " stage/timer " + std::to_string(stage)+"/"+std::to_string(timer));
    };
    for (unsigned value = 0; value < 256; ++value)
    for (const unsigned alias : {0u,0x80u}) {
        MemoryBus bus; bus.memory = source.memory;
        bus.memory[0x310] = 0xE6; bus.memory[0x318] = static_cast<std::uint8_t>(alias);
        bus.memory[0x50B] = static_cast<std::uint8_t>(value);
        compare(bus);
    }
    for (unsigned stage = 1; stage <= 6; ++stage)
    for (const unsigned alias : {0u,0x80u})
    for (unsigned value = 0; value < 256; ++value) {
        MemoryBus bus; bus.memory = source.memory;
        bus.memory[0x310] = 0xE6; bus.memory[0x318] = static_cast<std::uint8_t>(stage+alias);
        bus.memory[0x31B] = static_cast<std::uint8_t>(value);
        bus.memory[0x10D] = static_cast<std::uint8_t>(value);
        bus.memory[0x50B] = static_cast<std::uint8_t>(value);
        bus.memory[0xFA] = static_cast<std::uint8_t>(value);
        compare(bus);
    }
    // Blink without closing: all timer bytes independently of the B input.
    for (unsigned timer = 0; timer < 256; ++timer)
    for (const std::uint8_t stage : {4,0x84}) {
        MemoryBus bus; bus.memory = source.memory;
        bus.memory[0x310] = 0x66; bus.memory[0x318] = stage;
        bus.memory[0x31B] = static_cast<std::uint8_t>(timer); bus.memory[0x10D] = 0;
        compare(bus);
        const auto incremented = static_cast<std::uint8_t>(timer+1);
        expect(bus.memory[0x54D] == ((incremented&0x40) ? 0x81 : 0xFF));
    }
    for (unsigned reason = 0; reason < 4; ++reason) {
        MemoryBus bus; bus.memory = source.memory;
        bus.memory[0x310] = 0xE6; bus.memory[0x318] = 3;
        if (reason == 0) bus.memory[0xB528] = 0;
        if (reason == 1) bus.memory[0xACD7] = 0;
        if (reason == 2) { bus.memory[0xAD36] = 7; bus.memory[0xAD37] = 0x20; }
        if (reason == 3) { bus.memory[0x318] = 0; bus.memory[0x50B] = 0; bus.memory[0xB5CC] = 0; bus.memory[0xB5CD] = 0x20; }
        const auto before = bus.memory;
        SceneController scene;
        expect(!scene.advance_bank_four_maze_objects(bus));
        expect(bus.writes.empty() && bus.memory == before && bus.ppu_status_reads == 0 && bus.ppu_data_reads == 0);
    }
}

void check_maze_visual_event_stages_rom(const char* path) {
    MemoryBus source;
    load_maze_bank(source, path); load_fixed_bank(source, path);
    for (unsigned address = 0; address < 0x800; ++address)
        source.memory[address] = static_cast<std::uint8_t>(address*43+7);
    source.memory[0xFB] = 4; source.memory[0x14] = 0x20; source.memory[0x301] = 1;
    const auto compare = [](MemoryBus& bus) {
        MemoryBus reference; reference.memory = bus.memory;
        const auto type = bus.memory[0x310], stage = bus.memory[0x318], timer = bus.memory[0x31B];
        SceneController scene;
        expect(scene.advance_bank_four_maze_objects(bus));
        run_maze_fixture_rom(reference, 0xB474);
        if (bus.memory != reference.memory || bus.writes != reference.writes || bus.write_values != reference.write_values)
            throw std::runtime_error("visual event ROM differs type/stage/timer " +
                std::to_string(type)+"/"+std::to_string(stage)+"/"+std::to_string(timer));
        MemoryBus exported; scene.export_legacy_state(exported);
        for (unsigned address = 0x310; address < 0x400; ++address)
            expect(exported.memory[address] == bus.memory[address]);
        for (unsigned address = 0x526; address < 0x58F; ++address)
            expect(exported.memory[address] == bus.memory[address]);
        expect(exported.memory[0xFC] == bus.memory[0xFC] && exported.memory[0x80] == bus.memory[0x80]);
    };
    for (const std::uint8_t type : {0x45,0x5A}) {
        const unsigned count = type == 0x45 ? 12 : 17;
        for (unsigned stage = 0; stage < count; ++stage) {
            if (stage == 8 || (type == 0x5A && stage == 13)) continue;
            for (const unsigned alias : {0u,0x80u})
            for (unsigned value = 0; value < 256; ++value) {
                MemoryBus bus; bus.memory = source.memory;
                bus.memory[0x310] = type; bus.memory[0x318] = static_cast<std::uint8_t>(stage+alias);
                bus.memory[0x31B] = static_cast<std::uint8_t>(value);
                bus.memory[0x31D] = static_cast<std::uint8_t>(value*13);
                bus.memory[0x31E] = static_cast<std::uint8_t>(value*7);
                bus.memory[0xFC] = static_cast<std::uint8_t>(value);
                bus.memory[0x51A] = static_cast<std::uint8_t>(value&3);
                bus.memory[0x6E0] = static_cast<std::uint8_t>(value);
                compare(bus);
            }
        }
    }
    // The accelerated scroll's byte carry, cap, and scroll threshold are
    // varied independently rather than only along the coupled timer cases.
    for (unsigned value = 0; value < 256; ++value)
    for (const std::uint8_t scroll : {0,1,0xEF,0xF0,0xFF})
    for (const std::uint8_t step : {0,1,7,8,0xFF}) {
        MemoryBus bus; bus.memory = source.memory;
        bus.memory[0x310] = 0x45; bus.memory[0x318] = 6;
        bus.memory[0xFC] = scroll; bus.memory[0x31D] = static_cast<std::uint8_t>(value); bus.memory[0x31E] = step;
        compare(bus);
    }
    for (unsigned mismatch = 0; mismatch <= 7; ++mismatch)
    for (const std::uint8_t stage : {0,1,2,3,4,5,6,7,9,10,11}) {
        MemoryBus bus; bus.memory = source.memory;
        bus.memory[0x310] = 0x6C; bus.memory[0x318] = stage;
        bus.memory[0x51A] = 0;
        for (unsigned i = 0; i < 7; ++i) bus.memory[0x73+i] = source.memory[0xB382+i];
        if (mismatch != 7) bus.memory[0x73+mismatch] ^= 1;
        compare(bus);
    }
    for (unsigned selector = 0; selector < 18; ++selector)
    for (const unsigned alias : {0u,0x80u})
    for (const std::uint8_t x : {0,1,7,0xFF})
    for (const std::uint8_t y : {0,1,7,0xFF}) {
        MemoryBus bus, reference; bus.memory = source.memory;
        bus.memory[0x501] = static_cast<std::uint8_t>(selector+alias);
        bus.memory[0x518] = x; bus.memory[0x519] = y;
        reference.memory = bus.memory;
        MazeRoomManager maze; maze.import_legacy_state(bus);
        expect(maze.apply_visual_event_destination(bus));
        run_maze_fixture_rom(reference, 0xA70F);
        expect(bus.memory == reference.memory && bus.writes == reference.writes && bus.write_values == reference.write_values);
    }
    // Rebuild stages stay explicit fallbacks; malformed words and facing
    // reject before sound, queued packets, palette writes or input.
    for (unsigned reason = 0; reason < 6; ++reason) {
        MemoryBus bus; bus.memory = source.memory;
        bus.memory[0x310] = 0x45; bus.memory[0x318] = 0;
        if (reason == 0) bus.memory[0xB4E6] = bus.memory[0xB4E7] = 0;
        if (reason == 1) bus.memory[0xA539] = 0;
        if (reason == 2) bus.memory[0x318] = 8;
        if (reason == 3) { bus.memory[0x310] = 0x5A; bus.memory[0x318] = 8; }
        if (reason == 4) { bus.memory[0x310] = 0x5A; bus.memory[0x318] = 13; }
        if (reason == 5) { bus.memory[0x318] = 7; bus.memory[0x51A] = 4; }
        const auto before = bus.memory;
        SceneController scene;
        expect(!scene.advance_bank_four_maze_objects(bus));
        expect(bus.writes.empty() && bus.memory == before);
    }
}

void check_maze_visual_rebuild_bodies_rom(const char* path) {
    // $9963's graphics/audio composition has separate integration coverage.
    // Here replace only that callee with RTS in both memories; execute the
    // actual enclosing ROM, map sampling, descriptors, and recursive uploads.
    struct RebuiltView final : MazeViewServices {
        unsigned count = 0;
        bool rebuild(BootBus&, MazeRoomManager&, AudioSequenceManager&) override {
            ++count; return true;
        }
    };
    for (const std::uint8_t type : {0x45,0x5A,0x6C})
    for (const unsigned stage : {8u,13u}) {
        if (stage == 13 && type != 0x5A) continue;
        for (const unsigned alias : {0u,0x80u})
        for (unsigned selector = 0; selector < (type == 0x5A && stage == 8 ? 17u : 18u); ++selector)
        for (unsigned facing = 0; facing < 4; ++facing)
        for (const std::uint8_t position : {0,3}) {
            MemoryBus native, reference;
            load_maze_bank(native, path); load_fixed_bank(native, path);
            native.memory[0xFB] = 4; native.memory[0x14] = 0x20;
            native.memory[0x501] = static_cast<std::uint8_t>(selector);
            native.memory[0x518] = native.memory[0x519] = position;
            native.memory[0x51A] = static_cast<std::uint8_t>(facing);
            native.memory[0x51F] = 3;
            MazeRoomManager maze; maze.import_legacy_state(native);
            maze.reload_room_descriptor(native);
            native.memory[0x301] = 1; native.memory[0x310] = type;
            native.memory[0x318] = static_cast<std::uint8_t>(stage+alias);
            native.memory[0x520] = 0x20; native.memory[0x522] = 0xC1; native.memory[0x525] = 0x60;
            for (unsigned i = 0; i < 7; ++i) native.memory[0x73+i] = native.memory[0xB382+i];
            for (unsigned i = 0x200; i < 0x300; ++i) native.memory[i] = static_cast<std::uint8_t>(i*13+7);
            native.writes.clear(); native.write_values.clear();
            reference.memory = native.memory;
            reference.memory[0x9963] = 0x60;
            maze.import_legacy_state(native);
            AudioSequenceManager audio; audio.import_legacy_state(native);
            SpriteMotionManager sprites; sprites.import_legacy_state(native);
            GameplayVitalsManager vitals; vitals.import_legacy_state(native);
            RebuiltView views;
            if (!maze.advance_objects(native, audio, sprites, vitals, 0, 0x0B, &views))
                throw std::runtime_error("visual rebuild body rejected type/selector " + std::to_string(type)+"/"+std::to_string(selector));
            run_maze_fixture_rom(reference, 0xB474);
            reference.memory[0x9963] = native.memory[0x9963];
            if (native.memory != reference.memory || native.writes != reference.writes || native.write_values != reference.write_values) {
                unsigned address = 0, index = 0;
                while (address < 65536 && native.memory[address] == reference.memory[address]) ++address;
                while (index < native.writes.size() && index < reference.writes.size() &&
                    native.writes[index] == reference.writes[index] && native.write_values[index] == reference.write_values[index]) ++index;
                throw std::runtime_error("visual rebuild ROM mismatch type/selector/facing " + std::to_string(type)+"/"+std::to_string(selector)+"/"+std::to_string(facing)+
                    " first address/write " + std::to_string(address)+"/"+std::to_string(index)+
                    (address < 65536 ? " native/reference " + std::to_string(native.memory[address])+"/"+std::to_string(reference.memory[address]) : ""));
            }
            expect(views.count == 1);
            MemoryBus exported; maze.export_legacy_state(exported);
            for (unsigned address = 0x310; address < 0x58F; ++address)
                if ((address < 0x400 || address >= 0x500) && exported.memory[address] != native.memory[address])
                    throw std::runtime_error("visual rebuild snapshot mismatch address " + std::to_string(address));
        }
    }
}

void check_maze_edge_and_common_rom_flow(const char* path) {
    for (unsigned scenario = 0; scenario < 16; ++scenario) {
        MemoryBus native, reference;
        load_maze_bank(native, path);
        native.memory[0x9B] = scenario == 0 ? 1 : 0;
        native.memory[0x9C] = (scenario & 1) != 0;
        native.memory[0xA0] = (scenario & 2) != 0;
        native.memory[0xA4] = (scenario & 2) != 0;
        native.memory[0xA1] = (scenario & 4) != 0;
        native.memory[0xA5] = (scenario & 4) != 0;
        native.memory[0xA7] = (scenario & 8) != 0;
        reference.memory = native.memory;
        MazeRoomManager maze;
        maze.import_legacy_state(native);
        maze.upload_view_edge_details(native);
        run_maze_fixture_rom(reference, 0x9F2F);
        expect(native.memory == reference.memory && native.writes == reference.writes &&
               native.write_values == reference.write_values);
        for (const auto address : native.writes)
            expect(address != 0xFFFF); // RTS prevents entry into $9F7C.
    }
    for (unsigned facing = 0; facing < 4; ++facing) {
        MappedMazeBus native, reference;
        load_maze_and_bank_five(native, path);
        load_fixed_bank(native, path);
        native.memory[0xFB] = 4;
        native.memory[0x051A] = static_cast<std::uint8_t>(facing);
        reference.memory = native.memory;
        reference.maze_bank = native.maze_bank;
        reference.bank_five = native.bank_five;
        MazeRoomManager maze;
        maze.import_legacy_state(native);
        expect(maze.supports_native_common_graphics(native));
        maze.upload_view_common_graphics(native);
        run_maze_fixture_rom(reference, 0x9F7C);
        expect(native.memory == reference.memory && native.writes == reference.writes &&
               native.values == reference.values && native.mapped_bank == reference.mapped_bank);
        std::vector<std::uint8_t> returns, serial;
        for (unsigned i = 0; i < native.writes.size(); ++i) {
            if (native.writes[i] == 5 && native.values[i] != 0x20)
                returns.push_back(native.values[i]);
            if (native.writes[i] == 0xFFFF) serial.push_back(native.values[i]);
        }
        expect((returns == std::vector<std::uint8_t>{0x82,
            static_cast<std::uint8_t>((facing & 2) == 0 ? 0x8E : 0x94)}));
        expect((serial == std::vector<std::uint8_t>{5,2,1,0,0,4,2,1,0,0}));
        expect(native.mapped_bank == 4 && native.memory[0xFB] == 4 &&
               maze.state().view_bank_program_written);
        MemoryBus exported;
        maze.export_legacy_state(exported);
        for (unsigned address = 0; address < 11; ++address)
            expect(exported.memory[address] == native.memory[address]);
    }
    for (const std::uint8_t count : {0,1,15,16,255}) {
        MemoryBus native, reference;
        load_maze_bank(native, path);
        for (unsigned offset = 0; offset < 256; ++offset)
            native.memory[0x0300 + offset] = static_cast<std::uint8_t>(0x41 + offset);
        native.memory[0x0301] = count;
        reference.memory = native.memory;
        MazeRoomManager maze;
        maze.import_legacy_state(native);
        maze.clear_view_objects(native);
        run_maze_fixture_rom(reference, 0x86D1);
        expect(native.memory == reference.memory && native.writes == reference.writes &&
               native.write_values == reference.write_values);
        expect(native.writes.size() == 241 && native.writes[0] == 0x0301 &&
               native.writes[1] == 0x0310 && native.writes.back() == 0x03FF);
        expect(native.memory[0x0300] == 0x41 && native.memory[0x0302] == 0x43 &&
               maze.state().active_object_count == 0);
        MemoryBus exported;
        maze.export_legacy_state(exported);
        for (const unsigned address : {0x0300,0x0301,0x0302,0x0308,0x0309,0x030A})
            expect(exported.memory[address] == native.memory[address]);
        for (unsigned address = 0x0310; address < 0x0400; ++address)
            expect(exported.memory[address] == native.memory[address]);
    }
}

void check_maze_frame_0d(const char* path) {
    const auto prepare = [path](MappedMazeBus& bus, std::uint8_t facing) {
        load_maze_and_bank_five(bus, path);
        load_fixed_bank(bus, path);
        bus.memory[0x00FB] = 4;
        bus.memory[0x0014] = 0x20;
        bus.memory[0x00FF] = 0xB0;
        bus.memory[0x00FE] = 6;
        bus.memory[0x00FD] = 0xAB;
        bus.memory[0x00FC] = 0xCD;
        bus.memory[0x0500] = 0x0D;
        bus.memory[0x0501] = 0x0E;
        bus.memory[0x051A] = facing;
        bus.memory[0x0300] = 3;
        bus.memory[0x0301] = 15;
        for (unsigned address = 0x0310; address < 0x0400; ++address)
            bus.memory[address] = 0xAA;
    };
    for (std::uint8_t facing = 0; facing < 4; ++facing) {
        MappedMazeBus bus;
        prepare(bus, facing);
        SceneController scene;
        UnexpectedGameplayCall callbacks;
        FixedInput input;
        expect((facing & 1) == 0 ? scene.advance_bank_four_maze_frame(bus, &input) :
                                  scene.advance_bank_four_maze_frame(bus, callbacks, &input));
        expect(callbacks.count == 0 && input.samples == 0 && bus.memory[0x0500] == 0x0E &&
               bus.memory[0x0301] == 0 && bus.memory[0x0300] == 3 &&
               bus.memory[0x0502] == 5 && bus.memory[0x00FD] == 0 && bus.memory[0x00FC] == 0);
        for (unsigned address = 0x0310; address < 0x0400; ++address)
            expect(bus.memory[address] == 0);
        for (unsigned address = 0x0220; address < 0x02E0; ++address)
            expect(bus.memory[address] == 0xF0); // $C309 clears its selected OAM span.
        // Preserve the increment bit left by the resource stream. Only
        // nametable bit one changes after the hardware scroll restore.
        expect((bus.memory[0x00FF] & 2) != 0 &&
               bus.memory[0x2000] == (bus.memory[0x00FF] & 0xFD));
        expect(bus.mapped_bank == 4 && bus.memory[0x00FB] == 4 &&
               scene.maze().state().active_object_count == 0 &&
               scene.maze().state().view_bank_program_written);
        expect(scene.advance_bank_four_maze_frame(bus, callbacks, &input));
        expect(scene.advance_bank_four_maze_frame(bus, callbacks, &input));
        expect(bus.memory[0x0500] == 0x10 && input.samples == 0 && bus.memory[0x00FE] == 0x1E);
        expect(scene.advance_bank_four_maze_frame(bus, callbacks, &input));
        expect(input.samples == 1 && callbacks.count == 0);
    }
    for (unsigned rejection = 0; rejection < 6; ++rejection) {
        MappedMazeBus bus;
        prepare(bus, 0);
        if (rejection == 0) bus.maze_bank[0xDF] = 0;
        if (rejection == 1) bus.maze_bank[0x246] = 0;
        if (rejection == 2) bus.maze_bank[0x1F89] = 0;
        if (rejection == 3) bus.memory[0x0501] = 18;
        if (rejection == 4) bus.memory[0x051A] = 4;
        if (rejection == 5) bus.memory[0xC34D] = 0;
        SceneController scene;
        UnexpectedGameplayCall callbacks;
        FixedInput input;
        expect(!scene.advance_bank_four_maze_frame(bus, callbacks, &input));
        expect(bus.writes.empty() && callbacks.count == 0 && input.samples == 0);
    }
}

void check_maze_uploader_installation(const char* path) {
    for (const bool altered_template : {false,true}) {
        MemoryBus native, reference;
        load_maze_bank(native, path);
        for (unsigned i = 0; i < 6; ++i) {
            native.memory[0x0520+i] = 0xAA;
            if (altered_template)
                native.memory[0x9074+i] = static_cast<std::uint8_t>(0x80+i);
        }
        reference.memory = native.memory;
        MazeRoomManager maze;
        maze.import_legacy_state(native);
        maze.install_ppu_upload_stub(native);
        run_maze_fixture_rom(reference, 0x909E);
        expect(native.memory == reference.memory && native.writes == reference.writes &&
               native.write_values == reference.write_values);
        expect((native.writes == std::vector<std::uint16_t>{0x525,0x524,0x523,0x522,0x521,0x520}));
        const auto& stub = maze.state().ppu_upload_stub;
        expect(stub.call_opcode == native.memory[0x0520] &&
               stub.uploader == (native.memory[0x0521] | (native.memory[0x0522] << 8)) &&
               stub.stream == (native.memory[0x0523] | (native.memory[0x0524] << 8)) &&
               stub.return_opcode == native.memory[0x0525]);
        MemoryBus exported;
        maze.export_legacy_state(exported);
        for (unsigned i = 0; i < 6; ++i)
            expect(exported.memory[0x0520+i] == native.memory[0x0520+i]);
    }
}

void check_maze_initial_view_frame(const char* path) {
    const auto prepare = [path](MappedMazeBus& bus, std::uint8_t selector) {
        load_maze_and_bank_five(bus, path);
        load_fixed_bank(bus, path);
        bus.memory[0x00FB] = 4;
        bus.memory[0x0014] = 0x20;
        bus.memory[0x0300] = 3;
        bus.memory[0x00FF] = 0x30;
        bus.memory[0x00FE] = 6;
        bus.memory[0x0500] = 5;
        bus.memory[0x0501] = selector;
        bus.memory[0x0038] = 0xC2;
        bus.memory[0x003A] = 0x90;
        bus.memory[0x003B] = 1;
        bus.memory[0x051F] = 0xAA;
        bus.memory[0x051B] = 0x12;
        bus.memory[0x051D] = 9;
        // Initialization must replace stale geometry and an unusable stub.
        for (unsigned address = 0x0514; address <= 0x051A; ++address)
            bus.memory[address] = 0xEE;
        for (unsigned address = 0x0520; address <= 0x0525; ++address)
            bus.memory[address] = 0xAA;
    };
    for (std::uint8_t selector = 0; selector < 18; ++selector)
    for (const std::uint8_t overlays : {0,1}) {
        MappedMazeBus bus;
        prepare(bus, selector);
        bus.memory[0x0508] = overlays;
        bus.memory[0x050A] = overlays;
        bus.memory[0x050B] = overlays;
        bus.memory[0x050C] = overlays;
        SceneController scene;
        UnexpectedGameplayCall callbacks;
        FixedInput input;
        if (!scene.advance_bank_four_maze_frame(bus, callbacks, &input))
            throw std::runtime_error("initial maze frame rejected selector " + std::to_string(selector));
        expect(callbacks.count == 0 && input.samples == 0 && bus.memory[0x0500] == 6 &&
               bus.memory[0x051F] == 3 && bus.memory[0x051B] == 0x12 &&
               bus.memory[0x051D] == 9 && bus.mapped_bank == 4);
        for (unsigned i = 0; i < 4; ++i)
            expect(bus.memory[0x0514+i] == bus.maze_bank[0x11CB + 4*selector+i]);
        expect(bus.memory[0x0518] == bus.maze_bank[0x1195+selector] &&
               bus.memory[0x0519] == bus.maze_bank[0x11A7+selector] &&
               bus.memory[0x051A] == bus.maze_bank[0x11B9+selector]);
        expect(bus.memory[0x0520] == 0x20 && bus.memory[0x0521] == 0 &&
               bus.memory[0x0522] == 0xC1 && bus.memory[0x0525] == 0x60);
        expect(scene.maze().state().remaining_grenade_charges == 3 &&
               scene.maze().state().grid_x == bus.memory[0x0518] &&
               scene.maze().state().frame_state == 6 && bus.memory[0x0118] == 0);
        std::size_t installed = bus.writes.size();
        for (std::size_t i = 0; i < bus.writes.size(); ++i)
            if (bus.writes[i] == 0x0525) { installed = i; break; }
        expect(installed + 6 < bus.writes.size());
        for (unsigned i = 0; i < 6; ++i)
            expect(bus.writes[installed+i] == 0x0525-i);
        expect(bus.writes[installed+6] == 0x0518); // Room initialization follows the copy.
        if (selector == 0x0E && overlays == 0) {
            SceneController resumed;
            resumed.restore(scene.snapshot());
            MemoryBus exported;
            resumed.export_legacy_state(exported);
            for (unsigned address = 0x0514; address <= 0x051A; ++address)
                expect(exported.memory[address] == bus.memory[address]);
            for (unsigned address = 0x0520; address <= 0x0525; ++address)
                expect(exported.memory[address] == bus.memory[address]);
            expect(exported.memory[0x051F] == 3 && exported.memory[0x051B] == 0x12 &&
                   exported.memory[0x051D] == 9);
            // $05 itself does not invoke $8AD3's current-view object lookup.
            expect(bus.memory[0x0301] == 0);
            expect(scene.advance_bank_four_maze_frame(bus, callbacks, &input));
            expect(scene.advance_bank_four_maze_frame(bus, callbacks, &input));
            expect(scene.advance_bank_four_maze_frame(bus, callbacks, &input));
            expect(bus.memory[0x0500] == 8 && input.samples == 1 && callbacks.count == 0);
        }
    }
    MappedMazeBus inherited_object;
    prepare(inherited_object, 0x0E);
    inherited_object.memory[0x0301] = 1;
    inherited_object.memory[0x0310] = 0xFF;
    inherited_object.memory[0x0318] = 7;
    SceneController inherited_scene;
    UnexpectedGameplayCall inherited_calls;
    expect(inherited_scene.advance_bank_four_maze_frame(inherited_object, inherited_calls));
    expect(inherited_calls.count == 0 && inherited_object.memory[0x0301] == 1 &&
           inherited_object.memory[0x0310] == 0xFF && inherited_object.memory[0x0318] == 7);
    // The initial frame leaves records alone. Their unsupported updater
    // belongs to the next $06 frame and must reject before further writes.
    inherited_object.writes.clear(); inherited_object.values.clear();
    expect(!inherited_scene.advance_bank_four_maze_frame(inherited_object, inherited_calls));
    expect(inherited_object.writes.empty());
    for (unsigned rejection = 0; rejection < 7; ++rejection) {
        MappedMazeBus bus;
        prepare(bus, 0x0E);
        if (rejection == 0) bus.maze_bank[0xCF] = 0;
        if (rejection == 1) bus.maze_bank[0x148] = 0;
        if (rejection == 2) bus.maze_bank[0x1074] = 0;
        if (rejection == 3) std::fill(bus.maze_bank.begin()+0x19AE,
            bus.maze_bank.begin()+0x1AAE,0x80); // Cyclic background.
        if (rejection == 4) bus.memory[0x0501] = 18;
        if (rejection == 5) bus.memory[0xC34D] = 0;
        if (rejection == 6) bus.maze_bank[0x11C7] = 4;
        SceneController scene;
        UnexpectedGameplayCall callbacks;
        FixedInput input;
        expect(!scene.advance_bank_four_maze_frame(bus, callbacks, &input));
        expect(bus.writes.empty() && callbacks.count == 0 && input.samples == 0);
    }
}

void check_entry_audio_queue_wrap(const char* path) {
    MemoryBus source;
    load_fixed_bank(source, path);
    for (unsigned queued = 0; queued < 256; ++queued)
    for (const std::uint8_t command : {0,8,0xFF}) {
        MemoryBus native, reference;
        native.memory = source.memory;
        for (unsigned address = 0; address < 0x800; ++address)
            native.memory[address] = static_cast<std::uint8_t>(address * 17 + 31);
        native.memory[0x06E0] = static_cast<std::uint8_t>(queued);
        // Tiny register-loading fixture around the actual ROM $C22C body.
        const std::array<std::uint8_t,8> fixture{0xA9,command,0xA2,0xA7,0x20,0x2C,0xC2,0x60};
        for (unsigned i = 0; i < fixture.size(); ++i)
            native.memory[0x0060+i] = fixture[i];
        reference.memory = native.memory;
        AudioSequenceManager audio;
        audio.import_legacy_state(native);
        audio.queue_command(native, command, 0xA7);
        run_maze_fixture_rom(reference, 0x0060);
        expect(native.memory == reference.memory && native.writes == reference.writes &&
               native.write_values == reference.write_values);
        expect(audio.state().queue_count == native.memory[0x06E0]);
        MemoryBus exported;
        audio.export_legacy_state(exported);
        for (unsigned address = 0x06CF; address < 0x0800; ++address)
            expect(exported.memory[address] == native.memory[address]);
    }
}

void check_maze_health_failure_frames(const char* path) {
    MemoryBus source;
    load_maze_bank(source, path);
    load_fixed_bank(source, path);
    // Execute the original dispatcher and complete $841D body, including
    // the actual $C22C queue instructions, for every queue index/wrap.
    for (unsigned queued = 0; queued < 256; ++queued) {
        MemoryBus native, reference;
        native.memory = source.memory;
        for (unsigned address = 0; address < 0x800; ++address)
            native.memory[address] = static_cast<std::uint8_t>(address * 17 + 31);
        native.memory[0x00FB] = 4;
        native.memory[0x0500] = 0x1F;
        native.memory[0x06E0] = static_cast<std::uint8_t>(queued);
        reference.memory = native.memory;
        SceneController scene;
        FixedInput input;
        expect(scene.advance_bank_four_maze_frame(native, &input));
        run_maze_fixture_rom(reference, 0x80B3);
        expect(native.memory == reference.memory && native.writes == reference.writes &&
               native.write_values == reference.write_values);
        expect(input.samples == 0 && native.memory[0x0500] == 0x20 &&
               native.memory[0x058F] == 0x78 && native.memory[0x0502] == 5 &&
               native.memory[0x0118] == 0xFF);
        expect(scene.maze().state().health_failure_countdown == 0x78);
        MemoryBus exported;
        scene.export_legacy_state(exported);
        expect(exported.memory[0x058F] == 0x78);
    }
    // All incoming countdowns, then all full-byte selector/PPUMASK values
    // on the expiry path. Out-of-table selectors read adjacent ROM bytes.
    for (unsigned sample = 0; sample < 512; ++sample) {
        MemoryBus native, reference;
        native.memory = source.memory;
        for (unsigned address = 0; address < 0x800; ++address)
            native.memory[address] = static_cast<std::uint8_t>(address * 29 + 7);
        const auto selector = static_cast<std::uint8_t>(sample);
        const auto countdown = static_cast<std::uint8_t>(sample < 256 ? sample : 1);
        native.memory[0x00FB] = 4;
        native.memory[0x0500] = 0x20;
        native.memory[0x0501] = selector;
        native.memory[0x058F] = countdown;
        native.memory[0x00FE] = selector;
        reference.memory = native.memory;
        SceneController scene;
        FixedInput input;
        expect(scene.advance_bank_four_maze_frame(native, &input));
        run_maze_fixture_rom(reference, 0x80B3);
        expect(native.memory == reference.memory && native.writes == reference.writes &&
               native.write_values == reference.write_values);
        expect(input.samples == 0 && scene.maze().state().health_failure_countdown ==
               static_cast<std::uint8_t>(countdown - 1));
        if (countdown == 1) {
            expect(scene.opening().state().prg_bank_shadow == 5 &&
                   scene.opening().state().frame_index == 3 &&
                   scene.opening().state().death_room == source.memory[0x845C + selector]);
            expect(native.memory[0x00FE] == (selector & 0xE7));
            MemoryBus exported;
            SceneController resumed;
            resumed.restore(scene.snapshot());
            resumed.export_legacy_state(exported);
            expect(exported.memory[0x00FB] == 5 && exported.memory[0x0500] == 3 &&
                   exported.memory[0x013F] == native.memory[0x013F]);
        } else {
            expect(native.memory[0x00FB] == 4 && native.memory[0x0500] == 0x20 &&
                   native.memory[0x00FE] == selector);
        }
    }
    for (const std::uint8_t frame : {0x1F,0x20})
    for (const bool change_tail : {false,true}) {
        MemoryBus bus;
        bus.memory = source.memory;
        bus.memory[0x00FB] = 4;
        bus.memory[0x0500] = frame;
        bus.memory[change_tail ? (frame == 0x1F ? 0x8437 : 0x8458) :
                   0x80C5 + 2*frame] = 0;
        SceneController scene;
        FixedInput input;
        expect(!scene.advance_bank_four_maze_frame(bus, &input));
        expect(bus.writes.empty() && input.samples == 0);
    }
}

void check_maze_resume_view_frames(const char* path) {
    MemoryBus source;
    load_maze_bank(source, path);
    load_fixed_bank(source, path);
    for (const std::uint8_t frame : {0x1D,0x1E})
    for (unsigned selector = 0; selector < 18; ++selector)
    for (unsigned old_facing = 0; old_facing < 4; ++old_facing)
    for (unsigned new_facing = 0; new_facing < 4; ++new_facing) {
        MemoryBus native, reference;
        native.memory = source.memory;
        for (unsigned address = 0; address < 0x800; ++address)
            native.memory[address] = static_cast<std::uint8_t>(address * 23 + 11);
        native.memory[0x0500] = frame;
        native.memory[0x0501] = 0x0E;
        native.memory[0x051A] = static_cast<std::uint8_t>(old_facing);
        native.memory[0x0510] = static_cast<std::uint8_t>(selector);
        native.memory[0x0511] = 2;
        native.memory[0x0512] = 3;
        native.memory[0x0513] = static_cast<std::uint8_t>(new_facing);
        reference.memory = native.memory;
        // This comparison isolates the prefix through the descriptor reload.
        // Six already-tested drawing callees become inert in the ROM oracle;
        // its final scroll jump becomes RTS. Their composition is tested below.
        for (const unsigned callee : {0x9868,0x9963,0x9F94,0xA01B,0xA0D9,0x9006})
            reference.memory[callee] = 0x60;
        reference.memory[frame == 0x1D ? 0x83DC : 0x841A] = 0x60;
        MazeRoomManager maze;
        maze.import_legacy_state(native);
        expect(maze.select_frame_handler(native));
        maze.begin_resume_view_frame(native);
        run_maze_fixture_rom(reference, 0x80B3);
        for (unsigned address = 0; address < 0x800; ++address)
            expect(native.memory[address] == reference.memory[address]);
        expect(native.writes == reference.writes && native.write_values == reference.write_values);
        expect(maze.state().frame_state == 6);
        expect(maze.state().facing == (frame == 0x1D ? old_facing : new_facing));
    }
    for (const std::uint8_t frame : {0x1D,0x1E})
    for (unsigned selector = 0; selector < 18; ++selector)
    for (std::uint8_t old_facing = 0; old_facing < 4; ++old_facing) {
        MappedMazeBus bus;
        load_maze_and_bank_five(bus, path); load_fixed_bank(bus, path);
        bus.memory[0x00FB] = 4; bus.memory[0x0014] = 0x20;
        bus.memory[0x0501] = static_cast<std::uint8_t>(selector);
        SceneController scene;
        expect(scene.initialize_bank_four_maze_room(bus));
        bus.memory[0x0500] = frame;
        bus.memory[0x051A] = old_facing;
        const auto new_facing = static_cast<std::uint8_t>((old_facing+1)&3);
        const auto x = bus.memory[0x0518], y = bus.memory[0x0519];
        bus.memory[0x0510] = static_cast<std::uint8_t>(selector);
        bus.memory[0x0511] = x; bus.memory[0x0512] = y;
        bus.memory[0x0513] = new_facing;
        bus.memory[0x051F] = 3;
        bus.memory[0x0520] = 0x20; bus.memory[0x0521] = 0;
        bus.memory[0x0522] = 0xC1; bus.memory[0x0525] = 0x60;
        // Build the marker independently at the old facing, before either
        // full frame has a chance to restore the new facing.
        MazeRoomManager marker;
        marker.import_legacy_state(bus);
        expect(marker.draw_facing_marker(bus));
        const auto expected_markers = marker.state().facing_marker_sprites;
        bus.writes.clear(); bus.values.clear();
        UnexpectedGameplayCall callbacks;
        FixedInput input;
        expect(scene.advance_bank_four_maze_frame(bus, callbacks, &input));
        if (callbacks.count != 0 || input.samples != 0 || bus.memory[0x0500] != 6 ||
            bus.memory[0x0518] != x || bus.memory[0x0519] != y)
            throw std::runtime_error("resume frame " + std::to_string(frame) +
                " selector " + std::to_string(selector) + " facing " + std::to_string(old_facing) +
                " callbacks " + std::to_string(callbacks.count) + " frame/result " +
                std::to_string(bus.memory[0x0500]) + " objects " + std::to_string(bus.memory[0x0301]) +
                " x/y " + std::to_string(bus.memory[0x0518]) + "/" + std::to_string(bus.memory[0x0519]));
        expect(bus.memory[0x051A] == (frame == 0x1D ? old_facing : new_facing));
        for (unsigned i = 0; i < 4; ++i) {
            const auto& expected = expected_markers[i];
            const auto& actual = scene.maze().state().facing_marker_sprites[i];
            expect(actual.y == expected.y && actual.tile == expected.tile &&
                   actual.attributes == expected.attributes && actual.x == expected.x);
        }
        if (frame == 0x1E) {
            std::size_t marker_write = bus.writes.size(), facing_write = bus.writes.size();
            for (std::size_t i = 0; i < bus.writes.size(); ++i) {
                if (bus.writes[i] >= 0x0210 && bus.writes[i] <= 0x021F)
                    marker_write = i;
                if (bus.writes[i] == 0x051A) facing_write = i;
            }
            expect(marker_write < facing_write && facing_write < bus.writes.size());
        }
    }
    for (const std::uint8_t frame : {0x1D,0x1E})
    for (unsigned reason = 0; reason < 7; ++reason) {
        MappedMazeBus bus;
        load_maze_and_bank_five(bus, path); load_fixed_bank(bus, path);
        bus.memory[0x00FB] = 4; bus.memory[0x0501] = 0x0E;
        SceneController scene;
        expect(scene.initialize_bank_four_maze_room(bus));
        bus.memory[0x0500] = frame;
        bus.memory[0x0510] = 0x0E;
        bus.memory[0x0511] = 7; bus.memory[0x0512] = 7; bus.memory[0x0513] = 0;
        if (reason == 0) bus.maze_bank[0xC5 + 2*frame] = 0;
        if (reason == 1) bus.maze_bank[frame == 0x1D ? 0x3CD : 0x40B] = 0;
        if (reason == 2) bus.memory[0x051A] = 4;
        if (reason == 3) bus.memory[frame == 0x1D ? 0x0501 : 0x0510] = 18;
        if (reason == 4) bus.memory[0xC34D] = 0;
        if (reason == 5) {
            if (frame == 0x1D) { bus.memory[0x0514] = 0; bus.memory[0x0515] = 0x20; }
            else bus.memory[0x0513] = 4;
        }
        if (reason == 6) bus.memory[0x00FB] = 3;
        bus.writes.clear(); bus.values.clear();
        UnexpectedGameplayCall callbacks;
        FixedInput input;
        expect(!scene.advance_bank_four_maze_frame(bus, callbacks, &input));
        expect(bus.writes.empty() && callbacks.count == 0 && input.samples == 0);
    }
}

void check_maze_entry_frames(const char* path) {
    MemoryBus source;
    load_maze_bank(source, path);
    load_fixed_bank(source, path);
    for (unsigned frame = 0; frame < 4; ++frame)
    for (const std::uint8_t queued : {0,1,30,0xFE,0xFF}) {
        MemoryBus native, reference;
        native.memory = source.memory;
        for (unsigned address = 0; address < 0x800; ++address)
            native.memory[address] = static_cast<std::uint8_t>(address * 37 + 19);
        native.memory[0x00FB] = 4;
        native.memory[0x0500] = static_cast<std::uint8_t>(frame);
        native.memory[0x0501] = 0x0E;
        native.memory[0x06E0] = queued;
        reference.memory = native.memory;
        SceneController scene;
        FixedInput untouched;
        expect(scene.advance_bank_four_maze_frame(native, &untouched));
        run_maze_fixture_rom(reference, 0x80B3);
        expect(native.memory == reference.memory && native.writes == reference.writes &&
               native.write_values == reference.write_values);
        expect(untouched.samples == 0 && native.controller_reads == 0);
        expect(native.memory[0x0500] == (frame == 1 ? 0x1C : frame == 2 ? 0x1E : 4) &&
               native.memory[0x0501] == 0x0E && native.memory[0x0014] == 0x20 &&
               native.memory[0x0300] == 3 && native.memory[0x0301] == 0 &&
               native.memory[0x0080] == 0x23 && native.memory[0x0503] == 0 && native.memory[0x0504] == 0);
        expect(native.memory[0x00F8] == 0x1F && native.memory[0x00F9] == 0x0C &&
               native.memory[0x00FA] == 0x0B && native.memory[0x00FE] == 6 &&
               native.memory[0x00FF] == 0x30 && native.memory[0x2000] == 0x30);
        expect(native.memory[0x0200] == 0xBE && native.memory[0x0201] == 0xFE &&
               native.memory[0x0202] == 0x20 && native.memory[0x0203] == 0xD0);
        for (unsigned slot = 1; slot < 64; ++slot)
            expect(native.memory[0x0200 + 4*slot] == 0xF0);
        expect(scene.snapshot().audio.queue_count == native.memory[0x06E0] &&
               scene.snapshot().audio.saved_cpu_x == 0xFF &&
               scene.snapshot().maze.entry_work_04 == 0 &&
               scene.snapshot().maze.split_marker_sprite.tile == 0xFE &&
               scene.snapshot().maze.auxiliary_sprite.y == 0xF0);
        SceneController resumed;
        resumed.restore(scene.snapshot());
        MemoryBus exported;
        resumed.export_legacy_state(exported);
        for (unsigned address = 0x0200; address < 0x0210; ++address)
            expect(exported.memory[address] == native.memory[address]);
        expect(exported.memory[0x0504] == 0 && exported.memory[0x0080] == 0x23);
    }
    // Isolate both bulk clears, including all unclassified padding bytes.
    for (const auto reset : {MazeEntryReset::NavigationOnly, MazeEntryReset::RoomAndNavigation}) {
        MemoryBus native, reference;
        native.memory = source.memory;
        for (unsigned address = 0; address < 0x800; ++address)
            native.memory[address] = 0xA5;
        reference.memory = native.memory;
        MazeRoomManager maze;
        maze.import_legacy_state(native);
        maze.clear_entry_work(native, reset);
        run_maze_fixture_rom(reference, reset == MazeEntryReset::NavigationOnly ? 0x84FF : 0x84F5);
        expect(native.memory == reference.memory && native.writes == reference.writes &&
               native.write_values == reference.write_values);
        expect(native.writes.size() == (reset == MazeEntryReset::NavigationOnly ? 128u : 368u));
    }
    for (unsigned rejection = 0; rejection < 3; ++rejection) {
        MemoryBus unsupported;
        unsupported.memory = source.memory;
        unsupported.memory[0x00FB] = 4;
        unsupported.memory[0x0500] = 0;
        if (rejection == 0) unsupported.memory[0x80C5] = 0;
        if (rejection == 1) unsupported.memory[0x8118] = 0;
        if (rejection == 2) unsupported.memory[0x84E7] = 0;
        SceneController scene;
        FixedInput untouched;
        expect(!scene.advance_bank_four_maze_frame(unsupported, &untouched));
        expect(unsupported.writes.empty() && untouched.samples == 0);
    }
}

void check_maze_interaction_frames(const char* path) {
    MappedMazeBus source;
    load_maze_and_bank_five(source, path);
    load_fixed_bank(source, path);
    const auto prepare = [&source](MappedMazeBus& bus, std::uint8_t kind, std::uint8_t frame) {
        bus.memory = source.memory; bus.maze_bank = source.maze_bank; bus.bank_five = source.bank_five;
        for (unsigned address = 0; address < 0x800; ++address)
            bus.memory[address] = static_cast<std::uint8_t>(13*address + 17);
        bus.memory[0x00FB] = 4;
        bus.memory[0x0014] = 0x20;
        bus.memory[0x0081] = kind;
        bus.memory[0x0500] = frame;
        bus.memory[0x00FE] = 6;
        bus.memory[0x00FF] = 0xB0;
    };
    for (unsigned kind = 0; kind < 256; ++kind) {
        MappedMazeBus native, reference;
        prepare(native, static_cast<std::uint8_t>(kind), 0x14);
        reference.memory = native.memory; reference.maze_bank = native.maze_bank;
        reference.bank_five = native.bank_five;
        MazeRoomManager maze;
        maze.import_legacy_state(native);
        expect(maze.supports_native_interaction_graphics(native));
        maze.upload_view_interaction_graphics(native);
        run_maze_fixture_rom(reference, 0xA15F);
        expect(native.memory == reference.memory && native.writes == reference.writes &&
               native.values == reference.values && native.mapped_bank == reference.mapped_bank);
        expect(native.mapped_bank == 4 && native.memory[0x00FB] == 4 &&
               maze.state().view_bank_program_written);
        unsigned mapper_writes = 0;
        for (const auto address : native.writes) if (address == 0xFFFF) ++mapper_writes;
        expect(mapper_writes == 10);
        MemoryBus exported;
        maze.export_legacy_state(exported);
        for (unsigned address = 0; address < 11; ++address)
            expect(exported.memory[address] == native.memory[address]);
        for (unsigned address = 0x0210; address < 0x0300; ++address)
            expect(exported.memory[address] == native.memory[address]);
    }
    for (const std::uint8_t kind : {0,1,2,3,0xFF})
    for (const std::uint8_t count : {0,15,255}) {
        MappedMazeBus native, reference;
        prepare(native, kind, 0x14);
        native.memory[0x0301] = count;
        reference.memory = native.memory; reference.maze_bank = native.maze_bank;
        reference.bank_five = native.bank_five;
        SceneController scene;
        FixedInput untouched;
        expect(scene.advance_bank_four_maze_frame(native, &untouched));
        run_maze_fixture_rom(reference, 0x80B3);
        expect(native.memory == reference.memory && native.writes == reference.writes &&
               native.values == reference.values && native.mapped_bank == reference.mapped_bank);
        expect(untouched.samples == 0 && native.memory[0x0500] == 0x15 &&
               native.memory[0x0301] == 0 && scene.maze().state().active_object_count == 0);
    }
    for (unsigned kind = 0; kind < 256; ++kind)
    for (const std::uint8_t color : {0,0x0F,0x3E,0xFF}) {
        MemoryBus native, reference;
        load_maze_bank(native, path); load_fixed_bank(native, path);
        native.memory[0x00FB] = 4;
        native.memory[0x0014] = 0x20;
        native.memory[0x0081] = static_cast<std::uint8_t>(kind);
        native.memory[0x052E] = color;
        native.memory[0x0500] = 0x15;
        native.memory[0x00FE] = static_cast<std::uint8_t>(kind); // Sweep every input mask too.
        reference.memory = native.memory;
        SceneController scene;
        FixedInput untouched;
        expect(scene.advance_bank_four_maze_frame(native, &untouched));
        run_maze_fixture_rom(reference, 0x80B3);
        expect(native.memory == reference.memory && native.writes == reference.writes &&
               native.write_values == reference.write_values);
        expect(native.memory[0x052A] == (kind == 1 ? color & 0x0F : color) &&
               native.memory[0x0502] == 5 && native.memory[0x0500] == 0x16 &&
               untouched.samples == 0 && scene.maze().state().draw_work[4] == native.memory[0x052A]);
    }
    for (const std::uint8_t kind : {1,2}) {
        MappedMazeBus bus;
        prepare(bus, kind, 0x14);
        bus.memory[0x007C] = kind == 1 ? 5 : 6;
        SceneController scene;
        UnexpectedGameplayCall calls;
        FixedInput input;
        expect(scene.advance_bank_four_maze_frame(bus, calls, &input));
        expect(scene.advance_bank_four_maze_frame(bus, calls, &input));
        expect(input.samples == 0 && bus.memory[0x0500] == 0x16);
        expect(scene.advance_bank_four_maze_frame(bus, calls, &input));
        expect(input.samples == 1 && bus.memory[0x0500] == 0x16);
        input.pressed = 1;
        expect(scene.advance_bank_four_maze_frame(bus, calls, &input));
        expect(input.samples == 2 && calls.count == 0 &&
               bus.memory[0x0500] == (kind == 1 ? 0x17 : 0x19));
    }
    for (unsigned rejection = 0; rejection < 5; ++rejection) {
        MappedMazeBus bus;
        prepare(bus, 1, rejection == 4 ? 0x15 : 0x14);
        if (rejection == 0) bus.maze_bank[0xED] = 0;
        if (rejection == 1) bus.maze_bank[0x31E] = 0;
        if (rejection == 2) bus.maze_bank[0x216C] = 0;
        if (rejection == 3) bus.memory[0xC34D] = 0;
        if (rejection == 4) bus.maze_bank[0x338] = 0;
        SceneController scene;
        FixedInput untouched;
        expect(!scene.advance_bank_four_maze_frame(bus, &untouched));
        expect(bus.writes.empty() && untouched.samples == 0);
    }
}

void check_maze_interaction_destinations(const char* path) {
    MemoryBus source;
    load_maze_bank(source, path); load_fixed_bank(source, path);
    for (unsigned address = 0; address < 0x800; ++address)
        source.memory[address] = static_cast<std::uint8_t>(address*11 + 0x21);
    for (unsigned action = 0; action < 22; ++action)
    for (const unsigned alias : {0u,0x80u})
    for (const std::uint8_t facing : {0,1,2,3,0xFE,0xFF})
    for (const std::uint8_t grid_y : {0,7,0xFF})
    for (unsigned operation = 0; operation < 3; ++operation) {
        MemoryBus native, reference;
        native.memory = source.memory;
        native.memory[0x00FB] = 4; native.memory[0x0014] = 0x20;
        native.memory[0x0500] = 0x1A; native.memory[0x0501] = 0x0E;
        native.memory[0x0518] = 3; native.memory[0x0519] = grid_y;
        native.memory[0x051A] = facing;
        native.memory[0x0082] = static_cast<std::uint8_t>(action | alias);
        native.memory[0x0508] = facing & 1;
        reference.memory = native.memory;
        MazeRoomManager maze;
        maze.import_legacy_state(native);
        if (operation == 0) {
            expect(maze.apply_interaction_destination(native));
            run_maze_fixture_rom(reference, 0x8C1E);
        } else if (operation == 1) {
            expect(maze.update_interaction_destination(native));
            run_maze_fixture_rom(reference, 0x8C18);
        } else {
            SceneController scene;
            FixedInput untouched;
            expect(scene.advance_bank_four_maze_frame(native, &untouched));
            run_maze_fixture_rom(reference, 0x80B3);
            expect(untouched.samples == 0 && native.memory[0x00FB] == 0 &&
                   native.memory[0x0014] == 0 && scene.snapshot().opening.prg_bank_shadow == 0 &&
                   scene.snapshot().room.pending_room == native.memory[0x29] &&
                   scene.snapshot().maze.selector == native.memory[0x0501]);
        }
        expect(native.memory == reference.memory && native.writes == reference.writes &&
               native.write_values == reference.write_values);
        if (operation < 2) {
            MemoryBus exported;
            maze.export_legacy_state(exported);
            for (const unsigned address : {0x6D,0x6E,0x7C,0x82,0x87,0x501,0x502,0x503,
                                           0x514,0x515,0x516,0x517,0x518,0x519,0x51A})
                expect(exported.memory[address] == native.memory[address]);
            for (unsigned address = 0x0526; address <= 0x0549; ++address)
                expect(exported.memory[address] == native.memory[address]);
        }
    }
    for (unsigned selector = 0; selector < 256; ++selector)
    for (const std::uint8_t overlay : {0,1}) {
        MemoryBus native, reference;
        native.memory = source.memory;
        native.memory[0x0501] = static_cast<std::uint8_t>(selector);
        native.memory[0x0508] = overlay;
        reference.memory = native.memory;
        MazeRoomManager maze;
        maze.import_legacy_state(native);
        maze.reload_room_descriptor(native);
        run_maze_fixture_rom(reference, 0x917E);
        expect(native.memory == reference.memory && native.writes == reference.writes &&
               native.write_values == reference.write_values);
    }
    for (const std::uint8_t invalid : {22,0x7F,0x96,0xFF}) {
        MemoryBus bus;
        bus.memory = source.memory; bus.memory[0x0082] = invalid;
        MazeRoomManager maze;
        maze.import_legacy_state(bus);
        expect(!maze.apply_interaction_destination(bus) && bus.writes.empty());
    }
}

void check_maze_destination_and_cancel_frames(const char* path) {
    for (const std::uint8_t facing : {0,1,2,3})
    for (const std::uint8_t field : {0,1,3,0xFF}) {
        MemoryBus native, reference;
        load_maze_bank(native, path); load_fixed_bank(native, path);
        for (unsigned address = 0; address < 0x800; ++address)
            native.memory[address] = static_cast<std::uint8_t>(address*7 + 5);
        native.memory[0x00FB] = 4; native.memory[0x0014] = 0x20;
        native.memory[0x0500] = 0x1B; native.memory[0x051A] = facing;
        native.memory[0x009B] = field;
        reference.memory = native.memory;
        SceneController scene;
        FixedInput untouched;
        expect(scene.advance_bank_four_maze_frame(native, &untouched));
        run_maze_fixture_rom(reference, 0x80B3);
        expect(native.memory == reference.memory && native.writes == reference.writes &&
               native.write_values == reference.write_values);
        expect(untouched.samples == 0 && native.memory[0x0500] == 6 &&
               native.memory[0x052A] == 0x0F && (native.memory[0x00FF] & 2) == 0);
    }
    for (unsigned action = 0; action < 22; ++action)
    for (const unsigned alias : {0u,0x80u}) {
        MappedMazeBus bus;
        load_maze_and_bank_five(bus, path); load_fixed_bank(bus, path);
        bus.memory[0x00FB] = 4; bus.memory[0x0014] = 0x20;
        bus.memory[0x0500] = 0x18; bus.memory[0x0501] = 0x0E;
        bus.memory[0x0518] = 1; bus.memory[0x0519] = 2; bus.memory[0x051A] = 0;
        bus.memory[0x0082] = static_cast<std::uint8_t>(action|alias);
        bus.memory[0x0520] = 0x20; bus.memory[0x0522] = 0xC1; bus.memory[0x0525] = 0x60;
        bus.memory[0x051F] = 3; bus.memory[0x0038] = 0xC2;
        bus.memory[0x003A] = 0x90; bus.memory[0x003B] = 1;
        bus.memory[0x0300] = 3; bus.memory[0x00FE] = 6;
        MemoryBus expected;
        load_maze_bank(expected, path); load_fixed_bank(expected, path);
        for (unsigned address = 0; address < 0x800; ++address)
            expected.memory[address] = bus.memory[address];
        run_maze_fixture_rom(expected, 0x8C18);
        SceneController scene;
        UnexpectedGameplayCall calls;
        FixedInput untouched;
        if (!scene.advance_bank_four_maze_frame(bus, calls, &untouched))
            throw std::runtime_error("destination view rejected action " + std::to_string(action));
        expect(calls.count == 0 && untouched.samples == 0 && bus.memory[0x0500] == 6 &&
               bus.mapped_bank == 4 && scene.maze().state().selector == expected.memory[0x0501]);
        for (unsigned address = 0x0514; address <= 0x051A; ++address)
            expect(bus.memory[address] == expected.memory[address]);
        expect(bus.memory[0x0501] == expected.memory[0x0501]);
    }
    for (unsigned rejection = 0; rejection < 6; ++rejection) {
        MemoryBus bus;
        load_maze_bank(bus, path); load_fixed_bank(bus, path);
        bus.memory[0x00FB] = 4; bus.memory[0x0014] = 0x20;
        bus.memory[0x0500] = rejection < 3 ? 0x1B : 0x1A;
        if (rejection == 0) bus.memory[0x83A7] = 0;
        if (rejection == 1) bus.memory[0x051A] = 4;
        if (rejection == 2) bus.memory[0xC34D] = 0;
        if (rejection == 3) bus.memory[0x0082] = 22;
        if (rejection == 4) bus.memory[0x8C2F] = 0;
        if (rejection == 5) bus.memory[0x8394] = 0;
        SceneController scene;
        FixedInput untouched;
        expect(!scene.advance_bank_four_maze_frame(bus, &untouched));
        expect(bus.writes.empty() && untouched.samples == 0);
    }
}

void check_maze_destination_frame_rejection(const char* path) {
    for (const unsigned address : {0x80F5u,0x8373u}) {
        MemoryBus bus;
        load_maze_bank(bus, path); load_fixed_bank(bus, path);
        bus.memory[0x00FB] = 4; bus.memory[0x0500] = 0x18;
        bus.memory[address] = 0;
        SceneController scene;
        UnexpectedGameplayCall calls;
        expect(!scene.advance_bank_four_maze_frame(bus, calls));
        expect(bus.writes.empty() && calls.count == 0);
    }
}

void check_maze_object_reorientation(const char* path) {
    MemoryBus source;
    load_maze_bank(source, path);
    load_fixed_bank(source, path);
    const auto check = [&](std::uint8_t count, std::uint8_t movement,
                           std::uint8_t first_type) {
        MemoryBus native, reference;
        native.memory = source.memory;
        native.memory[0xFB] = 4;
        native.memory[0x0301] = count;
        native.memory[0x0072] = movement;
        native.memory[0] = 0x75; native.memory[1] = 0x91;
        for (unsigned slot = 0; slot < count; ++slot) {
            const unsigned address = 0x0310 + 16 * slot;
            for (unsigned byte = 0; byte < 16; ++byte)
                native.memory[address + byte] = static_cast<std::uint8_t>(17 * slot + byte);
            // Mixed reverse compaction, including a surviving final record.
            native.memory[address] = slot == 0 ? first_type :
                static_cast<std::uint8_t>((slot % 3 == 0 ? 0xD1 :
                                         slot % 3 == 1 ? 0xC6 : 0xFF));
        }
        reference.memory = native.memory;
        MazeRoomManager maze;
        maze.import_legacy_state(native);
        expect(maze.reorient_view_objects(native));
        run_maze_fixture_rom(reference);
        expect(native.memory == reference.memory);
        expect(native.writes == reference.writes &&
               native.write_values == reference.write_values);
        // Typed record snapshots must retain compaction and reset stages.
        MemoryBus exported;
        exported.memory = native.memory;
        maze.export_legacy_state(exported);
        for (unsigned address = 0x0300; address < 0x0400; ++address)
            expect(exported.memory[address] == reference.memory[address]);
        for (unsigned address = 0; address < 6; ++address)
            expect(exported.memory[address] == reference.memory[address]);
    };
    for (unsigned type = 0; type < 256; ++type)
        for (unsigned move = 0; move < 4; ++move)
            check(1, static_cast<std::uint8_t>(move), static_cast<std::uint8_t>(type));
    for (unsigned movement = 0; movement < 256; ++movement)
        check(1, static_cast<std::uint8_t>(movement), 0xC6);
    for (unsigned count = 0; count <= 15; ++count)
        for (unsigned move = 0; move < 4; ++move)
            check(static_cast<std::uint8_t>(count), static_cast<std::uint8_t>(move), 0xC7);
    MemoryBus wrapped;
    wrapped.memory[0x0301] = 16;
    MazeRoomManager maze;
    maze.import_legacy_state(wrapped);
    expect(maze.reorient_view_objects(wrapped));
    expect(wrapped.memory[0x0301] == 0xF0 && !wrapped.writes.empty());
}

void check_maze_interrupt_raster(const char* path) {
    for (const std::uint8_t mask : {0, 8, 0x10, 0x18, 0x1E}) {
        RasterMazeBus bus;
        bus.memory[0x00FE] = mask;
        bus.memory[0x00FF] = 0x7F;
        bus.memory[0x0080] = 0x2A;
        MazeRoomManager maze;
        maze.import_legacy_state(bus);
        maze.finish_interrupt_raster(bus);
        if ((mask & 0x18) == 0x18) {
            expect((bus.events == std::vector<std::pair<std::uint16_t,std::uint16_t>>{
                {0xFFFC,0}, {0x2005,0}, {0x2006,0x2A}, {0x2006,0x20},
                {0xFFFD,4309}, {0x2006,0x2A}, {0x2006,0xA0},
                {0xFFFD,451}, {0x2006,0x2A}, {0x2006,0xA0},
                {0x00FF,0xFF}, {0x2000,0xFF}}));
            expect(bus.sprite_hit_waits == 1 && bus.ppu_status_reads == 4);
        } else {
            expect((bus.events == std::vector<std::pair<std::uint16_t,std::uint16_t>>{
                {0x00FF,0xFF}, {0x2000,0xFF}}));
            expect(bus.sprite_hit_waits == 0 && bus.ppu_status_reads == 1);
        }
        expect(bus.memory[0x00FE] == mask && maze.state().split_ppu_address_high == 0x2A);
    }
    // Exercise the default bus wait, rather than the scheduler override:
    // a pre-existing hit must clear before a fresh hit is accepted.
    class StatusSequenceBus final : public MemoryBus {
    public:
        unsigned cursor = 0;
        std::uint8_t read(std::uint16_t address) override {
            constexpr std::array<std::uint8_t,5> status{0x40,0x40,0,0,0x40};
            if (address == 0x2002) {
                expect(cursor < status.size());
                return status[cursor++];
            }
            return MemoryBus::read(address);
        }
    } status_bus;
    status_bus.wait_for_sprite_zero_hit();
    expect(status_bus.cursor == 5);

    class RasterReferenceBus final : public MemoryBus {
    public:
        unsigned cursor = 0;
        std::vector<std::uint16_t> delays;
        std::uint8_t read(std::uint16_t address) override {
            constexpr std::array<std::uint8_t,9> status{0x40,0x40,0,0,0x40,0x12,0x23,0x34,0x45};
            if (address == 0x2002) {
                expect(cursor < status.size());
                return status[cursor++];
            }
            return MemoryBus::read(address);
        }
        void elapse_cpu_cycles(std::uint16_t cycles) override { delays.push_back(cycles); }
    } native, reference;
    load_maze_bank(native, path);
    load_fixed_bank(native, path);
    native.memory[0x00FE] = 0x18;
    native.memory[0x00FF] = 0x32;
    native.memory[0x0080] = 0x28;
    reference.memory = native.memory;
    MazeRoomManager maze;
    maze.import_legacy_state(native);
    const auto outgoing_x=maze.finish_interrupt_raster(native);
    std::vector<std::uint16_t> rom_delays;
    std::uint8_t reference_x=0;
    run_maze_fixture_rom(reference, 0x8051, &rom_delays,&reference_x);
    expect(native.memory == reference.memory && native.writes == reference.writes &&
           native.write_values == reference.write_values && native.cursor == reference.cursor);
    expect(native.delays == rom_delays &&
           (rom_delays == std::vector<std::uint16_t>{4309,451}));
    expect(outgoing_x==0x34 && outgoing_x==reference_x);
}

void check_complete_maze_interrupt(const char* path) {
    // Keep the large bus fixtures on the heap. Their combined debug-build
    // stack frame previously approached 2 MiB before nested scene calls.
    const auto prepare = [path](RasterMazeBus& bus, SceneController& scene) {
        load_maze_and_bank_five(bus, path);
        load_fixed_bank(bus, path);
        bus.memory[0x00FB] = 4;
        bus.memory[0x0014] = 0x20;
        bus.memory[0x0501] = 0x0E;
        expect(scene.initialize_bank_four_maze_room(bus));
        bus.memory[0x0500] = 7;
        bus.memory[0x00FE] = 0x1E;
        bus.memory[0x00FF] = 0xB6;
        bus.memory[0x0080] = 0x28;
        bus.memory[0x0038] = 49;
        bus.memory[0x003A] = 0x90;
        bus.memory[0x003B] = 1;
        bus.memory[0x0010] = 0xFF;
        bus.memory[0x0011] = 0x3B;
        bus.memory[0x0012] = 0x8E;
        bus.memory[0x0520] = 0x20;
        bus.memory[0x0521] = 0;
        bus.memory[0x0522] = 0xC1;
        bus.memory[0x0525] = 0x60;
        for (unsigned digit = 0; digit < 8; ++digit)
            bus.memory[0x02E1 + 4*digit] = 0xFE;
        bus.writes.clear(); bus.values.clear(); bus.events.clear();
    };
    auto bus_storage = std::make_unique<RasterMazeBus>();
    auto& bus = *bus_storage;
    SceneController scene;
    prepare(bus, scene);
    FixedInput idle;
    UnexpectedGameplayCall callbacks;
    expect(scene.try_advance_bank_four_maze_interrupt(bus, callbacks, &idle));
    expect(callbacks.count == 0 && idle.samples == 0);
    expect(bus.memory[0x0500] == 8 && bus.memory[0x0502] == 5 &&
           bus.memory[0x008B] == 0x42 && bus.memory[0x0010] == 0 &&
           bus.memory[0x0011] == 0x3B && bus.memory[0x0012] == 0x8E &&
           bus.memory[0x008A] == 17 && bus.memory[0x00FF] == 0xB2 &&
           bus.memory[0x00FE] == 0x1E && bus.memory[0x00FB] == 4 && bus.mapped_bank == 4);
    expect(bus.writes.size() > 5);
    expect((std::vector<std::uint16_t>(bus.writes.begin(), bus.writes.begin()+5) ==
            std::vector<std::uint16_t>{0x00FF,0x2000,0x2001,0x2003,0x4014}));
    expect(bus.values[0] == 0x32 && bus.values[1] == 0x32 &&
           bus.values[2] == 0 && bus.values[3] == 0 && bus.values[4] == 2);
    expect(bus.sprite_hit_waits == 1 && bus.ppu_status_reads != 0);
    expect(bus.memory[0x02E1] == 0xF6 && bus.memory[0x02E5] == 0xEC);
    for (unsigned i = 0; i < 8; ++i)
        if (bus.memory[0x02E1 + 4*i] == 0xFE)
            expect(bus.memory[0x02E0 + 4*i] == 0xF0);
    expect(scene.snapshot().frame_counter == 0 && scene.snapshot().second_counter == 0x3B &&
           scene.snapshot().minute_counter == 0x8E && scene.snapshot().vitals.health == 49 &&
           scene.snapshot().maze.split_ppu_address_high == 0x28);
    SceneController resumed;
    resumed.restore(scene.snapshot());
    MemoryBus exported;
    resumed.export_legacy_state(exported);
    // Check RAM owned by these typed managers. SceneSnapshot does not yet
    // include the general PPU $FE/$FF shadows or the hardware PPU state.
    for (const unsigned address : {0x10,0x11,0x12,0x14,0x38,0x39,0x3A,0x3B,
                                   0x80,0x8A,0x8B,0xFB,0xFC,0xFD,0x500,0x502})
        if (exported.memory[address] != bus.memory[address])
            throw std::runtime_error("maze interrupt snapshot differs at decimal address " +
                                     std::to_string(address));
    for (unsigned address = 0x02E0; address < 0x0300; ++address)
        expect(exported.memory[address] == bus.memory[address]);
    // The next interrupt consumes the ready frame's pending packet before
    // polling input in frame eight. Seconds and minutes remain untouched.
    expect(scene.try_advance_bank_four_maze_interrupt(bus, callbacks, &idle));
    expect(idle.samples == 1 && callbacks.count == 0 && bus.memory[0x0010] == 1 &&
           bus.memory[0x0500] == 8 && bus.memory[0x0011] == 0x3B);

    auto exit_storage = std::make_unique<RasterMazeBus>();
    auto& exit = *exit_storage;
    SceneController exit_scene;
    prepare(exit, exit_scene);
    exit.memory[0x0500] = 0x0A;
    exit.memory[0x0501] = 0x0C;
    exit.memory[0x0519] = 2;
    exit.memory[0x051A] = 1;
    expect(exit_scene.try_advance_bank_four_maze_interrupt(exit, callbacks, &idle));
    expect(exit.memory[0x00FB] == 0 && exit.mapped_bank == 4 &&
           exit.memory[0x0014] == 0 && exit.memory[0x0029] == 0x2D &&
           exit.memory[0x00FE] == 6 && exit.sprite_hit_waits == 0 && callbacks.count == 0);
    expect(exit_scene.snapshot().opening.prg_bank_shadow == 0);

    auto entry_chain_storage = std::make_unique<RasterMazeBus>();
    auto& entry_chain = *entry_chain_storage;
    SceneController entry_scene;
    prepare(entry_chain, entry_scene);
    entry_chain.memory[0x0500] = 0;
    FixedInput entry_input;
    for (const std::uint8_t expected_frame : {4,5,6,7,8,8}) {
        expect(entry_scene.try_advance_bank_four_maze_interrupt(entry_chain, callbacks, &entry_input));
        expect(entry_chain.memory[0x0500] == expected_frame && callbacks.count == 0 &&
               entry_chain.memory[0x0014] == 0x20 && entry_chain.memory[0x00FB] == 4);
    }
    expect(entry_input.samples == 1 && entry_chain.sprite_hit_waits == 2 &&
           entry_chain.memory[0x0010] == 5 && entry_chain.memory[0x0011] == 0x3B &&
           entry_chain.memory[0x0012] == 0x8E && entry_chain.memory[0x0080] == 0x23);
    expect(entry_scene.maze().state().split_marker_sprite.y == 0xBE &&
           entry_scene.maze().state().split_marker_sprite.tile == 0xFE &&
           entry_chain.memory[0x00F8] == 0x1F && entry_chain.memory[0x00F9] == 0x0C &&
           entry_chain.memory[0x00FA] == 0x0B);

    for (const std::uint8_t kind : {1,2}) {
        auto interaction_storage = std::make_unique<RasterMazeBus>();
        auto& interaction = *interaction_storage;
        SceneController interaction_scene;
        prepare(interaction, interaction_scene);
        interaction.memory[0x0500] = 8;
        interaction.memory[0x0083] = kind;
        interaction.memory[0x0082] = kind == 1 ? 1 : 3;
        interaction.memory[0x009B] = 2;
        FixedInput interaction_input;
        interaction_input.pressed = 0x10;
        expect(interaction_scene.try_advance_bank_four_maze_interrupt(interaction, callbacks, &interaction_input));
        expect(interaction.memory[0x0500] == 0x13 && interaction.memory[0x0081] == kind &&
               interaction.memory[0x007C] == (kind == 1 ? 5 : 6));
        interaction_input.pressed = 0;
        expect(interaction_scene.try_advance_bank_four_maze_interrupt(interaction, callbacks, &interaction_input));
        expect(interaction.memory[0x0500] == 0x14 && interaction.sprite_hit_waits == 1);
        expect(interaction_scene.try_advance_bank_four_maze_interrupt(interaction, callbacks, &interaction_input));
        expect(interaction.memory[0x0500] == 0x15 && interaction.sprite_hit_waits == 1);
        expect(interaction_scene.try_advance_bank_four_maze_interrupt(interaction, callbacks, &interaction_input));
        expect(interaction.memory[0x0500] == 0x16 && interaction.memory[0x0502] == 5 &&
               interaction_input.samples == 1 && interaction.sprite_hit_waits == 2);
        expect(interaction_scene.try_advance_bank_four_maze_interrupt(interaction, callbacks, &interaction_input));
        expect(interaction.memory[0x0500] == 0x16 && interaction.memory[0x0502] == 0 &&
               interaction_input.samples == 2 && interaction.sprite_hit_waits == 3 && callbacks.count == 0);

        auto cancellation = interaction;
        SceneController cancel_scene;
        cancel_scene.restore(interaction_scene.snapshot());
        FixedInput cancel_input;
        cancel_input.pressed = 0x20;
        expect(cancel_scene.try_advance_bank_four_maze_interrupt(cancellation, callbacks, &cancel_input));
        expect(cancellation.memory[0x0500] == 0x1B);
        cancel_input.pressed = 0;
        for (const std::uint8_t frame : {6,7,8,8}) {
            expect(cancel_scene.try_advance_bank_four_maze_interrupt(cancellation, callbacks, &cancel_input));
            expect(cancellation.memory[0x0500] == frame && callbacks.count == 0);
        }
        expect(cancel_input.samples == 2 && cancellation.memory[0x00FB] == 4);

        interaction_input.pressed = 1;
        expect(interaction_scene.try_advance_bank_four_maze_interrupt(interaction, callbacks, &interaction_input));
        expect(interaction.memory[0x0500] == (kind == 1 ? 0x17 : 0x19));
        interaction_input.pressed = 0;
        expect(interaction_scene.try_advance_bank_four_maze_interrupt(interaction, callbacks, &interaction_input));
        expect(interaction.memory[0x0500] == (kind == 1 ? 0x18 : 0x1A));
        expect(interaction_scene.try_advance_bank_four_maze_interrupt(interaction, callbacks, &interaction_input));
        expect(callbacks.count == 0 && interaction_input.samples == 3);
        if (kind == 1)
            expect(interaction.memory[0x0500] == 6 && interaction.memory[0x0501] == 2 &&
                   interaction.memory[0x0518] == 5 && interaction.memory[0x0519] == 0 &&
                   interaction.memory[0x051A] == 2 && interaction.memory[0x00FB] == 4);
        else
            expect(interaction.memory[0x00FB] == 0 && interaction.memory[0x0014] == 0 &&
                   interaction.memory[0x0028] == 1 && interaction.memory[0x0029] == 0x12 &&
                   interaction.mapped_bank == 4);
    }

    constexpr std::array<std::uint8_t,33> native_frames{
        0,1,2,3,4,5,6,7,8,9,0x0A,0x0B,0x0C,0x0D,0x0E,0x0F,0x10,0x11,0x12,0x13,0x14,0x15,0x16,0x17,0x18,0x19,0x1A,0x1B,0x1C,0x1D,0x1E,0x1F,0x20};
    for (const auto frame : native_frames) {
        auto composed_storage = std::make_unique<RasterMazeBus>();
        auto& composed = *composed_storage;
        SceneController composed_scene;
        prepare(composed, composed_scene);
        composed.memory[0x0500] = frame;
        composed.memory[0x007C] = frame == 0x12 ? 2 : 0;
        FixedInput no_press;
        expect(composed_scene.try_advance_bank_four_maze_interrupt(composed, callbacks, &no_press));
        expect(callbacks.count == 0 && composed.memory[0x0010] == 0 &&
               composed.memory[0x0011] == 0x3B && composed.memory[0x0012] == 0x8E);
        expect(no_press.samples == (frame == 8 || frame == 0x10 || frame == 0x16 ? 1u : 0u));
    }
    // The failure setup queues its palette for the following interrupt.
    // After exactly $78 waiting frames the shadow selects bank five, but
    // this interrupt's audio tail still returns the physical mapper to four.
    // Follow type $02 -> $13 through complete ordinary gameplay interrupts,
    // including graphics, queued sound, both damage events, and removal.
    auto visual_storage = std::make_unique<RasterMazeBus>();
    auto& visual = *visual_storage;
    SceneController visual_scene;
    prepare(visual, visual_scene);
    visual.memory[0x0500] = 8;
    visual.memory[0x0038] = 100; visual.memory[0x0039] = 0;
    visual.memory[0x0301] = 1; visual.memory[0x0310] = 0x45;
    FixedInput visual_input;
    unsigned visual_ticks = 0;
    do {
        expect(visual_scene.try_advance_bank_four_maze_interrupt(visual, callbacks, &visual_input));
        ++visual_ticks;
        expect(visual_ticks < 200 && callbacks.count == 0 && visual.memory[0x0500] == 8);
    } while (visual.memory[0x0318] != 8);
    expect(visual_input.samples == visual_ticks && visual.memory[0x0502] == 5 &&
           visual.memory[0x00FE] == 6 && visual.memory[0x00FC] == 0 && visual.memory[0x0080] == 0x23);
    // Audio-less entry points and malformed rebuild inputs reject before
    // the pending palette job, DMA, polling, or raster synchronization.
    for (unsigned reason = 0; reason < 3; ++reason) {
        auto rejected = visual;
        rejected.writes.clear(); rejected.values.clear(); rejected.events.clear();
        rejected.ppu_status_reads = 0;
        if (reason == 1) rejected.maze_bank[0x1963] = 0;
        if (reason == 2) {
            rejected.memory[0x310] = 0x5A;
            rejected.memory[0x520] = 0;
        }
        const auto before = rejected.memory;
        const auto waits = rejected.sprite_hit_waits;
        SceneController rejected_scene;
        FixedInput rejected_input;
        const bool handled = reason == 0 ?
            rejected_scene.advance_bank_four_maze_standard_frame(rejected, &rejected_input) :
            rejected_scene.try_advance_bank_four_maze_interrupt(rejected, callbacks, &rejected_input);
        expect(!handled && rejected.memory == before && rejected.writes.empty() &&
               rejected_input.samples == 0 && rejected.sprite_hit_waits == waits &&
               rejected.ppu_status_reads == 0 && callbacks.count == 0);
    }
    const auto apu_ticks = [](const auto& writes, std::size_t first) {
        unsigned count = 0;
        for (std::size_t i = first; i < writes.size(); ++i)
            if (writes[i] == 0x4015) ++count;
        return count;
    };
    // A rebuild in the last record must leave audio scratch synchronized
    // before the earlier inert record and final OAM allocation run.
    // The complete-interrupt fixture already has many large bus instances;
    // keep this additional snapshot case off the host test stack.
    auto direct_storage = std::make_unique<RasterMazeBus>(visual);
    auto& direct_objects = *direct_storage;
    for (unsigned i = 0; i < 16; ++i) {
        direct_objects.memory[0x320+i] = direct_objects.memory[0x310+i];
        direct_objects.memory[0x310+i] = 0;
    }
    direct_objects.memory[0x301] = 2;
    direct_objects.writes.clear(); direct_objects.values.clear();
    SceneController direct_scene;
    expect(direct_scene.advance_bank_four_maze_objects(direct_objects, callbacks));
    expect(apu_ticks(direct_objects.writes, 0) == 2 && callbacks.count == 0 &&
           direct_objects.memory[0x328] == 9 && direct_objects.mapped_bank == 4);
    auto direct_export = std::make_unique<MemoryBus>();
    direct_scene.export_legacy_state(*direct_export);
    for (const unsigned address : {0,1,2,3,5,6,10,0x301,0x302,0x501,0x518,0x519})
        expect(direct_export->memory[address] == direct_objects.memory[address]);
    for (unsigned address = 0x310; address < 0x400; ++address)
        expect(direct_export->memory[address] == direct_objects.memory[address]);
    auto double_update = visual;
    double_update.writes.clear(); double_update.values.clear();
    double_update.memory[0x500] = 6;
    SceneController double_scene;
    expect(double_scene.advance_bank_four_maze_frame(double_update, callbacks));
    expect(double_update.memory[0x500] == 7 && double_update.memory[0x318] == 10 &&
           double_update.mapped_bank == 4 && apu_ticks(double_update.writes, 0) == 2 && callbacks.count == 0);
    // Continue through the destination rebuild, two mapped audio ticks,
    // rendering enable, scroll, shake, and removal without a gameplay bridge.
    visual.writes.clear(); visual.values.clear();
    expect(visual_scene.try_advance_bank_four_maze_interrupt(visual, callbacks, &visual_input));
    ++visual_ticks;
    expect(apu_ticks(visual.writes, 0) == 3 && visual.memory[0x318] == 9 && callbacks.count == 0);
    do {
        expect(visual_scene.try_advance_bank_four_maze_interrupt(visual, callbacks, &visual_input));
        ++visual_ticks;
        expect(visual_ticks < 300 && callbacks.count == 0);
    } while (visual.memory[0x301] != 0);
    expect(visual_input.samples == visual_ticks && visual.memory[0x501] == 0x0F &&
           visual.memory[0x518] == 1 && visual.memory[0x519] == 6 && visual.mapped_bank == 4);

    auto alternate_visual_storage = std::make_unique<RasterMazeBus>();
    auto& alternate_visual = *alternate_visual_storage;
    SceneController alternate_scene;
    prepare(alternate_visual, alternate_scene);
    alternate_visual.memory[0x500] = 8;
    alternate_visual.memory[0x38] = 100;
    alternate_visual.memory[0x301] = 1; alternate_visual.memory[0x310] = 0x5A;
    FixedInput alternate_input;
    unsigned alternate_ticks = 0;
    do {
        const auto first_write = alternate_visual.writes.size();
        const bool rebuilding = alternate_visual.memory[0x318] == 8 || alternate_visual.memory[0x318] == 13;
        expect(alternate_scene.try_advance_bank_four_maze_interrupt(alternate_visual, callbacks, &alternate_input));
        expect(apu_ticks(alternate_visual.writes, first_write) == (rebuilding ? 3u : 1u));
        ++alternate_ticks;
        expect(alternate_ticks < 400 && callbacks.count == 0);
    } while (alternate_visual.memory[0x301] != 0);
    expect(alternate_input.samples == alternate_ticks && alternate_visual.memory[0x501] == 0x11 &&
           alternate_visual.memory[0x518] == 1 && alternate_visual.memory[0x519] == 0 && alternate_visual.mapped_bank == 4);

    auto text_storage = std::make_unique<RasterMazeBus>();
    auto& text = *text_storage;
    SceneController text_scene;
    prepare(text, text_scene);
    text.memory[0x0500] = 8;
    text.memory[0x0038] = 100; text.memory[0x0039] = 0;
    text.memory[0x0301] = 1; text.memory[0x0310] = 0xE6;
    text.memory[0x00FA] = 0x0B; // Bank-four entry's saved gameplay CHR bank.
    FixedInput text_input;
    for (unsigned tick = 0; tick < 11; ++tick)
        expect(text_scene.try_advance_bank_four_maze_interrupt(text, callbacks, &text_input));
    expect(text.memory[0x0318] == 2);
    text_input.pressed = 1;
    expect(text_scene.try_advance_bank_four_maze_interrupt(text, callbacks, &text_input));
    expect(text.memory[0x0318] == 3 && text.memory[0x00FE] == 6 && text.memory[0x0310] == 0x66);
    text_input.pressed = 0;
    text.writes.clear(); text.values.clear();
    expect(text_scene.try_advance_bank_four_maze_interrupt(text, callbacks, &text_input));
    if (text.memory[0x0318] != 4 || text.memory[0x0502] != 7 || text.memory[0x00FA] != 0x0B)
        throw std::runtime_error("text display state/request/shadow " + std::to_string(text.memory[0x318])+"/"+
            std::to_string(text.memory[0x502])+"/"+std::to_string(text.memory[0xFA]));
    std::vector<std::uint8_t> chr_writes;
    for (std::size_t i = 0; i < text.writes.size(); ++i)
        if (text.writes[i] == 0xDFFF) chr_writes.push_back(text.values[i]);
    expect((chr_writes == std::vector<std::uint8_t>{0x0D,6,3,1,0}));
    text.memory[0x031B] = 0x3F;
    expect(text_scene.try_advance_bank_four_maze_interrupt(text, callbacks, &text_input));
    expect(text.memory[0x031B] == 0x40 && text.memory[0x054D] == 0x81 && text.memory[0x0502] == 1 &&
           text.memory[0x00FE] == 0x0E && callbacks.count == 0);
    // Keep the copied hardware/ROM fixture, restore typed owners, and
    // verify export preserves the CHR shadow without mapping it early.
    auto resumed_text_storage = std::make_unique<RasterMazeBus>(text);
    auto& resumed_text = *resumed_text_storage;
    resumed_text.writes.clear(); resumed_text.values.clear();
    SceneController resumed_text_scene;
    resumed_text_scene.restore(text_scene.snapshot());
    resumed_text_scene.export_legacy_state(resumed_text);
    expect(resumed_text.memory[0x00FA] == 0x0B && resumed_text.memory[0x0318] == 4);
    for (const auto address : resumed_text.writes) expect(address != 0xDFFF);
    text_input.pressed = 2;
    expect(resumed_text_scene.try_advance_bank_four_maze_interrupt(resumed_text, callbacks, &text_input));
    expect(resumed_text.memory[0x0318] == 5 && resumed_text.memory[0x00FE] == 6);
    text_input.pressed = 0;
    resumed_text.writes.clear(); resumed_text.values.clear();
    expect(resumed_text_scene.try_advance_bank_four_maze_interrupt(resumed_text, callbacks, &text_input));
    expect(resumed_text.memory[0x0318] == 6 && resumed_text.memory[0x050B] == 1 && resumed_text.memory[0x0502] == 4);
    chr_writes.clear();
    for (std::size_t i = 0; i < resumed_text.writes.size(); ++i)
        if (resumed_text.writes[i] == 0xDFFF) chr_writes.push_back(resumed_text.values[i]);
    expect((chr_writes == std::vector<std::uint8_t>{0x0B,5,2,1,0}));
    expect(resumed_text_scene.try_advance_bank_four_maze_interrupt(resumed_text, callbacks, &text_input));
    expect(resumed_text.memory[0x0301] == 0 && resumed_text.memory[0x0502] == 6);
    expect(resumed_text_scene.try_advance_bank_four_maze_interrupt(resumed_text, callbacks, &text_input));
    expect(callbacks.count == 0 && text_input.samples == 18 && resumed_text.memory[0x00FE] == 0x1E &&
           resumed_text.memory[0x0500] == 8 && resumed_text.memory[0x00FA] == 0x0B);

    auto diving_defeat_storage = std::make_unique<RasterMazeBus>();
    auto& diving_defeat = *diving_defeat_storage;
    SceneController diving_defeat_scene;
    prepare(diving_defeat, diving_defeat_scene);
    diving_defeat.memory[0x0500] = 8;
    diving_defeat.memory[0x0038] = 100; diving_defeat.memory[0x0039] = 0;
    diving_defeat.memory[0x0301] = 1; diving_defeat.memory[0x0310] = 0xC6;
    FixedInput diving_defeat_input;
    expect(diving_defeat_scene.try_advance_bank_four_maze_interrupt(diving_defeat, callbacks, &diving_defeat_input));
    expect(diving_defeat.memory[0x0318] == 1);
    diving_defeat.memory[0x0319] |= 0x80; // Inject the independently tested hit latch.
    expect(diving_defeat_scene.try_advance_bank_four_maze_interrupt(diving_defeat, callbacks, &diving_defeat_input));
    expect(diving_defeat.memory[0x0318] == 7 && diving_defeat.memory[0x0038] == 120);
    unsigned defeat_ticks = 2;
    while (diving_defeat.memory[0x0301] != 0) {
        expect(diving_defeat_scene.try_advance_bank_four_maze_interrupt(diving_defeat, callbacks, &diving_defeat_input));
        ++defeat_ticks;
        expect(defeat_ticks < 50 && callbacks.count == 0);
    }
    expect(defeat_ticks == 33 && diving_defeat_input.samples == 33);

    auto diving_attack_storage = std::make_unique<RasterMazeBus>();
    auto& diving_attack = *diving_attack_storage;
    SceneController diving_attack_scene;
    prepare(diving_attack, diving_attack_scene);
    diving_attack.memory[0x0500] = 8;
    diving_attack.memory[0x0038] = 0xC8; diving_attack.memory[0x0039] = 0;
    diving_attack.memory[0x0301] = 1; diving_attack.memory[0x0310] = 0xC6;
    diving_attack.memory[0x0311] = 0x68; diving_attack.memory[0x0312] = 0x78;
    diving_attack.memory[0x0318] = 1; diving_attack.memory[0x0319] = 0x40;
    diving_attack.memory[0x031B] = 1;
    FixedInput diving_attack_input;
    unsigned attack_ticks = 0;
    do {
        expect(diving_attack_scene.try_advance_bank_four_maze_interrupt(diving_attack, callbacks, &diving_attack_input));
        ++attack_ticks;
        expect(attack_ticks < 60 && callbacks.count == 0 && diving_attack.memory[0x0500] == 8);
    } while (diving_attack.memory[0x0310] != 0x47);
    expect(attack_ticks == 46 && diving_attack.memory[0x0301] == 2 &&
           diving_attack.memory[0x0320] == 0x53 && diving_attack.memory[0x0328] == 0 &&
           diving_attack.memory[0x0038] == 170);
    while (diving_attack.memory[0x0301] != 1) {
        expect(diving_attack_scene.try_advance_bank_four_maze_interrupt(diving_attack, callbacks, &diving_attack_input));
        ++attack_ticks;
        expect(attack_ticks < 150 && callbacks.count == 0);
    }
    expect(attack_ticks == 112 && diving_attack_input.samples == 112 &&
           diving_attack.memory[0x0038] == 166 && diving_attack.memory[0x0039] == 0 &&
           diving_attack.memory[0x0310] == 0x47 && diving_attack.memory[0x0500] == 8);

    for (const std::uint8_t type : {0xE7,0xE8}) {
        auto opponent_storage = std::make_unique<RasterMazeBus>();
        auto& opponent = *opponent_storage;
        SceneController opponent_scene;
        prepare(opponent, opponent_scene);
        opponent.memory[0x0500] = 8;
        opponent.memory[0x0038] = 100; opponent.memory[0x0039] = 0;
        opponent.memory[0x0301] = 1; opponent.memory[0x0310] = type;
        FixedInput opponent_input;
        expect(opponent_scene.try_advance_bank_four_maze_interrupt(opponent, callbacks, &opponent_input));
        const unsigned hit_count = type == 0xE7 ? 1 : 3;
        expect(opponent.memory[0x0310] == 0xCA && opponent.memory[0x0318] == 1 &&
               opponent.memory[0x031E] == hit_count);
        unsigned ticks = 1;
        for (unsigned hit = 0; hit < hit_count; ++hit) {
            opponent.memory[0x0319] |= 0x80; // Isolate the independently tested hit latch.
            expect(opponent_scene.try_advance_bank_four_maze_interrupt(opponent, callbacks, &opponent_input));
            ++ticks;
            expect(opponent.memory[0x031E] == hit_count-hit-1);
            if (hit+1 != hit_count) {
                expect(opponent.memory[0x0318] == 0x16 && opponent.memory[0x031B] == 15);
                for (unsigned recovery = 0; recovery < 15; ++recovery) {
                    expect(opponent_scene.try_advance_bank_four_maze_interrupt(opponent, callbacks, &opponent_input));
                    ++ticks;
                }
                expect(opponent.memory[0x0318] == 0x11);
            }
        }
        expect(opponent.memory[0x0318] == 0x14);
        expect(opponent_scene.try_advance_bank_four_maze_interrupt(opponent, callbacks, &opponent_input));
        ++ticks;
        expect(opponent.memory[0x0318] == 0x15 && opponent.memory[0x0038] == 150 &&
               opponent.memory[type == 0xE7 ? 0x050D : 0x0509] == 1 &&
               opponent.memory[0x0508] == (type == 0xE8 ? 1 : 0));
        while (opponent.memory[0x0301] != 0) {
            expect(opponent_scene.try_advance_bank_four_maze_interrupt(opponent, callbacks, &opponent_input));
            ++ticks;
            expect(ticks < 100 && callbacks.count == 0 && opponent.memory[0x0500] == 8);
        }
        expect(ticks == (type == 0xE7 ? 34u : 66u) && opponent_input.samples == ticks);
    }
    for (const std::uint8_t type : {0xCF,0xD0}) {
        auto route_storage = std::make_unique<RasterMazeBus>();
        auto& route = *route_storage;
        SceneController route_scene;
        prepare(route, route_scene);
        route.memory[0x0500] = 8;
        route.memory[0x0038] = 100; route.memory[0x0039] = 0;
        route.memory[0x0301] = 1; route.memory[0x0310] = type;
        FixedInput route_input;
        for (unsigned tick = 0; tick < 11; ++tick)
            expect(route_scene.try_advance_bank_four_maze_interrupt(route, callbacks, &route_input));
        expect(route.memory[0x0318] == 2);
        route_input.pressed = 1;
        expect(route_scene.try_advance_bank_four_maze_interrupt(route, callbacks, &route_input));
        expect(route.memory[0x0301] == 0 && route.memory[type == 0xCF ? 0x050A : 0x050C] == 1 &&
               route.memory[0x0502] == 4 && route.memory[0x0523] == (type == 0xCF ? 0x8E : 0x58) &&
               route.memory[0x0524] == 0xA0);
        route_input.pressed = 0;
        expect(route_scene.try_advance_bank_four_maze_interrupt(route, callbacks, &route_input));
        expect(callbacks.count == 0 && route_input.samples == 13 && route.memory[0x0502] == 0 &&
               route.memory[0x0500] == 8);
    }
    auto periodic_storage = std::make_unique<RasterMazeBus>();
    auto& periodic = *periodic_storage;
    SceneController periodic_scene;
    prepare(periodic, periodic_scene);
    periodic.memory[0x0500] = 8;
    periodic.memory[0x0038] = 0xC8; periodic.memory[0x0039] = 0;
    periodic.memory[0x0301] = 1; periodic.memory[0x0310] = 0x47;
    periodic.memory[0x0318] = 1; periodic.memory[0x031B] = 0xFF;
    FixedInput periodic_input;
    expect(periodic_scene.try_advance_bank_four_maze_interrupt(periodic, callbacks, &periodic_input));
    expect(periodic.memory[0x0301] == 2 && periodic.memory[0x0320] == 0x53 &&
           periodic.memory[0x0328] == 0 && periodic.memory[0x031B] == 0x80 && periodic.memory[0x0038] == 185);
    unsigned periodic_ticks = 1;
    while (periodic.memory[0x0301] != 1) {
        expect(periodic_scene.try_advance_bank_four_maze_interrupt(periodic, callbacks, &periodic_input));
        ++periodic_ticks;
        expect(periodic_ticks < 100 && callbacks.count == 0 && periodic.memory[0x0500] == 8);
    }
    expect(periodic_ticks == 67 && periodic_input.samples == 67 && periodic.memory[0x0038] == 181 &&
           periodic.memory[0x0039] == 0 && periodic.memory[0x0310] == 0x47);

    auto supply_storage = std::make_unique<RasterMazeBus>();
    auto& supply = *supply_storage;
    SceneController supply_scene;
    prepare(supply, supply_scene);
    supply.memory[0x0500] = 8;
    supply.memory[0x0038] = 100; supply.memory[0x0039] = 0;
    supply.memory[0x003A] = 10; supply.memory[0x003B] = 0;
    supply.memory[0x0301] = 4;
    supply.memory[0x0310] = 0xDB; supply.memory[0x0320] = 0xE9;
    supply.memory[0x0330] = 0xEA; supply.memory[0x0340] = 0xEB;
    supply.memory[0x051F] = 0;
    FixedInput supply_input;
    for (unsigned tick = 0; tick < 11; ++tick)
        expect(supply_scene.try_advance_bank_four_maze_interrupt(supply, callbacks, &supply_input));
    expect(supply.memory[0x0318] == 2 && supply.memory[0x031B] == 0 && supply_input.samples == 11);
    supply_input.pressed = 1;
    expect(supply_scene.try_advance_bank_four_maze_interrupt(supply, callbacks, &supply_input));
    expect(supply.memory[0x0318] == 3 && supply.memory[0x0310] == 0x5B &&
           supply.memory[0x0508] == 1 && supply.memory[0x0038] == 0xC8 &&
           supply.memory[0x003A] == 0x90 && supply.memory[0x003B] == 1 && supply.memory[0x0502] == 4);
    supply_input.pressed = 0;
    for (unsigned stage = 4; stage <= 7; ++stage) {
        expect(supply_scene.try_advance_bank_four_maze_interrupt(supply, callbacks, &supply_input));
        expect(supply.memory[0x0318] == stage);
    }
    expect(supply.memory[0x051F] == 3);
    expect(supply_scene.try_advance_bank_four_maze_interrupt(supply, callbacks, &supply_input));
    expect(supply.memory[0x0301] == 3 && supply.memory[0x0310] == 0xE9 &&
           supply.memory[0x0320] == 0xEA && supply.memory[0x0330] == 0xEB &&
           supply.memory[0x0523] == 0xA9 && supply.memory[0x0524] == 0xA0 && supply.memory[0x0502] == 4);
    // Consume the final queued PPU stream before the remaining indicators
    // blink on the next ordinary frame. Exactly one sample per interrupt.
    expect(supply_scene.try_advance_bank_four_maze_interrupt(supply, callbacks, &supply_input));
    expect(callbacks.count == 0 && supply_input.samples == 18 && supply.memory[0x0502] == 0 &&
           supply.memory[0x0500] == 8 && supply.memory[0x0038] == 0xC8);
    for (unsigned slot = 0; slot < 3; ++slot) {
        const unsigned record = 0x0310+16*slot;
        expect(supply.memory[record+8] == 1 && supply.memory[record+1] ==
               ((supply.memory[record+11]&0x10) ? 0xF0 : 0xC7));
    }

    auto effects_storage = std::make_unique<RasterMazeBus>();
    auto& effects = *effects_storage;
    SceneController effects_scene;
    prepare(effects, effects_scene);
    effects.memory[0x0500] = 8;
    effects.memory[0x0038] = 0xC8; effects.memory[0x0039] = 0;
    effects.memory[0x0301] = 1; effects.memory[0x0310] = 0x56;
    effects.memory[0x0508] = 1; effects.memory[0x050A] = 0;
    effects.memory[0x0085] = 0; effects.memory[0x0108] = 0;
    effects.memory[0x000A] = 0;
    FixedInput effects_input;
    bool saw_group = false, saw_child = false, saw_exit = false;
    for (unsigned tick = 0; tick < 64; ++tick) {
        expect(effects_scene.try_advance_bank_four_maze_interrupt(effects, callbacks, &effects_input));
        expect(callbacks.count == 0 && effects.memory[0x0500] == 8);
        for (unsigned slot = 0; slot < effects.memory[0x0301]; ++slot) {
            const unsigned address = 0x0310+16*slot;
            const unsigned type = effects.memory[address]&0x3F;
            if (type == 0x17) {
                saw_group = true;
                if (effects.memory[address+8] == 3) saw_exit = true;
            }
            if (type == 0x19) saw_child = true;
        }
    }
    expect(saw_group && saw_child && saw_exit && effects_input.samples == 64);

    auto recurring_storage = std::make_unique<RasterMazeBus>();
    auto& recurring = *recurring_storage;
    SceneController recurring_scene;
    prepare(recurring, recurring_scene);
    recurring.memory[0x0500] = 8;
    recurring.memory[0x0038] = 0xC8; recurring.memory[0x0039] = 0;
    recurring.memory[0x0301] = 1; recurring.memory[0x0310] = 0x58;
    FixedInput recurring_input;
    for (unsigned tick = 0; tick < 16; ++tick)
        expect(recurring_scene.try_advance_bank_four_maze_interrupt(recurring, callbacks, &recurring_input));
    expect(callbacks.count == 0 && recurring_input.samples == 16 && recurring.memory[0x0500] == 8 &&
           recurring.memory[0x0038] == 180 && recurring.memory[0x0039] == 0 &&
           recurring.memory[0x0318] == 2 && recurring.memory[0x031B] == 20 && recurring.memory[0x031A] == 0);

    auto thrower_storage = std::make_unique<RasterMazeBus>();
    auto& thrower = *thrower_storage;
    SceneController thrower_scene;
    prepare(thrower, thrower_scene);
    thrower.memory[0x0500] = 8;
    thrower.memory[0x0038] = 150; thrower.memory[0x0039] = 0;
    thrower.memory[0x0301] = 1;
    thrower.memory[0x0310] = 0xC1; thrower.memory[0x0311] = 0x68;
    thrower.memory[0x0312] = 0x78; thrower.memory[0x0315] = 2;
    thrower.memory[0x0318] = 1; thrower.memory[0x0319] = 0x40;
    thrower.memory[0x031A] = 0xC0; thrower.memory[0x031B] = 0x31;
    thrower.memory[0x051F] = 2;
    FixedInput thrower_input;
    expect(thrower_scene.try_advance_bank_four_maze_interrupt(thrower, callbacks, &thrower_input));
    expect(thrower.memory[0x0301] == 2 && thrower.memory[0x0320] == 0xC2 &&
           thrower.memory[0x0322] == 0x78 && thrower.memory[0x0328] == 0);
    // Feed the hit latch already independently tested in $8E13. The child
    // initializes on this second pass; the parent enters recoil/reward.
    thrower.memory[0x0319] = 0xC0;
    expect(thrower_scene.try_advance_bank_four_maze_interrupt(thrower, callbacks, &thrower_input));
    expect(thrower.memory[0x0318] == 2 && thrower.memory[0x0038] == 160 &&
           thrower.memory[0x0328] == 1);
    expect(thrower_scene.try_advance_bank_four_maze_interrupt(thrower, callbacks, &thrower_input));
    expect(thrower.memory[0x0318] == 3 && thrower.memory[0x051F] == 3);
    unsigned thrower_ticks = 3;
    while (thrower.memory[0x0301] != 0) {
        expect(thrower_scene.try_advance_bank_four_maze_interrupt(thrower, callbacks, &thrower_input));
        ++thrower_ticks;
        expect(thrower_ticks < 100 && callbacks.count == 0 && thrower.memory[0x0500] == 8);
    }
    expect(thrower_ticks == 92 && thrower_input.samples == 92 &&
           thrower.memory[0x0038] == 126 && thrower.memory[0x0039] == 0);

    auto hazard_storage = std::make_unique<RasterMazeBus>();
    auto& hazard = *hazard_storage;
    SceneController hazard_scene;
    prepare(hazard, hazard_scene);
    hazard.memory[0x0500] = 8;
    hazard.memory[0x0038] = 0xC8; hazard.memory[0x0039] = 0;
    hazard.memory[0x0301] = 1;
    hazard.memory[0x0310] = 0xC2;
    hazard.memory[0x0312] = 0x40;
    FixedInput hazard_input;
    unsigned hazard_ticks = 0;
    bool saw_impact = false;
    do {
        expect(hazard_scene.try_advance_bank_four_maze_interrupt(hazard, callbacks, &hazard_input));
        ++hazard_ticks;
        expect(callbacks.count == 0 && hazard.memory[0x0500] == 8);
        if (hazard.memory[0x0310] == 0x53) saw_impact = true;
        if (hazard.memory[0x0310] == 0xC2 && hazard.memory[0x0311] == 0x90)
            expect(hazard.memory[0x0038] == 0xAA && hazard.memory[0x0039] == 0);
        expect(hazard_ticks < 100);
    } while (hazard.memory[0x0301] != 0);
    expect(saw_impact && hazard_ticks == 91 && hazard_input.samples == hazard_ticks &&
           hazard.memory[0x0038] == 0xA6 && hazard.memory[0x0039] == 0 &&
           hazard_scene.vitals().state().health == 0xA6);

    auto failure_storage = std::make_unique<RasterMazeBus>();
    auto& failure = *failure_storage;
    SceneController failure_scene;
    prepare(failure, failure_scene);
    failure.memory[0x0500] = 0x1F;
    FixedInput failure_input;
    expect(failure_scene.try_advance_bank_four_maze_interrupt(failure, callbacks, &failure_input));
    expect(failure.memory[0x0500] == 0x20 && failure.memory[0x058F] == 0x78 &&
           failure.memory[0x0502] == 5);
    for (unsigned tick = 1; tick <= 0x78; ++tick) {
        expect(failure_scene.try_advance_bank_four_maze_interrupt(failure, callbacks, &failure_input));
        expect(failure.memory[0x058F] == 0x78 - tick && callbacks.count == 0);
        if (tick != 0x78)
            expect(failure.memory[0x00FB] == 4 && failure.memory[0x0500] == 0x20);
    }
    expect(failure.memory[0x00FB] == 5 && failure.mapped_bank == 4 &&
           failure.memory[0x0500] == 3 && failure.memory[0x013F] == failure.maze_bank[0x45C + 0x0E] &&
           failure.memory[0x00FE] == 6 && failure_input.samples == 0);
    expect(failure_scene.snapshot().opening.prg_bank_shadow == 5 &&
           failure_scene.snapshot().opening.frame_index == 3 &&
           failure_scene.snapshot().maze.health_failure_countdown == 0);
    expect(!failure_scene.try_advance_bank_four_maze_interrupt(failure, callbacks, &failure_input));

    // Prefix request two samples hardware tiles. Its literal length must
    // stay safe when actual tile bytes differ from the inert preflight PPU.
    for (const std::uint8_t tile : {0,0x7F,0x80,0xFF}) {
        auto sampled_storage = std::make_unique<RasterMazeBus>();
        auto& sampled = *sampled_storage;
        SceneController sampled_scene;
        prepare(sampled, sampled_scene);
        sampled.memory[0x0500] = 8;
        sampled.memory[0x0502] = 2;
        sampled.memory[0x054A] = 0x28;
        sampled.memory[0x054B] = 0;
        sampled.memory[0x054C] = 4;
        sampled.memory[0x2007] = tile;
        FixedInput no_press;
        expect(sampled_scene.try_advance_bank_four_maze_interrupt(sampled, callbacks, &no_press));
        expect(callbacks.count == 0 && no_press.samples == 1 && sampled.memory[0x0502] == 0);
        for (unsigned i = 0; i < 4; ++i)
            expect(sampled.memory[0x054D+i] == tile);
        expect(sampled.memory[0x0551] == 0xFF);
    }

    for (unsigned rejection = 0; rejection < 6; ++rejection) {
        auto unsupported_storage = std::make_unique<RasterMazeBus>();
        auto& unsupported = *unsupported_storage;
        SceneController unsupported_scene;
        prepare(unsupported, unsupported_scene);
        if (rejection == 0) unsupported.memory[0x0500] = 0x21;
        if (rejection == 1) unsupported.memory[0x0502] = 8;
        if (rejection == 2) unsupported.maze_bank[0x34] = 0; // $8033 no longer calls $80B3.
        if (rejection == 3) unsupported.memory[0x00FB] = 3;
        if (rejection == 4) {
            unsupported.memory[0x0500] = 8;
            unsupported.memory[0x0301] = 1;
            unsupported.memory[0x0310] = 0xFF; // Untranslated object.
        }
        if (rejection == 5) {
            unsupported.memory[0x0502] = 2;
            unsupported.memory[0x054C] = 0x44;
            unsupported.maze_bank[0x1077] = 0;
            unsupported.maze_bank[0x1078] = 0x20; // Explicit unsupported I/O source.
        }
        FixedInput untouched;
        expect(!unsupported_scene.try_advance_bank_four_maze_interrupt(
            unsupported, callbacks, &untouched));
        expect(unsupported.writes.empty() && unsupported.events.empty() &&
               unsupported.ppu_status_reads == 0 && unsupported.sprite_hit_waits == 0 &&
               untouched.samples == 0);
    }
}

void check_complete_maze_view_frame(const char* path) {
    const auto prepare = [](MappedMazeBus& bus) {
        bus.memory[0x00FB] = 4;
        bus.memory[0x00FF] = 0xB2;
        bus.memory[0x007C] = 2;
        bus.memory[0x00F0] = 0;
        bus.memory[0x0500] = 0x12;
        bus.memory[0x0501] = 0x0E;
        bus.memory[0x0514] = 0x03;
        bus.memory[0x0515] = 0x95;
        bus.memory[0x0516] = 8;
        bus.memory[0x0517] = 8;
        bus.memory[0x0518] = 7;
        bus.memory[0x0519] = 7;
        bus.memory[0x051A] = 0;
        bus.memory[0x051F] = 3;
        bus.memory[0x0520] = 0x20;
        bus.memory[0x0521] = 0;
        bus.memory[0x0522] = 0xC1;
        bus.memory[0x0525] = 0x60;
        bus.memory[0xC34D] = 0x20;
    };
    MappedMazeBus bus;
    load_maze_and_bank_five(bus, path);
    prepare(bus);
    SceneController scene;
    UnexpectedGameplayCall callbacks;
    expect(scene.advance_bank_four_maze_frame(bus, callbacks));
    expect(callbacks.count == 0 && bus.mapped_bank == 4 &&
           bus.memory[0x0500] == 6 && bus.memory[0x0518] == 7 &&
           bus.memory[0x0519] == 7 && bus.memory[0x054A] == 0x2C &&
           bus.memory[0x058E] == 0 && bus.memory[0x06E0] == 1 &&
           bus.memory[0x06E1] == 0x1C &&
           bus.memory[0x0118] == 0x1C);
    expect(scene.maze().state().frame_state == 6 &&
           scene.maze().state().view_audio_cpu_x == 0x1C);
    // $80B3 selects frame $12's $828A; that routine then publishes $82B4
    // before starting the view body. Both scratch stores are observable.
    expect(bus.writes.size() >= 5);
    expect((std::vector<std::uint16_t>(bus.writes.begin(),bus.writes.begin()+5) ==
        std::vector<std::uint16_t>{0x6D,0x6E,0xFF,0x6D,0x6E}));
    expect((std::vector<std::uint8_t>(bus.values.begin(),bus.values.begin()+5) ==
        std::vector<std::uint8_t>{0x8A,0x82,0xB0,0xB4,0x82}));
    std::size_t palette_first = bus.writes.size();
    std::size_t view_sprite_first = bus.writes.size();
    std::size_t sound_last = bus.writes.size();
    for (std::size_t i = 0; i < bus.writes.size(); ++i) {
        if (bus.writes[i] == 0x2007 && bus.values[i] == 0x0F &&
            palette_first == bus.writes.size())
            palette_first = i;
        if (bus.writes[i] == 0x0220 && view_sprite_first == bus.writes.size())
            view_sprite_first = i;
        if (bus.writes[i] == 0x06E1 && bus.values[i] == 0x1C)
            sound_last = i;
    }
    expect(palette_first < view_sprite_first &&
           view_sprite_first < sound_last && sound_last < bus.writes.size());

    // From the annotated (7,7,N) start, $007F=-1 enters the north
    // trap-wall cell (7,6). The $8AD3 room list selects object type $43.
    MappedMazeBus trap_wall;
    load_maze_and_bank_five(trap_wall, path);
    load_fixed_bank(trap_wall, path);
    prepare(trap_wall);
    trap_wall.memory[0x0014] = 0x20;
    trap_wall.memory[0x0300] = 3;
    trap_wall.memory[0x0038] = 0xC2;
    trap_wall.memory[0x003A] = 0x90;
    trap_wall.memory[0x003B] = 1;
    trap_wall.memory[0x007F] = 0xFF;
    SceneController trap_scene;
    expect(trap_scene.advance_bank_four_maze_frame(trap_wall, callbacks));
    expect(trap_wall.memory[0x0518] == 7 &&
           trap_wall.memory[0x0519] == 6 &&
           trap_wall.memory[0x0301] == 1 &&
           trap_wall.memory[0x0310] == 0x43 &&
           trap_wall.memory[0x0118] == 0x1C &&
           trap_wall.memory[0x06E1] == 0x1C);
    // Follow the native redraw -> object composition -> ready -> gameplay
    // sequence without the interrupt wrapper or any gameplay callbacks.
    expect(trap_scene.advance_bank_four_maze_frame(trap_wall, callbacks));
    expect(trap_wall.memory[0x0500] == 7 && trap_wall.memory[0x0318] == 1 &&
           trap_wall.memory[0x031B] == 14);
    FixedInput idle;
    expect(trap_scene.advance_bank_four_maze_frame(trap_wall, callbacks, &idle));
    expect(trap_wall.memory[0x0500] == 8 && trap_wall.memory[0x008A] == 17 &&
           idle.samples == 0);
    expect(trap_scene.advance_bank_four_maze_frame(trap_wall, callbacks, &idle));
    expect(trap_wall.memory[0x0500] == 8 && trap_wall.memory[0x031B] == 13 &&
           idle.samples == 1 && callbacks.count == 0);

    // $0B rebuilds at the existing coordinates, remaps old records, and
    // spawns the current-view object after the final scroll restoration.
    for (const bool retain_enemy : {false, true}) {
        MappedMazeBus turned;
        load_maze_and_bank_five(turned, path);
        load_fixed_bank(turned, path);
        prepare(turned);
        turned.memory[0x0014] = 0x20;
        turned.memory[0x0038] = 0xC2;
        turned.memory[0x003A] = 0x90;
        turned.memory[0x003B] = 1;
        turned.memory[0x0500] = 0x0B;
        turned.memory[0x0519] = 6;
        turned.memory[0x0072] = 1; // Left turn, already reflected in facing.
        turned.memory[0x007E] = 0x7F;
        turned.memory[0x007F] = 0x80; // Must not be applied on this rebuild.
        turned.memory[0x00FD] = 0x12;
        turned.memory[0x00FC] = 0x34;
        turned.memory[0x0088] = 5;
        turned.memory[0x0089] = 6;
        turned.memory[0x0301] = 1;
        turned.memory[0x0310] = retain_enemy ? 0xD1 : 0x43;
        turned.memory[0x0311] = 0x77;
        turned.memory[0x0318] = 7;
        turned.memory[0x031B] = 0xAA;
        SceneController turn_scene;
        FixedInput untouched_input;
        expect(turn_scene.advance_bank_four_maze_frame(turned, callbacks, &untouched_input));
        expect(callbacks.count == 0 && untouched_input.samples == 0);
        expect(turned.memory[0x0500] == 6 && turned.memory[0x0518] == 7 &&
               turned.memory[0x0519] == 6 && turned.memory[0x007C] == 0 &&
               turned.memory[0x00FD] == 0 && turned.memory[0x00FC] == 0 &&
               turned.memory[0x0088] == 0 && turned.memory[0x0089] == 0 &&
               (turned.memory[0x00FF] & 3) == 0 && turned.memory[0x0502] == 5);
        expect(turned.memory[0x0301] == 1); // A survivor suppresses $8AD3 spawning.
        if (retain_enemy)
            expect(turned.memory[0x0310] == 0x53 && turned.memory[0x0318] == 0 &&
                   turned.memory[0x0311] == 0x77 && turned.memory[0x031B] == 0xAA);
        expect(turned.memory[0x0310] == (retain_enemy ? 0x53 : 0x43));
        expect(turned.memory[0x0118] == 0); // No $82E9 sound-$1C tail on $0B.
        std::size_t last_scroll = 0, last_type_store = 0;
        for (std::size_t i = 0; i < turned.writes.size(); ++i) {
            if (turned.writes[i] == 0x2005) last_scroll = i;
            if (turned.writes[i] == 0x0310) last_type_store = i;
        }
        expect(last_scroll != 0 && (retain_enemy ? last_type_store < last_scroll :
                                                 last_scroll < last_type_store));
        const auto snapshot = turn_scene.maze().state();
        expect(snapshot.active_object_count == turned.memory[0x0301] &&
               snapshot.frame_state == 6 && snapshot.enemy_flash_step == 0 &&
               snapshot.enemy_shake_step == 0);
        expect(turn_scene.snapshot().vitals.health == 0xC2 &&
               turn_scene.snapshot().sprites.ammo_low == 0x90 &&
               turn_scene.snapshot().sprites.ammo_high == 1);
        if (!retain_enemy) {
            expect(turn_scene.advance_bank_four_maze_frame(turned, callbacks));
            expect(turn_scene.advance_bank_four_maze_frame(turned, callbacks));
            expect(turn_scene.advance_bank_four_maze_frame(turned, callbacks, &untouched_input));
            expect(turned.memory[0x0500] == 8 && untouched_input.samples == 1 &&
                   callbacks.count == 0);
        }
    }
    for (unsigned rejection = 0; rejection < 6; ++rejection) {
        MappedMazeBus unsupported;
        load_maze_and_bank_five(unsupported, path);
        load_fixed_bank(unsupported, path);
        prepare(unsupported);
        unsupported.memory[0x0500] = 0x0B;
        if (rejection == 0) unsupported.maze_bank[0x216] = 0; // Changed $8B2D call.
        if (rejection == 1) std::fill(unsupported.maze_bank.begin()+0x19AE,
            unsupported.maze_bank.begin()+0x1AAE,0x80); // Cyclic background.
        if (rejection == 2) unsupported.maze_bank[0x1027] = 0; // Changed strip pointer.
        if (rejection == 3) {
            unsupported.memory[0x0301] = 16;
            unsupported.maze_bank[0x21F] = 0; // Changed $9963 builder target.
        }
        if (rejection == 4) unsupported.memory[0x051A] = 4;
        if (rejection == 5) unsupported.memory[0x0501] = 18;
        SceneController unsupported_scene;
        FixedInput untouched_input;
        expect(!unsupported_scene.advance_bank_four_maze_frame(
            unsupported, callbacks, &untouched_input));
        expect(unsupported.writes.empty() && untouched_input.samples == 0);
    }

    MappedMazeBus changed;
    load_maze_and_bank_five(changed, path);
    prepare(changed);
    changed.maze_bank[0x2D7] = 0; // $82D7 no longer calls $9963.
    SceneController changed_scene;
    expect(!changed_scene.advance_bank_four_maze_frame(changed, callbacks));
    expect(changed.writes.empty());

    MappedMazeBus bad_template;
    load_maze_and_bank_five(bad_template, path);
    prepare(bad_template);
    std::fill(bad_template.maze_bank.begin()+0x19AE,
              bad_template.maze_bank.begin()+0x1AAE,0x80);
    SceneController bad_template_scene;
    expect(!bad_template_scene.advance_bank_four_maze_frame(
        bad_template, callbacks));
    expect(bad_template.writes.empty());

    MappedMazeBus bad_overlay_stub;
    load_maze_and_bank_five(bad_overlay_stub, path);
    prepare(bad_overlay_stub);
    bad_overlay_stub.memory[0x050A] = 1;
    bad_overlay_stub.memory[0x0520] = 0;
    SceneController bad_overlay_scene;
    expect(!bad_overlay_scene.advance_bank_four_maze_frame(
        bad_overlay_stub, callbacks));
    expect(bad_overlay_stub.writes.empty());
}

void check_maze_frame_12_other_branches(const char* path) {
    constexpr std::array<std::uint16_t, 9> targets{
        0x82B3, 0x82B3, 0x82B4, 0x82FE, 0x82EE,
        0x82B3, 0x82B3, 0x8305, 0x8308};
    for (const std::uint8_t selector :
         std::array<std::uint8_t, 8>{0, 1, 3, 4, 5, 6, 7, 8}) {
        MemoryBus bus;
        load_maze_bank(bus, path);
        bus.memory[0x00FF] = 0xB6;
        bus.memory[0x00FB] = 4;
        bus.memory[0x0014] = 0x20;
        bus.memory[0x0500] = 0x12;
        bus.memory[0x051A] = 1;
        bus.memory[0x007C] = selector;
        SceneController scene;
        UnexpectedGameplayCall callbacks;
        expect(scene.advance_bank_four_maze_frame(bus, callbacks));
        expect(callbacks.count == 0 && bus.memory[0x00FF] == 0xB4 &&
               bus.memory[0x006D] == static_cast<std::uint8_t>(targets[selector]) &&
               bus.memory[0x006E] == static_cast<std::uint8_t>(targets[selector] >> 8) &&
               scene.maze().state().indirect_handler == targets[selector]);
        const bool resets = selector == 3 || selector == 4 || selector == 7;
        expect(bus.memory[0x00FB] == (resets ? 0 : 4) &&
               bus.memory[0x0014] == (resets ? 0 : 0x20) &&
               scene.encounters().state().prg_bank_shadow ==
                   (resets ? 0 : 4) &&
               static_cast<std::uint8_t>(scene.phase()) ==
                   (resets ? 0 : 0x20));
        const std::uint8_t frame = selector == 4 ? 1 :
            selector == 7 || selector == 8 ? 2 : 0x12;
        expect(bus.memory[0x0500] == frame &&
               scene.maze().state().frame_state == frame &&
               bus.memory[0x051A] == (selector == 4 ? 3 : 1));
        expect(bus.writes.size() == (selector == 4 ? 9 :
            selector == 7 ? 8 : selector == 3 ? 7 :
            selector == 8 ? 6 : 5));
        expect(bus.writes[0] == 0x006D && bus.writes[1] == 0x006E &&
               bus.writes[2] == 0x00FF && bus.writes[3] == 0x006D &&
               bus.writes[4] == 0x006E);
        for (const std::uint16_t address : bus.writes)
            expect(address != 0x2000);
    }
    for (const std::uint8_t selector :
         std::array<std::uint8_t, 2>{2, 9}) {
        MemoryBus bus;
        load_maze_bank(bus, path);
        bus.memory[0x0500] = 0x12;
        bus.memory[0x007C] = selector;
        SceneController scene;
        expect(!scene.advance_bank_four_maze_frame(bus));
        expect(bus.writes.empty());
    }
    MemoryBus changed;
    load_maze_bank(changed, path);
    changed.memory[0x0500] = 0x12;
    changed.memory[0x007C] = 4;
    changed.memory[0x82A9] = 0; // Branch word for selector four.
    SceneController scene;
    expect(!scene.advance_bank_four_maze_frame(changed));
    expect(changed.writes.empty());
}

} // namespace

int main(int argc, char** argv) {
    if (argc == 3 && std::string(argv[2]) == "--readback") {
        check_ppu_readback_view(argv[1]); return 0;
    }
    if (argc != 2)
        return 2;
    check_room_setup(argv[1]);
    check_navigation(argv[1]);
    check_later_room_events(argv[1]);
    check_frame_dispatch(argv[1]);
    check_frame_state_10(argv[1]);
    check_frame_state_16(argv[1]);
    check_frame_state_0e(argv[1]);
    check_render_disable_frames(argv[1]);
    check_maze_view_oam_helpers(argv[1]);
    check_maze_map_view(argv[1]);
    check_maze_view_object_spawn(argv[1]);
    check_maze_grenade_display_slot(argv[1]);
    check_maze_grenade_icon_upload(argv[1]);
    check_maze_grenade_new_a_action(argv[1]);
    check_maze_idle_input(argv[1]);
    check_maze_active_attack_input(argv[1]);
    check_maze_object_updates(argv[1]);
    check_maze_pickup_objects(argv[1]);
    check_maze_enemy_objects(argv[1]);
    check_maze_drawing_requests(argv[1]);
    check_maze_object_frame(argv[1]);
    check_maze_standard_frame(argv[1]);
    check_maze_ready_and_turn_frames(argv[1]);
    check_maze_alert_and_blank_hud(argv[1]);
    check_maze_view_overlay_upload(argv[1]);
    check_maze_interaction_graphics(argv[1]);
    check_maze_interaction_selector(argv[1]);
    check_maze_background_template(argv[1]);
    check_maze_view_decoration(argv[1]);
    check_maze_view_edge_details(argv[1]);
    check_maze_view_builder(argv[1]);
    check_maze_map_field_graphics(argv[1]);
    check_maze_view_palette_clear();
    check_maze_nametable_strip_copy(argv[1]);
    check_maze_object_reorientation(argv[1]);
    check_maze_edge_and_common_rom_flow(argv[1]);
    check_maze_frame_0d(argv[1]);
    check_maze_uploader_installation(argv[1]);
    check_maze_initial_view_frame(argv[1]);
    check_maze_entry_frames(argv[1]);
    check_entry_audio_queue_wrap(argv[1]);
    check_maze_interaction_frames(argv[1]);
    check_maze_interaction_destinations(argv[1]);
    check_maze_destination_and_cancel_frames(argv[1]);
    check_maze_destination_frame_rejection(argv[1]);
    check_maze_health_failure_frames(argv[1]);
    check_maze_resume_view_frames(argv[1]);
    check_maze_descending_hazard_rom(argv[1]);
    check_maze_throwing_enemy_rom(argv[1]);
    check_maze_effect_family_rom(argv[1]);
    check_maze_supply_and_indicators_rom(argv[1]);
    check_maze_periodic_hazards_and_route_gates_rom(argv[1]);
    check_maze_multi_stage_opponent_rom(argv[1]);
    check_maze_diving_enemy_rom(argv[1]);
    check_maze_text_interaction_rom(argv[1]);
    check_maze_visual_event_stages_rom(argv[1]);
    check_maze_visual_rebuild_bodies_rom(argv[1]);
    check_maze_interrupt_raster(argv[1]);
    check_complete_maze_interrupt(argv[1]);
    check_complete_maze_view_frame(argv[1]);
    check_maze_frame_12_other_branches(argv[1]);
}
