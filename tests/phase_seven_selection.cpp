#include "audio_sequence.hpp"
#include "encounter_manager.hpp"
#include "scene_controller.hpp"

#include <array>
#include <cstdint>
#include <fstream>
#include <stdexcept>

using namespace golgo13::decomp;

namespace {

void expect(bool ok) {
    if (!ok) throw std::runtime_error("phase-seven selection differs from ROM");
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

void load_fixed_banks(MemoryBus& bus, const char* path) {
    std::ifstream rom(path, std::ios::binary);
    expect(static_cast<bool>(rom));
    rom.seekg(16 + 0x1D * 4096);
    rom.read(reinterpret_cast<char*>(bus.memory.data() + 0xD000), 4096);
    expect(rom.gcount() == 4096);
    rom.seekg(16 + 0x1F * 4096);
    rom.read(reinterpret_cast<char*>(bus.memory.data() + 0xF000), 4096);
    expect(rom.gcount() == 4096);
    expect(bus.memory[0xD4D3] == 0xAD && bus.memory[0xF77D] == 0);
    expect(bus.memory[0xD573] == 0xAD && bus.memory[0xD587] == 0xDE);
    expect(bus.memory[0xD607] == 0xE6 && bus.memory[0xD6A4] == 0xE6);
    expect(bus.memory[0xD710] == 0xA6);
    expect(bus.memory[0xD379] == 0xA6 && bus.memory[0xD740] == 0xEA);
}

void check_case(const char* rom, std::uint8_t variant, std::uint8_t room,
                std::uint8_t selector, std::uint8_t expected_step,
                int template_offset = -1) {
    MemoryBus bus;
    load_fixed_banks(bus, rom);
    bus.memory[0x0030] = 1;
    bus.memory[0x0031] = 0x55;
    bus.memory[0x0017] = room;
    bus.memory[0x0100] = variant;
    for (unsigned i = 0; i < 32; ++i)
        bus.memory[0x02C0 + i] = 0xAA;
    EncounterManager encounters;
    SpriteMotionManager sprites;
    AudioSequenceManager audio;
    encounters.import_legacy_state(bus);
    sprites.import_legacy_state(bus);
    audio.import_legacy_state(bus);
    encounters.advance_phase_seven_selection(bus, room, variant, sprites, audio);
    expect(encounters.state().scene_step == expected_step);
    expect(bus.memory[0x0030] == expected_step);
    if (expected_step != 8) {
        expect(encounters.state().scene_selector == selector * 3);
        expect(bus.memory[0x0036] == selector * 3);
        expect(bus.memory[0x0002] == selector);
    }
    for (unsigned i = 0; i < 32; ++i) {
        const std::uint8_t expected = template_offset < 0 ? 0xAA :
            bus.memory[0xD533 + template_offset + i];
        expect(bus.memory[0x02C0 + i] == expected);
    }
    if (expected_step == 5) {
        expect(bus.memory[0x0031] == 0);
        expect(sprites.state().work_31 == 0);
        expect(audio.state().queue_count == 1);
        expect(audio.state().queue_slots[0] == 0x0F);
        expect(bus.memory[0x0118] == selector * 3);
    } else {
        expect(bus.memory[0x0031] == 0x55);
        expect(audio.state().queue_count == 0);
    }
    MemoryBus restored;
    encounters.export_legacy_state(restored);
    expect(restored.memory[0x0030] == expected_step);
    if (template_offset >= 0)
        expect(restored.memory[0x02C3] == bus.memory[0x02C3]);
}

void check_visual(const char* rom, std::uint8_t x, std::uint8_t tile,
                  std::uint8_t frame, std::uint8_t expected_step,
                  std::uint8_t expected_x, std::uint8_t expected_tile) {
    MemoryBus bus;
    load_fixed_banks(bus, rom);
    bus.memory[0x0030] = 2;
    for (unsigned i = 0; i < 8; ++i) {
        bus.memory[0x02C1 + i * 4] = static_cast<std::uint8_t>(tile + i * 2);
        bus.memory[0x02C3 + i * 4] = x;
    }
    EncounterManager encounters;
    encounters.import_legacy_state(bus);
    encounters.advance_phase_seven_visual(bus, frame);
    expect(encounters.state().scene_step == expected_step);
    expect(bus.memory[0x0030] == expected_step);
    for (unsigned i = 0; i < 8; ++i) {
        expect(bus.memory[0x02C3 + i * 4] == expected_x);
        expect(bus.memory[0x02C1 + i * 4] ==
               static_cast<std::uint8_t>(expected_tile + i * 2));
        expect(encounters.state().scene_visual_sprites[i].x == expected_x);
    }
    MemoryBus restored;
    encounters.export_legacy_state(restored);
    expect(restored.memory[0x02C3] == expected_x);
    expect(restored.memory[0x02C1] == expected_tile);
}

void check_return(const char* rom, std::uint8_t selector,
                  std::uint8_t expected_step) {
    MemoryBus bus;
    load_fixed_banks(bus, rom);
    bus.memory[0x0030] = 4;
    bus.memory[0x0031] = 0x55;
    bus.memory[0x0036] = static_cast<std::uint8_t>(selector * 3);
    EncounterManager encounters;
    SpriteMotionManager sprites;
    AudioSequenceManager audio;
    encounters.import_legacy_state(bus);
    sprites.import_legacy_state(bus);
    audio.import_legacy_state(bus);
    encounters.advance_phase_seven_return(bus, sprites, audio);
    expect(encounters.state().scene_step == expected_step);
    expect(bus.memory[0x0030] == expected_step && bus.memory[0x0031] == 0);
    expect(sprites.state().work_31 == 0);
    expect(audio.state().queue_count == (expected_step == 5 ? 1 : 0));
    if (expected_step == 5) {
        expect(bus.memory[0x06E1] == 0x0F);
        expect(bus.memory[0x0118] == selector * 3);
    }
}

void check_reveal(const char* rom, std::uint8_t selector,
                  std::uint8_t initial_timer, std::uint8_t expected_step,
                  int template_offset) {
    MemoryBus bus;
    load_fixed_banks(bus, rom);
    bus.memory[0x0030] = 5;
    bus.memory[0x0031] = initial_timer;
    bus.memory[0x0036] = static_cast<std::uint8_t>(selector * 3);
    for (unsigned i = 0; i < 32; ++i)
        bus.memory[0x02C0 + i] = 0xAA;
    EncounterManager encounters;
    SpriteMotionManager sprites;
    encounters.import_legacy_state(bus);
    sprites.import_legacy_state(bus);
    encounters.advance_phase_seven_reveal(bus, sprites);
    expect(bus.memory[0x0031] == static_cast<std::uint8_t>(initial_timer + 1));
    expect(sprites.state().work_31 == bus.memory[0x0031]);
    expect(encounters.state().scene_step == expected_step);
    for (unsigned i = 0; i < 32; ++i) {
        const std::uint8_t expected = initial_timer == 0 ? 0xF0 :
            template_offset >= 0 && i < 20 ?
                bus.memory[0xD654 + template_offset + i] : 0xAA;
        expect(bus.memory[0x02C0 + i] == expected);
    }
}

void check_tiles(const char* rom, std::uint8_t initial_timer,
                 std::uint8_t expected_step, int tile_offset) {
    MemoryBus bus;
    load_fixed_banks(bus, rom);
    bus.memory[0x0030] = 6;
    bus.memory[0x0031] = initial_timer;
    for (unsigned i = 0; i < 8; ++i)
        bus.memory[0x02C1 + i * 4] = 0xAA;
    EncounterManager encounters;
    SpriteMotionManager sprites;
    encounters.import_legacy_state(bus);
    sprites.import_legacy_state(bus);
    encounters.advance_phase_seven_tiles(bus, sprites);
    expect(bus.memory[0x0031] == static_cast<std::uint8_t>(initial_timer + 1));
    expect(encounters.state().scene_step == expected_step);
    for (unsigned i = 0; i < 8; ++i) {
        const std::uint8_t expected = tile_offset < 0 ? 0xAA :
            bus.memory[0xD6E0 + tile_offset + i];
        expect(bus.memory[0x02C1 + i * 4] == expected);
        expect(encounters.state().scene_visual_sprites[i].tile == expected);
    }
}

void check_final_entry(const char* rom, std::uint8_t selector,
                       std::uint8_t expected_id, int first, int second) {
    MemoryBus bus;
    load_fixed_banks(bus, rom);
    bus.memory[0x0030] = 7;
    bus.memory[0x0036] = static_cast<std::uint8_t>(selector * 3);
    EncounterManager encounters;
    AudioSequenceManager audio;
    encounters.import_legacy_state(bus);
    audio.import_legacy_state(bus);
    encounters.advance_phase_seven_final_entry(bus, audio);
    expect(encounters.state().scene_step == 8);
    expect(encounters.state().encounter_id == expected_id);
    expect(encounters.state().route == BankThreeRoute::Encounter);
    expect(encounters.state().object_address == 0x028C);
    expect(bus.memory[0x0400] == expected_id && bus.memory[0x0402] == 2);
    expect(bus.memory[0x00FB] == 3 && bus.memory[0x0030] == 8);
    expect(audio.state().queue_count == (first < 0 ? 0 : 2));
    if (first >= 0) {
        expect(bus.memory[0x06E1] == first && bus.memory[0x06E2] == second);
        expect(bus.memory[0x0118] == selector * 3);
    }
}

void check_finish(const char* rom, std::uint8_t selector,
                  std::uint8_t expected_room, std::uint8_t expected_scroll,
                  std::uint8_t expected_spawn, std::uint8_t expected_variant) {
    MemoryBus bus;
    load_fixed_banks(bus, rom);
    bus.memory[0x0030] = 8;
    bus.memory[0x0036] = static_cast<std::uint8_t>(selector * 3);
    bus.memory[0x0100] = 3;
    bus.memory[0x0029] = 0xFE;
    bus.memory[0x002A] = 0xFE;
    bus.memory[0x002B] = 0xFE;
    bus.memory[0x0033] = 0xFE;
    bus.memory[0x0034] = 0xFE;
    EncounterManager encounters;
    RoomManager rooms;
    PhaseManager phases;
    SpriteMotionManager sprites;
    encounters.import_legacy_state(bus);
    sprites.import_legacy_state(bus);
    phases.select_sound_variant(3);
    const bool stage_completed=encounters.finish_phase_seven(bus, rooms, phases, sprites);
    expect(stage_completed==(expected_variant==4));
    expect(bus.memory[0x0029] == expected_room);
    expect(bus.memory[0x002A] == expected_scroll);
    expect(bus.memory[0x002B] == expected_spawn);
    expect(bus.memory[0x0028] == (expected_room == 0xFE ? 0 : 1));
    expect(bus.memory[0x0100] == expected_variant);
    expect(phases.state().sound_variant == expected_variant);
    expect(bus.memory[0x0238] == 0xA1 && bus.memory[0x023B] == 0x10);
    expect(bus.memory[0x0033] == 0 && bus.memory[0x0034] == 0);
    expect(sprites.state().scene_end_work_33 == 0);
    expect(sprites.state().sprites[0].x == 0x10);
}

} // namespace

int main(int argc, char** argv) {
    expect(argc == 2);
    check_case(argv[1], 0, 0, 1, 2, 0);     // First visual template.
    check_case(argv[1], 2, 4, 4, 2, 0x20); // Bit four selects second template.
    check_case(argv[1], 7, 26, 17, 5);    // Queue sound and reset timer.
    check_case(argv[1], 15, 74, 38, 3);   // Encounter step.
    check_case(argv[1], 15, 78, 0, 8);    // End of list.
    check_visual(argv[1], 0x87, 0x02, 2, 3, 0x87, 0x02); // Advance first.
    check_visual(argv[1], 0x90, 0x02, 2, 2, 0x8F, 0x12); // Move and flip.
    check_visual(argv[1], 0x90, 0x12, 2, 2, 0x8F, 0x02); // Flip back.
    check_visual(argv[1], 0x90, 0x02, 3, 2, 0x90, 0x02); // Odd frame.
    check_visual(argv[1], 0x90, 0x02, 4, 2, 0x8F, 0x02); // Move only.
    check_return(argv[1], 1, 8);  // No post-encounter branch.
    check_return(argv[1], 4, 5);  // $08 queues sound.
    check_return(argv[1], 48, 6); // $0C advances directly.
    check_reveal(argv[1], 1, 0, 5, -1);      // Clear the sprite block.
    check_reveal(argv[1], 1, 1, 5, 0);       // First 20-byte template.
    check_reveal(argv[1], 4, 1, 5, 0x28);    // Alternate template.
    check_reveal(argv[1], 1, 0x3F, 5, 0x14);// Second 20-byte template.
    check_reveal(argv[1], 4, 0x3F, 5, 0x3C);// Alternate second half.
    check_reveal(argv[1], 1, 0x6F, 7, -1);  // Skip directly to stage seven.
    check_tiles(argv[1], 0, 6, 0);          // First sparse timer entry.
    check_tiles(argv[1], 0x3B, 6, 8);      // Second sparse timer entry.
    check_tiles(argv[1], 0xE7, 7, -1);     // Finish animation.
    check_final_entry(argv[1], 4, 0x0A, 0, 0x08);
    check_final_entry(argv[1], 32, 0x28, 0x1E, 0x14);
    check_final_entry(argv[1], 33, 0x2A, 0x22, 0x15);
    check_final_entry(argv[1], 1, 0x00, -1, -1);
    check_finish(argv[1], 3, 0x09, 0, 0x72, 4);
    check_finish(argv[1], 6, 0x08, 0, 0xA7, 3);
    check_finish(argv[1], 10, 0x0A, 0, 0x43, 4);
    check_finish(argv[1], 15, 0x19, 0, 0xA7, 3);
    check_finish(argv[1], 17, 0x1C, 0, 0xA1, 3);
    check_finish(argv[1], 20, 0x17, 0x2E, 0xA7, 3);
    check_finish(argv[1], 22, 0x84, 0, 0, 3);
    check_finish(argv[1], 45, 0x1D, 0x20, 0xA8, 3);
    check_finish(argv[1], 4, 0xFE, 0xFE, 0xFE, 4);
    check_finish(argv[1], 1, 0xFE, 0xFE, 0xFE, 3);
}
