#include "scene_controller.hpp"
#include "sprite_motion.hpp"
#include "gameplay.hpp"
#include "audio_sequence.hpp"

#include <array>
#include <cstdint>
#include <fstream>
#include <stdexcept>
#include <string>

using namespace golgo13::decomp;

namespace {
void expect_at(bool okay, int line) {
    if (!okay)
        throw std::runtime_error("fixed-bank sprite routine differs at line " +
            std::to_string(line));
}
#define expect(condition) expect_at((condition), __LINE__)

class MemoryBus final : public BootBus {
public:
    std::array<std::uint8_t, 65536> memory{};
    std::uint8_t read(std::uint16_t address) override { return memory[address]; }
    void write(std::uint16_t address, std::uint8_t value) override { memory[address] = value; }
    void wait_for_vblank() override {}
    void set_interrupts_enabled(bool) override {}
    void set_stack_pointer(std::uint8_t) override {}
};

class PaletteCalls final : public GameplayCall {
public:
    unsigned calls = 0;
    void call(BootBus& bus, std::uint16_t address) override {
        ++calls;
        (void)bus;
        if (address == 0x8081)
            throw std::runtime_error("$8081 should run natively");
        if (address == 0xFC1A)
            throw std::runtime_error("$FC1A should run natively");
        if (address == 0x8010)
            throw std::runtime_error("bank-six $8010 callback is retired");
    }
};

void check_rom_entry_bytes(const char* path) {
    std::ifstream rom(path, std::ios::binary);
    expect(static_cast<bool>(rom));
    const auto opcode = [&rom](std::uint16_t address) {
        rom.seekg(16 + 7 * 16384 + (address - 0xC000));
        return static_cast<std::uint8_t>(rom.get());
    };
    expect(opcode(0xF61E) == 0xAD && opcode(0xF634) == 0xA2 &&
           opcode(0xF664) == 0xA2 && opcode(0xF698) == 0xA2);
    expect(opcode(0xF635) == 0x58 && opcode(0xF665) == 0x54 &&
           opcode(0xF699) == 0x4C);
    expect(opcode(0xD0AB) == 0xA5 && opcode(0xD0AC) == 0x32 &&
           opcode(0xD0FA) == 0x60);
    expect(opcode(0xEBE4) == 0xA9 && opcode(0xEBE6) == 0x8D &&
           opcode(0xEBF6) == 0xBD && opcode(0xEC02) == 0xB1 &&
           opcode(0xEC2E) == 0x60 && opcode(0xEC2F) == 0x6F &&
           opcode(0xEC30) == 0xEC && opcode(0xEC6F) == 0x04);
    expect(opcode(0xEA02) == 0xA5 && opcode(0xEA2D) == 0xE6 &&
           opcode(0xEAAA) == 0xA5 && opcode(0xEAB6) == 0xAD &&
           opcode(0xEACE) == 0x60 && opcode(0xEAD9) == 0xA5 &&
           opcode(0xE971) == 0xA6 && opcode(0xE973) == 0xBD &&
           opcode(0xE9D2) == 0 && opcode(0xE9D8) == 0xFA &&
           opcode(0xEB2F) == 0xA5 && opcode(0xEEC9) == 0xA5 &&
           opcode(0xEEB7) == 0x18 && opcode(0xEA61) == 0xAD);
    expect(opcode(0xEF19) == 0xA5 && opcode(0xEF2D) == 0xA5 &&
           opcode(0xEF7B) == 0xA5 && opcode(0xEFAA) == 0xA9 &&
           opcode(0xF23D) == 0xA5 && opcode(0xF299) == 0x20);
}

void check_room_code_two_player(const char* path) {
    MemoryBus bus;
    std::ifstream rom(path, std::ios::binary);
    expect(static_cast<bool>(rom));
    rom.seekg(16 + 0x1E * 4096);
    rom.read(reinterpret_cast<char*>(bus.memory.data() + 0xE000), 8192);
    expect(rom.gcount() == 8192);
    bus.memory[0x0238] = 0x40;
    bus.memory[0x023B] = 0x70;
    bus.memory[0x0254] = 0xF0;
    bus.memory[0x0258] = 0xF0;
    SpriteMotionManager motion;
    AudioSequenceManager audio;
    motion.import_legacy_state(bus);
    audio.import_legacy_state(bus);
    motion.advance_room_code_2_player(bus, 0, 0, 0, 0, audio);
    expect(bus.memory[0x0036] == 0 && bus.memory[0x0037] == 9);
    expect(bus.memory[0x0238] == 0x40 && bus.memory[0x0239] == 0x4C);
    expect(bus.memory[0x023C] == 0x40 && bus.memory[0x023F] == 0x78);
    expect(bus.memory[0x0240] == 0x40 && bus.memory[0x0243] == 0x80);
    expect(bus.memory[0x0000] == 0xD5 && bus.memory[0x0001] == 0xF0);

    // Up moves before layout composition. Frame value three maps to one.
    bus.memory[0x0238] = 0x40;
    bus.memory[0x0036] = 0;
    motion.import_legacy_state(bus);
    motion.advance_room_code_2_player(bus, 0, 0x10, 0, 0x30, audio);
    expect(bus.memory[0x0036] == 2 && bus.memory[0x0037] == 1);
    expect(bus.memory[0x0238] == 0x3F && bus.memory[0x0239] == 0);
    expect(bus.memory[0x0240] == 0x4F && bus.memory[0x0241] == 0x0A);

    // $EF1B skips both layout and firing while the scene is locked.
    bus.memory[0x0036] = 0;
    bus.memory[0x0238] = 0x40;
    bus.memory[0x023B] = 0x70;
    bus.memory[0x0254] = 0xF0;
    bus.memory[0x003A] = 1;
    motion.import_legacy_state(bus);
    motion.advance_room_code_2_player(bus, 1, 0, 1, 0, audio);
    expect(bus.memory[0x0239] == 0 && bus.memory[0x0254] == 0xF0 &&
           bus.memory[0x003A] == 1 && bus.memory[0x06E0] == 0);
    // Unlocked fire composes the layout first, then uses the free shot slot.
    motion.advance_room_code_2_player(bus, 0, 0, 1, 0, audio);
    expect(bus.memory[0x0239] == 0x4C && bus.memory[0x0254] == 0x47);
    expect(bus.memory[0x0255] == 0x3C && bus.memory[0x0256] == 0);
    expect(bus.memory[0x0257] == 0x88 && bus.memory[0x003A] == 0);
    expect(bus.memory[0x06E0] == 1 && bus.memory[0x06E1] == 0x0F);

    bus.memory[0x0036] = 0x10;
    bus.memory[0x003A] = 0;
    bus.memory[0x003B] = 1;
    bus.memory[0x0254] = 0x20;
    bus.memory[0x0258] = 0xF0;
    motion.import_legacy_state(bus);
    motion.advance_room_code_2_player(bus, 0, 0, 1, 0, audio);
    expect(bus.memory[0x0258] == 0x47 && bus.memory[0x025A] == 0x40);
    expect(bus.memory[0x025B] == 0x64 && bus.memory[0x003A] == 0xFF);
    expect(bus.memory[0x003B] == 0 && bus.memory[0x06E0] == 2);
}

void check_room_code_zero_attack_start() {
    MemoryBus bus;
    bus.memory[0x0036] = 0x10;
    bus.memory[0x0238] = 0x40;
    SpriteMotionManager motion;
    motion.import_legacy_state(bus);
    motion.try_begin_room_code_zero_attack(bus, 0, 0, 0);
    expect(bus.memory[0x0033] == 0 && bus.memory[0x0238] == 0x40);
    motion.try_begin_room_code_zero_attack(bus, 1, 0, 0);
    expect(bus.memory[0x0030] == 1 && bus.memory[0x0031] == 0x20 &&
           bus.memory[0x0238] == 0x28 && bus.memory[0x0036] == 0x14 &&
           bus.memory[0x0033] == 1 && bus.memory[0x0034] == 0);

    bus.memory[0x0036] = 0x13;
    bus.memory[0x0033] = 0;
    bus.memory[0x0238] = 0x40;
    motion.import_legacy_state(bus);
    motion.try_begin_room_code_zero_attack(bus, 1, 0, 0);
    expect(bus.memory[0x0036] == 0x14 && bus.memory[0x0238] == 0x40);
    bus.memory[0x0036] = 0x15;
    bus.memory[0x0033] = 0;
    motion.import_legacy_state(bus);
    motion.try_begin_room_code_zero_attack(bus, 1, 0, 0);
    expect(bus.memory[0x0036] == 0x15 && bus.memory[0x0033] == 0);

    bus.memory[0x0036] = 0x10;
    bus.memory[0x003A] = 1;
    motion.import_legacy_state(bus);
    motion.try_begin_room_code_zero_attack(bus, 1, 1, 0);
    expect(bus.memory[0x0036] == 0x16 && bus.memory[0x0238] == 0x40);
    bus.memory[0x0036] = 0x14;
    bus.memory[0x0033] = 0;
    motion.import_legacy_state(bus);
    motion.try_begin_room_code_zero_attack(bus, 1, 1, 0x09);
    expect(bus.memory[0x0036] == 0x19); // Inherited X is observable here.
}

void check_room_code_zero_animation_and_projectile() {
    MemoryBus bus;
    bus.memory[0x0036] = 1;
    bus.memory[0x003A] = 1;
    bus.memory[0x0238] = 0x40;
    bus.memory[0x023B] = 0x70;
    for (std::uint16_t address : {0x0258, 0x025C, 0x0260, 0x0264})
        bus.memory[address] = 0xF0;
    SpriteMotionManager motion;
    AudioSequenceManager audio;
    motion.import_legacy_state(bus);
    audio.import_legacy_state(bus);
    motion.select_room_code_zero_animation(bus, 0x10, audio);
    expect(bus.memory[0x0037] == 1 && bus.memory[0x0002] == 1);
    motion.select_room_code_zero_animation(bus, 0x20, audio);
    expect(bus.memory[0x0037] == 0);
    motion.select_room_code_zero_animation(bus, 0x30, audio);
    expect(bus.memory[0x0037] == 2);
    bus.memory[0x0036] = 0x16;
    bus.memory[0x0034] = 7;
    motion.import_legacy_state(bus);
    motion.select_room_code_zero_animation(bus, 0, audio);
    expect(bus.memory[0x0037] == 0x17 && bus.memory[0x06E0] == 0);
    bus.memory[0x0034] = 8;
    motion.import_legacy_state(bus);
    motion.select_room_code_zero_animation(bus, 0, audio);
    expect(bus.memory[0x0037] == 0x18 && bus.memory[0x0258] == 0x43 &&
           bus.memory[0x0259] == 0xBE && bus.memory[0x025A] == 0x40 &&
           bus.memory[0x025B] == 0x60);
    expect(bus.memory[0x003A] == 0 && bus.memory[0x06E0] == 1 &&
           bus.memory[0x06E1] == 0x0E && bus.memory[0x0118] == 0x58);
    bus.memory[0x0034] = 8;
    motion.import_legacy_state(bus);
    motion.select_room_code_zero_animation(bus, 0, audio);
    expect(bus.memory[0x025C] == 0xF0 && bus.memory[0x06E0] == 1);

    // Borrow from the high ammo byte and use the next free projectile slot.
    bus.memory[0x003A] = 0;
    bus.memory[0x003B] = 1;
    bus.memory[0x025C] = 0xE8;
    motion.import_legacy_state(bus);
    motion.select_room_code_zero_animation(bus, 0, audio);
    expect(bus.memory[0x025C] == 0x43 && bus.memory[0x025F] == 0x60 &&
           bus.memory[0x003A] == 0xFF && bus.memory[0x003B] == 0 &&
           bus.memory[0x06E0] == 2 && bus.memory[0x0118] == 0x5C);
    bus.memory[0x0036] = 5;
    bus.memory[0x0034] = 0x1F;
    motion.import_legacy_state(bus);
    motion.select_room_code_zero_animation(bus, 0, audio);
    expect(bus.memory[0x0034] == 0x20 && bus.memory[0x0037] == 0x0A);
    bus.memory[0x0034] = 0xDF;
    motion.import_legacy_state(bus);
    motion.select_room_code_zero_animation(bus, 0, audio);
    expect(bus.memory[0x0036] == 0 && bus.memory[0x0037] == 7);
}

void check_room_code_zero_jump_continuation() {
    MemoryBus bus;
    bus.memory[0xE9D8] = 0xFA; // Timer six moves the player up six pixels.
    bus.memory[0xE966] = 0x7F;
    bus.memory[0x0030] = 1;
    bus.memory[0x0031] = 6;
    bus.memory[0x0033] = 1;
    bus.memory[0x0036] = 3;
    bus.memory[0x0238] = 0x40;
    SpriteMotionManager motion;
    motion.import_legacy_state(bus);
    motion.advance_room_code_zero_jump(bus, 0x02, 0, 5);
    expect(motion.state().sprites[0].y == 0x3A &&
           motion.state().work_31 == 7 && bus.memory[0x0238] == 0x3A);
    motion.advance_room_code_zero_jump(bus, 0, 0, 5);
    expect(motion.state().work_31 == 0x18); // Releasing B skips ascent.

    bus.memory[0x0031] = 0x30;
    bus.memory[0x0036] = 0x13;
    bus.memory[0x0238] = 0x8F;
    motion.import_legacy_state(bus);
    motion.advance_room_code_zero_jump(bus, 0x20, 0x7F, 5);
    expect(bus.memory[0x0238] == 0x92 && bus.memory[0x0030] == 0);
    expect(bus.memory[0x0033] == 0 && bus.memory[0x0036] == 0x10);

    bus.memory[0x0030] = 1;
    bus.memory[0x0031] = 0x30;
    bus.memory[0x0033] = 1;
    bus.memory[0x0036] = 0x03;
    bus.memory[0x0238] = 0x81;
    motion.import_legacy_state(bus);
    motion.advance_room_code_zero_jump(bus, 0x20, 0x7F, 5);
    expect(bus.memory[0x0030] == 1 && bus.memory[0x0238] == 0x87);
    motion.advance_room_code_zero_jump(bus, 0, 0x7F, 5);
    expect(bus.memory[0x0030] == 0 && bus.memory[0x0238] == 0x82);

    bus.memory[0x0030] = 1;
    bus.memory[0x0031] = 0xFF;
    bus.memory[0x0036] = 0x03;
    bus.memory[0x0238] = 0xFE;
    motion.import_legacy_state(bus);
    motion.advance_room_code_zero_jump(bus, 0x02, 0, 5);
    expect(bus.memory[0x0031] == 0 && bus.memory[0x0238] == 4);
}

void check_room_code_zero_player_helpers() {
    MemoryBus bus;
    bus.memory[0x0036] = 0x10;
    bus.memory[0xE966] = 0x7F; // $E961 indexed by CHR bank one ($05).
    SpriteMotionManager motion;
    motion.import_legacy_state(bus);

    motion.try_begin_room_code_zero_jump(bus, 0, 0x7F, 5);
    expect(motion.state().scene_step == 0 && bus.memory[0x0036] == 0x10);
    motion.try_begin_room_code_zero_jump(bus, 0, 0x7E, 5);
    expect(motion.state().scene_step == 1 &&
           motion.state().work_31 == 0x20 &&
           motion.state().scene_selector == 0x13);
    expect(bus.memory[0x0030] == 1 && bus.memory[0x0031] == 0x20 &&
           bus.memory[0x0036] == 0x13);
    motion.try_begin_room_code_zero_jump(bus, 0x02, 0, 5);
    expect(motion.state().work_31 == 0x20); // Pose three blocks restart.
    bus.memory[0x0036] = 0x10;
    motion.import_legacy_state(bus);
    motion.try_begin_room_code_zero_jump(bus, 0x02, 0xFF, 5);
    expect(motion.state().work_31 == 0 && bus.memory[0x0036] == 0x13);

    motion.update_room_code_zero_facing(bus, 0);
    expect(bus.memory[0x0036] == 0x13);
    motion.update_room_code_zero_facing(bus, 0x80);
    expect(bus.memory[0x0036] == 3);
    motion.update_room_code_zero_facing(bus, 0x40);
    expect(bus.memory[0x0036] == 0x13);
    motion.update_room_code_zero_facing(bus, 0xC0);
    expect(bus.memory[0x0036] == 3);

    bus.memory[0x0036] = 0x10;
    motion.import_legacy_state(bus);
    motion.update_room_code_zero_movement_pose(bus, 0x40);
    expect(bus.memory[0x0036] == 0x11); // Left starts walking.
    motion.update_room_code_zero_movement_pose(bus, 0x60);
    expect(bus.memory[0x0036] == 0x12); // Down while walking crouches.
    motion.update_room_code_zero_movement_pose(bus, 0x80);
    expect(bus.memory[0x0036] == 0); // Right changes facing and stands.
    motion.update_room_code_zero_movement_pose(bus, 0x20);
    expect(bus.memory[0x0036] == 2); // Down also crouches from idle.
    bus.memory[0x0036] = 0x14;
    motion.import_legacy_state(bus);
    motion.update_room_code_zero_movement_pose(bus, 0x80);
    expect(bus.memory[0x0036] == 0x14); // Attack pose locks facing.

    bus.memory[0x0033] = 1;
    bus.memory[0x0034] = 0x1E;
    bus.memory[0x0036] = 0x14;
    motion.import_legacy_state(bus);
    motion.advance_room_code_zero_attack_timer(bus);
    expect(bus.memory[0x0034] == 0x1F && bus.memory[0x0033] == 1);
    motion.advance_room_code_zero_attack_timer(bus);
    expect(bus.memory[0x0034] == 0x20 && bus.memory[0x0033] == 0 &&
           bus.memory[0x0036] == 0x13);
    bus.memory[0x0033] = 1;
    bus.memory[0x0034] = 0x1F;
    bus.memory[0x0036] = 0x16;
    motion.import_legacy_state(bus);
    motion.advance_room_code_zero_attack_timer(bus);
    expect(bus.memory[0x0036] == 0x10 && bus.memory[0x0033] == 0);
    bus.memory[0x0033] = 1;
    bus.memory[0x0034] = 0xDF;
    bus.memory[0x0036] = 0x15;
    motion.import_legacy_state(bus);
    motion.advance_room_code_zero_attack_timer(bus);
    expect(bus.memory[0x0034] == 0xE0 && bus.memory[0x0036] == 0x10);
    SpriteMotionManager restored;
    restored.restore(motion.snapshot());
    MemoryBus replay;
    restored.export_legacy_state(replay);
    expect(replay.memory[0x0036] == 0x10 && replay.memory[0x0034] == 0xE0);
}

void check_room_code_zero_composition() {
    MemoryBus bus;
    bus.memory[0x0037] = 0;
    bus.memory[0xEC2F] = 0xFF;
    bus.memory[0xEC30] = 0x90;
    bus.memory[0x90FF] = 2;
    const std::uint8_t layout[] = {1, 0x21, 0x80, 2, 3, 0x22, 0x40, 4};
    for (unsigned i = 0; i < sizeof(layout); ++i)
        bus.memory[0x9100 + i] = layout[i];
    bus.memory[0x0238] = 0x10;
    bus.memory[0x023B] = 0x20;
    for (std::uint16_t address : {0x0248, 0x024C, 0x0250, 0x0254})
        bus.memory[address] = 0x20;
    SpriteMotionManager sprites;
    sprites.import_legacy_state(bus);
    sprites.compose_room_code_zero_animation(bus);
    expect(bus.memory[0x0000] == 0 && bus.memory[0x0001] == 0x91);
    expect(bus.memory[0x0238] == 0x11 && bus.memory[0x0239] == 0x21 &&
           bus.memory[0x023A] == 0x80 && bus.memory[0x023B] == 0x22);
    expect(bus.memory[0x023C] == 0x14 && bus.memory[0x023D] == 0x22 &&
           bus.memory[0x023E] == 0x40 && bus.memory[0x023F] == 0x26);
    for (std::uint16_t address : {0x0248, 0x024C, 0x0250, 0x0254})
        expect(bus.memory[address] == 0xF0);
    expect(sprites.state().sprites[0].y == 0x11 &&
           sprites.state().sprites[1].y == 0x14 &&
           sprites.state().sprites[4].y == 0xF0);
    SpriteMotionManager restored;
    restored.restore(sprites.snapshot());
    MemoryBus replay;
    restored.export_legacy_state(replay);
    expect(replay.memory[0x0238] == 0x11 && replay.memory[0x023C] == 0x14 &&
           replay.memory[0x0248] == 0xF0);
}

void check_directional_x() {
    const auto check = [](std::uint8_t side, std::uint8_t buttons,
                          std::uint8_t start, std::uint8_t expected) {
        MemoryBus bus;
        bus.memory[0x0032] = side;
        bus.memory[0x023B] = start;
        SpriteMotionManager motion;
        motion.import_legacy_state(bus);
        motion.adjust_directional_transition_x(bus, buttons);
        expect(bus.memory[0x023B] == expected &&
               motion.state().sprites[0].x == expected);
    };
    check(0, 0x40, 0x40, 0x40);
    check(1, 0, 0x40, 0x40);
    check(1, 0x40, 0x11, 0x10);
    check(1, 0x40, 0x10, 0x10);
    check(1, 0x80, 0x77, 0x78);
    check(1, 0xC0, 0x78, 0x78);
    check(2, 0x40, 0x78, 0x79);
    check(2, 0x40, 0x79, 0x78);
    check(2, 0x80, 0xDF, 0xE0);
    check(2, 0x80, 0xE0, 0xE0);
}
}

