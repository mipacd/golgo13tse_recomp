#include "audio_sequence.hpp"
#include "sprite_motion.hpp"

#include <array>
#include <cstdint>
#include <fstream>
#include <stdexcept>

using namespace golgo13::decomp;

namespace {
void expect(bool okay) {
    if (!okay)
        throw std::runtime_error("$F394 room-code-one action differs from ROM logic");
}

class MemoryBus final : public BootBus {
public:
    std::array<std::uint8_t, 65536> memory{};
    std::uint8_t read(std::uint16_t address) override { return memory[address]; }
    void write(std::uint16_t address, std::uint8_t value) override { memory[address] = value; }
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
    expect(bus.memory[0xF394] == 0x20 && bus.memory[0xF397] == 0x20 &&
           bus.memory[0xF39A] == 0x20);
    expect(bus.memory[0xF428] == 0 && bus.memory[0xF461] == 8);
}

void hide_projectiles(MemoryBus& bus) {
    for (std::uint16_t offset = 0x4C; offset <= 0x58; offset += 4)
        bus.memory[0x0200 + offset] = 0xF0;
}
}

int main(int argc, char** argv) {
    expect(argc == 2);
    MemoryBus bus;
    load_fixed_bank(bus, argv[1]);
    bus.memory[0x0238] = 0x40;
    bus.memory[0x023B] = 0x80;
    bus.memory[0x003A] = 2;
    hide_projectiles(bus);
    SpriteMotionManager sprites;
    AudioSequenceManager audio;
    sprites.import_legacy_state(bus);
    audio.import_legacy_state(bus);
    sprites.advance_room_code_1_action(bus, 0x50, 0x01, 0, 2, audio);
    expect(bus.memory[0x0238] == 0x3F && bus.memory[0x023B] == 0x7E);
    expect(bus.memory[0x023C] == 0x3F && bus.memory[0x023F] == 0x86);
    expect(bus.memory[0x0240] == 0x3F && bus.memory[0x0243] == 0x76);
    expect(bus.memory[0x0244] == 0x2F && bus.memory[0x0247] == 0x87);
    expect(bus.memory[0x0248] == 0x2F && bus.memory[0x024B] == 0x7F);
    constexpr std::uint8_t up_tiles[] = {2, 4, 0, 0x12, 0x12};
    for (unsigned i = 0; i < 5; ++i)
        expect(bus.memory[0x0239 + 4 * i] == up_tiles[i] &&
               bus.memory[0x023A + 4 * i] == 0);
    expect(bus.memory[0x024C] == 0x3F && bus.memory[0x024D] == 0x16 &&
           bus.memory[0x024E] == 0 && bus.memory[0x024F] == 0x86);
    expect(bus.memory[0x003A] == 1 && bus.memory[0x003B] == 0);
    expect(bus.memory[0x0108] == 1 && bus.memory[0x06E0] == 1 &&
           bus.memory[0x06E1] == 0x0F && bus.memory[0x0118] == 0x4C);
    expect(audio.snapshot().queue_count == 1 && sprites.snapshot().ammo_low == 1);
    SpriteMotionManager restored_sprites;
    restored_sprites.restore(sprites.snapshot());
    MemoryBus restored_bus;
    restored_sprites.export_legacy_state(restored_bus);
    expect(restored_bus.memory[0x003A] == 1 &&
           restored_bus.memory[0x003B] == 0 &&
           restored_bus.memory[0x0108] == 1 &&
           restored_bus.memory[0x024C] == 0x3F);

    // $F419 issues consecutive SBCs; a borrow from the first changes the
    // second X by one. No ammo means no random advance or shot.
    MemoryBus borrow;
    load_fixed_bank(borrow, argv[1]);
    borrow.memory[0x0238] = 0x30;
    borrow.memory[0x023B] = 0;
    SpriteMotionManager borrow_sprites;
    AudioSequenceManager borrow_audio;
    borrow_sprites.import_legacy_state(borrow);
    borrow_audio.import_legacy_state(borrow);
    borrow_sprites.advance_room_code_1_action(borrow, 0, 0, 0, 0, borrow_audio);
    expect(borrow.memory[0x0247] == 0xFB && borrow.memory[0x024B] == 0xF2);
    expect(borrow.memory[0x0239] == 8 && borrow.memory[0x003A] == 0);

    // A press with all four slots active advances the random index but
    // consumes no ammo and queues no sound. $1F wraps to zero at $C2A3.
    MemoryBus full;
    load_fixed_bank(full, argv[1]);
    full.memory[0x0238] = 0x40;
    full.memory[0x023B] = 0x80;
    full.memory[0x003A] = 2;
    full.memory[0x0108] = 0x1F;
    for (std::uint16_t offset = 0x4C; offset <= 0x58; offset += 4)
        full.memory[0x0200 + offset] = 0x20;
    SpriteMotionManager full_sprites;
    AudioSequenceManager full_audio;
    full_sprites.import_legacy_state(full);
    full_audio.import_legacy_state(full);
    full_sprites.advance_room_code_1_action(full, 0, 1, 0, 2, full_audio);
    expect(full.memory[0x0108] == 0 && full.memory[0x003A] == 2 &&
           full.memory[0x06E0] == 0);

    // The low byte borrows from the high byte when the last low unit is
    // spent; this is a two-byte ammo count, not two independent counters.
    MemoryBus high_ammo;
    load_fixed_bank(high_ammo, argv[1]);
    high_ammo.memory[0x0238] = 0x40;
    high_ammo.memory[0x023B] = 0x80;
    high_ammo.memory[0x003B] = 1;
    hide_projectiles(high_ammo);
    SpriteMotionManager high_sprites;
    AudioSequenceManager high_audio;
    high_sprites.import_legacy_state(high_ammo);
    high_audio.import_legacy_state(high_ammo);
    high_sprites.advance_room_code_1_action(high_ammo, 0, 1, 0, 2, high_audio);
    expect(high_ammo.memory[0x003A] == 0xFF &&
           high_ammo.memory[0x003B] == 0 &&
           high_ammo.memory[0x024C] == 0x40);

    // At screen bounds the held directions cannot move the origin.
    MemoryBus bounds;
    load_fixed_bank(bounds, argv[1]);
    bounds.memory[0x0238] = 0x11;
    bounds.memory[0x023B] = 0x17;
    SpriteMotionManager bound_sprites;
    AudioSequenceManager bound_audio;
    bound_sprites.import_legacy_state(bounds);
    bound_audio.import_legacy_state(bounds);
    bound_sprites.advance_room_code_1_action(bounds, 0x50, 0, 0, 2, bound_audio);
    expect(bounds.memory[0x0238] == 0x11 && bounds.memory[0x023B] == 0x17);
}
