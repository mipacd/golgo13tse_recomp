#include "gameplay.hpp"
#include "scene_controller.hpp"

#include <array>
#include <cstdint>
#include <fstream>
#include <stdexcept>
#include <vector>

using namespace golgo13::decomp;

namespace {

void expect(bool value) {
    if (!value)
        throw std::runtime_error("fixed-bank retry handoff differs from ROM");
}

class MemoryBus final : public BootBus {
public:
    std::array<std::uint8_t, 65536> memory{};
    std::vector<std::uint16_t> writes;
    std::uint8_t read(std::uint16_t address) override { return memory[address]; }
    void write(std::uint16_t address, std::uint8_t value) override {
        memory[address] = value;
        writes.push_back(address);
    }
    void wait_for_vblank() override {}
    void set_interrupts_enabled(bool) override {}
    void set_stack_pointer(std::uint8_t) override {}
};

class NoCallbacks final : public OpeningCall, public GameplayCall {
public:
    void call(BootBus&, std::uint16_t) override {
        throw std::runtime_error("retry used untranslated callback");
    }
};

void load_fixed_bank(MemoryBus& bus, const char* path) {
    std::ifstream rom(path, std::ios::binary);
    expect(static_cast<bool>(rom));
    rom.seekg(16 + 7 * 16384);
    rom.read(reinterpret_cast<char*>(bus.memory.data() + 0xC000), 16384);
    expect(rom.gcount() == 16384);
    expect(bus.memory[0xE664] == 0xAD && bus.memory[0xE712] == 0x32 &&
           bus.memory[0xE85E] == 0xA9);
}

void load_audio_bank(MemoryBus& bus, const char* path) {
    std::ifstream rom(path, std::ios::binary);
    expect(static_cast<bool>(rom));
    rom.seekg(16 + 5 * 16384);
    rom.read(reinterpret_cast<char*>(bus.memory.data() + 0x8000), 16384);
    expect(rom.gcount() == 16384 && bus.memory[0xA0C9] == 0xA5);
}

void prepare(MemoryBus& bus, const char* path, std::uint8_t room,
             std::uint8_t variant, std::uint8_t ammo_low,
             std::uint8_t ammo_high) {
    load_fixed_bank(bus, path);
    bus.memory[0x0600] = 0x60;
    bus.memory[0x013E] = 1;
    bus.memory[0x013F] = room;
    bus.memory[0x0100] = variant;
    bus.memory[0x0014] = 3;
    bus.memory[0x0038] = 2;
    bus.memory[0x003A] = ammo_low;
    bus.memory[0x003B] = ammo_high;
    bus.memory[0x0035] = 7;
    bus.memory[0x00FF] = 0xB0;
    bus.memory[0x00FB] = 5;
    bus.memory[0x0541] = 0xB0;
    bus.memory[0x0542] = 6;
    bus.memory[0x010B] = 0x80;
}

void run_nested_retry_tick(MemoryBus& bus, SceneController& scene, NoCallbacks& callbacks) {
    OpeningEngineManager program;
    program.import_legacy_state(bus);
    (void)program.begin_scene_ram_program(bus);
    scene.import_legacy_state(bus);
    bool terminated=false;
    expect(scene.try_advance_fixed_opening_tick(bus,callbacks,&terminated));
    expect(terminated);
}

void run(MemoryBus& bus, SceneController& scene) {
    NoCallbacks callbacks;
    run_nested_retry_tick(bus,scene,callbacks);
    expect(bus.memory[0x013E] == 0 && bus.memory[0x0038] == 0xC8 &&
           bus.memory[0x0039] == 0 && bus.memory[0x0106] == 3 &&
           bus.memory[0x0541] == 0xB0 && bus.memory[0x0542] == 6 &&
           bus.memory[0x010B] == 0 && (bus.memory[0x00FF] & 0x80) != 0);
    expect(scene.clock().state().frame == 1);
}

void check_retry_routes(const char* path) {
    {
        MemoryBus table;
        load_fixed_bank(table, path);
        for (unsigned variant = 0; variant < 16; ++variant) {
            const std::uint16_t entry = static_cast<std::uint16_t>(
                0xE712 + variant * 2);
            const std::uint16_t list = static_cast<std::uint16_t>(
                table.memory[entry] | (table.memory[entry + 1] << 8));
            const std::uint16_t next = variant == 15 ? 0xE85A :
                static_cast<std::uint16_t>(table.memory[entry + 2] |
                    (table.memory[entry + 3] << 8));
            expect(list >= 0xE732 && next <= 0xE85A &&
                   next - list == 1 + 4 * table.memory[list]);
        }
        OpeningEngineManager opening;
        const auto ordinary = opening.retry_room(table, 0, 1);
        const auto wrapped = opening.retry_room(table, 0x80, 1);
        expect(ordinary && wrapped && ordinary->found && wrapped->found &&
               ordinary->list_cpu_address == wrapped->list_cpu_address &&
               ordinary->pending_room == wrapped->pending_room &&
               ordinary->packed_scroll == wrapped->packed_scroll &&
               ordinary->sound_variant == wrapped->sound_variant);
        const auto empty_wrapped = opening.retry_room(table, 0x8A, 1);
        expect(empty_wrapped && !empty_wrapped->found &&
               empty_wrapped->sound_variant == 0x8A);
        const auto ram_empty = opening.retry_room(table, 0x90, 1);
        expect(ram_empty && !ram_empty->found && ram_empty->list_cpu_address == 0x0103 &&
               ram_empty->sound_variant == 0x90);
        expect(!opening.retry_room(table, 0xB4, 1)); // Adjacent word points into I/O $4305.
    }
    {
        MemoryBus bus;
        prepare(bus, path, 1, 0, 4, 1);
        SceneController scene;
        run(bus, scene);
        expect(bus.memory[0x0029] == 1 && bus.memory[0x002A] == 0 &&
               bus.memory[0x002B] == 0xA1 && bus.memory[0x001B] == 0 &&
               bus.memory[0x0100] == 0 && bus.memory[0x0014] == 0 &&
               bus.memory[0x00FB] == 0 && bus.memory[0x003A] == 0x82 &&
               bus.memory[0x003B] == 0);
        expect(scene.rooms().state().pending_room == 1 &&
               scene.sprites().state().ammo_low == 0x82);
    }
    {
        MemoryBus bus;
        prepare(bus, path, 1, 0x80, 4, 1);
        SceneController scene;
        run(bus, scene); // $E682 wraps to variant-zero's pointer.
        expect(bus.memory[0x0029] == 1 && bus.memory[0x0100] == 0 &&
               scene.rooms().state().pending_room == 1);
    }
    {
        MemoryBus bus;
        prepare(bus, path, 0x69, 0, 2, 0);
        SceneController scene;
        run(bus, scene);
        expect(bus.memory[0x0017] == 0x69 && bus.memory[0x0029] == 0x49 &&
               bus.memory[0x002A] == 0 && bus.memory[0x0100] == 0x0F &&
               bus.memory[0x002B] == 0x93 && bus.memory[0x003A] == 10 &&
               bus.memory[0x0004] == 0x5A && bus.memory[0x0005] == 0xE8);
    }
    {
        MemoryBus bus;
        prepare(bus, path, 0x50, 0, 0, 0);
        SceneController scene;
        run(bus, scene);
        expect(bus.memory[0x0017] == 0x50 && bus.memory[0x0035] == 0 &&
               bus.memory[0x00FB] == 2 && bus.memory[0x0014] == 0x10 &&
               bus.memory[0x003A] == 10);
    }
    {
        MemoryBus bus;
        prepare(bus, path, 0x78, 0, 0x12, 0);
        SceneController scene;
        run(bus, scene);
        expect(bus.memory[0x0501] == 0 && bus.memory[0x0500] == 3 &&
               bus.memory[0x0502] == 0 && bus.memory[0x00FB] == 4 &&
               bus.memory[0x0014] == 0x20 && bus.memory[0x003A] == 10);
    }
    {
        MemoryBus bus;
        prepare(bus, path, 0x77, 0, 1, 0);
        bus.memory[0x0029] = 0x77; // $E85E exempts pending room $77 from the floor.
        SceneController scene;
        run(bus, scene);
        expect(bus.memory[0x0014] == 0x10 && bus.memory[0x003A] == 0);
    }
    {
        MemoryBus bus;
        prepare(bus, path, 1, 10, 3, 0); // Variant ten has an empty list.
        SceneController scene;
        run(bus, scene);
        expect(bus.memory[0x0029] == 0 && bus.memory[0x002A] == 0 &&
               bus.memory[0x002B] == 0 && bus.memory[0x0014] == 0 &&
               bus.memory[0x003A] == 10);
    }
    {
        MemoryBus bus;
        prepare(bus, path, 1, 0, 4, 0);
        const std::uint16_t list = static_cast<std::uint16_t>(
            bus.memory[0xE712] | (bus.memory[0xE713] << 8));
        bus.memory[list] = 1; // $E693 tests only whether this is zero.
        bus.memory[list + 1] = 2; // First record does not match room one.
        bus.memory[list + 5] = 1; // Second record lies beyond count.
        bus.memory[list + 6] = 0x29;
        bus.memory[list + 7] = 0xB3;
        bus.memory[list + 8] = 0x7A;
        SceneController scene;
        run(bus, scene);
        expect(bus.memory[0x0029] == 0x29 &&
               bus.memory[0x002A] == 0xB0 &&
               bus.memory[0x0100] == 3 &&
               bus.memory[0x002B] == 0x7A &&
               bus.memory[0x0004] == static_cast<std::uint8_t>(list));
    }
    {
        MemoryBus bus;
        load_fixed_bank(bus, path);
        const std::uint16_t list = static_cast<std::uint16_t>(
            bus.memory[0xE712] | (bus.memory[0xE713] << 8));
        bus.memory[list] = 1;
        for (unsigned probe = 0; probe < 64; ++probe)
            bus.memory[list + 1 + probe * 4] = 2;
        bus.memory[list + 253] = 1; // Last distinct eight-bit Y offset.
        bus.memory[list + 254] = 0x31;
        bus.memory[list + 255] = 0x93;
        bus.memory[list + 256] = 0x66; // $E6B9 wraps Y and ignores this.
        OpeningEngineManager opening;
        const auto retry = opening.retry_room(bus, 0, 1);
        expect(retry && retry->found && retry->pending_room == 0x31 &&
               retry->packed_scroll == 0x90 &&
               retry->sound_variant == 3 &&
               retry->spawn_coordinate == 1);
    }
    {
        MemoryBus bus;
        prepare(bus, path, 0, 0, 2, 0); // Nonempty variant-zero list has no room zero.
        SceneController scene;
        scene.import_legacy_state(bus);
        class UnusedCall final : public GameplayCall {
        public:
            void call(BootBus&, std::uint16_t) override {
                throw std::runtime_error("unexpected callback");
            }
        } calls;
        bus.writes.clear();
        bool terminated = false;
        expect(!scene.try_advance_fixed_opening_tick(bus, calls, &terminated));
        expect(!terminated && bus.writes.empty());
    }
}

void check_fixed_early_exits(const char* path) {
    {
        MemoryBus bus;
        prepare(bus, path, 1, 0, 4, 0);
        load_audio_bank(bus, path);
        bus.memory[0x013A] = 2; // $CA03 branches before the retry flag.
        bus.memory[0x013B] = 0x51;
        bus.memory[0x013C] = 0x67;
        SceneController scene;
        NoCallbacks calls;
        scene.import_legacy_state(bus);
        run_nested_retry_tick(bus,scene,calls);
        expect(bus.memory[0x013E] == 1 && bus.memory[0x013A] == 1 &&
               bus.memory[0x0238] == 0x51 && bus.memory[0x023B] == 0x67 &&
               bus.memory[0x0541] == 0xB0 && bus.memory[0x00FB] == 0 &&
               (bus.memory[0x00FF] & 0x80) != 0);
    }
    {
        MemoryBus bus;
        prepare(bus, path, 1, 0, 4, 0);
        bus.memory[0x013E] = 0;
        bus.memory[0x0014] = 0x0C;
        bus.memory[0x0028] = 1;
        bus.memory[0x0029] = 0x21;
        SceneController scene;
        NoCallbacks calls;
        scene.import_legacy_state(bus);
        run_nested_retry_tick(bus,scene,calls);
        expect(bus.memory[0x0017] == 0x21 && bus.memory[0x0014] == 0 &&
               bus.memory[0x0028] == 1 && bus.memory[0x0541] == 0xB0 &&
               bus.memory[0x00FB] == 0 && (bus.memory[0x00FF] & 0x80) != 0);
    }
}

} // namespace

int main(int argc, char** argv) {
    expect(argc == 2);
    check_retry_routes(argv[1]);
    check_fixed_early_exits(argv[1]);
}
