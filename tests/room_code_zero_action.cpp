#include "room_code_zero_action.hpp"
#include "audio_sequence.hpp"
#include "scene_controller.hpp"

#include <array>
#include <cstdint>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>

using namespace golgo13::decomp;

namespace {
void expect_at(bool value, int line) {
    if (!value)
        throw std::runtime_error("room-code-zero action differs at line " +
                                 std::to_string(line));
}
#define expect(...) expect_at((__VA_ARGS__), __LINE__)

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

void check_rom(const char* path) {
    std::ifstream rom(path, std::ios::binary);
    expect(static_cast<bool>(rom));
    rom.seekg(16 + 0x1F * 4096 + 0xBE0);
    std::array<std::uint8_t, 5> object_entry{};
    rom.read(reinterpret_cast<char*>(object_entry.data()), object_entry.size());
    expect(rom.gcount() == static_cast<std::streamsize>(object_entry.size()));
    expect(object_entry == std::array<std::uint8_t, 5>({0xAE, 0x01, 0x03, 0xF0, 0x18}));
    rom.seekg(16 + 0x1F * 4096 + 0xBFE);
    std::array<std::uint8_t, 5> color_entry{};
    rom.read(reinterpret_cast<char*>(color_entry.data()), color_entry.size());
    expect(rom.gcount() == static_cast<std::streamsize>(color_entry.size()));
    expect(color_entry == std::array<std::uint8_t, 5>({0xAD, 0x14, 0x01, 0xD0, 0x06}));
    rom.seekg(16 + 0x1F * 4096 + 0xC16);
    std::array<std::uint8_t, 4> color_store{};
    rom.read(reinterpret_cast<char*>(color_store.data()), color_store.size());
    expect(rom.gcount() == static_cast<std::streamsize>(color_store.size()));
    expect(color_store == std::array<std::uint8_t, 4>({0x8D, 0x53, 0x01, 0x60}));
    rom.seekg(16 + 0x1F * 4096 + 0xA47);
    std::array<std::uint8_t, 9> hit_entry{};
    rom.read(reinterpret_cast<char*>(hit_entry.data()), hit_entry.size());
    expect(hit_entry == std::array<std::uint8_t, 9>({
        0xAD, 0x15, 0x01, 0xF0, 0x04, 0xCE, 0x15, 0x01, 0x60}));
    rom.seekg(16 + 0x1F * 4096 + 0xA66);
    std::array<std::uint8_t, 10> hit_dispatch{};
    rom.read(reinterpret_cast<char*>(hit_dispatch.data()), hit_dispatch.size());
    expect(hit_dispatch == std::array<std::uint8_t, 10>({
        0xA9, 0x40, 0x8D, 0x15, 0x01, 0xA9, 0x0D, 0x20, 0x2C, 0xC2}));
    rom.seekg(16 + 0x1F * 4096 + 0xA7B);
    std::array<std::uint8_t, 8> hit_clear{};
    rom.read(reinterpret_cast<char*>(hit_clear.data()), hit_clear.size());
    expect(hit_clear == std::array<std::uint8_t, 8>({
        0xA0, 0x04, 0xB1, 0x00, 0x29, 0x3F, 0x91, 0x00}));
    rom.seekg(16 + 0x1F * 4096 + 0xA8E);
    std::array<std::uint8_t, 12> reaction_entry{};
    rom.read(reinterpret_cast<char*>(reaction_entry.data()), reaction_entry.size());
    expect(reaction_entry == std::array<std::uint8_t, 12>({
        0xA9, 0x10, 0x85, 0x00, 0xA9, 0x03, 0x85, 0x01,
        0xAE, 0x01, 0x03, 0xF0}));
    rom.seekg(16 + 0x1F * 4096 + 0xAED);
    std::array<std::uint8_t, 13> reaction_tail{};
    rom.read(reinterpret_cast<char*>(reaction_tail.data()), reaction_tail.size());
    expect(reaction_tail == std::array<std::uint8_t, 13>({
        0xA0, 0x04, 0xB1, 0x00, 0x29, 0x1F, 0x91, 0x00,
        0xA5, 0x00, 0x18, 0x69, 0x10}));
    rom.seekg(16 + 0x1F * 4096 + 0xAD4);
    std::array<std::uint8_t, 15> hitbox_choice{};
    rom.read(reinterpret_cast<char*>(hitbox_choice.data()), hitbox_choice.size());
    expect(hitbox_choice == std::array<std::uint8_t, 15>({
        0xAE, 0x22, 0x01, 0x4C, 0xE8, 0xFA, 0xAE, 0x27,
        0x01, 0xE0, 0x40, 0x90, 0x07, 0xA2, 0x5C}));
    rom.seekg(16 + 0x1F * 4096 + 0x984);
    std::array<std::uint8_t, 8> player_hit_entry{};
    rom.read(reinterpret_cast<char*>(player_hit_entry.data()), player_hit_entry.size());
    expect(player_hit_entry == std::array<std::uint8_t, 8>({
        0xAD, 0x14, 0x01, 0xF0, 0x01, 0x60, 0xA9, 0x10}));
    rom.seekg(16 + 0x1F * 4096 + 0xA05);
    std::array<std::uint8_t, 24> special_hit{};
    rom.read(reinterpret_cast<char*>(special_hit.data()), special_hit.size());
    expect(special_hit == std::array<std::uint8_t, 24>({
        0xA9, 0x07, 0x85, 0x36, 0xA9, 0x00, 0x85, 0x34,
        0xA9, 0xC8, 0x85, 0x38, 0xA0, 0x0B, 0xA9, 0xF0,
        0x91, 0x00, 0xA9, 0x01, 0x8D, 0x38, 0x01, 0x60}));
    rom.seekg(16 + 0x1F * 4096 + 0x804);
    std::array<std::uint8_t, 8> collision_entry{};
    rom.read(reinterpret_cast<char*>(collision_entry.data()), collision_entry.size());
    expect(collision_entry == std::array<std::uint8_t, 8>({
        0xAD, 0x19, 0x01, 0xF0, 0x1A, 0xAD, 0x1C, 0x01}));
    rom.seekg(16 + 0x1F * 4096 + 0x86F);
    std::array<std::uint8_t, 11> collision_object_gate{};
    rom.read(reinterpret_cast<char*>(collision_object_gate.data()),
             collision_object_gate.size());
    expect(collision_object_gate == std::array<std::uint8_t, 11>({
        0xA0, 0x00, 0xB1, 0x00, 0x29, 0xC0, 0xC9, 0xC0,
        0xF0, 0x03, 0x4C}));
    rom.seekg(16 + 0x1F * 4096 + 0xB7F);
    std::array<std::uint8_t, 12> action_calls{};
    rom.read(reinterpret_cast<char*>(action_calls.data()), action_calls.size());
    expect(action_calls == std::array<std::uint8_t, 12>({
        0x20, 0xE0, 0xFB, 0x20, 0x04, 0xF8,
        0x20, 0x84, 0xF9, 0x20, 0x47, 0xFA}));
    rom.seekg(16 + 0x1F * 4096 + 0xBD3);
    std::array<std::uint8_t, 13> action_tail{};
    rom.read(reinterpret_cast<char*>(action_tail.data()), action_tail.size());
    expect(action_tail == std::array<std::uint8_t, 13>({
        0x20, 0xE0, 0xFB, 0x20, 0x04, 0xF8, 0x20,
        0x8E, 0xFA, 0x20, 0xFE, 0xFB, 0x60}));
    rom.seekg(16 + 0x1F * 4096 + 0xC1A);
    std::array<std::uint8_t, 8> code_one_entry{};
    rom.read(reinterpret_cast<char*>(code_one_entry.data()), code_one_entry.size());
    expect(code_one_entry == std::array<std::uint8_t, 8>({
        0xAD, 0x14, 0x01, 0xF0, 0x0E, 0xA5, 0x10, 0x29}));
    rom.seekg(16 + 0x1F * 4096 + 0xC43);
    std::array<std::uint8_t, 18> code_one_tail{};
    rom.read(reinterpret_cast<char*>(code_one_tail.data()), code_one_tail.size());
    expect(code_one_tail == std::array<std::uint8_t, 18>({
        0xA5, 0x10, 0x29, 0x01, 0xD0, 0x06, 0x20, 0x62, 0xFC,
        0x4C, 0x52, 0xFC, 0x20, 0xBD, 0xFC, 0x20, 0xE0, 0xFB}));
    rom.seekg(16 + 0x1F * 4096 + 0xD18);
    std::array<std::uint8_t, 8> code_two_entry{};
    rom.read(reinterpret_cast<char*>(code_two_entry.data()), code_two_entry.size());
    expect(code_two_entry == code_one_entry);
    rom.seekg(16 + 0x1F * 4096 + 0xD4E);
    std::array<std::uint8_t, 19> code_two_tail{};
    rom.read(reinterpret_cast<char*>(code_two_tail.data()), code_two_tail.size());
    expect(code_two_tail == std::array<std::uint8_t, 19>({
        0x20, 0xBD, 0xFC, 0x20, 0xE0, 0xFB, 0x20, 0x04,
        0xF8, 0x20, 0x84, 0xF9, 0x20, 0x8E, 0xFA,
        0x20, 0xFE, 0xFB, 0x60}));
}

void check_object_flags() {
    MemoryBus empty;
    RoomCodeZeroActionManager action;
    action.import_legacy_state(empty);
    action.clear_object_contact_flags(empty);
    expect(empty.writes.empty());

    MemoryBus bus;
    bus.memory[0x0301] = 3;
    bus.memory[0x0314] = 0xFF;
    bus.memory[0x0324] = 0xA5;
    bus.memory[0x0334] = 0x34;
    action.import_legacy_state(bus);
    action.clear_object_contact_flags(bus);
    expect(action.state().object_contact_flags[0] == 0x1F &&
           action.state().object_contact_flags[1] == 0x05 &&
           action.state().object_contact_flags[2] == 0x14);
    expect(bus.memory[0x0314] == 0x1F && bus.memory[0x0324] == 0x05 &&
           bus.memory[0x0334] == 0x14);
    expect(bus.memory[0x0000] == 0x10 && bus.memory[0x0001] == 0x03);
    expect(bus.writes == std::vector<std::uint16_t>({
        0x0000, 0x0001, 0x0314, 0x0324, 0x0334}));

    MemoryBus copied;
    action.export_legacy_state(copied);
    RoomCodeZeroActionManager restored;
    restored.import_legacy_state(copied);
    expect(restored.state().object_contact_flags[0] == 0x1F &&
           restored.state().object_contact_flags[2] == 0x14);

    // Y wraps after 16 records; a seventeenth record revisits $0314.
    bus.memory[0x0301] = 17;
    bus.memory[0x0314] = 0xE7;
    action.import_legacy_state(bus);
    action.clear_object_contact_flags(bus);
    expect(bus.memory[0x0314] == 0x07);

    MemoryBus indexed_overflow;
    indexed_overflow.memory[0x0301] = 16;
    indexed_overflow.memory[0x0304] = 0xD5;
    indexed_overflow.memory[0x0404] = 0xE7;
    action.import_legacy_state(indexed_overflow);
    action.clear_object_contact_flags(indexed_overflow);
    expect(indexed_overflow.memory[0x0404] == 0x07);
    expect(indexed_overflow.memory[0x0304] == 0xD5);
}

void check_palette_color() {
    MemoryBus bus;
    bus.memory[0x0114] = 0;
    bus.memory[0x0116] = 0x2A;
    RoomCodeZeroActionManager action;
    action.import_legacy_state(bus);
    action.select_palette_color(bus, 0, 0x35);
    expect(action.state().current_palette_color == 0x2A &&
           bus.memory[0x0153] == 0x2A);

    auto state = action.state();
    state.hit_flash_timer = 3;
    action.restore(state);
    action.select_palette_color(bus, 0, 0x35);
    expect(bus.memory[0x0153] == 0x16);
    action.select_palette_color(bus, 2, 0x35);
    expect(bus.memory[0x0153] == 0x35);

    // The scene snapshot carries these working bytes only in room code zero.
    bus.memory[0x0014] = 3;
    bus.memory[0x0114] = 3;
    bus.memory[0x0115] = 0x12;
    bus.memory[0x0038] = 0x70;
    bus.memory[0x0036] = 4;
    bus.memory[0x0301] = 1;
    bus.memory[0x0310] = 0x25;
    bus.memory[0x0311] = 0x44;
    bus.memory[0x0312] = 0x55;
    bus.memory[0x031F] = 0x22;
    bus.memory[0x0119] = 0x80;
    bus.memory[0x011A] = 0x66;
    SceneController scene;
    scene.import_legacy_state(bus);
    expect(scene.snapshot().room_code_zero_action.hit_flash_timer == 3 &&
           scene.snapshot().room_code_zero_action.attack_cooldown == 0x12 &&
           scene.snapshot().room_code_zero_action.player_health_counter == 0x70 &&
           scene.snapshot().room_code_zero_action.object_type_codes[0] == 0x25 &&
           scene.snapshot().room_code_zero_action.object_y[0] == 0x44 &&
           scene.snapshot().room_code_zero_action.player_hitboxes[0].y == 0x66);
    MemoryBus replay;
    scene.export_legacy_state(replay);
    expect(replay.memory[0x0114] == 3 && replay.memory[0x0115] == 0x12 &&
           replay.memory[0x0038] == 0x70 && replay.memory[0x0310] == 0x25 &&
           replay.memory[0x0311] == 0x44 && replay.memory[0x031F] == 0x22 &&
           replay.memory[0x0119] == 0x80 && replay.memory[0x011A] == 0x66);
}

void check_object_hits() {
    MemoryBus cooldown_bus;
    cooldown_bus.memory[0x0115] = 2;
    cooldown_bus.memory[0x0301] = 1;
    cooldown_bus.memory[0x0314] = 0xC1;
    RoomCodeZeroActionManager action;
    AudioSequenceManager audio;
    action.import_legacy_state(cooldown_bus);
    audio.import_legacy_state(cooldown_bus);
    action.resolve_object_hits(cooldown_bus, audio);
    expect(cooldown_bus.memory[0x0115] == 1);
    expect(cooldown_bus.memory[0x0314] == 0xC1);
    expect(cooldown_bus.writes == std::vector<std::uint16_t>({0x0115}));

    MemoryBus empty;
    action.import_legacy_state(empty);
    action.resolve_object_hits(empty, audio);
    expect(empty.writes == std::vector<std::uint16_t>({0x0000, 0x0001}));

    MemoryBus hits;
    hits.memory[0x0301] = 3;
    hits.memory[0x0314] = 0xC1;
    hits.memory[0x0324] = 0x82;
    hits.memory[0x0334] = 0x43;
    hits.memory[0x0316] = 2;
    hits.memory[0x0336] = 0;
    action.import_legacy_state(hits);
    audio.import_legacy_state(hits);
    action.resolve_object_hits(hits, audio);
    expect(action.state().attack_cooldown == 0x40);
    expect(hits.memory[0x0314] == 0x01 && hits.memory[0x0324] == 0x02 &&
           hits.memory[0x0334] == 0x03);
    expect(hits.memory[0x0316] == 1 && hits.memory[0x0336] == 0);
    expect(hits.memory[0x06E0] == 2 && hits.memory[0x06E1] == 0x0D &&
           hits.memory[0x06E2] == 0x0D && hits.memory[0x0118] == 1);
    expect(hits.memory[0x0000] == 0x40 && hits.memory[0x0001] == 0x03);
    expect(audio.state().queue_count == 2);

    // Sixteen-bit record address does not grow: the low pointer byte wraps.
    MemoryBus wrapping;
    wrapping.memory[0x0301] = 17;
    wrapping.memory[0x0314] = 0x80;
    action.import_legacy_state(wrapping);
    audio.import_legacy_state(wrapping);
    action.resolve_object_hits(wrapping, audio);
    expect(wrapping.memory[0x0314] == 0 && wrapping.memory[0x0000] == 0x20);

    MemoryBus pointer_overflow;
    pointer_overflow.memory[0x0301] = 16;
    pointer_overflow.memory[0x0304] = 0xC2;
    pointer_overflow.memory[0x0306] = 2;
    pointer_overflow.memory[0x0404] = 0xD7;
    action.import_legacy_state(pointer_overflow);
    audio.import_legacy_state(pointer_overflow);
    action.resolve_object_hits(pointer_overflow, audio);
    expect(pointer_overflow.memory[0x0304] == 0x02 &&
           pointer_overflow.memory[0x0306] == 1);
    expect(pointer_overflow.memory[0x0404] == 0xD7);
    expect(pointer_overflow.memory[0x06E0] == 1 &&
           pointer_overflow.memory[0x0118] == 1);

    MemoryBus copied;
    action.export_legacy_state(copied);
    expect(copied.memory[0x0301] == 16 && copied.memory[0x0304] == 0x02 &&
           copied.memory[0x0404] == 0xD7);
}

void check_object_hit_reactions() {
    RoomCodeZeroActionManager action;
    MemoryBus empty;
    action.import_legacy_state(empty);
    action.advance_object_hit_reactions(empty);
    expect(empty.writes == std::vector<std::uint16_t>({0x0000, 0x0001}));

    MemoryBus aging;
    aging.memory[0x0301] = 1;
    aging.memory[0x0314] = 0xE3;
    aging.memory[0x0316] = 0x22;
    action.import_legacy_state(aging);
    action.advance_object_hit_reactions(aging);
    expect(aging.memory[0x0316] == 0x12 && aging.memory[0x0314] == 0x03);
    expect(aging.memory[0x0000] == 0x20);

    for (std::uint8_t damage : {std::uint8_t{0}, std::uint8_t{0x0F}}) {
        MemoryBus ignored;
        ignored.memory[0x0301] = 1;
        ignored.memory[0x0314] = 0x43;
        ignored.memory[0x0316] = damage;
        action.import_legacy_state(ignored);
        action.advance_object_hit_reactions(ignored);
        expect(ignored.memory[0x0316] == damage && ignored.memory[0x0314] == 3);
    }

    MemoryBus first;
    first.memory[0x0301] = 1;
    first.memory[0x0314] = 0x42;
    first.memory[0x0316] = 3;
    first.memory[0x0122] = 1;
    action.import_legacy_state(first);
    action.advance_object_hit_reactions(first);
    expect(first.memory[0x0316] == 0xF2 && first.memory[0x0314] == 2);
    expect(first.memory[0x0201] == 0xF0);

    MemoryBus second;
    second.memory[0x0301] = 1;
    second.memory[0x0314] = 0x22;
    second.memory[0x0316] = 3;
    second.memory[0x0127] = 1;
    action.import_legacy_state(second);
    action.advance_object_hit_reactions(second);
    expect(second.memory[0x0316] == 0xF2 && second.memory[0x0201] == 0xF0);

    MemoryBus extended;
    extended.memory[0x0301] = 1;
    extended.memory[0x0314] = 0x22;
    extended.memory[0x0316] = 2;
    extended.memory[0x0127] = 0x40;
    extended.memory[0x0326] = 0x12;
    action.import_legacy_state(extended);
    action.advance_object_hit_reactions(extended);
    expect(extended.memory[0x025C] == 0xF0 && extended.memory[0x0260] == 0xF0);
    expect(extended.memory[0x0326] == 0x02); // X override visits later slots.
    expect(extended.memory[0x0000] == 0xD0); // 92 passes, low pointer wraps.

    MemoryBus pointer_wrap;
    pointer_wrap.memory[0x0301] = 16;
    pointer_wrap.memory[0x0304] = 0x82;
    pointer_wrap.memory[0x0306] = 0x20;
    pointer_wrap.memory[0x0404] = 0xF4;
    action.import_legacy_state(pointer_wrap);
    action.advance_object_hit_reactions(pointer_wrap);
    expect(pointer_wrap.memory[0x0304] == 2 && pointer_wrap.memory[0x0306] == 0x10);
    expect(pointer_wrap.memory[0x0404] == 0xF4);
}

void check_player_damage() {
    RoomCodeZeroActionManager action;
    AudioSequenceManager audio;
    MemoryBus flash;
    flash.memory[0x0114] = 1;
    flash.memory[0x0301] = 1;
    flash.memory[0x0314] = 0x80;
    action.import_legacy_state(flash);
    audio.import_legacy_state(flash);
    action.resolve_player_damage(flash, audio);
    expect(flash.writes.empty());

    MemoryBus empty;
    action.import_legacy_state(empty);
    action.resolve_player_damage(empty, audio);
    expect(empty.writes == std::vector<std::uint16_t>({0x0000, 0x0001}));

    MemoryBus no_hit;
    no_hit.memory[0x0301] = 2;
    no_hit.memory[0x0314] = 0x72;
    no_hit.memory[0x0324] = 0x11;
    action.import_legacy_state(no_hit);
    action.resolve_player_damage(no_hit, audio);
    expect(no_hit.memory[0x0314] == 0x72 && no_hit.memory[0x0324] == 0x11);
    expect(no_hit.memory[0x0000] == 0x30);

    MemoryBus type_zero;
    type_zero.memory[0x0301] = 1;
    type_zero.memory[0x0314] = 0x80;
    action.import_legacy_state(type_zero);
    action.resolve_player_damage(type_zero, audio);
    expect(type_zero.memory[0x0314] == 0x80 && type_zero.memory[0x0114] == 0);
    expect(type_zero.memory[0x06E0] == 0);

    MemoryBus normal;
    normal.memory[0x0301] = 2;
    normal.memory[0x0314] = 0x12;
    normal.memory[0x0324] = 0x80;
    normal.memory[0x0320] = 0x04;
    normal.memory[0xFA21] = 0x28; // ROM table at $FA1D + type four.
    normal.memory[0x0038] = 0x35;
    action.import_legacy_state(normal);
    audio.import_legacy_state(normal);
    action.resolve_player_damage(normal, audio);
    expect(normal.memory[0x0038] == 0x0D && normal.memory[0x0114] == 0x10);
    expect(normal.memory[0x06E0] == 1 && normal.memory[0x06E1] == 0x43 &&
           normal.memory[0x0118] == 1);
    expect(normal.memory[0x0000] == 0x20 && normal.memory[0x0324] == 0x80);

    MemoryBus clamp;
    clamp.memory[0x0301] = 1;
    clamp.memory[0x0314] = 0x80;
    clamp.memory[0x0310] = 0x09;
    clamp.memory[0x0316] = 5;
    clamp.memory[0xFA26] = 0x28;
    clamp.memory[0x0038] = 3;
    action.import_legacy_state(clamp);
    audio.import_legacy_state(clamp);
    action.resolve_player_damage(clamp, audio);
    expect(clamp.memory[0x0038] == 0 && clamp.memory[0x0316] == 0);

    for (std::uint8_t type : {std::uint8_t{0x16}, std::uint8_t{0x18},
                              std::uint8_t{0x22}, std::uint8_t{0x25}}) {
        MemoryBus clearing;
        clearing.memory[0x0301] = 1;
        clearing.memory[0x0314] = 0x80;
        clearing.memory[0x0310] = type;
        clearing.memory[0x0316] = 4;
        clearing.memory[0x0038] = 0x30;
        action.import_legacy_state(clearing);
        audio.import_legacy_state(clearing);
        action.resolve_player_damage(clearing, audio);
        expect(clearing.memory[0x0316] == 0);
    }

    MemoryBus special;
    special.memory[0x0301] = 1;
    special.memory[0x0314] = 0x80;
    special.memory[0x0310] = 0x27;
    special.memory[0x0036] = 2;
    special.memory[0x0034] = 9;
    action.import_legacy_state(special);
    audio.import_legacy_state(special);
    action.resolve_player_damage(special, audio);
    expect(special.memory[0x0036] == 7 && special.memory[0x0034] == 0 &&
           special.memory[0x0038] == 0xC8 && special.memory[0x031B] == 0xF0 &&
           special.memory[0x0138] == 1 && special.memory[0x06E0] == 0);

    MemoryBus ordinary_27;
    ordinary_27.memory[0x0301] = 1;
    ordinary_27.memory[0x0314] = 0x80;
    ordinary_27.memory[0x0310] = 0x27;
    ordinary_27.memory[0x0036] = 3;
    ordinary_27.memory[0xFA44] = 0x0A;
    ordinary_27.memory[0x0038] = 0x20;
    action.import_legacy_state(ordinary_27);
    audio.import_legacy_state(ordinary_27);
    action.resolve_player_damage(ordinary_27, audio);
    expect(ordinary_27.memory[0x0036] == 3 && ordinary_27.memory[0x0038] == 0x16);
    expect(ordinary_27.memory[0x06E1] == 0x43 && ordinary_27.memory[0x0138] == 0);

    MemoryBus pointer_wrap;
    pointer_wrap.memory[0x0301] = 16;
    pointer_wrap.memory[0x0304] = 0x80;
    pointer_wrap.memory[0x0300] = 0x04;
    pointer_wrap.memory[0xFA21] = 0x10;
    pointer_wrap.memory[0x0038] = 0x20;
    action.import_legacy_state(pointer_wrap);
    audio.import_legacy_state(pointer_wrap);
    action.resolve_player_damage(pointer_wrap, audio);
    expect(pointer_wrap.memory[0x0038] == 0x10 && pointer_wrap.memory[0x0118] == 1);
    expect(pointer_wrap.memory[0x0000] == 0);
}

void check_collision_scan() {
    RoomCodeZeroActionManager action;
    MemoryBus empty;
    empty.memory[0x0119] = 0x80;
    empty.memory[0x011A] = 0x20;
    empty.memory[0x011B] = 0x30;
    empty.memory[0x011C] = 0x22;
    action.import_legacy_state(empty);
    action.scan_object_collisions(empty);
    expect(empty.memory[0x0008] == 0x28 && empty.memory[0x0009] == 0x38);
    expect(empty.memory[0x0000] == 0 && empty.memory[0x0001] == 0);

    MemoryBus all;
    all.memory[0x0301] = 1;
    all.memory[0x0310] = 0xC4;
    all.memory[0x0311] = 0x20;
    all.memory[0x0312] = 0x30;
    all.memory[0x0314] = 1;
    all.memory[0x031F] = 0x22;
    for (unsigned i = 0; i < 3; ++i) {
        const std::uint16_t base = static_cast<std::uint16_t>(0x0119 + i * 5);
        all.memory[base] = static_cast<std::uint8_t>(0x80 >> i);
        all.memory[base + 1] = 0x24;
        all.memory[base + 2] = 0x34;
        all.memory[base + 3] = 0x22;
    }
    action.import_legacy_state(all);
    action.scan_object_collisions(all);
    expect(all.memory[0x0314] == 0xE1);
    expect(all.memory[0x0002] == 0x20 && all.memory[0x0003] == 0x30 &&
           all.memory[0x0004] == 0x28 && all.memory[0x0005] == 0x38);
    expect(all.memory[0x0000] == 0x20 && all.memory[0x0001] == 3);

    MemoryBus no_object;
    no_object.memory = all.memory;
    no_object.memory[0x0310] = 0x80;
    no_object.memory[0x0314] = 0;
    action.import_legacy_state(no_object);
    action.scan_object_collisions(no_object);
    expect(no_object.memory[0x0314] == 0);

    MemoryBus y_carry;
    y_carry.memory = all.memory;
    y_carry.memory[0x0311] = 0xFE;
    y_carry.memory[0x0314] = 0;
    y_carry.memory[0x031F] = 0x12;
    action.import_legacy_state(y_carry);
    action.scan_object_collisions(y_carry);
    expect(y_carry.memory[0x0314] == 0 && y_carry.memory[0x0004] == 2);

    MemoryBus x_carry;
    x_carry.memory = all.memory;
    x_carry.memory[0x0312] = 0xFE;
    x_carry.memory[0x0314] = 0;
    x_carry.memory[0x031F] = 0x21;
    action.import_legacy_state(x_carry);
    action.scan_object_collisions(x_carry);
    expect(x_carry.memory[0x0314] == 0 && x_carry.memory[0x0005] == 2);

    MemoryBus bottom;
    bottom.memory[0x0301] = 1;
    bottom.memory[0x0310] = 0xC1;
    bottom.memory[0x0311] = 0xE1;
    bottom.memory[0x0312] = 0x30;
    bottom.memory[0x031F] = 0x22;
    bottom.memory[0x0119] = 0x80;
    bottom.memory[0x011A] = 0xE2;
    bottom.memory[0x011B] = 0x32;
    bottom.memory[0x011C] = 0x22;
    action.import_legacy_state(bottom);
    action.scan_object_collisions(bottom);
    expect(bottom.memory[0x0314] == 0);

    MemoryBus wrap;
    wrap.memory[0x0301] = 1;
    wrap.memory[0x0310] = 0xC1;
    wrap.memory[0x0311] = 4;
    wrap.memory[0x0312] = 0x30;
    wrap.memory[0x031F] = 0x22;
    wrap.memory[0x011E] = 0x40;
    wrap.memory[0x011F] = 0xF8;
    wrap.memory[0x0120] = 0x32;
    wrap.memory[0x0121] = 0x22;
    action.import_legacy_state(wrap);
    action.scan_object_collisions(wrap);
    expect(wrap.memory[0x0314] == 0x40);

    MemoryBus record_wrap;
    record_wrap.memory[0x0301] = 16;
    record_wrap.memory[0x0300] = 0xC4;
    record_wrap.memory[0x0302] = 0x30;
    record_wrap.memory[0x030F] = 0x22;
    record_wrap.memory[0x0119] = 0x80;
    record_wrap.memory[0x011A] = 0x12;
    record_wrap.memory[0x011B] = 0x32;
    record_wrap.memory[0x011C] = 0x22;
    record_wrap.memory[0x0404] = 0x55;
    action.import_legacy_state(record_wrap);
    action.scan_object_collisions(record_wrap);
    expect(record_wrap.memory[0x0304] == 0x80 && record_wrap.memory[0x0404] == 0x55);
    expect(record_wrap.memory[0x0000] == 0x10);
}

void check_room_code_zero_action() {
    RoomCodeZeroActionManager action;
    AudioSequenceManager audio;
    MemoryBus idle;
    idle.memory[0x0238] = 0x20;
    idle.memory[0x023B] = 0x30;
    idle.memory[0x0258] = 0xF0;
    idle.memory[0x025C] = 0xF0;
    idle.memory[0x0116] = 0x2A;
    action.import_legacy_state(idle);
    audio.import_legacy_state(idle);
    action.advance_room_code_zero(idle, audio, 0);
    expect(idle.memory[0x0119] == 0x80 && idle.memory[0x011A] == 0x28 &&
           idle.memory[0x011B] == 0x36 && idle.memory[0x011C] == 0x81);
    expect(idle.memory[0x011E] == 0 && idle.memory[0x0123] == 0);
    expect(idle.memory[0x0153] == 0x2A);

    MemoryBus pose_two;
    pose_two.memory = idle.memory;
    pose_two.memory[0x0036] = 2;
    action.import_legacy_state(pose_two);
    action.advance_room_code_zero(pose_two, audio, 0);
    expect(pose_two.memory[0x011A] == 0x33 && pose_two.memory[0x011C] == 0x61);

    MemoryBus flash;
    flash.memory = idle.memory;
    flash.memory[0x0114] = 2;
    flash.memory[0x0115] = 2;
    action.import_legacy_state(flash);
    audio.import_legacy_state(flash);
    action.advance_room_code_zero(flash, audio, 0);
    expect(flash.memory[0x0114] == 1 && flash.memory[0x0119] == 0);
    expect(flash.memory[0x0115] == 0 && flash.memory[0x0153] == 0x16);

    MemoryBus attack;
    attack.memory = idle.memory;
    attack.memory[0x0036] = 4;
    attack.memory[0x0034] = 2;
    attack.memory[0x0301] = 1;
    attack.memory[0x0310] = 0xC0;
    attack.memory[0x0311] = 0x35;
    attack.memory[0x0312] = 0x40;
    attack.memory[0x0314] = 0;
    attack.memory[0x0316] = 2;
    attack.memory[0x031F] = 0x22;
    action.import_legacy_state(attack);
    audio.import_legacy_state(attack);
    action.advance_room_code_zero(attack, audio, 0);
    expect(attack.memory[0x011F] == 0x31 && attack.memory[0x0120] == 0x3E);
    expect(attack.memory[0x011E] == 0 && attack.memory[0x0316] == 1);
    expect(attack.memory[0x0115] == 0x40 && attack.memory[0x06E1] == 0x0D);

    MemoryBus damage;
    damage.memory = idle.memory;
    damage.memory[0x0301] = 1;
    damage.memory[0x0310] = 0xC4;
    damage.memory[0x0311] = 0x30;
    damage.memory[0x0312] = 0x38;
    damage.memory[0x031F] = 0x22;
    damage.memory[0xFA21] = 0x10;
    damage.memory[0x0038] = 0x40;
    action.import_legacy_state(damage);
    audio.import_legacy_state(damage);
    action.advance_room_code_zero(damage, audio, 2);
    expect(damage.memory[0x0038] == 0x30 && damage.memory[0x0114] == 0x10);
    expect(damage.memory[0x06E1] == 0x43 && damage.memory[0x0153] == 0x30);
}

void check_shared_room_action_routes() {
    RoomCodeZeroActionManager action;
    AudioSequenceManager audio;
    MemoryBus even;
    even.memory[0x0238] = 0x20;
    even.memory[0x023B] = 0x30;
    even.memory[0x024C] = 0x40;
    even.memory[0x024F] = 0x50;
    even.memory[0x0250] = 0x41;
    even.memory[0x0253] = 0x51;
    even.memory[0x0254] = 0xF0;
    even.memory[0x0258] = 0xF0;
    action.import_legacy_state(even);
    audio.import_legacy_state(even);
    action.advance_room_code_one(even, audio, 0);
    expect(even.memory[0x0119] == 0x80 && even.memory[0x011A] == 0x20 &&
           even.memory[0x011B] == 0x30 && even.memory[0x011C] == 0x44);
    expect(even.memory[0x011E] == 0x40 && even.memory[0x011F] == 0x40 &&
           even.memory[0x0120] == 0x50 && even.memory[0x0121] == 0x14 &&
           even.memory[0x0122] == 0x4C);
    expect(even.memory[0x0123] == 0x20 && even.memory[0x0124] == 0x41 &&
           even.memory[0x0125] == 0x51 && even.memory[0x0126] == 0x14 &&
           even.memory[0x0127] == 0x50);

    MemoryBus odd;
    odd.memory[0x0238] = 0x22;
    odd.memory[0x023B] = 0x32;
    odd.memory[0x024C] = 0xF0;
    odd.memory[0x0254] = 0x45;
    odd.memory[0x0257] = 0x55;
    odd.memory[0x0258] = 0x46;
    odd.memory[0x025B] = 0x56;
    action.import_legacy_state(odd);
    action.advance_room_code_one(odd, audio, 1);
    expect(odd.memory[0x011F] == 0x45 && odd.memory[0x0120] == 0x55 &&
           odd.memory[0x0122] == 0x54);
    expect(odd.memory[0x0124] == 0x46 && odd.memory[0x0125] == 0x56 &&
           odd.memory[0x0127] == 0x58);

    MemoryBus invalid;
    invalid.memory[0x024C] = 0xE8;
    invalid.memory[0x0250] = 0x20;
    invalid.memory[0x0253] = 0xE0;
    invalid.memory[0x011F] = 0x77;
    invalid.memory[0x0121] = 0x66;
    invalid.memory[0x0126] = 0x55;
    action.import_legacy_state(invalid);
    action.advance_room_code_one(invalid, audio, 0);
    expect(invalid.memory[0x011E] == 0 && invalid.memory[0x011F] == 0x77);
    expect(invalid.memory[0x0123] == 0 && invalid.memory[0x0124] == 0x20 &&
           invalid.memory[0x0125] == 0xE0 && invalid.memory[0x0126] == 0x55);

    MemoryBus code_two;
    code_two.memory[0x0036] = 1;
    code_two.memory[0x0238] = 0x25;
    code_two.memory[0x023B] = 0x35;
    code_two.memory[0x0254] = 0x48;
    code_two.memory[0x0257] = 0x58;
    code_two.memory[0x0258] = 0x49;
    code_two.memory[0x025B] = 0x59;
    action.import_legacy_state(code_two);
    action.advance_room_code_two(code_two, audio, 0);
    expect(code_two.memory[0x011C] == 0x44 && code_two.memory[0x0122] == 0x54 &&
           code_two.memory[0x0127] == 0x58);
    code_two.memory[0x0036] = 2;
    action.import_legacy_state(code_two);
    action.advance_room_code_two(code_two, audio, 1);
    expect(code_two.memory[0x011C] == 0x63);

    MemoryBus flash;
    flash.memory[0x0114] = 2;
    flash.memory[0x0254] = 0xF0;
    flash.memory[0x0258] = 0xF0;
    action.import_legacy_state(flash);
    action.advance_room_code_two(flash, audio, 1);
    expect(flash.memory[0x0114] == 2 && flash.memory[0x0119] == 0);
    action.advance_room_code_two(flash, audio, 2);
    expect(flash.memory[0x0114] == 1 && flash.memory[0x0119] == 0);
}
} // namespace

int main(int argc, char** argv) {
    expect(argc == 2);
    check_rom(argv[1]);
    check_object_flags();
    check_palette_color();
    check_object_hits();
    check_object_hit_reactions();
    check_player_damage();
    check_collision_scan();
    check_room_code_zero_action();
    check_shared_room_action_routes();
}