int main(int argc, char** argv) {
    expect(argc == 2);
    check_rom_entry_bytes(argv[1]);
    check_room_code_two_player(argv[1]);
    check_room_code_zero_composition();
    check_room_code_zero_jump_continuation();
    check_room_code_zero_animation_and_projectile();
    check_room_code_zero_attack_start();
    check_room_code_zero_player_helpers();
    check_directional_x();
    MemoryBus bus;
    // $F634: four sprites, two directions, right-edge hide, and hidden skip.
    bus.memory[0x0258] = 0x20; bus.memory[0x025B] = 0xEF;
    bus.memory[0x025C] = 0x20; bus.memory[0x025E] = 0x40; bus.memory[0x025F] = 0x02;
    bus.memory[0x0260] = 0xE8; bus.memory[0x0263] = 0x22;
    bus.memory[0x0264] = 0x20; bus.memory[0x0267] = 0xF1;
    SpriteMotionManager motion;
    motion.import_legacy_state(bus);
    motion.advance_room_code_0_sprites(bus);
    expect(bus.memory[0x025B] == 0xF5 && bus.memory[0x0258] == 0x20);
    expect(bus.memory[0x025F] == 0xFC && bus.memory[0x025C] == 0xF0);
    expect(bus.memory[0x0263] == 0x22 && bus.memory[0x0260] == 0xE8);
    expect(bus.memory[0x0267] == 0xF7 && bus.memory[0x0264] == 0xF0);

    // $F664: both edge bands hide, and eight-bit arithmetic wraps.
    bus.memory[0x0254] = 0x30; bus.memory[0x0257] = 0x03;
    bus.memory[0x0258] = 0x30; bus.memory[0x025A] = 0x40; bus.memory[0x025B] = 0x0B;
    motion.import_legacy_state(bus);
    motion.advance_room_code_2_sprites(bus);
    expect(bus.memory[0x0257] == 0x07 && bus.memory[0x0254] == 0xF0);
    expect(bus.memory[0x025B] == 0x07 && bus.memory[0x0258] == 0xF0);

    // $F698: four +8 updates, with a wrapping X that remains visible.
    bus.memory[0x024C] = 0x30; bus.memory[0x024F] = 0xF9;
    bus.memory[0x0250] = 0x30; bus.memory[0x0253] = 0xF0;
    bus.memory[0x0254] = 0x30; bus.memory[0x0257] = 0xED;
    bus.memory[0x0258] = 0xE8; bus.memory[0x025B] = 0x44;
    motion.import_legacy_state(bus);
    motion.advance_room_code_1_sprites(bus);
    expect(bus.memory[0x024F] == 0x01 && bus.memory[0x024C] == 0x30);
    expect(bus.memory[0x0253] == 0xF8 && bus.memory[0x0250] == 0xF0);
    expect(bus.memory[0x0257] == 0xF5 && bus.memory[0x0254] == 0x30);
    expect(bus.memory[0x025B] == 0x44 && bus.memory[0x0258] == 0xE8);

    const SpriteMotionState saved = motion.snapshot();
    SpriteMotionManager resumed;
    resumed.restore(saved);
    MemoryBus copy;
    resumed.export_legacy_state(copy);
    for (std::uint16_t address = 0x024C; address < 0x0268; ++address)
        expect(copy.memory[address] == bus.memory[address]);

    // $F61E: odd/even frame parity controls the input before bank-six handoff.
    for (std::uint8_t parity = 0; parity < 2; ++parity) {
        MemoryBus scene_bus;
        scene_bus.memory[0x0014] = 4;
        scene_bus.memory[0x0013] = 1;
        scene_bus.memory[0x0019] = 8; // The native scroll marks a tile upload.
        scene_bus.memory[0x0421] = 4;
        // Original $82C8 slot four selects native $81E1. The PPU path
        // resolves this read-only word before the bank-six handoff.
        scene_bus.memory[0x82D0] = 0xE1;
        scene_bus.memory[0x82D1] = 0x81;
        scene_bus.memory[0x0010] = parity;
        scene_bus.memory[0x010B] = 0x25;
        SceneController scene;
        scene.import_legacy_state(scene_bus);
        PaletteCalls calls;
        expect(scene.advance_room_phase(scene_bus, calls)==RoomPhaseResult::Unsupported);
        expect(calls.calls==0); // Synthetic fixture has no bank-six entry code.
        expect(scene_bus.memory[0x0019] == (parity == 0 ? 8 : 9));
        expect(scene_bus.memory[0x010B] == 0x25);
    }
}
