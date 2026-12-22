#include "room_code_zero_action.hpp"
#include "sprite_motion.hpp"
#include "audio_sequence.hpp"

#include <array>
#include <cstdint>
#include <fstream>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using namespace golgo13::decomp;

namespace {
void expect_at(bool ok, int line) {
    if (!ok)
        throw std::runtime_error("bank-six resource update differs at line " +
                                 std::to_string(line));
}
#define expect(value) expect_at((value), __LINE__)

class MemoryBus final : public BootBus {
public:
    // Many independent bus fixtures share one test scope; keep their 64 KiB
    // images off the stack so the test also runs with console-sized stacks.
    std::vector<std::uint8_t> memory = std::vector<std::uint8_t>(65536);
    std::vector<std::pair<std::uint16_t, std::uint8_t>> writes;
    std::uint8_t read(std::uint16_t address) override { return memory[address]; }
    void write(std::uint16_t address, std::uint8_t value) override {
        memory[address] = value;
        writes.emplace_back(address, value);
    }
    void wait_for_vblank() override {}
    void set_interrupts_enabled(bool) override {}
    void set_stack_pointer(std::uint8_t) override {}
};

void load_bank_six(MemoryBus& bus, const char* path) {
    std::ifstream rom(path, std::ios::binary);
    expect(static_cast<bool>(rom));
    rom.seekg(16 + 6 * 16384);
    rom.read(reinterpret_cast<char*>(bus.memory.data() + 0x8000), 16384);
    expect(rom.gcount() == 16384);
    expect(bus.memory[0x831C] == 0xA5 && bus.memory[0x8327] == 0xA5 &&
           bus.memory[0x8354] == 0 && bus.memory[0x8356] == 0x1E &&
           bus.memory[0x8380] == 5);
}

void load_fixed_bank(MemoryBus& bus, const char* path) {
    std::ifstream rom(path, std::ios::binary);
    expect(static_cast<bool>(rom));
    rom.seekg(16 + 7 * 16384);
    rom.read(reinterpret_cast<char*>(bus.memory.data() + 0xC000), 16384);
    expect(rom.gcount() == 16384);
    expect(bus.memory[0xC347] == 0x60 && bus.memory[0xC34F] == 0x5C);
}

void run_case(const char* path, std::uint8_t health, std::uint8_t ammo_low,
              std::uint8_t ammo_high, std::uint8_t object_type,
              std::uint8_t expected_health, std::uint8_t expected_low,
              std::uint8_t expected_high, unsigned expected_writes) {
    MemoryBus bus;
    load_bank_six(bus, path);
    bus.memory[0x0038] = health;
    bus.memory[0x003A] = ammo_low;
    bus.memory[0x003B] = ammo_high;
    RoomCodeZeroActionManager actions;
    SpriteMotionManager sprites;
    actions.import_legacy_state(bus);
    sprites.import_legacy_state(bus);
    bus.writes.clear();
    actions.apply_bank_six_resource_delta(bus, sprites, object_type);
    expect(actions.state().player_health_counter == expected_health &&
           sprites.state().ammo_low == expected_low &&
           sprites.state().ammo_high == expected_high);
    expect(bus.memory[0x0038] == expected_health &&
           bus.memory[0x003A] == expected_low &&
           bus.memory[0x003B] == expected_high);
    expect(bus.writes.size() == expected_writes);
    if (expected_writes != 0) {
        expect(bus.writes[0].first == 0x0038 &&
               bus.writes[1].first == 0x003A &&
               bus.writes[2].first == 0x003B);
    }
}

void check_record_loop(const char* path) {
    {
        MemoryBus empty;
        load_bank_six(empty, path);
        RoomCodeZeroActionManager actions;
        SpriteMotionManager sprites;
        AudioSequenceManager audio;
        actions.import_legacy_state(empty);
        actions.advance_bank_six_resource_records(empty, sprites, audio);
        expect(empty.writes.empty());
    }
    MemoryBus bus;
    load_bank_six(bus, path);
    expect(bus.memory[0x82F5] == 0xAE && bus.memory[0x8305] == 0xB1 &&
           bus.memory[0x8703] == 0xA9 && bus.memory[0x86CD] == 0x85);
    bus.memory[0x0301] = 3;
    bus.memory[0x0038] = 0x20;
    bus.memory[0x003A] = 0x10;
    bus.memory[0x0310] = 2;
    bus.memory[0x0316] = 0x10;
    bus.memory[0x0317] = 0x80;
    bus.memory[0x0319] = 0xBC;
    bus.memory[0x0320] = 3;
    bus.memory[0x0326] = 0;
    bus.memory[0x0327] = 0xFF;
    bus.memory[0x0329] = 2;
    bus.memory[0x0330] = 4;
    bus.memory[0x0336] = 0x11;
    RoomCodeZeroActionManager actions;
    SpriteMotionManager sprites;
    AudioSequenceManager audio;
    actions.import_legacy_state(bus);
    sprites.import_legacy_state(bus);
    bus.writes.clear();
    actions.advance_bank_six_resource_records(bus, sprites, audio);
    expect(bus.memory[0x0038] == 0x7A && bus.memory[0x003A] == 0x33 &&
           bus.memory[0x003B] == 0 && actions.state().player_health_counter == 0x7A &&
           sprites.state().ammo_low == 0x33);
    for (const std::uint16_t record : {std::uint16_t{0x0310}, std::uint16_t{0x0320}}) {
        expect(bus.memory[record] == 0xD0 && bus.memory[record + 4] == 2 &&
               bus.memory[record + 6] == 0x0F && bus.memory[record + 8] == 2 &&
               bus.memory[record + 14] == 0);
    }
    expect(bus.memory[0x0317] == 0 && bus.memory[0x0319] == 0x1C &&
           bus.memory[0x0327] == 0x7F && bus.memory[0x0329] == 0x12);
    expect(bus.memory[0x0330] == 4 && bus.memory[0x0336] == 0x11 &&
           bus.memory[0x06E0] == 2 && bus.memory[0x06E1] == 0x10 &&
           bus.memory[0x06E2] == 0x10 && bus.memory[0x0118] == 2 &&
           bus.memory[0x0000] == 0x40 && bus.memory[0x0001] == 3);
    std::vector<std::uint8_t> saved_x;
    for (const auto& write : bus.writes)
        if (write.first == 0x0118) saved_x.push_back(write.second);
    expect(saved_x == std::vector<std::uint8_t>({3, 2}));
    MemoryBus copy;
    actions.export_legacy_state(copy);
    expect(copy.memory[0x0310] == 0xD0 && copy.memory[0x0329] == 0x12 &&
           copy.memory[0x0336] == 0x11 && copy.memory[0x0038] == 0x7A);
}

void check_object_oam_offsets(const char* path) {
    MemoryBus bus;
    load_bank_six(bus, path);
    load_fixed_bank(bus, path);
    expect(bus.memory[0x81E3] == 0xA2 && bus.memory[0x8249] == 0xB1 &&
           bus.memory[0x8256] == 0x88 && bus.memory[0x8264] == 0xAD);
    bus.memory[0x0301] = 3;
    bus.memory[0x0303] = 0;
    bus.memory[0x0310] = 0;
    bus.memory[0x0314] = 0;
    bus.memory[0x0320] = 0x80;
    bus.memory[0x0324] = 3;
    bus.memory[0x0330] = 0x80;
    bus.memory[0x0334] = 1;
    bus.memory[0x0323] = 0x99;
    bus.memory[0x03F3] = 0x99;
    RoomCodeZeroActionManager actions;
    actions.import_legacy_state(bus);
    bus.writes.clear();
    const std::uint8_t allocation_exit_x = actions.allocate_bank_six_object_oam(bus, 0);
    expect(allocation_exit_x == 3);
    expect(bus.memory[0x0303] == 1 && bus.memory[0x0003] == 1 &&
           bus.memory[0x0000] == 0x10 && bus.memory[0x0001] == 3 &&
           bus.memory[0x0002] == 0x70);
    expect(bus.memory[0x0313] == 0 && bus.memory[0x0323] == 0x60 &&
           bus.memory[0x0333] == 0x6C && bus.memory[0x03F3] == 0);
    expect(actions.state().oam_allocation_cursor == 1 &&
           actions.state().object_oam_offsets[0] == 0 &&
           actions.state().object_oam_offsets[1] == 0x60);
    for (unsigned slot = 0; slot < 15; ++slot)
        expect(bus.writes[slot] == std::make_pair(
            static_cast<std::uint16_t>(0x0313 + slot * 16), std::uint8_t{0}));
    MemoryBus snapshot;
    actions.export_legacy_state(snapshot);
    expect(snapshot.memory[0x0303] == 1 && snapshot.memory[0x0313] == 0 &&
           snapshot.memory[0x0323] == 0x60);

    MemoryBus overflow;
    load_bank_six(overflow, path);
    load_fixed_bank(overflow, path);
    overflow.memory[0x0301] = 2;
    overflow.memory[0x0310] = 0x80;
    overflow.memory[0x0320] = 0x80;
    overflow.memory[0x0314] = 0x1F;
    overflow.memory[0x0324] = 0x1F;
    actions.import_legacy_state(overflow);
    const std::uint8_t overflow_exit_x =
        actions.allocate_bank_six_object_oam(overflow, 4);
    expect(overflow_exit_x == 1); // $825B jumps over the second INX on carry.
    expect(overflow.memory[0x0303] == 1 && overflow.memory[0x0002] == 0x54 &&
           overflow.memory[0x0313] == 0 && overflow.memory[0x0323] == 0x5C);

    MemoryBus empty;
    load_bank_six(empty, path);
    load_fixed_bank(empty, path);
    empty.memory[0x0313] = 7;
    actions.import_legacy_state(empty);
    expect(actions.allocate_bank_six_object_oam(empty, 0) == 1);
    expect(empty.memory[0x0303] == 0 && empty.memory[0x0313] == 0);
}

void check_object_dispatch_selection(const char* path) {
    MemoryBus bus;
    load_bank_six(bus, path);
    bus.memory[0x0000] = 0x10;
    bus.memory[0x0001] = 3;
    bus.memory[0x0301] = 3;
    bus.memory[0x0310] = 0xD0; // Masked type $10? $D0 & $3F = $10.
    bus.memory[0x0320] = 0xF2; // Masked type $32, skipped by $8264.
    bus.memory[0x0330] = 0xC2;
    RoomCodeZeroActionManager actions;
    actions.import_legacy_state(bus);
    bus.writes.clear();
    const auto first = actions.begin_bank_six_object_dispatch(bus);
    expect(first && first->object_slot == 0 && first->type_index == 0x10 &&
           first->handler_address == 0x9A14 && bus.memory[0x0302] == 0 &&
           bus.memory[0x0304] == 0x14 && bus.memory[0x0305] == 0x9A);
    const auto next = actions.resume_bank_six_object_dispatch(bus);
    expect(next && next->object_slot == 2 && next->type_index == 2 &&
           next->handler_address == 0x8B68 && bus.memory[0x0000] == 0x30 &&
           bus.memory[0x0302] == 2 && bus.memory[0x0304] == 0x68 &&
           bus.memory[0x0305] == 0x8B);
    expect(!actions.resume_bank_six_object_dispatch(bus));
    expect(bus.memory[0x0000] == 0x40 && bus.memory[0x0302] == 3);
    MemoryBus saved;
    actions.export_legacy_state(saved);
    expect(saved.memory[0x0302] == 3 && saved.memory[0x0304] == 0x68 &&
           saved.memory[0x0305] == 0x8B);

    MemoryBus empty;
    load_bank_six(empty, path);
    empty.memory[0x0000] = 0x10;
    RoomCodeZeroActionManager empty_actions;
    empty_actions.import_legacy_state(empty);
    empty.writes.clear();
    expect(!empty_actions.begin_bank_six_object_dispatch(empty));
    expect(empty.writes.empty());

    MemoryBus invalid;
    load_bank_six(invalid, path);
    invalid.memory[0x0000] = 0x10;
    invalid.memory[0x0301] = 1;
    invalid.memory[0x0310] = 1;
    RoomCodeZeroActionManager invalid_actions;
    invalid_actions.import_legacy_state(invalid);
    const auto unresolved = invalid_actions.begin_bank_six_object_dispatch(invalid);
    expect(unresolved && unresolved->type_index == 1 &&
           unresolved->handler_address == 0xFFFF);

    MemoryBus rebased;
    load_bank_six(rebased, path);
    rebased.memory[0x0000] = 0x20;
    rebased.memory[0x0301] = 1;
    rebased.memory[0x0310] = 0xF2;
    rebased.memory[0x0320] = 0xC3;
    RoomCodeZeroActionManager rebased_actions;
    rebased_actions.import_legacy_state(rebased);
    const auto from_pointer = rebased_actions.begin_bank_six_object_dispatch(rebased);
    expect(from_pointer && from_pointer->object_slot == 1 &&
           from_pointer->type_index == 3 &&
           from_pointer->handler_address == 0x8C43 &&
           rebased.memory[0x0302] == 0);
}

void check_object_removal(const char* path) {
    MemoryBus bus;
    load_fixed_bank(bus, path);
    expect(bus.memory[0xC43D] == 0xA5 && bus.memory[0xC476] == 0xCE);
    bus.memory[0x0000] = 0x10;
    bus.memory[0x0301] = 3;
    for (std::uint16_t slot = 0; slot < 3; ++slot)
        for (std::uint16_t field = 0; field < 16; ++field)
            bus.memory[0x0310 + slot * 16 + field] = static_cast<std::uint8_t>(
                0x10 * (slot + 1) + field);
    RoomCodeZeroActionManager actions;
    actions.import_legacy_state(bus);
    actions.remove_bank_six_object(bus);
    for (std::uint16_t field = 0; field < 16; ++field) {
        expect(bus.memory[0x0310 + field] == 0x20 + field);
        expect(bus.memory[0x0320 + field] == 0x30 + field);
        expect(bus.memory[0x0330 + field] == 0);
    }
    expect(actions.state().active_object_count == 2 &&
           actions.state().object_type_codes[0] == 0x20 &&
           actions.state().object_type_codes[1] == 0x30 &&
           actions.state().object_byte_0c[1] == 0x3C &&
           bus.memory[0x0000] == 0 && bus.memory[0x0002] == 0x10 &&
           bus.memory[0x0004] == 0x20 && bus.memory[0x0003] == 3 &&
           bus.memory[0x0005] == 3 && bus.memory[0x0301] == 2);
    MemoryBus saved;
    actions.export_legacy_state(saved);
    expect(saved.memory[0x031C] == 0x2C && saved.memory[0x032D] == 0x3D &&
           saved.memory[0x0330] == 0);

    MemoryBus last;
    load_fixed_bank(last, path);
    last.memory[0x0000] = 0x30;
    last.memory[0x0301] = 3;
    for (std::uint16_t field = 0; field < 16; ++field) {
        last.memory[0x0330 + field] = static_cast<std::uint8_t>(0x70 + field);
        last.memory[0x0340 + field] = 0xEE;
    }
    RoomCodeZeroActionManager last_actions;
    last_actions.import_legacy_state(last);
    last_actions.remove_bank_six_object(last);
    for (std::uint16_t field = 0; field < 16; ++field) {
        expect(last.memory[0x0330 + field] == 0);
        expect(last.memory[0x0340 + field] == 0xEE);
    }
    expect(last.memory[0x0301] == 2 && last.memory[0x0000] == 0x20);

    MemoryBus tail;
    load_bank_six(tail, path);
    load_fixed_bank(tail, path);
    expect(tail.memory[0x8B08] == 0xA0 && tail.memory[0x8B10] == 0x20);
    tail.memory[0x0000] = 0x10;
    tail.memory[0x0301] = 1;
    tail.memory[0x0310] = 0xD0;
    RoomCodeZeroActionManager tail_actions;
    tail_actions.import_legacy_state(tail);
    tail.writes.clear();
    tail_actions.finish_bank_six_object_update(tail);
    expect(tail.writes.empty() && tail.memory[0x0301] == 1);
    tail.memory[0x0310] = 0x50;
    tail_actions.import_legacy_state(tail);
    tail_actions.finish_bank_six_object_update(tail);
    expect(tail_actions.state().active_object_count == 0 &&
           tail.memory[0x0301] == 0 && tail.memory[0x0000] == 0 &&
           tail.memory[0x0310] == 0);
}

void check_object_projection(const char* path) {
    MemoryBus visible;
    load_bank_six(visible, path);
    load_fixed_bank(visible, path);
    expect(visible.memory[0x8A76] == 0xA0 && visible.memory[0xC3FC] == 0xA0 &&
           visible.memory[0xA800] == 0x52 && visible.memory[0xA852] == 0x70 &&
           visible.memory[0xA970] == 4);
    visible.memory[0x0000] = 0x10;
    visible.memory[0x0001] = 3;
    visible.memory[0x0310] = 0x40;
    visible.memory[0x0313] = 0x10;
    visible.memory[0x0314] = 0x80;
    visible.memory[0x0315] = 0;
    visible.memory[0x0319] = 0;
    visible.memory[0x031A] = 0x30;
    visible.memory[0x031B] = 0x50;
    RoomCodeZeroActionManager actions;
    actions.import_legacy_state(visible);
    actions.advance_bank_six_object_projection(visible, 0, 0x10, 3);
    expect(visible.memory[0x0310] == 0xC0 && visible.memory[0x0311] == 0x50 &&
           visible.memory[0x0312] == 0x20 && visible.memory[0x0313] == 0x10 &&
           visible.memory[0x0314] == 0x84 && visible.memory[0x0002] == 0x70 &&
           visible.memory[0x0003] == 0xA9 && visible.memory[0x0004] == 0 &&
           visible.memory[0x0005] == 0x20 && visible.memory[0x0006] == 4);
    expect(actions.state().object_type_codes[0] == 0xC0 &&
           actions.state().object_x[0] == 0x20 &&
           actions.state().object_contact_flags[0] == 0x84);

    MemoryBus clipped;
    load_bank_six(clipped, path);
    clipped.memory[0x0000] = 0x10;
    clipped.memory[0x0001] = 3;
    clipped.memory[0x0310] = 0xC0;
    clipped.memory[0x0311] = 0xAA;
    clipped.memory[0x0312] = 0xBB;
    clipped.memory[0x0319] = 1;
    clipped.memory[0x031A] = 0x30;
    clipped.memory[0x031B] = 0x50;
    actions.import_legacy_state(clipped);
    actions.advance_bank_six_object_projection(clipped, 0, 0, 3);
    expect(clipped.memory[0x0310] == 0x40 && clipped.memory[0x0311] == 0xAA &&
           clipped.memory[0x0312] == 0xBB && clipped.memory[0x0314] == 4);

    MemoryBus borrowed;
    load_bank_six(borrowed, path);
    borrowed.memory[0x0000] = 0x10;
    borrowed.memory[0x0001] = 3;
    borrowed.memory[0x0310] = 0x40;
    borrowed.memory[0x0319] = 1;
    borrowed.memory[0x031A] = 0;
    borrowed.memory[0x031B] = 0xE8;
    actions.import_legacy_state(borrowed);
    actions.advance_bank_six_object_projection(borrowed, 0, 0x10, 3);
    expect(borrowed.memory[0x0310] == 0x40 && borrowed.memory[0x0311] == 0xE8 &&
           borrowed.memory[0x0312] == 0xF0 && borrowed.memory[0x0004] == 0 &&
           borrowed.memory[0x0005] == 0xF0);

    MemoryBus overflow;
    load_bank_six(overflow, path);
    overflow.memory[0x0000] = 0x10;
    overflow.memory[0x0001] = 3;
    overflow.memory[0x0310] = 0x40;
    overflow.memory[0x0313] = 0xF0;
    overflow.memory[0x0314] = 0xC0;
    overflow.memory[0x031A] = 0x20;
    overflow.memory[0x031B] = 0x50;
    actions.import_legacy_state(overflow);
    actions.advance_bank_six_object_projection(overflow, 0, 0, 3);
    expect(overflow.memory[0x0313] == 0 && overflow.memory[0x0314] == 0 &&
           actions.state().object_oam_offsets[0] == 0 &&
           actions.state().object_contact_flags[0] == 0);
}

void check_object_scripts(const char* path) {
    MemoryBus bus;
    load_bank_six(bus, path);
    expect(bus.memory[0x89A7] == 0xA0 && bus.memory[0x89B2] == 0x20 &&
           bus.memory[0x89C0] == 0xA0 && bus.memory[0x8A66] == 0xA0 &&
           bus.memory[0x8B8E] == 0x20 && bus.memory[0x8C69] == 0x20 &&
           bus.memory[0x8CFD] == 0x20 &&
           bus.memory[0x8BE6] == 0xA0);
    bus.memory[0x0000] = 0x10;
    bus.memory[0x0001] = 3;
    bus.memory[0x0319] = 0;
    RoomCodeZeroActionManager actions;
    actions.import_legacy_state(bus);

    const auto base = actions.select_bank_six_object_script(
        bus, BankSixScriptTable::Base);
    expect(base == 0x8B24 && bus.memory[0x0002] == 0x24 &&
           bus.memory[0x0003] == 0x8B);
    const auto two_four = actions.select_bank_six_object_script(
        bus, BankSixScriptTable::TypeTwoFour);
    expect(two_four == 0x8C03 && bus.memory[0x0002] == 3 &&
           bus.memory[0x0003] == 0x8C && bus.memory[two_four] == 1);
    actions.decode_bank_six_object_script_frame(bus, two_four);
    expect(bus.memory[0x0006] == 1 && bus.memory[0x0318] == 0x30 &&
           bus.memory[0x0315] == 4 &&
           actions.state().object_byte_08[0] == 0x30 &&
           actions.state().object_template_indices[0] == 4);
    expect(actions.advance_bank_six_object_script_cursor(bus, two_four) == 1 &&
           bus.memory[0x0004] == 1 && bus.memory[0x031E] == 1 &&
           actions.state().object_byte_0e[0] == 1);

    bus.memory[0x0319] = 0x10;
    actions.import_legacy_state(bus);
    const auto three = actions.select_bank_six_object_script(
        bus, BankSixScriptTable::TypeThree);
    expect(three == 0x8C8C && bus.memory[0x0002] == 0x8C &&
           bus.memory[0x0003] == 0x8C && bus.memory[three] == 3);
    bus.memory[0x0319] = 0;
    actions.import_legacy_state(bus);
    const auto five = actions.select_bank_six_object_script(
        bus, BankSixScriptTable::TypeFive);
    expect(five == 0x8D1B && bus.memory[0x0002] == 0x1B &&
           bus.memory[0x0003] == 0x8D && bus.memory[five] == 4);
    const auto six = actions.select_bank_six_object_script(
        bus, BankSixScriptTable::TypeSix);
    expect(six == 0x8E31 && bus.memory[0x0002] == 0x31 &&
           bus.memory[0x0003] == 0x8E && bus.memory[six] == 4);
    const auto seven = actions.select_bank_six_object_script(
        bus, BankSixScriptTable::TypeSeven);
    expect(seven == 0x91BC && bus.memory[0x0002] == 0xBC &&
           bus.memory[0x0003] == 0x91 && bus.memory[seven] == 1);
    const auto nine = actions.select_bank_six_object_script(
        bus, BankSixScriptTable::TypeNine);
    expect(nine == 0x9203 && bus.memory[0x0002] == 3 &&
           bus.memory[0x0003] == 0x92 && bus.memory[nine] == 0x0D);
    const auto ten = actions.select_bank_six_object_script(
        bus, BankSixScriptTable::TypeTen);
    expect(ten == 0x9335 && bus.memory[0x0002] == 0x35 &&
           bus.memory[0x0003] == 0x93 && bus.memory[ten] == 4);
    const auto eleven = actions.select_bank_six_object_script(
        bus, BankSixScriptTable::TypeEleven);
    expect(eleven == 0x94CE && bus.memory[0x0002] == 0xCE &&
           bus.memory[0x0003] == 0x94 && bus.memory[eleven] == 5);
    const auto twelve = actions.select_bank_six_object_script(
        bus, BankSixScriptTable::TypeTwelve);
    expect(twelve == 0x96F2 && bus.memory[0x0002] == 0xF2 &&
           bus.memory[0x0003] == 0x96 && bus.memory[twelve] == 3);
    const auto thirteen = actions.select_bank_six_object_script(
        bus, BankSixScriptTable::TypeThirteen);
    expect(thirteen == 0x984D && bus.memory[0x0002] == 0x4D &&
           bus.memory[0x0003] == 0x98 && bus.memory[thirteen] == 1);
    const auto fourteen = actions.select_bank_six_object_script(
        bus, BankSixScriptTable::TypeFourteen);
    expect(fourteen == 0x98A1 && bus.memory[0x0002] == 0xA1 &&
           bus.memory[0x0003] == 0x98 && bus.memory[fourteen] == 1);
    const auto fifteen = actions.select_bank_six_object_script(
        bus, BankSixScriptTable::TypeFifteen);
    expect(fifteen == 0x99C4 && bus.memory[0x0002] == 0xC4 &&
           bus.memory[0x0003] == 0x99 && bus.memory[fifteen] == 1);
    const auto sixteen = actions.select_bank_six_object_script(
        bus, BankSixScriptTable::TypeSixteen);
    expect(sixteen == 0x9A4A && bus.memory[0x0002] == 0x4A &&
           bus.memory[0x0003] == 0x9A && bus.memory[sixteen] == 5);
    expect(actions.select_bank_six_object_script(
        bus, BankSixScriptTable::TypeTwentySix) == 0x9F4C);
    expect(actions.select_bank_six_object_script(
        bus, BankSixScriptTable::TypeTwentySeven) == 0x9F85);
    expect(actions.select_bank_six_object_script(
        bus, BankSixScriptTable::TypeTwentyEight) == 0xA0B8);
    expect(actions.select_bank_six_object_script(
        bus, BankSixScriptTable::TypeThirty) == 0xA222);
    expect(actions.select_bank_six_object_script(
        bus, BankSixScriptTable::TypeThirtyTwo) == 0xA3C2);
    expect(actions.select_bank_six_object_script(
        bus, BankSixScriptTable::TypeThirtySix) == 0xA5D7);
    expect(actions.select_bank_six_object_script(
        bus, BankSixScriptTable::TypeTwentyFive) == 0x9E41);
    expect(actions.select_bank_six_object_script(
        bus, BankSixScriptTable::TypeTwentyNine) == 0xA106);
    expect(actions.select_bank_six_object_script(
        bus, BankSixScriptTable::TypeThirtyFive) == 0xA4AB);
    bus.memory[0x0319] = 0x10;
    actions.import_legacy_state(bus);
    actions.select_bank_six_object_script(bus, BankSixScriptTable::TypeThree);
    bus.memory[0x031E] = 0;
    actions.import_legacy_state(bus);
    actions.decode_bank_six_object_script_frame(bus, three);
    expect(bus.memory[0x0318] == 0x10 && bus.memory[0x0315] == 0 &&
           bus.memory[0x0006] == 1);

    bus.memory[0x031B] = 0x20;
    actions.import_legacy_state(bus);
    actions.clamp_bank_six_object_y(bus);
    expect(bus.memory[0x031B] == 0x24 &&
           actions.state().object_byte_0b[0] == 0x24);
    bus.writes.clear();
    actions.clamp_bank_six_object_y(bus);
    expect(bus.writes.empty());

    // The 6502 frame index and cursor both wrap at eight bits. Direct
    // low-level helpers retain raw bus reads; checked dispatch rejects
    // speculative peripheral metadata instead (covered by the ROM matrix).
    bus.memory[0x031E] = 0xFF;
    bus.memory[0x4000] = 7;
    bus.memory[0x40FD] = 0xFF;
    bus.memory[0x40FE] = 0xE6;
    actions.import_legacy_state(bus);
    actions.decode_bank_six_object_script_frame(bus, 0x4000);
    expect(bus.memory[0x0006] == 0xFD && bus.memory[0x0318] == 0x3F &&
           bus.memory[0x0315] == 6);
    expect(actions.advance_bank_six_object_script_cursor(bus, 0x4000) == 0 &&
           bus.memory[0x0004] == 7 && bus.memory[0x031E] == 0);
    MemoryBus saved;
    actions.export_legacy_state(saved);
    expect(saved.memory[0x031E] == 0 && saved.memory[0x031B] == 0x24);
}

void check_object_direction(const char* path) {
    MemoryBus rom;
    load_bank_six(rom, path);
    load_fixed_bank(rom, path);
    expect(rom.memory[0x8B9C] == 0x20 && rom.memory[0x8A0A] == 0xA5 &&
           rom.memory[0x8A53] == 0x85 && rom.memory[0xC2A3] == 0xEE);
    const auto run = [&](std::uint8_t x, std::uint8_t y,
                         std::uint8_t player_y, std::uint8_t old_direction,
                         std::uint8_t random, std::uint8_t movement) {
        MemoryBus bus;
        load_bank_six(bus, path);
        load_fixed_bank(bus, path);
        bus.memory[0x0000] = 0x10;
        bus.memory[0x0001] = 3;
        bus.memory[0x0108] = 0;
        bus.memory[0xC2BA] = random; // First $C2A3 step indexes table byte one.
        bus.memory[0x0238] = player_y;
        bus.memory[0x0311] = y;
        bus.memory[0x0312] = x;
        bus.memory[0x0319] = old_direction;
        bus.memory[0x031E] = 7;
        bus.memory[0x0007] = 0xCC;
        RoomCodeZeroActionManager actions;
        SpriteMotionManager sprites;
        actions.import_legacy_state(bus);
        sprites.import_legacy_state(bus);
        actions.choose_bank_six_object_direction(bus, sprites);
        expect(bus.memory[0x0108] == 1 && sprites.state().random_index == 1 &&
               bus.memory[0x0008] == random && bus.memory[0x0004] == y &&
               bus.memory[0x0005] == x && bus.memory[0x0006] == movement &&
               bus.memory[0x0319] == ((old_direction & 0x0F) | movement) &&
               bus.memory[0x031E] == 0 &&
               actions.state().object_byte_09[0] == bus.memory[0x0319] &&
               actions.state().object_byte_0e[0] == 0);
        expect(bus.memory[0x0007] ==
               ((x < 0x28 || x >= 0xC0) ? 0xCC : (old_direction & 0x40)));
    };
    run(0x27, 0x50, 0x50, 0x4A, 4, 0);
    run(0x27, 0x50, 0x50, 0x0A, 5, 0x40);
    run(0xC0, 0x50, 0x50, 0x4A, 4, 0x40);
    run(0xC0, 0x50, 0x50, 0x4A, 5, 0);
    run(0x60, 0x23, 0x00, 0x4A, 0x10, 0x70);
    run(0x60, 0x24, 0x23, 0x4A, 0x00, 0x40);
    run(0x60, 0x24, 0x24, 0x0A, 0x00, 0x20);
    run(0x60, 0xA8, 0xF0, 0x4A, 0x10, 0x50);
}

void check_base_object_direction(const char* path) {
    MemoryBus rom;
    load_bank_six(rom, path);
    load_fixed_bank(rom, path);
    expect(rom.memory[0x89DE] == 0x20 && rom.memory[0x8AF4] == 0xA0 &&
           rom.memory[0x8A53] == 0x85 && rom.memory[0xC1F1] == 0x0A &&
           rom.memory[0xC1F4] == 0x0A && rom.memory[0xC1F5] == 0x60);
    const auto run = [&](std::uint8_t direction, std::uint8_t fine,
                         std::uint8_t lower, std::uint8_t upper,
                         std::uint8_t screen_x, std::uint8_t previous_random,
                         std::uint8_t next_random,
                         std::uint8_t movement, bool consumes_random) {
        MemoryBus bus;
        load_bank_six(bus, path);
        load_fixed_bank(bus, path);
        bus.memory[0x0000] = 0x10;
        bus.memory[0x0001] = 3;
        bus.memory[0x0005] = 0xDD;
        bus.memory[0x0007] = 0xCC;
        bus.memory[0x0008] = previous_random;
        bus.memory[0xC2BA] = next_random;
        bus.memory[0x0312] = screen_x;
        bus.memory[0x0319] = direction;
        bus.memory[0x031A] = fine;
        bus.memory[0x031C] = lower;
        bus.memory[0x031D] = upper;
        bus.memory[0x031E] = 3;
        RoomCodeZeroActionManager actions;
        SpriteMotionManager sprites;
        actions.import_legacy_state(bus);
        sprites.import_legacy_state(bus);
        actions.choose_bank_six_base_direction(bus, sprites);
        const std::uint8_t packed = static_cast<std::uint8_t>(
            (direction << 4) | (fine >> 4));
        expect(bus.memory[0x0004] == packed && bus.memory[0x0006] == movement &&
               bus.memory[0x0319] == ((direction & 0x0F) | movement) &&
               bus.memory[0x031E] == 0 &&
               bus.memory[0x0108] == (consumes_random ? 1 : 0) &&
               bus.memory[0x0008] ==
                   (consumes_random ? next_random : previous_random) &&
               actions.state().object_byte_09[0] == bus.memory[0x0319]);
        if (!consumes_random)
            expect(bus.memory[0x0005] == 0xDD && bus.memory[0x0007] == 0xCC);
    };
    run(1, 0x20, 0x12, 0, 0x60, 5, 0, 0x40, false);
    expect(static_cast<std::uint8_t>((1 << 4) | (0x20 >> 4)) == 0x12);
    run(1, 0x20, 0, 0x11, 0x60, 4, 0, 0x40, false);
    run(0, 0x20, 0, 0, 0x1F, 0, 5, 0x40, true);
    run(0, 0x20, 0, 0, 0xE0, 0, 4, 0x40, true);
    run(0, 0x20, 0, 0, 0x57, 0, 0, 0x10, true);
    run(0, 0x20, 0, 0, 0x58, 0, 0x30, 0, true);
    run(0x40, 0x20, 0, 0, 0x97, 0, 0x20, 0x40, true);
    run(0x40, 0x20, 0, 0, 0x98, 0, 0x20, 0x60, true);
}

void check_type_six_direction_and_projectile(const char* path) {
    MemoryBus rom;
    load_bank_six(rom, path);
    load_fixed_bank(rom, path);
    expect(rom.memory[0x8DE7] == 0xA2 && rom.memory[0x90FF] == 0xAD &&
           rom.memory[0x9674] == 0xB1 && rom.memory[0x9687] == 0xB1);
    const auto direction_case = [&](std::uint8_t object_x,
                                    std::uint8_t player_x,
                                    std::uint8_t expected) {
        MemoryBus bus;
        load_bank_six(bus, path);
        load_fixed_bank(bus, path);
        bus.memory[0x0000] = 0x10;
        bus.memory[0x0001] = 3;
        bus.memory[0x023B] = player_x;
        bus.memory[0xC2BA] = 0x72;
        bus.memory[0x0312] = object_x;
        bus.memory[0x0319] = 0x09;
        bus.memory[0x031E] = 7;
        RoomCodeZeroActionManager actions;
        SpriteMotionManager sprites;
        actions.import_legacy_state(bus);
        sprites.import_legacy_state(bus);
        actions.choose_bank_six_type_six_direction(bus, sprites);
        expect(bus.memory[0x0004] == expected &&
               bus.memory[0x0319] == (expected | 9) &&
               bus.memory[0x031E] == 0 && bus.memory[0x0108] == 1);
    };
    direction_case(0x50, 0x60, 0x70);
    direction_case(0x60, 0x60, 0xF0);

    const auto projectile_case = [&](std::uint8_t direction,
                                     std::uint8_t cursor,
                                     std::uint8_t timer,
                                     std::uint8_t fine,
                                     std::uint8_t expected_coarse,
                                     std::uint8_t expected_fine,
                                     std::uint8_t facing) {
        MemoryBus bus;
        load_bank_six(bus, path);
        load_fixed_bank(bus, path);
        bus.memory[0x0000] = 0x10;
        bus.memory[0x0001] = 3;
        bus.memory[0x0301] = 1;
        bus.memory[0x0318] = timer;
        bus.memory[0x0319] = direction;
        bus.memory[0x031A] = fine;
        bus.memory[0x031B] = 0x50;
        bus.memory[0x031E] = cursor;
        RoomCodeZeroActionManager actions;
        AudioSequenceManager audio;
        actions.import_legacy_state(bus);
        audio.import_legacy_state(bus);
        expect(actions.spawn_bank_six_type_six_projectile(bus, audio));
        expect(bus.memory[0x0301] == 2 && bus.memory[0x0004] == timer &&
               bus.memory[0x000A] == 0x20 && bus.memory[0x000B] == 3 &&
               bus.memory[0x0320] == 0xDC && bus.memory[0x0325] == facing &&
               bus.memory[0x0326] == 1 && bus.memory[0x0328] == 0x3F &&
               bus.memory[0x0329] == expected_coarse &&
               bus.memory[0x032A] == expected_fine &&
               bus.memory[0x032B] == 0x56 &&
               bus.memory[0x0118] == facing &&
               bus.memory[0x06E0] == 1 && bus.memory[0x06E1] == 0x0F &&
               actions.state().active_object_count == 2 &&
               actions.state().object_type_codes[1] == 0xDC &&
               audio.state().queue_count == 1);
    };
    projectile_case(0x70, 4, 0x23, 0xF8, 0x11, 8, 1);
    projectile_case(0xE0, 4, 0x27, 4, 0x0F, 0xFC, 0);
    projectile_case(0x70, 6, 0x17, 0x30, 0x10, 0x40, 1);
    projectile_case(0x70, 8, 0x37, 0x30, 0x10, 0x40, 1);

    MemoryBus capped;
    capped.memory[0x0301] = 13;
    RoomCodeZeroActionManager capped_actions;
    AudioSequenceManager capped_audio;
    capped_actions.import_legacy_state(capped);
    capped_audio.import_legacy_state(capped);
    expect(!capped_actions.spawn_bank_six_type_six_projectile(capped,
                                                               capped_audio));
    expect(capped.writes.empty());
}

void check_type_six_handler(const char* path) {
    MemoryBus bus;
    load_bank_six(bus, path);
    load_fixed_bank(bus, path);
    expect(bus.memory[0x8DB3] == 0x20 && bus.memory[0x8DD9] == 0x20 &&
           bus.memory[0x8E11] == 0x31 && bus.memory[0x8F67] == 0x0C &&
           bus.memory[0x8F78] == 0x24);
    bus.memory[0x0000] = 0x10;
    bus.memory[0x0001] = 3;
    bus.memory[0x0301] = 1;
    bus.memory[0x0310] = 0x46;
    bus.memory[0x0312] = 0x60;
    bus.memory[0x0318] = 0x24;
    bus.memory[0x0319] = 0x70;
    bus.memory[0x031A] = 0x30;
    bus.memory[0x031B] = 0x50;
    bus.memory[0x031E] = 4;
    RoomCodeZeroActionManager actions;
    SpriteMotionManager sprites;
    AudioSequenceManager audio;
    actions.import_legacy_state(bus);
    sprites.import_legacy_state(bus);
    audio.import_legacy_state(bus);
    actions.advance_bank_six_type_six_object(bus, sprites, audio, 0, 0, 3, 0);
    expect(bus.memory[0x0310] == 0xC6 && bus.memory[0x0318] == 0x23 &&
           bus.memory[0x0319] == 0x70 && bus.memory[0x031E] == 4 &&
           bus.memory[0x0301] == 2 && bus.memory[0x0320] == 0xDC &&
           bus.memory[0x0329] == 0x10 && bus.memory[0x032A] == 0x40 &&
           bus.memory[0x032B] == 0x56 && bus.memory[0x06E1] == 0x0F &&
           actions.state().active_object_count == 2 &&
           audio.state().queue_count == 1);

    // With an ordinary timer and direction, the same path updates only
    // the current object and does not allocate a projectile record.
    MemoryBus quiet;
    load_bank_six(quiet, path);
    load_fixed_bank(quiet, path);
    quiet.memory[0x0000] = 0x10;
    quiet.memory[0x0001] = 3;
    quiet.memory[0x0301] = 1;
    quiet.memory[0x0310] = 0x46;
    quiet.memory[0x0318] = 2;
    quiet.memory[0x0319] = 0;
    quiet.memory[0x031A] = 0x30;
    quiet.memory[0x031B] = 0x50;
    actions.import_legacy_state(quiet);
    sprites.import_legacy_state(quiet);
    audio.import_legacy_state(quiet);
    actions.advance_bank_six_type_six_object(quiet, sprites, audio,
                                             0, 0, 3, 1);
    expect(quiet.memory[0x0310] == 0xC6 && quiet.memory[0x0318] == 1 &&
           quiet.memory[0x031A] == 0x31 && quiet.memory[0x0301] == 1 &&
           quiet.memory[0x06E0] == 0);
}

void check_type_seven_and_nine(const char* path) {
    MemoryBus seven;
    load_bank_six(seven, path);
    load_fixed_bank(seven, path);
    expect(seven.memory[0x916F] == 0x20 && seven.memory[0x91A0] == 0x20 &&
           seven.memory[0x91B8] == 0xBC && seven.memory[0x91C1] == 1);
    seven.memory[0x0000] = 0x10;
    seven.memory[0x0001] = 3;
    seven.memory[0xC2BA] = 0x10;
    seven.memory[0x0319] = 9;
    seven.memory[0x031E] = 7;
    RoomCodeZeroActionManager actions;
    SpriteMotionManager sprites;
    actions.import_legacy_state(seven);
    sprites.import_legacy_state(seven);
    actions.choose_bank_six_type_seven_direction(seven, sprites);
    expect(seven.memory[0x0004] == 0x10 && seven.memory[0x0319] == 0x19 &&
           seven.memory[0x031E] == 0 && seven.memory[0x0108] == 1 &&
           actions.state().object_byte_09[0] == 0x19);
    expect(actions.select_bank_six_object_script(
        seven, BankSixScriptTable::TypeSeven) == 0x91C1);

    MemoryBus nine;
    load_bank_six(nine, path);
    load_fixed_bank(nine, path);
    expect(nine.memory[0x91C6] == 0x20 && nine.memory[0x92D3] == 0xA0 &&
           nine.memory[0x9203] == 0x0D && nine.memory[0xACFA] == 3);
    nine.memory[0x0000] = 0x10;
    nine.memory[0x0001] = 3;
    nine.memory[0x0301] = 1;
    nine.memory[0x0310] = 0x49;
    nine.memory[0x0315] = 3;
    nine.memory[0x0318] = 2;
    nine.memory[0x0319] = 0;
    nine.memory[0x031A] = 0x30;
    nine.memory[0x031B] = 0x50;
    actions.import_legacy_state(nine);
    actions.advance_bank_six_type_nine_object(nine, 0, 0, 3, 4);
    expect(nine.memory[0x0310] == 0xC9 && nine.memory[0x0311] == 0x52 &&
           nine.memory[0x0312] == 0x2D && nine.memory[0x0314] == 3 &&
           nine.memory[0x0315] == 1 && nine.memory[0x0318] == 1 &&
           nine.memory[0x031A] == 0x2D && nine.memory[0x031B] == 0x52 &&
           nine.memory[0x0004] == 0 &&
           actions.state().object_template_indices[0] == 1);
    MemoryBus saved;
    actions.export_legacy_state(saved);
    expect(saved.memory[0x0315] == 1 && saved.memory[0x0314] == 3);

    nine.memory[0x0318] = 1;
    nine.memory[0x0319] = 0x40;
    actions.import_legacy_state(nine);
    actions.advance_bank_six_type_nine_object(nine, 0, 0, 3, 0x0C);
    expect(nine.memory[0x0004] == 4 && nine.memory[0x0315] == 7);

    MemoryBus expired;
    load_bank_six(expired, path);
    load_fixed_bank(expired, path);
    expired.memory[0x0000] = 0x10;
    expired.memory[0x0001] = 3;
    expired.memory[0x0301] = 1;
    expired.memory[0x0310] = 0x49;
    expired.memory[0x0319] = 0;
    expired.memory[0x031A] = 0x30;
    expired.memory[0x031B] = 0x50;
    actions.import_legacy_state(expired);
    actions.advance_bank_six_type_nine_object(expired, 0, 0, 3, 0);
    expect(expired.memory[0x0310] == 0xC9 && expired.memory[0x0318] == 3 &&
           expired.memory[0x031E] == 1 && expired.memory[0x031A] == 0x2D &&
           expired.memory[0x031B] == 0x51 && expired.memory[0x0108] == 0);
}

void check_type_ten_handler(const char* path) {
    MemoryBus bus;
    load_bank_six(bus, path);
    load_fixed_bank(bus, path);
    expect(bus.memory[0x92EB] == 0x20 && bus.memory[0x9317] == 0x20 &&
           bus.memory[0x939B] == 0xA5 && bus.memory[0x93C1] == 0xAD &&
           bus.memory[0x9335] == 4);
    bus.memory[0x0000] = 0x10;
    bus.memory[0x0001] = 3;
    RoomCodeZeroActionManager actions;
    actions.import_legacy_state(bus);
    for (std::uint8_t phase = 0; phase < 4; ++phase) {
        actions.update_bank_six_type_ten_variant(bus,
            static_cast<std::uint8_t>(phase << 4));
        const std::uint8_t expected = phase == 3 ? 1 : phase;
        expect(bus.memory[0x0004] == expected && bus.memory[0x0315] == expected);
    }
    bus.memory[0x0319] = 0x40;
    actions.import_legacy_state(bus);
    actions.update_bank_six_type_ten_variant(bus, 0x20);
    expect(bus.memory[0x0004] == 2 && bus.memory[0x0315] == 5);

    const auto projectile_case = [&](std::uint8_t direction,
                                     std::uint8_t fine,
                                     std::uint8_t player_x,
                                     std::uint8_t expected_coarse,
                                     std::uint8_t expected_fine) {
        MemoryBus shot;
        load_bank_six(shot, path);
        load_fixed_bank(shot, path);
        shot.memory[0x0000] = 0x10;
        shot.memory[0x0001] = 3;
        shot.memory[0x0301] = 1;
        shot.memory[0x023B] = player_x;
        shot.memory[0xC2BA] = 0;
        shot.memory[0x0312] = 0x50;
        shot.memory[0x0318] = 0x1A;
        shot.memory[0x0319] = direction;
        shot.memory[0x031A] = fine;
        shot.memory[0x031B] = 0x50;
        RoomCodeZeroActionManager shooter;
        SpriteMotionManager sprites;
        AudioSequenceManager audio;
        shooter.import_legacy_state(shot);
        sprites.import_legacy_state(shot);
        audio.import_legacy_state(shot);
        expect(shooter.spawn_bank_six_type_ten_projectile(shot, sprites, audio));
        expect(shot.memory[0x0301] == 2 && shot.memory[0x000A] == 0x20 &&
               shot.memory[0x000B] == 3 &&
               shot.memory[0x0004] == (direction & 0x40) &&
               shot.memory[0x0320] == 0xDC && shot.memory[0x0326] == 1 &&
               shot.memory[0x0328] == 0x3F &&
               shot.memory[0x0329] == expected_coarse &&
               shot.memory[0x032A] == expected_fine &&
               shot.memory[0x032B] == 0x51 && shot.memory[0x0108] == 1 &&
               shot.memory[0x0118] == 1 && shot.memory[0x06E1] == 0x0F &&
               audio.state().queue_count == 1);
    };
    projectile_case(0, 4, 0x40, 0x0F, 0xFC);
    projectile_case(0x40, 0xF8, 0x60, 0x11, 0x10);

    MemoryBus full;
    load_bank_six(full, path);
    load_fixed_bank(full, path);
    full.memory[0x0000] = 0x10;
    full.memory[0x0001] = 3;
    full.memory[0x0301] = 1;
    full.memory[0x023B] = 0x20;
    full.memory[0xC2BA] = 0;
    full.memory[0x0310] = 0x4A;
    full.memory[0x0318] = 0x1B;
    full.memory[0x0319] = 0;
    full.memory[0x031A] = 0x30;
    full.memory[0x031B] = 0x50;
    RoomCodeZeroActionManager full_actions;
    SpriteMotionManager full_sprites;
    AudioSequenceManager full_audio;
    full_actions.import_legacy_state(full);
    full_sprites.import_legacy_state(full);
    full_audio.import_legacy_state(full);
    full_actions.advance_bank_six_type_ten_object(full, full_sprites,
        full_audio, 0, 0, 3, 0);
    expect(full.memory[0x0310] == 0xCA && full.memory[0x0318] == 0x1A &&
           full.memory[0x031A] == 0x2E && full.memory[0x0315] == 0 &&
           full.memory[0x0301] == 2 && full.memory[0x0320] == 0xDC &&
           full.memory[0x0329] == 0 && full.memory[0x032A] == 0x26 &&
           full.memory[0x032B] == 0x51 && full.memory[0x06E1] == 0x0F);

    MemoryBus reject;
    reject.memory[0x0000] = 0x10;
    reject.memory[0x0001] = 3;
    reject.memory[0x0301] = 1;
    reject.memory[0x0318] = 0x1B;
    RoomCodeZeroActionManager reject_actions;
    SpriteMotionManager reject_sprites;
    AudioSequenceManager reject_audio;
    reject_actions.import_legacy_state(reject);
    reject_sprites.import_legacy_state(reject);
    reject_audio.import_legacy_state(reject);
    expect(!reject_actions.spawn_bank_six_type_ten_projectile(
        reject, reject_sprites, reject_audio));
    expect(reject.memory[0x0108] == 0 && reject.memory[0x0301] == 1);
    reject.memory[0x0318] = 0x1A;
    reject.memory[0x0312] = 0x50;
    reject.memory[0x023B] = 0x40;
    reject.memory[0xC2BA] = 9;
    reject_actions.import_legacy_state(reject);
    reject_sprites.import_legacy_state(reject);
    expect(!reject_actions.spawn_bank_six_type_ten_projectile(
        reject, reject_sprites, reject_audio));
    expect(reject.memory[0x0108] == 1 && reject.memory[0x0301] == 1 &&
           reject.memory[0x06E0] == 0);
    reject.memory[0x0301] = 10;
    reject.memory[0x0108] = 0;
    reject_actions.import_legacy_state(reject);
    reject_sprites.import_legacy_state(reject);
    reject.writes.clear();
    expect(!reject_actions.spawn_bank_six_type_ten_projectile(
        reject, reject_sprites, reject_audio));
    expect(reject.writes.empty() && reject.memory[0x0108] == 0);
}

void check_type_eleven_handler(const char* path) {
    MemoryBus rom;
    load_bank_six(rom, path);
    load_fixed_bank(rom, path);
    expect(rom.memory[0x945A] == 0x20 && rom.memory[0x9497] == 0xA0 &&
           rom.memory[0x95EE] == 0xA0 && rom.memory[0x9621] == 0xAD &&
           rom.memory[0x94CE] == 5 && rom.memory[0x9546] == 0x18);
    const auto facing_case = [&](std::uint8_t direction,
                                 std::uint8_t screen_x,
                                 std::uint8_t expected) {
        MemoryBus bus;
        bus.memory[0x0000] = 0x10;
        bus.memory[0x0001] = 3;
        bus.memory[0x0007] = 0xCC;
        bus.memory[0x0312] = screen_x;
        bus.memory[0x0319] = direction;
        RoomCodeZeroActionManager actions;
        actions.import_legacy_state(bus);
        actions.constrain_bank_six_type_eleven_facing(bus);
        expect(bus.memory[0x0319] == expected &&
               bus.memory[0x0007] ==
                   (expected == direction ? 0xCC : (direction & 0x40)));
    };
    facing_case(0x39, 0x4F, 0x39);
    facing_case(0x39, 0x50, 0x09);
    facing_case(0x79, 0x9F, 0x49);
    facing_case(0x79, 0xA0, 0x79);

    MemoryBus reroll;
    load_fixed_bank(reroll, path);
    reroll.memory[0x0000] = 0x10;
    reroll.memory[0x0001] = 3;
    reroll.memory[0xC2BA] = 2;
    reroll.memory[0x023B] = 0x50;
    reroll.memory[0x0312] = 0x60;
    reroll.memory[0x0319] = 0x2A;
    reroll.memory[0x031E] = 5;
    RoomCodeZeroActionManager actions;
    SpriteMotionManager sprites;
    actions.import_legacy_state(reroll);
    sprites.import_legacy_state(reroll);
    actions.reroll_bank_six_type_eleven_facing(reroll, sprites);
    expect(reroll.memory[0x0108] == 1 && reroll.memory[0x0004] == 0x40 &&
           reroll.memory[0x0319] == 0x6A);
    reroll.memory[0x031E] = 4;
    actions.import_legacy_state(reroll);
    actions.reroll_bank_six_type_eleven_facing(reroll, sprites);
    expect(reroll.memory[0x0108] == 1 && reroll.memory[0x0319] == 0x6A);
    reroll.memory[0x031E] = 7;
    reroll.memory[0xC2BB] = 3;
    actions.import_legacy_state(reroll);
    actions.reroll_bank_six_type_eleven_facing(reroll, sprites);
    expect(reroll.memory[0x0108] == 2 && reroll.memory[0x0319] == 0x6A);

    const auto projectile_case = [&](std::uint8_t direction,
                                     std::uint8_t cursor,
                                     std::uint8_t fine,
                                     std::uint8_t expected_coarse,
                                     std::uint8_t expected_fine,
                                     std::uint8_t facing) {
        MemoryBus shot;
        shot.memory[0x0000] = 0x10;
        shot.memory[0x0001] = 3;
        shot.memory[0x0301] = 1;
        shot.memory[0x0318] = 0x17;
        shot.memory[0x0319] = direction;
        shot.memory[0x031A] = fine;
        shot.memory[0x031B] = 0x50;
        shot.memory[0x031E] = cursor;
        RoomCodeZeroActionManager shooter;
        AudioSequenceManager audio;
        shooter.import_legacy_state(shot);
        audio.import_legacy_state(shot);
        expect(shooter.spawn_bank_six_type_eleven_projectile(shot, audio));
        expect(shot.memory[0x0301] == 2 && shot.memory[0x0320] == 0xDC &&
               shot.memory[0x0325] == facing && shot.memory[0x0326] == 1 &&
               shot.memory[0x0328] == 0x3F &&
               shot.memory[0x0329] == expected_coarse &&
               shot.memory[0x032A] == expected_fine &&
               shot.memory[0x032B] == 0x50 &&
               shot.memory[0x0118] == facing && shot.memory[0x06E1] == 0x0F);
    };
    projectile_case(0x30, 4, 0x30, 0x10, 0x40, 1);
    projectile_case(0x70, 4, 4, 0x0F, 0xFC, 0);
    projectile_case(0x10, 6, 0x30, 0x10, 0x40, 1);
    projectile_case(0x50, 8, 4, 0x0F, 0xFC, 0);

    MemoryBus full;
    load_bank_six(full, path);
    load_fixed_bank(full, path);
    full.memory[0x0000] = 0x10;
    full.memory[0x0001] = 3;
    full.memory[0x0301] = 1;
    full.memory[0x0310] = 0x4B;
    full.memory[0x0318] = 0x18;
    full.memory[0x0319] = 0x30;
    full.memory[0x031A] = 0x30;
    full.memory[0x031B] = 0x50;
    full.memory[0x031E] = 4;
    RoomCodeZeroActionManager full_actions;
    SpriteMotionManager full_sprites;
    AudioSequenceManager full_audio;
    full_actions.import_legacy_state(full);
    full_sprites.import_legacy_state(full);
    full_audio.import_legacy_state(full);
    full_actions.advance_bank_six_type_eleven_object(full, full_sprites,
        full_audio, 0, 0, 3, 0);
    expect(full.memory[0x0310] == 0xCB && full.memory[0x0318] == 0x17 &&
           full.memory[0x031E] == 4 && full.memory[0x0301] == 2 &&
           full.memory[0x0320] == 0xDC && full.memory[0x0329] == 0x10 &&
           full.memory[0x032A] == 0x40 && full.memory[0x032B] == 0x50 &&
           full.memory[0x06E1] == 0x0F);

    MemoryBus reject;
    reject.memory[0x0000] = 0x10;
    reject.memory[0x0001] = 3;
    reject.memory[0x0301] = 1;
    reject.memory[0x0318] = 0x17;
    reject.memory[0x0319] = 0x30;
    reject.memory[0x031E] = 6;
    RoomCodeZeroActionManager reject_actions;
    AudioSequenceManager reject_audio;
    reject_actions.import_legacy_state(reject);
    reject_audio.import_legacy_state(reject);
    expect(!reject_actions.spawn_bank_six_type_eleven_projectile(
        reject, reject_audio));
    expect(reject.memory[0x0301] == 1 && reject.memory[0x06E0] == 0);
    reject.memory[0x0301] = 13;
    reject_actions.import_legacy_state(reject);
    reject.writes.clear();
    expect(!reject_actions.spawn_bank_six_type_eleven_projectile(
        reject, reject_audio));
    expect(reject.writes.empty());
}

void check_type_twelve_handler(const char* path) {
    MemoryBus bus;
    load_bank_six(bus, path);
    load_fixed_bank(bus, path);
    expect(bus.memory[0x96B8] == 0x20 && bus.memory[0x96D4] == 0x20 &&
           bus.memory[0x975A] == 0xAD && bus.memory[0x96F2] == 3);
    bus.memory[0x0000] = 0x10;
    bus.memory[0x0001] = 3;
    bus.memory[0x0301] = 1;
    bus.memory[0x023B] = 0x24;
    bus.memory[0xC2BA] = 0x10;
    bus.memory[0x0312] = 0x60;
    bus.memory[0x0319] = 0;
    bus.memory[0x031A] = 0x60;
    bus.memory[0x031B] = 0x50;
    RoomCodeZeroActionManager actions;
    SpriteMotionManager sprites;
    actions.import_legacy_state(bus);
    sprites.import_legacy_state(bus);
    expect(actions.spawn_bank_six_type_twelve_clones(bus, sprites));
    expect(bus.memory[0x0301] == 4 && bus.memory[0x0006] == 0x30 &&
           bus.memory[0x0108] == 1 && actions.state().active_object_count == 4);
    for (std::uint8_t index = 0; index < 3; ++index) {
        const std::uint16_t record = static_cast<std::uint16_t>(
            0x0320 + index * 16);
        expect(bus.memory[record] == 0xCD && bus.memory[record + 6] == 1 &&
               bus.memory[record + 10] == 0x60 &&
               bus.memory[record + 11] == 0x58 &&
               bus.memory[record + 14] == 0 &&
               bus.memory[record + 9] == 0x30 + index * 0x10 &&
               actions.state().object_type_codes[index + 1] == 0xCD);
    }
    expect(bus.memory[0x0328] == 0x3F && bus.memory[0x0338] == 0x26 &&
           bus.memory[0x0348] == 0x13);
    MemoryBus saved;
    actions.export_legacy_state(saved);
    expect(saved.memory[0x0340] == 0xCD && saved.memory[0x0349] == 0x50);

    // The alternate record parity uses a six-pixel-wide distance window.
    MemoryBus even;
    even.memory[0x0000] = 0x20;
    even.memory[0x0001] = 3;
    even.memory[0x0301] = 2;
    even.memory[0x023B] = 0x2C;
    even.memory[0x0322] = 0x60; // $60-$2C = $34.
    even.memory[0x0329] = 0x40;
    even.memory[0x032A] = 0x20;
    even.memory[0x032B] = 0x50;
    RoomCodeZeroActionManager even_actions;
    SpriteMotionManager even_sprites;
    even_actions.import_legacy_state(even);
    even_sprites.import_legacy_state(even);
    expect(even_actions.spawn_bank_six_type_twelve_clones(even, even_sprites));
    expect(even.memory[0x0301] == 5 && even.memory[0x0339] == 0x40 &&
           even.memory[0x0349] == 0x50 && even.memory[0x0359] == 0x60);

    MemoryBus rejected;
    rejected.memory[0x0000] = 0x10;
    rejected.memory[0x0001] = 3;
    rejected.memory[0x0301] = 8;
    RoomCodeZeroActionManager rejected_actions;
    SpriteMotionManager rejected_sprites;
    rejected_actions.import_legacy_state(rejected);
    rejected_sprites.import_legacy_state(rejected);
    expect(!rejected_actions.spawn_bank_six_type_twelve_clones(
        rejected, rejected_sprites));
    expect(rejected.writes.empty());
    rejected.memory[0x0301] = 1;
    rejected.memory[0x0312] = 0xD0;
    rejected_actions.import_legacy_state(rejected);
    rejected_sprites.import_legacy_state(rejected);
    expect(!rejected_actions.spawn_bank_six_type_twelve_clones(
        rejected, rejected_sprites));
    expect(rejected.writes.empty());
    rejected.memory[0x0312] = 0x60;
    rejected.memory[0x023B] = 0x25; // Distance $3B misses the odd-slot gate.
    rejected_actions.import_legacy_state(rejected);
    rejected_sprites.import_legacy_state(rejected);
    expect(!rejected_actions.spawn_bank_six_type_twelve_clones(
        rejected, rejected_sprites));
    expect(rejected.writes.empty() && rejected.memory[0x0108] == 0);

    MemoryBus full;
    load_bank_six(full, path);
    load_fixed_bank(full, path);
    full.memory[0x0000] = 0x10;
    full.memory[0x0001] = 3;
    full.memory[0x0301] = 1;
    full.memory[0x023B] = 0x21;
    full.memory[0xC2BA] = 0;
    full.memory[0x0310] = 0x4C;
    full.memory[0x0318] = 2;
    full.memory[0x0319] = 0;
    full.memory[0x031A] = 0x60;
    full.memory[0x031B] = 0x50;
    RoomCodeZeroActionManager full_actions;
    SpriteMotionManager full_sprites;
    full_actions.import_legacy_state(full);
    full_sprites.import_legacy_state(full);
    full_actions.advance_bank_six_type_twelve_object(full, full_sprites,
                                                      0, 0, 3, 0);
    expect(full.memory[0x0310] == 0xCC && full.memory[0x0318] == 1 &&
           full.memory[0x031A] == 0x5D && full.memory[0x0312] == 0x5D &&
           full.memory[0x0301] == 4 && full.memory[0x0320] == 0xCD &&
           full.memory[0x0329] == 0x20 && full.memory[0x0339] == 0x30 &&
           full.memory[0x0349] == 0x40 && full.memory[0x032B] == 0x58);
}

void check_script_motion(const char* path) {
    MemoryBus bus;
    load_bank_six(bus, path);
    load_fixed_bank(bus, path);
    expect(bus.memory[0x8932] == 0xA0 && bus.memory[0x8AD9] == 0x20 &&
           bus.memory[0xC1F6] == 0x4A && bus.memory[0x8C03] == 1 &&
           bus.memory[0x8C04] == 0x30 && bus.memory[0x8C05] == 0x24 &&
           bus.memory[0x8C06] == 2);
    bus.memory[0x0000] = 0x10;
    bus.memory[0x0001] = 3;
    bus.memory[0x0315] = 0;
    bus.memory[0x0318] = 0x30;
    bus.memory[0x0319] = 0xA0;
    bus.memory[0x031A] = 0xFE;
    bus.memory[0x031B] = 0x50;
    RoomCodeZeroActionManager actions;
    actions.import_legacy_state(bus);
    actions.advance_bank_six_script_motion(bus, 0x8C03, 0);
    expect(bus.memory[0x0006] == 3 && bus.memory[0x0315] == 4 &&
           bus.memory[0x0318] == 0x2F && bus.memory[0x0319] == 0xA1 &&
           bus.memory[0x031A] == 0 && bus.memory[0x031B] == 0x50 &&
           actions.state().object_byte_09[0] == 0xA1 &&
           actions.state().object_byte_0a[0] == 0);
    actions.advance_bank_six_script_motion(bus, 0x8C03, 1);
    expect(bus.memory[0x0315] == 5 && bus.memory[0x031A] == 2 &&
           bus.memory[0x0319] == 0xA1 && bus.memory[0x0318] == 0x2E);

    // A three-bit interval rejects this slot at phase one, after its
    // variant changes, then accepts it when the phase wraps to zero.
    bus.memory[0x6001] = 0xC1;
    bus.memory[0x6002] = 0xE7;
    bus.memory[0x6003] = 0xFE;
    bus.memory[0x6004] = 0xFF;
    bus.memory[0x0319] = 0xA0;
    bus.memory[0x031A] = 1;
    bus.memory[0x031B] = 0x50;
    bus.memory[0x0318] = 2;
    actions.import_legacy_state(bus);
    actions.advance_bank_six_script_motion(bus, 0x6000, 0);
    expect(bus.memory[0x0006] == 1 && bus.memory[0x0004] == 7 &&
           bus.memory[0x0315] == 7 && bus.memory[0x0319] == 0xA0 &&
           bus.memory[0x031A] == 1 && bus.memory[0x031B] == 0x50 &&
           bus.memory[0x0318] == 2);
    actions.advance_bank_six_script_motion(bus, 0x6000, 7);
    expect(bus.memory[0x0006] == 3 && bus.memory[0x0315] == 7 &&
           bus.memory[0x0319] == 0x9F && bus.memory[0x031A] == 0xFF &&
           bus.memory[0x031B] == 0x4F && bus.memory[0x0318] == 1);

    // A negative delta without a fine-byte borrow leaves coarse X alone.
    bus.memory[0x6001] = 0;
    bus.memory[0x6002] = 0;
    bus.memory[0x6003] = 0xFF;
    bus.memory[0x6004] = 2;
    bus.memory[0x031A] = 3;
    actions.import_legacy_state(bus);
    actions.advance_bank_six_script_motion(bus, 0x6000, 0);
    expect(bus.memory[0x0319] == 0x9F && bus.memory[0x031A] == 2 &&
           bus.memory[0x031B] == 0x51 && bus.memory[0x0318] == 0 &&
           bus.memory[0x0315] == 7);
    MemoryBus saved;
    actions.export_legacy_state(saved);
    expect(saved.memory[0x0319] == 0x9F && saved.memory[0x031A] == 2 &&
           saved.memory[0x031B] == 0x51 && saved.memory[0x0318] == 0);
}

void check_scripted_handlers(const char* path) {
    // $981E and $9989 use the shared motion path directly. Even with a
    // zero timer they leave the script cursor and template variant alone.
    const auto direct = [&](std::uint16_t handler, std::uint8_t type,
                            std::uint8_t delta_x, std::uint8_t delta_y) {
        MemoryBus bus;
        load_bank_six(bus, path);
        load_fixed_bank(bus, path);
        expect(bus.memory[handler] == 0x20);
        bus.memory[0x0000] = 0x10;
        bus.memory[0x0001] = 3;
        bus.memory[0x0301] = 1;
        bus.memory[0x0310] = type;
        bus.memory[0x0315] = 7;
        bus.memory[0x0318] = 1;
        bus.memory[0x0319] = 0;
        bus.memory[0x031A] = 0x30;
        bus.memory[0x031B] = 0x20;
        RoomCodeZeroActionManager actions;
        SpriteMotionManager sprites;
        actions.import_legacy_state(bus);
        sprites.import_legacy_state(bus);
        expect(actions.advance_bank_six_scripted_object(
            bus, sprites, handler, 0, 0, 3, 0));
        expect(bus.memory[0x0310] == (type | 0x80) &&
               bus.memory[0x0311] == static_cast<std::uint8_t>(0x20 + delta_y) &&
               bus.memory[0x0312] == static_cast<std::uint8_t>(0x30 + delta_x) &&
               bus.memory[0x0315] == 7 && bus.memory[0x0318] == 0 &&
               bus.memory[0x031A] == static_cast<std::uint8_t>(0x30 + delta_x) &&
               bus.memory[0x031B] == static_cast<std::uint8_t>(0x20 + delta_y) &&
               bus.memory[0x031E] == 0 && bus.memory[0x0108] == 0 &&
               actions.state().object_type_codes[0] == (type | 0x80));
    };
    direct(0x981E, 0x4D, 1, 0xFD);
    direct(0x9989, 0x4F, 2, 1);

    const auto run = [&](std::uint16_t handler, std::uint8_t type,
                         std::uint8_t direction, std::uint8_t timer,
                         std::uint8_t expected_timer,
                         std::uint8_t expected_cursor,
                         std::uint8_t expected_variant,
                         std::uint8_t expected_x,
                         std::uint8_t expected_y,
                         std::uint8_t expected_random_index) {
        MemoryBus bus;
        load_bank_six(bus, path);
        load_fixed_bank(bus, path);
        bus.memory[0x0000] = 0x10;
        bus.memory[0x0001] = 3;
        bus.memory[0x0238] = 0;
        bus.memory[0xC2BA] = 0;
        bus.memory[0x0310] = type;
        bus.memory[0x0311] = 0x50;
        bus.memory[0x0312] = 0x60;
        bus.memory[0x0318] = timer;
        bus.memory[0x0319] = direction;
        bus.memory[0x031A] = 0x30;
        bus.memory[0x031B] = 0x50;
        RoomCodeZeroActionManager actions;
        SpriteMotionManager sprites;
        actions.import_legacy_state(bus);
        sprites.import_legacy_state(bus);
        expect(actions.advance_bank_six_scripted_object(
            bus, sprites, handler, 0, 0, 3, 0));
        expect(bus.memory[0x0310] == (type | 0x80));
        expect(bus.memory[0x0311] == expected_y);
        expect(bus.memory[0x0312] == expected_x);
        expect(bus.memory[0x0315] == expected_variant);
        expect(bus.memory[0x0318] == expected_timer);
        expect(bus.memory[0x031A] == expected_x);
        expect(bus.memory[0x031B] == expected_y);
        expect(bus.memory[0x031E] == expected_cursor);
        expect(bus.memory[0x0108] == expected_random_index);
        expect(actions.state().object_type_codes[0] == (type | 0x80));
        expect(actions.state().object_byte_0e[0] == expected_cursor);
    };
    // One-frame scripts expire immediately and reroll direction.
    run(0x8B68, 0x42, 0, 0, 0x2F, 0, 4, 0x32, 0x50, 1);
    run(0x8C43, 0x43, 0, 0, 0x27, 0, 0, 0x31, 0x50, 1);
    // A three-frame script continues without consuming randomness.
    run(0x8B68, 0x42, 0x10, 0, 0x0F, 1, 7, 0x32, 0x4F, 0);
    run(0x8CD7, 0x45, 0, 0, 0x0F, 1, 2, 0x31, 0x50, 0);
    run(0x916F, 0x47, 0, 0, 0x3E, 0, 0, 0x30, 0x50, 1);
    // A live animation timer skips cursor selection and frame decode.
    run(0x8B68, 0x42, 0, 2, 1, 0, 4, 0x32, 0x50, 0);

    MemoryBus base;
    load_bank_six(base, path);
    load_fixed_bank(base, path);
    expect(base.memory[0x890F] == 0x20 && base.memory[0x8B14] == 0x24 &&
           base.memory[0x8B24] == 4);
    base.memory[0x0000] = 0x10;
    base.memory[0x0001] = 3;
    base.memory[0xC2BA] = 0;
    base.memory[0x0310] = 0x40;
    base.memory[0x0312] = 0x60;
    base.memory[0x0319] = 0;
    base.memory[0x031A] = 0x30;
    base.memory[0x031B] = 0x10;
    base.memory[0x031E] = 3; // Next cursor reaches the four-frame limit.
    RoomCodeZeroActionManager base_actions;
    SpriteMotionManager base_sprites;
    base_actions.import_legacy_state(base);
    base_sprites.import_legacy_state(base);
    expect(base_actions.advance_bank_six_scripted_object(
        base, base_sprites, 0x890F, 0, 0, 3, 1));
    expect(base.memory[0x0310] == 0xC0 && base.memory[0x0311] == 0x10 &&
           base.memory[0x0312] == 0x31 && base.memory[0x0315] == 3 &&
           base.memory[0x0318] == 9 && base.memory[0x031A] == 0x31 &&
           base.memory[0x031B] == 0x10 && base.memory[0x031E] == 0 &&
           base.memory[0x0108] == 1 &&
           base_actions.state().object_y[0] == 0x10);

    MemoryBus clipped;
    load_bank_six(clipped, path);
    load_fixed_bank(clipped, path);
    clipped.memory[0x0000] = 0x10;
    clipped.memory[0x0001] = 3;
    clipped.memory[0x0301] = 1;
    clipped.memory[0x0310] = 0xC2;
    clipped.memory[0x0318] = 2;
    clipped.memory[0x0319] = 1; // Next coarse scroll page.
    clipped.memory[0x031A] = 0x30;
    clipped.memory[0x031B] = 0x50;
    RoomCodeZeroActionManager clipped_actions;
    SpriteMotionManager clipped_sprites;
    clipped_actions.import_legacy_state(clipped);
    clipped_sprites.import_legacy_state(clipped);
    expect(clipped_actions.advance_bank_six_scripted_object(
        clipped, clipped_sprites, 0x8B68, 0, 0, 3, 0));
    expect(clipped.memory[0x0310] == 0 && clipped.memory[0x0301] == 0 &&
           clipped.memory[0x0000] == 0 &&
           clipped_actions.state().active_object_count == 0);

    MemoryBus invalid;
    RoomCodeZeroActionManager actions;
    SpriteMotionManager sprites;
    actions.import_legacy_state(invalid);
    sprites.import_legacy_state(invalid);
    expect(!actions.advance_bank_six_scripted_object(
        invalid, sprites, 0xFFFF, 0, 0, 3, 0));
    expect(invalid.writes.empty());
}

void check_type_sixteen_handler(const char* path) {
    MemoryBus bus;
    load_bank_six(bus, path);
    load_fixed_bank(bus, path);
    expect(bus.memory[0x9A14] == 0x20 && bus.memory[0x9A38] == 0x20 &&
           bus.memory[0x9A46] == 0x4A);
    bus.memory[0x0000] = 0x10;
    bus.memory[0x0001] = 3;
    bus.memory[0x0301] = 1;
    bus.memory[0x0310] = 0x50;
    bus.memory[0x0318] = 1;
    bus.memory[0x0319] = 0;
    bus.memory[0x031A] = 0x30;
    bus.memory[0x031B] = 0x40;
    RoomCodeZeroActionManager actions;
    actions.import_legacy_state(bus);
    actions.advance_bank_six_type_sixteen_object(bus, 0, 0, 3, 0);
    expect(bus.memory[0x0310] == 0xD0 && bus.memory[0x0312] == 0x30 &&
           bus.memory[0x0311] == 0x40 && bus.memory[0x0318] == 0 &&
           bus.memory[0x031E] == 0 && bus.memory[0x0301] == 1);

    // A zero timer advances the five-frame script and decodes frame one.
    actions.advance_bank_six_type_sixteen_object(bus, 0, 0, 3, 0);
    expect(bus.memory[0x0310] == 0xD0 && bus.memory[0x031E] == 1 &&
           bus.memory[0x0315] == 1 && bus.memory[0x0318] == 1 &&
           bus.memory[0x0301] == 1);

    // The last cursor removes the object before motion or projection.
    bus.memory[0x0318] = 0;
    bus.memory[0x031E] = 4;
    actions.import_legacy_state(bus);
    actions.advance_bank_six_type_sixteen_object(bus, 0, 0, 3, 0);
    expect(bus.memory[0x0301] == 0 && bus.memory[0x0000] == 0 &&
           actions.state().active_object_count == 0);
}

void check_type_fourteen_handler(const char* path) {
    const auto spawn = [&](std::uint8_t player_y, std::uint8_t player_x,
                           std::uint8_t random_index,
                           std::uint8_t expected_direction,
                           std::uint8_t second_random = 0) {
        MemoryBus bus;
        load_bank_six(bus, path);
        load_fixed_bank(bus, path);
        expect(bus.memory[0x987F] == 0x20 && bus.memory[0x98AB] == 0xAD &&
               bus.memory[0x9956] == 0xA9);
        bus.memory[0x0000] = 0x10;
        bus.memory[0x0001] = 3;
        bus.memory[0x0301] = 1;
        bus.memory[0x0108] = random_index;
        bus.memory[0xC2B9] = 0;
        bus.memory[0xC2BA] = 0;
        bus.memory[0xC2BB] = second_random;
        bus.memory[0x0238] = player_y;
        bus.memory[0x023B] = player_x;
        bus.memory[0x0310] = 0x4E;
        bus.memory[0x0311] = 0x50;
        bus.memory[0x0312] = 0x50;
        bus.memory[0x0318] = 4;
        bus.memory[0x0319] = 1;
        bus.memory[0x031A] = 0xF5;
        bus.memory[0x031B] = 0x60;
        RoomCodeZeroActionManager actions;
        SpriteMotionManager sprites;
        actions.import_legacy_state(bus);
        sprites.import_legacy_state(bus);
        expect(actions.spawn_bank_six_type_fourteen_projectile(bus, sprites));
        expect(bus.memory[0x0301] == 2 && bus.memory[0x0320] == 0xCF &&
               bus.memory[0x032B] == 0x68 && bus.memory[0x032A] == 9 &&
               bus.memory[0x0329] == (expected_direction | 2) &&
               bus.memory[0x0328] == 0x3F && bus.memory[0x032E] == 0 &&
               bus.memory[0x0326] == 1 && bus.memory[0x0006] ==
               expected_direction && actions.state().active_object_count == 2);
    };
    spawn(0x70, 0x60, 0, 0xE0); // below and right, steeper Y.
    spawn(0x70, 0x40, 0, 0xA0); // below and left.
    spawn(0x40, 0x70, 0, 0x00); // above and right.
    spawn(0x40, 0x30, 0, 0x60); // above and left.
    spawn(0x50, 0x51, 0x1F, 0x20); // RNG wrap clears carry into first SBC.
    spawn(0x70, 0x60, 0, 0xF0, 5); // Jitter $50 folds to $10.

    MemoryBus gated;
    load_fixed_bank(gated, path);
    gated.memory[0x0000] = 0x10;
    gated.memory[0x0001] = 3;
    gated.memory[0x0301] = 8;
    gated.memory[0x0318] = 4;
    RoomCodeZeroActionManager gated_actions;
    SpriteMotionManager gated_sprites;
    gated_actions.import_legacy_state(gated);
    gated_sprites.import_legacy_state(gated);
    expect(!gated_actions.spawn_bank_six_type_fourteen_projectile(
        gated, gated_sprites));
    expect(gated.memory[0x0108] == 0);
    gated.memory[0x0301] = 1;
    gated.memory[0x0318] = 3;
    gated_actions.import_legacy_state(gated);
    expect(!gated_actions.spawn_bank_six_type_fourteen_projectile(
        gated, gated_sprites));
    expect(gated.memory[0x0108] == 0);
    gated.memory[0x0318] = 4;
    gated.memory[0xC2BA] = 1;
    gated_actions.import_legacy_state(gated);
    expect(!gated_actions.spawn_bank_six_type_fourteen_projectile(
        gated, gated_sprites));
    expect(gated.memory[0x0108] == 1 && gated.memory[0x0301] == 1);

    MemoryBus full;
    load_bank_six(full, path);
    load_fixed_bank(full, path);
    full.memory[0x0000] = 0x10;
    full.memory[0x0001] = 3;
    full.memory[0x0301] = 1;
    full.memory[0xC2BA] = 0;
    full.memory[0xC2BB] = 0;
    full.memory[0x0238] = 0x60;
    full.memory[0x023B] = 0x50;
    full.memory[0x0310] = 0x4E;
    full.memory[0x0311] = 0x50;
    full.memory[0x0312] = 0x40;
    full.memory[0x0318] = 5;
    full.memory[0x0319] = 0;
    full.memory[0x031A] = 0x40;
    full.memory[0x031B] = 0x50;
    RoomCodeZeroActionManager full_actions;
    SpriteMotionManager full_sprites;
    full_actions.import_legacy_state(full);
    full_sprites.import_legacy_state(full);
    full_actions.advance_bank_six_type_fourteen_object(
        full, full_sprites, 0, 0, 3, 0);
    expect(full.memory[0x0310] == 0xCE && full.memory[0x0318] == 4 &&
           full.memory[0x0312] == 0x41 && full.memory[0x0301] == 2 &&
           full.memory[0x0320] == 0xCF && full.memory[0x0329] == 0xE0 &&
           full.memory[0x032A] == 0x55 && full.memory[0x032B] == 0x58);
}

void check_type_eighteen_handler(const char* path) {
    MemoryBus bus;
    load_bank_six(bus, path);
    load_fixed_bank(bus, path);
    expect(bus.memory[0x9C1E] == 0xA0 && bus.memory[0x9C26] == 0x20 &&
           bus.memory[0x9C2A] == 0x20);
    bus.memory[0x0000] = 0x10;
    bus.memory[0x0001] = 3;
    bus.memory[0x0301] = 1;
    bus.memory[0x0310] = 0x52;
    bus.memory[0x0319] = 0;
    bus.memory[0x031A] = 0x45;
    bus.memory[0x031B] = 0x50;
    RoomCodeZeroActionManager actions;
    actions.import_legacy_state(bus);
    actions.advance_bank_six_type_eighteen_object(bus, 0, 0, 3);
    expect(bus.memory[0x0310] == 0xD2 && bus.memory[0x0312] == 0x45 &&
           bus.memory[0x0311] == 0x50 && bus.memory[0x0301] == 1);

    bus.memory[0x0310] = 0x12;
    actions.import_legacy_state(bus);
    actions.advance_bank_six_type_eighteen_object(bus, 0, 0, 3);
    expect(bus.memory[0x0301] == 0 && bus.memory[0x0000] == 0 &&
           actions.state().active_object_count == 0);
}

void check_type_twenty_three_handler(const char* path) {
    MemoryBus bus;
    load_bank_six(bus, path);
    load_fixed_bank(bus, path);
    expect(bus.memory[0x9CD5] == 0x20 && bus.memory[0x9CF4] == 0xA9 &&
           bus.memory[0x9CFD] == 4 && bus.memory[0x9D12] == 0xA0);
    bus.memory[0x0000] = 0x10;
    bus.memory[0x0001] = 3;
    bus.memory[0x0301] = 1;
    bus.memory[0x0310] = 0x57;
    bus.memory[0x0318] = 0;
    bus.memory[0x0319] = 0;
    bus.memory[0x031A] = 0x40;
    bus.memory[0x031B] = 0x60;
    RoomCodeZeroActionManager actions;
    actions.import_legacy_state(bus);
    actions.advance_bank_six_type_twenty_three_object(bus, 0, 0, 3, 0);
    expect(bus.memory[0x0310] == 0xD7 && bus.memory[0x0311] == 0x5D &&
           bus.memory[0x031B] == 0x5D && bus.memory[0x0318] == 7 &&
           bus.memory[0x031E] == 1 && bus.memory[0x0301] == 1);

    bus.memory[0x0310] = 0x57;
    bus.memory[0x0318] = 1;
    bus.memory[0x031E] = 0;
    bus.memory[0x031B] = 0xF2; // Frame zero moves Y by -2 to exactly $F0.
    actions.import_legacy_state(bus);
    actions.advance_bank_six_type_twenty_three_object(bus, 0, 0, 3, 0);
    expect(bus.memory[0x0301] == 0 && bus.memory[0x0000] == 0 &&
           actions.state().active_object_count == 0);
}

void check_type_seventeen_helpers(const char* path) {
    MemoryBus bus;
    load_bank_six(bus, path);
    expect(bus.memory[0x9AB8] == 0xA5 && bus.memory[0x9ABA] == 0x29 &&
           bus.memory[0x9AE3] == 0xA2 && bus.memory[0x9AF1] == 0x18 &&
           bus.memory[0x9B12] == 0xA0 && bus.memory[0x9BD3] == 0xA0 &&
           bus.memory[0x9BEA] == 0x20 && bus.memory[0x9BF6] == 0xA0 &&
           bus.memory[0x9C09] == 0x20);
    bus.memory[0x0000] = 0x10;
    bus.memory[0x0001] = 3;
    bus.memory[0x0238] = 0x50;
    bus.memory[0x023B] = 0x70;
    bus.memory[0x0310] = 0x80;
    bus.memory[0x0312] = 0x60;
    bus.memory[0x0319] = 0xA5;
    bus.memory[0x031B] = 0x40;
    bus.memory[0x031C] = 0x3E;
    bus.memory[0x031E] = 7;
    RoomCodeZeroActionManager actions;
    SpriteMotionManager sprites;
    actions.import_legacy_state(bus);
    sprites.import_legacy_state(bus);

    actions.track_bank_six_type_seventeen_player_y(bus, sprites, 1);
    expect(bus.memory[0x031B] == 0x40);
    actions.track_bank_six_type_seventeen_player_y(bus, sprites, 4);
    expect(bus.memory[0x031B] == 0x41);
    bus.memory[0x031B] = 0x50;
    actions.import_legacy_state(bus);
    actions.track_bank_six_type_seventeen_player_y(bus, sprites, 8);
    expect(bus.memory[0x031B] == 0x4F); // Equality selects the -1 branch.
    bus.memory[0x031B] = 0;
    actions.import_legacy_state(bus);
    actions.track_bank_six_type_seventeen_player_y(bus, sprites, 12);
    expect(bus.memory[0x031B] == 1);

    actions.reset_bank_six_type_seventeen_direction(bus, sprites);
    expect(bus.memory[0x031C] == 0x3F && bus.memory[0x0319] == 0x15 &&
           bus.memory[0x031E] == 0 && bus.memory[0x0002] == 0x10);
    bus.memory[0x031C] = 0x3F;
    bus.memory[0x031E] = 4;
    actions.import_legacy_state(bus);
    actions.reset_bank_six_type_seventeen_direction(bus, sprites);
    expect(bus.memory[0x031C] == 0x40 && bus.memory[0x0319] == 5 &&
           bus.memory[0x031E] == 0 && bus.memory[0x0002] == 0);
    bus.memory[0x0310] = 0;
    bus.memory[0x031C] = 0xFF;
    bus.memory[0x031E] = 4;
    actions.import_legacy_state(bus);
    actions.reset_bank_six_type_seventeen_direction(bus, sprites);
    expect(bus.memory[0x031C] == 0xFF && bus.memory[0x0319] == 5 &&
           bus.memory[0x031E] == 0);

    bus.memory[0x0316] = 0xA2;
    bus.memory[0x0336] = 7;
    actions.import_legacy_state(bus);
    actions.retire_bank_six_type_seventeen_satellite(bus);
    expect(bus.memory[0x0316] == 0xA1 && bus.memory[0x0336] == 0 &&
           bus.memory[0x0004] == 0xA0);
    bus.memory[0x0316] = 0xB5;
    bus.memory[0x0326] = 9;
    actions.import_legacy_state(bus);
    actions.retire_bank_six_type_seventeen_satellite(bus);
    expect(bus.memory[0x0316] == 0xB5 && bus.memory[0x0326] == 9 &&
           bus.memory[0x0004] == 0xB0);
    bus.memory[0x0316] = 0xC0;
    actions.import_legacy_state(bus);
    actions.retire_bank_six_type_seventeen_satellite(bus);
    expect(bus.memory[0x0316] == 0 && bus.memory[0x0004] == 0xC0);

    MemoryBus cull;
    cull.memory[0x0000] = 0x10;
    cull.memory[0x0001] = 3;
    cull.memory[0x0301] = 5;
    cull.memory[0x0310] = 0x91;
    cull.memory[0x0319] = 0x01;
    cull.memory[0x031A] = 0x20;
    cull.memory[0x0320] = 0xC1;
    cull.memory[0x0330] = 0xC2;
    cull.memory[0x0340] = 0xC3;
    cull.memory[0x0350] = 0xC4;
    RoomCodeZeroActionManager cull_actions;
    cull_actions.import_legacy_state(cull);
    cull_actions.cull_bank_six_type_seventeen_satellites(cull, 1, 0x20);
    expect(cull.memory[0x0301] == 5 && cull.memory[0x0000] == 0x10 &&
           cull.memory[0x0310] == 0x91);
    cull_actions.cull_bank_six_type_seventeen_satellites(cull, 1, 0x21);
    expect(cull.memory[0x0301] == 4 && cull.memory[0x0000] == 0 &&
           cull.memory[0x0310] == 1 && cull.memory[0x0320] == 2 &&
           cull.memory[0x0330] == 3 && cull.memory[0x0340] == 4 &&
           cull.memory[0x0350] == 0);

    MemoryBus positions;
    load_bank_six(positions, path);
    positions.memory[0x0000] = 0x10;
    positions.memory[0x0001] = 3;
    positions.memory[0x0301] = 5;
    positions.memory[0x0316] = 4;
    positions.memory[0x0319] = 0x12;
    positions.memory[0x031A] = 0xFE;
    positions.memory[0x031B] = 0x50;
    positions.memory[0x031D] = 0;
    RoomCodeZeroActionManager position_actions;
    position_actions.import_legacy_state(positions);
    position_actions.position_bank_six_type_seventeen_satellites(positions);
    expect(positions.memory[0x031D] == 2 &&
           positions.memory[0x0329] == 0x12 &&
           positions.memory[0x032A] == 0xF2 &&
           positions.memory[0x032B] == 0x2D &&
           positions.memory[0x0339] == 0x12 &&
           positions.memory[0x033A] == 0xDB &&
           positions.memory[0x033B] == 0x54 &&
           positions.memory[0x0349] == 0x13 &&
           positions.memory[0x034A] == 2 &&
           positions.memory[0x034B] == 0x6B &&
           positions.memory[0x0359] == 0x13 &&
           positions.memory[0x035A] == 0x19 &&
           positions.memory[0x035B] == 0x44 &&
           positions.memory[0x0005] == 0x23);
    positions.memory[0x0316] = 3;
    positions.memory[0x031D] = 0;
    position_actions.import_legacy_state(positions);
    position_actions.position_bank_six_type_seventeen_satellites(positions);
    expect(positions.memory[0x031D] == 0);
    positions.memory[0x0316] = 4;
    positions.memory[0x031A] = 8;
    position_actions.import_legacy_state(positions);
    position_actions.position_bank_six_type_seventeen_satellites(positions);
    expect(positions.memory[0x0329] == 0x11 &&
           positions.memory[0x032A] == 0xFC &&
           positions.memory[0x0339] == 0x11 &&
           positions.memory[0x033A] == 0xE5);

    MemoryBus full;
    load_bank_six(full, path);
    load_fixed_bank(full, path);
    expect(full.memory[0x9A84] == 0xA0 && full.memory[0x9AD5] == 0x20 &&
           full.memory[0x9B19] == 0x1D && full.memory[0x9B1A] == 0x9B);
    full.memory[0x0000] = 0x10;
    full.memory[0x0001] = 3;
    full.memory[0x0301] = 5;
    full.memory[0x0238] = 0x60;
    full.memory[0x023B] = 0x70;
    full.memory[0x0310] = 0x51;
    full.memory[0x0316] = 5;
    full.memory[0x0318] = 1;
    full.memory[0x0319] = 1;
    full.memory[0x031A] = 0x40;
    full.memory[0x031B] = 0x50;
    RoomCodeZeroActionManager full_actions;
    SpriteMotionManager full_sprites;
    full_actions.import_legacy_state(full);
    full_sprites.import_legacy_state(full);
    full_actions.advance_bank_six_type_seventeen_object(
        full, full_sprites, 1, 0, 3, 0);
    expect(full.memory[0x0310] == 0xD1 && full.memory[0x0311] == 0x51 &&
           full.memory[0x0312] == 0x40 && full.memory[0x0318] == 1 &&
           full.memory[0x031B] == 0x51 && full.memory[0x031D] == 2 &&
           full.memory[0x0301] == 5);

    MemoryBus expiry;
    load_bank_six(expiry, path);
    load_fixed_bank(expiry, path);
    expiry.memory[0x0000] = 0x10;
    expiry.memory[0x0001] = 3;
    expiry.memory[0x0301] = 5;
    expiry.memory[0x0238] = 0x60;
    expiry.memory[0x023B] = 0x70;
    expiry.memory[0x0310] = 0xD1;
    expiry.memory[0x0316] = 5;
    expiry.memory[0x0318] = 0;
    expiry.memory[0x0319] = 1;
    expiry.memory[0x031A] = 0x40;
    expiry.memory[0x031B] = 0x50;
    RoomCodeZeroActionManager expiry_actions;
    SpriteMotionManager expiry_sprites;
    expiry_actions.import_legacy_state(expiry);
    expiry_sprites.import_legacy_state(expiry);
    expiry_actions.advance_bank_six_type_seventeen_object(
        expiry, expiry_sprites, 1, 0, 3, 0);
    expect(expiry.memory[0x0319] == 0x11 && expiry.memory[0x031C] == 1 &&
           expiry.memory[0x031A] == 0x41 && expiry.memory[0x0318] == 0x0B &&
           expiry.memory[0x031E] == 0 && expiry.memory[0x031B] == 0x51);
}

void check_type_twenty_four_handler(const char* path) {
    MemoryBus bus;
    load_bank_six(bus, path);
    load_fixed_bank(bus, path);
    expect(bus.memory[0x9D24] == 0x20 && bus.memory[0x9D37] == 0x20 &&
           bus.memory[0x9D45] == 0x59 && bus.memory[0x9D81] == 0xA0 &&
           bus.memory[0x9DE5] == 0xA5 && bus.memory[0x86CB] == 0xA9);
    bus.memory[0x0000] = 0x10;
    bus.memory[0x0001] = 3;
    bus.memory[0x0301] = 1;
    bus.memory[0x023B] = 0x70;
    bus.memory[0x0310] = 0x58;
    bus.memory[0x0314] = 0xFF;
    bus.memory[0x0317] = 0xFF;
    bus.memory[0x0318] = 9;
    bus.memory[0x0319] = 0xA2;
    bus.memory[0x031E] = 3;
    RoomCodeZeroActionManager actions;
    SpriteMotionManager sprites;
    AudioSequenceManager audio;
    actions.import_legacy_state(bus);
    sprites.import_legacy_state(bus);
    audio.import_legacy_state(bus);
    actions.transform_bank_six_type_twenty_four(bus, audio, 0x2A);
    expect(bus.memory[0x0310] == 0xD0 && bus.memory[0x0314] == 2 &&
           bus.memory[0x0316] == 0x0F && bus.memory[0x0317] == 0x7F &&
           bus.memory[0x0318] == 2 && bus.memory[0x0319] == 2 &&
           bus.memory[0x031E] == 0 && bus.memory[0x0004] == 0 &&
           bus.memory[0x06E0] == 1 && bus.memory[0x06E1] == 0x10 &&
           bus.memory[0x0118] == 0x2A);

    MemoryBus aim;
    load_fixed_bank(aim, path);
    aim.memory[0x0000] = 0x10;
    aim.memory[0x0001] = 3;
    aim.memory[0x023B] = 0x70;
    aim.memory[0x0312] = 0x30;
    aim.memory[0x0319] = 0x12;
    aim.memory[0x031B] = 0x90;
    RoomCodeZeroActionManager aim_actions;
    SpriteMotionManager aim_sprites;
    AudioSequenceManager aim_audio;
    aim_actions.import_legacy_state(aim);
    aim_sprites.import_legacy_state(aim);
    aim_audio.import_legacy_state(aim);
    aim_actions.update_bank_six_type_twenty_four_ai(
        aim, aim_sprites, aim_audio, 0);
    expect(aim.memory[0x0319] == 0x82 && aim.memory[0x0318] == 0x3F &&
           aim.memory[0x0004] == 0x80 && aim.memory[0x0108] == 0);
    aim.memory[0x0312] = 0x80;
    aim.memory[0x0319] = 0x12;
    aim_actions.import_legacy_state(aim);
    aim_actions.update_bank_six_type_twenty_four_ai(
        aim, aim_sprites, aim_audio, 0);
    expect(aim.memory[0x0319] == 0x92 && aim.memory[0x0004] == 0x90);
    aim.memory[0x0319] = 0x82;
    aim.memory[0x031B] = 0x90;
    aim.memory[0xC2BA] = 0;
    aim_actions.import_legacy_state(aim);
    aim_actions.update_bank_six_type_twenty_four_ai(
        aim, aim_sprites, aim_audio, 0x55);
    expect(aim.memory[0x0310] == 0xD0 && aim.memory[0x0108] == 1 &&
           aim.memory[0x0118] == 1 && aim.memory[0x06E1] == 0x10);

    MemoryBus random_gate;
    load_fixed_bank(random_gate, path);
    random_gate.memory[0x0000] = 0x10;
    random_gate.memory[0x0001] = 3;
    random_gate.memory[0x023B] = 0x70;
    random_gate.memory[0x0312] = 0x30;
    random_gate.memory[0x0319] = 2;
    random_gate.memory[0x031B] = 0x80;
    random_gate.memory[0xC2BA] = 0;
    random_gate.memory[0xC2BB] = 1;
    RoomCodeZeroActionManager gate_actions;
    SpriteMotionManager gate_sprites;
    AudioSequenceManager gate_audio;
    gate_actions.import_legacy_state(random_gate);
    gate_sprites.import_legacy_state(random_gate);
    gate_audio.import_legacy_state(random_gate);
    gate_actions.update_bank_six_type_twenty_four_ai(
        random_gate, gate_sprites, gate_audio, 0);
    expect(random_gate.memory[0x0319] == 2 &&
           random_gate.memory[0x0108] == 1);
    gate_actions.update_bank_six_type_twenty_four_ai(
        random_gate, gate_sprites, gate_audio, 0);
    expect(random_gate.memory[0x0319] == 0x82 &&
           random_gate.memory[0x0108] == 2);
    random_gate.memory[0x0319] = 0x82;
    random_gate.memory[0x031B] = 0xC0;
    gate_actions.import_legacy_state(random_gate);
    gate_actions.update_bank_six_type_twenty_four_ai(
        random_gate, gate_sprites, gate_audio, 0x55);
    expect(random_gate.memory[0x0310] == 0xD0 &&
           random_gate.memory[0x0118] == 0x55 &&
           random_gate.memory[0x0108] == 2);

    MemoryBus variant;
    variant.memory[0x0000] = 0x10;
    variant.memory[0x0001] = 3;
    variant.memory[0x0319] = 0x42;
    RoomCodeZeroActionManager variant_actions;
    variant_actions.import_legacy_state(variant);
    variant_actions.update_bank_six_type_twenty_four_variant(variant, 6);
    expect(variant.memory[0x0315] == 7);
    variant.memory[0x0319] = 0x82;
    variant_actions.import_legacy_state(variant);
    variant_actions.update_bank_six_type_twenty_four_variant(variant, 6);
    expect(variant.memory[0x0315] == 3);

    MemoryBus full;
    load_bank_six(full, path);
    load_fixed_bank(full, path);
    full.memory[0x0000] = 0x10;
    full.memory[0x0001] = 3;
    full.memory[0x0301] = 1;
    full.memory[0x0310] = 0x58;
    full.memory[0x0318] = 5;
    full.memory[0x0319] = 0;
    full.memory[0x031A] = 0x40;
    full.memory[0x031B] = 0x50;
    RoomCodeZeroActionManager full_actions;
    SpriteMotionManager full_sprites;
    AudioSequenceManager full_audio;
    full_actions.import_legacy_state(full);
    full_sprites.import_legacy_state(full);
    full_audio.import_legacy_state(full);
    full_actions.advance_bank_six_type_twenty_four_object(
        full, full_sprites, full_audio, 0, 0, 3, 0, 0x55);
    expect(full.memory[0x0310] == 0xD8 && full.memory[0x0311] == 0x53 &&
           full.memory[0x0312] == 0x3E && full.memory[0x0318] == 4 &&
           full.memory[0x031A] == 0x3E && full.memory[0x031B] == 0x53 &&
           full.memory[0x0315] == 0 && full.memory[0x0301] == 1);
}

void check_type_thirty_one_handler(const char* path) {
    MemoryBus bus;
    load_bank_six(bus, path);
    load_fixed_bank(bus, path);
    expect(bus.memory[0xA24A] == 0x20 && bus.memory[0xA278] == 0x20 &&
           bus.memory[0xA286] == 0x8A && bus.memory[0xA2FC] == 0xA0 &&
           bus.memory[0xA316] == 0xA0 && bus.memory[0xA338] == 0xAD);
    bus.memory[0x0000] = 0x10;
    bus.memory[0x0001] = 3;
    bus.memory[0x0301] = 1;
    bus.memory[0x023B] = 0x70;
    bus.memory[0x0312] = 0x30;
    bus.memory[0x0319] = 0xA2;
    bus.memory[0x031E] = 5;
    RoomCodeZeroActionManager actions;
    SpriteMotionManager sprites;
    actions.import_legacy_state(bus);
    sprites.import_legacy_state(bus);
    actions.reset_bank_six_type_thirty_one_direction(bus, sprites);
    expect(bus.memory[0x0319] == 2 && bus.memory[0x031E] == 0);
    bus.memory[0x0312] = 0x80;
    bus.memory[0x0319] = 0xA2;
    actions.import_legacy_state(bus);
    actions.reset_bank_six_type_thirty_one_direction(bus, sprites);
    expect(bus.memory[0x0319] == 0x12);
    actions.align_bank_six_type_thirty_one_direction(bus, sprites);
    expect(bus.memory[0x0319] == 0x12);
    bus.memory[0x0312] = 0x30;
    bus.memory[0x0319] = 0xA2;
    actions.import_legacy_state(bus);
    actions.align_bank_six_type_thirty_one_direction(bus, sprites);
    expect(bus.memory[0x0319] == 2);

    bus.memory[0x0319] = 0x12;
    bus.memory[0x031A] = 0xF0;
    bus.memory[0x031B] = 0xFD;
    bus.memory[0xC2BA] = 9;
    actions.import_legacy_state(bus);
    expect(!actions.spawn_bank_six_type_thirty_one_projectile(bus, sprites, 0));
    expect(bus.memory[0x0108] == 0);
    expect(actions.spawn_bank_six_type_thirty_one_projectile(bus, sprites, 0x0D));
    expect(bus.memory[0x0301] == 2 && bus.memory[0x0320] == 0xE0 &&
           bus.memory[0x0328] == 0x1C && bus.memory[0x0329] == 0x12 &&
           bus.memory[0x032A] == 0xF0 && bus.memory[0x032B] == 3 &&
           bus.memory[0x032E] == 0 && bus.memory[0x0326] == 1 &&
           bus.memory[0x0004] == 0x10 && bus.memory[0x0108] == 1);

    MemoryBus gated;
    load_fixed_bank(gated, path);
    gated.memory[0x0000] = 0x10;
    gated.memory[0x0001] = 3;
    gated.memory[0x0301] = 10;
    gated.memory[0xC2BA] = 9;
    RoomCodeZeroActionManager gated_actions;
    SpriteMotionManager gated_sprites;
    gated_actions.import_legacy_state(gated);
    gated_sprites.import_legacy_state(gated);
    expect(!gated_actions.spawn_bank_six_type_thirty_one_projectile(
        gated, gated_sprites, 0x0D));
    expect(gated.memory[0x0108] == 0);
    gated.memory[0x0301] = 1;
    gated.memory[0xC2BA] = 8;
    gated_actions.import_legacy_state(gated);
    expect(!gated_actions.spawn_bank_six_type_thirty_one_projectile(
        gated, gated_sprites, 0x0D));
    expect(gated.memory[0x0108] == 1 && gated.memory[0x0301] == 1);

    MemoryBus full;
    load_bank_six(full, path);
    load_fixed_bank(full, path);
    full.memory[0x0000] = 0x10;
    full.memory[0x0001] = 3;
    full.memory[0x0301] = 1;
    full.memory[0x023B] = 0x70;
    full.memory[0xC2BA] = 9;
    full.memory[0x0310] = 0xDF;
    full.memory[0x0318] = 1;
    full.memory[0x0319] = 0;
    full.memory[0x031A] = 0x40;
    full.memory[0x031B] = 0x50;
    RoomCodeZeroActionManager full_actions;
    SpriteMotionManager full_sprites;
    AudioSequenceManager full_audio;
    full_actions.import_legacy_state(full);
    full_sprites.import_legacy_state(full);
    full_audio.import_legacy_state(full);
    full_actions.advance_bank_six_type_thirty_one_object(
        full, full_sprites, full_audio, 0, 0, 3, 0x0D, 0x55);
    expect(full.memory[0x0310] == 0xDF && full.memory[0x0318] == 0 &&
           full.memory[0x031B] == 0x4F && full.memory[0x0315] == 2 &&
           full.memory[0x0301] == 2 && full.memory[0x0320] == 0xE0 &&
           full.memory[0x032B] == 0x55 && full.memory[0x0108] == 1);

    MemoryBus expiry;
    load_bank_six(expiry, path);
    load_fixed_bank(expiry, path);
    expiry.memory[0x0000] = 0x10;
    expiry.memory[0x0001] = 3;
    expiry.memory[0x0301] = 1;
    expiry.memory[0x023B] = 0x70;
    expiry.memory[0x0310] = 0xDF;
    expiry.memory[0x0312] = 0x80;
    expiry.memory[0x0318] = 0;
    expiry.memory[0x0319] = 0;
    expiry.memory[0x031A] = 0x40;
    expiry.memory[0x031B] = 0x50;
    expiry.memory[0x031E] = 13;
    RoomCodeZeroActionManager expiry_actions;
    SpriteMotionManager expiry_sprites;
    AudioSequenceManager expiry_audio;
    expiry_actions.import_legacy_state(expiry);
    expiry_sprites.import_legacy_state(expiry);
    expiry_audio.import_legacy_state(expiry);
    expiry_actions.advance_bank_six_type_thirty_one_object(
        expiry, expiry_sprites, expiry_audio, 0, 0, 3, 0, 0x33);
    expect(expiry.memory[0x0319] == 0x10 && expiry.memory[0x031E] == 0 &&
           expiry.memory[0x06E0] == 1 && expiry.memory[0x06E1] == 0x32 &&
           expiry.memory[0x0118] == 0x33 && expiry.memory[0x0301] == 1);
}

void check_native_object_dispatch(const char* path) {
    MemoryBus bus;
    load_bank_six(bus, path);
    load_fixed_bank(bus, path);
    bus.memory[0x0000] = 0x10;
    bus.memory[0x0001] = 3;
    bus.memory[0x0301] = 1;
    bus.memory[0x0310] = 0xD8; // Type $18 with active and script bits.
    bus.memory[0x0318] = 5;
    bus.memory[0x0319] = 0;
    bus.memory[0x031A] = 0x40;
    bus.memory[0x031B] = 0x50;
    RoomCodeZeroActionManager actions;
    SpriteMotionManager sprites;
    AudioSequenceManager audio;
    actions.import_legacy_state(bus);
    sprites.import_legacy_state(bus);
    audio.import_legacy_state(bus);
    const auto dispatch = actions.begin_bank_six_object_dispatch(bus);
    expect(dispatch.has_value() && dispatch->type_index == 0x18 &&
           dispatch->handler_address == 0x9D24);
    expect(actions.advance_bank_six_dispatched_object(bus, sprites, audio,
        *dispatch, 0, 0, 3, 0, 0x44));
    expect(bus.memory[0x0318] == 4 && bus.memory[0x031B] == 0x53);
    expect(!actions.resume_bank_six_object_dispatch(bus).has_value());

    bus.memory[0x0310] = 0xC1; // $82A3 entry one is $FFFF.
    actions.import_legacy_state(bus);
    bus.memory[0x0000] = 0x10;
    const auto missing = actions.begin_bank_six_object_dispatch(bus);
    expect(missing.has_value() && missing->handler_address == 0xFFFF);
    bus.writes.clear();
    expect(!actions.advance_bank_six_dispatched_object(bus, sprites, audio,
        *missing, 0, 0, 3, 0, 0));
    expect(bus.writes.empty());
}

void check_type_twenty_two_handler(const char* path) {
    const auto spawn = [&](std::uint8_t source_fine,
                           std::uint8_t random_x, std::uint8_t frame,
                           std::uint8_t expected_fine,
                           std::uint8_t expected_coarse) {
        MemoryBus bus;
        load_bank_six(bus, path);
        load_fixed_bank(bus, path);
        expect(bus.memory[0x9C2E] == 0x20 && bus.memory[0x9C47] == 0xA9 &&
               bus.memory[0x9C50] == 1 && bus.memory[0x9C55] == 0xA5);
        bus.memory[0x0000] = 0x10;
        bus.memory[0x0001] = 3;
        bus.memory[0x0301] = 1;
        bus.memory[0xC2BA] = 0;
        bus.memory[0xC2BB] = random_x;
        bus.memory[0x0318] = 9;
        bus.memory[0x0319] = 2;
        bus.memory[0x031A] = source_fine;
        RoomCodeZeroActionManager actions;
        SpriteMotionManager sprites;
        actions.import_legacy_state(bus);
        sprites.import_legacy_state(bus);
        expect(actions.spawn_bank_six_type_twenty_two_projectile(
            bus, sprites, frame));
        expect(bus.memory[0x0301] == 2 && bus.memory[0x0320] == 0xD7 &&
               bus.memory[0x032B] == static_cast<std::uint8_t>(
                   0xC0 + (frame & 0x10)) &&
               bus.memory[0x032A] == expected_fine &&
               bus.memory[0x0329] == expected_coarse &&
               bus.memory[0x0328] == 8 && bus.memory[0x032E] == 0 &&
               bus.memory[0x0326] == 1 && bus.memory[0x0108] == 2);
    };
    spawn(8, 0x10, 0, 0xF8, 1); // Subtraction borrows into coarse X.
    spawn(0xF0, 0x3F, 0x10, 0x17, 3); // Addition carries into coarse X.

    MemoryBus gated;
    load_fixed_bank(gated, path);
    gated.memory[0x0000] = 0x10;
    gated.memory[0x0001] = 3;
    gated.memory[0x0301] = 1;
    gated.memory[0x0318] = 9;
    gated.memory[0xC2BA] = 0;
    RoomCodeZeroActionManager gated_actions;
    SpriteMotionManager gated_sprites;
    gated_actions.import_legacy_state(gated);
    gated_sprites.import_legacy_state(gated);
    expect(!gated_actions.spawn_bank_six_type_twenty_two_projectile(
        gated, gated_sprites, 1));
    expect(gated.memory[0x0108] == 0);
    gated.memory[0x0318] = 8;
    gated_actions.import_legacy_state(gated);
    expect(!gated_actions.spawn_bank_six_type_twenty_two_projectile(
        gated, gated_sprites, 0));
    expect(gated.memory[0x0108] == 0);
    gated.memory[0x0318] = 9;
    gated.memory[0xC2BA] = 0x0C;
    gated_actions.import_legacy_state(gated);
    expect(!gated_actions.spawn_bank_six_type_twenty_two_projectile(
        gated, gated_sprites, 0));
    expect(gated.memory[0x0108] == 1);
    gated.memory[0x0108] = 0;
    gated.memory[0xC2BA] = 0;
    gated.memory[0x0301] = 10;
    gated_actions.import_legacy_state(gated);
    gated_sprites.import_legacy_state(gated);
    expect(!gated_actions.spawn_bank_six_type_twenty_two_projectile(
        gated, gated_sprites, 0));
    expect(gated.memory[0x0108] == 1 && gated.memory[0x0301] == 10);

    MemoryBus full;
    load_bank_six(full, path);
    load_fixed_bank(full, path);
    full.memory[0x0000] = 0x10;
    full.memory[0x0001] = 3;
    full.memory[0x0301] = 1;
    full.memory[0xC2BA] = 0;
    full.memory[0xC2BB] = 0x18;
    full.memory[0x0310] = 0x56;
    full.memory[0x0318] = 0x0A;
    full.memory[0x0319] = 0;
    full.memory[0x031A] = 0x40;
    full.memory[0x031B] = 0x50;
    RoomCodeZeroActionManager full_actions;
    SpriteMotionManager full_sprites;
    full_actions.import_legacy_state(full);
    full_sprites.import_legacy_state(full);
    full_actions.advance_bank_six_type_twenty_two_object(
        full, full_sprites, 0, 0, 3, 0);
    expect(full.memory[0x0310] == 0xD6 && full.memory[0x0318] == 9 &&
           full.memory[0x0301] == 2 && full.memory[0x0320] == 0xD7 &&
           full.memory[0x0329] == 0 && full.memory[0x032A] == 0x40 &&
           full.memory[0x032B] == 0xC0);

    // $9C55's mandatory random draw supplies X to the immediately following
    // $A24A cursor-end sound, whether allocation fails or appends a child.
    for (const bool append_child : {false, true}) {
        MemoryBus pair;
        load_bank_six(pair, path);
        load_fixed_bank(pair, path);
        pair.memory[0x0301] = 2;
        pair.memory[0xC2BA] = append_child ? 0 : 0x0C;
        pair.memory[0xC2BB] = 0x18;
        pair.memory[0x0310] = 0xD6;
        pair.memory[0x0316] = 1;
        pair.memory[0x0318] = 0x0A;
        pair.memory[0x0319] = 0;
        pair.memory[0x031A] = 0x50;
        pair.memory[0x031B] = 0x80;
        pair.memory[0x0320] = 0xDF;
        pair.memory[0x0322] = 0x80;
        pair.memory[0x0326] = 1;
        pair.memory[0x0328] = 0;
        pair.memory[0x0329] = 0;
        pair.memory[0x032A] = 0x80;
        pair.memory[0x032B] = 0x80;
        pair.memory[0x032E] = 13;
        BankSixFrameContext frame{};
        frame.gameplay_phase = 3;
        frame.fine_scroll = 8; // $801F skips aligned room spawning.
        RoomCodeZeroActionManager pair_actions;
        SpriteMotionManager pair_sprites;
        AudioSequenceManager pair_audio;
        pair_actions.import_legacy_state(pair);
        pair_sprites.import_legacy_state(pair);
        pair_audio.import_legacy_state(pair);
        expect(pair_actions.supports_native_bank_six_objects(pair, 0, &frame));
        for (const std::uint8_t timer : {std::uint8_t{0x0B},
                                         std::uint8_t{0},
                                         std::uint8_t{0x0A}}) {
            MemoryBus no_draw = pair;
            no_draw.memory[0x0318] = timer;
            BankSixFrameContext no_draw_frame = frame;
            no_draw_frame.frame_counter = timer == 0x0A ? 1 : 0;
            RoomCodeZeroActionManager no_draw_actions;
            SpriteMotionManager no_draw_sprites;
            AudioSequenceManager no_draw_audio;
            no_draw_actions.import_legacy_state(no_draw);
            no_draw_sprites.import_legacy_state(no_draw);
            no_draw_audio.import_legacy_state(no_draw);
            expect(no_draw_actions.supports_native_bank_six_objects(
                no_draw, no_draw_frame.frame_counter, &no_draw_frame));
            expect(no_draw_actions.advance_bank_six_body(no_draw,
                no_draw_sprites, no_draw_audio, no_draw_frame) ==
                BankSixBodyResult::Complete);
            const std::uint16_t type_pointer = static_cast<std::uint16_t>(
                no_draw.memory[0xA82C] | (no_draw.memory[0xA82D] << 8));
            const std::uint8_t variant = static_cast<std::uint8_t>(
                no_draw.memory[0x0315] & 0x1F);
            const std::uint8_t projection_x = no_draw.memory[
                static_cast<std::uint16_t>(type_pointer + variant * 2)];
            expect(no_draw.memory[0x0108] == 0 &&
                   no_draw.memory[0x06E1] == 0x32 &&
                   no_draw.memory[0x0118] == projection_x);
        }
        MemoryBus hidden_source = pair;
        hidden_source.memory[0x031B] = 0xF0;
        RoomCodeZeroActionManager hidden_actions;
        hidden_actions.import_legacy_state(hidden_source);
        expect(!hidden_actions.supports_native_bank_six_objects(
            hidden_source, 0, &frame));
        MemoryBus high_timer = pair;
        high_timer.memory[0x0318] = 0x1A;
        RoomCodeZeroActionManager high_timer_actions;
        SpriteMotionManager high_timer_sprites;
        AudioSequenceManager high_timer_audio;
        high_timer_actions.import_legacy_state(high_timer);
        high_timer_sprites.import_legacy_state(high_timer);
        high_timer_audio.import_legacy_state(high_timer);
        expect(high_timer_actions.supports_native_bank_six_objects(
            high_timer, 0, &frame));
        expect(high_timer_actions.advance_bank_six_body(high_timer,
            high_timer_sprites, high_timer_audio, frame) ==
            BankSixBodyResult::Complete);
        expect(high_timer.memory[0x0108] == (append_child ? 2 : 1) &&
               high_timer.memory[0x06E1] == 0x32 &&
               high_timer.memory[0x0118] == (append_child ? 2 : 1));
        expect(pair_actions.advance_bank_six_body(pair, pair_sprites,
            pair_audio, frame) == BankSixBodyResult::Complete);
        expect(pair.memory[0x06E1] == 0x32 &&
               pair.memory[0x0118] == (append_child ? 2 : 1) &&
               pair.memory[0x0108] == (append_child ? 2 : 1));
    }

    // A crowded visible $16 source that misses $9C55's projectile gate
    // still leaves the projection's X for the next $1F sound handler.
    // Skipped type-$30 records make the count boundary explicit without
    // introducing another handler's X or random effects.
    for (const std::uint8_t count :
         {std::uint8_t{10}, std::uint8_t{11}, std::uint8_t{15}})
    for (const std::uint8_t timer :
         {std::uint8_t{0x08}, std::uint8_t{0x0B}})
    for (const std::uint8_t tick :
         {std::uint8_t{0}, std::uint8_t{0x0D}})
    for (const bool type_thirty_one_visible : {true, false})
    for (const std::uint8_t player_x :
         {std::uint8_t{0}, std::uint8_t{0xF0}})
    for (const std::uint8_t random_index :
         {std::uint8_t{0}, std::uint8_t{2}}) {
        MemoryBus crowded_source;
        load_bank_six(crowded_source, path);
        load_fixed_bank(crowded_source, path);
        crowded_source.memory[0x0301] = count;
        crowded_source.memory[0x023B] = player_x;
        crowded_source.memory[0x0108] = random_index;
        for (std::uint8_t slot = 0; slot < count; ++slot) {
            const std::uint16_t record = static_cast<std::uint16_t>(
                0x0310 + slot * 16);
            crowded_source.memory[record] = 0xF0;
            crowded_source.memory[record + 6] = 1;
        }
        crowded_source.memory[0x0310] = 0xD6;
        crowded_source.memory[0x0318] = timer;
        crowded_source.memory[0x031A] = 0x50;
        crowded_source.memory[0x031B] = 0x80;
        crowded_source.memory[0x0320] = 0xDF;
        crowded_source.memory[0x0322] = 0x80;
        crowded_source.memory[0x032A] = type_thirty_one_visible ? 0x80 : 0;
        crowded_source.memory[0x032B] = type_thirty_one_visible ? 0x80 : 0;
        crowded_source.memory[0x032E] = 13;
        BankSixFrameContext crowded_frame{};
        crowded_frame.gameplay_phase = 3;
        crowded_frame.fine_scroll = 8;
        crowded_frame.frame_counter = tick;
        RoomCodeZeroActionManager crowded_actions;
        SpriteMotionManager crowded_sprites;
        AudioSequenceManager crowded_audio;
        crowded_actions.import_legacy_state(crowded_source);
        crowded_sprites.import_legacy_state(crowded_source);
        crowded_audio.import_legacy_state(crowded_source);
        expect((crowded_sprites.peek_next_random_value(crowded_source) & 0x0F) ==
               (random_index == 0 ? 6 : 9)); // ROM $C2BA/$C2BC.
        if (!crowded_actions.supports_native_bank_six_objects(
                crowded_source, tick, &crowded_frame, &crowded_sprites))
            throw std::runtime_error("crowded no-gate source preflight: count=" +
                std::to_string(count) + " timer=" + std::to_string(timer) +
                " tick=" + std::to_string(tick));
        if (count == 10 && tick == 0x0D && !type_thirty_one_visible &&
            random_index == 2) {
            MemoryBus altered_child = crowded_source;
            altered_child.memory[0x82A3 + 32 * 2] = 0xFF;
            RoomCodeZeroActionManager altered_actions;
            SpriteMotionManager altered_sprites;
            altered_actions.import_legacy_state(altered_child);
            altered_sprites.import_legacy_state(altered_child);
            expect(!altered_actions.supports_native_bank_six_objects(
                altered_child, tick, &crowded_frame, &altered_sprites));
        }
        expect(crowded_actions.advance_bank_six_body(crowded_source,
            crowded_sprites, crowded_audio, crowded_frame) ==
            BankSixBodyResult::Complete);
        const std::uint16_t type_pointer = static_cast<std::uint16_t>(
            crowded_source.memory[0xA82C] |
            (crowded_source.memory[0xA82D] << 8));
        const std::uint8_t variant = static_cast<std::uint8_t>(
            crowded_source.memory[0x0315] & 0x1F);
        const std::uint8_t projection_x = crowded_source.memory[
            static_cast<std::uint16_t>(type_pointer + variant * 2)];
        const bool appends_child = count == 10 && tick == 0x0D &&
            !type_thirty_one_visible && random_index == 2;
        if (!(crowded_source.memory[0x0301] ==
                  count - (type_thirty_one_visible ? 0 : 1) +
                      (appends_child ? 1 : 0) &&
              crowded_source.memory[0x0108] ==
                  (random_index + (count == 10 && tick == 0x0D &&
                                   !type_thirty_one_visible ? 1 : 0)) &&
              crowded_source.memory[0x06E1] == 0x32 &&
              crowded_source.memory[0x0118] == projection_x))
            throw std::runtime_error("crowded no-gate state: count=" +
                std::to_string(count) + " timer=" + std::to_string(timer) +
                " tick=" + std::to_string(tick) +
                " visible=" + std::to_string(type_thirty_one_visible) +
                " player_x=" + std::to_string(player_x) +
                " random_index=" + std::to_string(random_index) +
                " actual_count=" + std::to_string(crowded_source.memory[0x0301]) +
                " rng=" + std::to_string(crowded_source.memory[0x0108]) +
                " sound=" + std::to_string(crowded_source.memory[0x06E1]) +
                " x=" + std::to_string(crowded_source.memory[0x0118]) +
                " expected_x=" + std::to_string(projection_x));
    }

    // The forward aim before the source spends a ROM random byte at Y=$80.
    // $A278 must inspect the following byte after the hidden $1F retires.
    for (const std::uint8_t random_index :
         {std::uint8_t{0}, std::uint8_t{1}}) {
        MemoryBus preceded_source;
        load_bank_six(preceded_source, path);
        load_fixed_bank(preceded_source, path);
        preceded_source.memory[0x0301] = 10;
        preceded_source.memory[0x0108] = random_index;
        for (std::uint8_t slot = 0; slot < 10; ++slot) {
            const std::uint16_t record = static_cast<std::uint16_t>(
                0x0310 + slot * 16);
            preceded_source.memory[record] = 0xF0;
            preceded_source.memory[record + 6] = 1;
        }
        preceded_source.memory[0x0310] = 0xD8; // Forward aim.
        preceded_source.memory[0x0318] = 1;
        preceded_source.memory[0x031A] = 0x80;
        preceded_source.memory[0x031B] = 0x7D;
        preceded_source.memory[0x0320] = 0xD6; // Visible no-draw source.
        preceded_source.memory[0x0328] = 0x08;
        preceded_source.memory[0x032A] = 0x50;
        preceded_source.memory[0x032B] = 0x80;
        preceded_source.memory[0x0330] = 0xDF; // Hidden cursor-end sound.
        preceded_source.memory[0x0332] = 0x80;
        preceded_source.memory[0x033E] = 13;
        BankSixFrameContext preceded_frame{};
        preceded_frame.gameplay_phase = 3;
        preceded_frame.fine_scroll = 8;
        preceded_frame.frame_counter = 0x0D;
        RoomCodeZeroActionManager preceded_actions;
        SpriteMotionManager preceded_sprites;
        AudioSequenceManager preceded_audio;
        preceded_actions.import_legacy_state(preceded_source);
        preceded_sprites.import_legacy_state(preceded_source);
        preceded_audio.import_legacy_state(preceded_source);
        const std::uint8_t allocation =
            preceded_sprites.peek_random_value_after(preceded_source, 2);
        expect((allocation & 0x0F) == (random_index == 0 ? 0 : 9));
        expect(preceded_actions.supports_native_bank_six_objects(
            preceded_source, preceded_frame.frame_counter,
            &preceded_frame, &preceded_sprites));
        expect(preceded_actions.advance_bank_six_body(preceded_source,
            preceded_sprites, preceded_audio, preceded_frame) ==
            BankSixBodyResult::Complete);
        expect(preceded_source.memory[0x0108] == random_index + 2 &&
               preceded_source.memory[0x0301] ==
                   (random_index == 0 ? 9 : 10) &&
               preceded_source.memory[0x06E1] == 0x32);
    }

    // At an aligned scroll position $803B skips the room spawn lookup when
    // no horizontal input is held, so the bounded $E0 append is still safe.
    MemoryBus aligned_child;
    load_bank_six(aligned_child, path);
    load_fixed_bank(aligned_child, path);
    aligned_child.memory[0x0301] = 10;
    aligned_child.memory[0x0108] = 2; // Next ROM byte $E9 appends $E0.
    for (std::uint8_t slot = 0; slot < 10; ++slot) {
        const std::uint16_t record = static_cast<std::uint16_t>(
            0x0310 + slot * 16);
        aligned_child.memory[record] = 0xF0;
        aligned_child.memory[record + 6] = 1;
    }
    aligned_child.memory[0x0310] = 0xD6;
    aligned_child.memory[0x0318] = 8;
    aligned_child.memory[0x031A] = 0x50;
    aligned_child.memory[0x031B] = 0x80;
    aligned_child.memory[0x0320] = 0xDF;
    aligned_child.memory[0x0322] = 0x80;
    aligned_child.memory[0x032A] = 0x80;
    aligned_child.memory[0x032B] = 0xF0;
    aligned_child.memory[0x032E] = 13;
    aligned_child.memory[0xB500] = 0xAA;
    aligned_child.memory[0xB501] = 0xB5;
    aligned_child.memory[0xB5AA] = 0; // Valid type-zero room spawn.
    aligned_child.memory[0xB5AB] = 0; // Matches aligned coarse/fine zero.
    aligned_child.memory[0xB5AD] = 0;
    BankSixFrameContext aligned_frame{};
    aligned_frame.gameplay_phase = 3;
    aligned_frame.fine_scroll = 0;
    aligned_frame.frame_counter = 0x0D;
    RoomCodeZeroActionManager aligned_actions;
    SpriteMotionManager aligned_sprites;
    AudioSequenceManager aligned_audio;
    aligned_actions.import_legacy_state(aligned_child);
    aligned_sprites.import_legacy_state(aligned_child);
    aligned_audio.import_legacy_state(aligned_child);
    expect(aligned_actions.supports_native_bank_six_objects(
        aligned_child, aligned_frame.frame_counter, &aligned_frame,
        &aligned_sprites));
    expect(aligned_actions.supports_aligned_bank_six_spawn(
        aligned_child, aligned_frame, &aligned_sprites));
    BankSixFrameContext moving_frame = aligned_frame;
    moving_frame.held_buttons = 0x40;
    expect(aligned_actions.supports_native_bank_six_objects(
        aligned_child, moving_frame.frame_counter, &moving_frame,
        &aligned_sprites));
    expect(aligned_actions.supports_aligned_bank_six_spawn(
        aligned_child, moving_frame, &aligned_sprites));
    MemoryBus moving_child = aligned_child;
    RoomCodeZeroActionManager moving_actions;
    SpriteMotionManager moving_sprites;
    AudioSequenceManager moving_audio;
    moving_actions.import_legacy_state(moving_child);
    moving_sprites.import_legacy_state(moving_child);
    moving_audio.import_legacy_state(moving_child);
    expect(moving_actions.advance_bank_six_body(moving_child,
        moving_sprites, moving_audio, moving_frame) ==
        BankSixBodyResult::Complete);
    expect(moving_child.memory[0x0301] == 10 &&
           moving_child.memory[0x0108] == 3 &&
           moving_child.memory[0x06E1] == 0x32);
    MemoryBus rejected_child = aligned_child;
    rejected_child.memory[0x0108] = 0; // $C2BA low nibble six: no child.
    RoomCodeZeroActionManager rejected_actions;
    SpriteMotionManager rejected_sprites;
    AudioSequenceManager rejected_audio;
    rejected_actions.import_legacy_state(rejected_child);
    rejected_sprites.import_legacy_state(rejected_child);
    rejected_audio.import_legacy_state(rejected_child);
    expect(rejected_actions.supports_native_bank_six_objects(
        rejected_child, moving_frame.frame_counter, &moving_frame,
        &rejected_sprites));
    expect(rejected_actions.supports_aligned_bank_six_spawn(
        rejected_child, moving_frame, &rejected_sprites));
    expect(rejected_actions.advance_bank_six_body(rejected_child,
        rejected_sprites, rejected_audio, moving_frame) ==
        BankSixBodyResult::Complete);
    expect(rejected_child.memory[0x0301] == 9 &&
           rejected_child.memory[0x0108] == 1 &&
           rejected_child.memory[0x06E1] == 0x32);
    expect(aligned_actions.advance_bank_six_body(aligned_child,
        aligned_sprites, aligned_audio, aligned_frame) ==
        BankSixBodyResult::Complete);
    expect(aligned_child.memory[0x0108] == 3 &&
           aligned_child.memory[0x0301] == 10 &&
           aligned_child.memory[0x06E1] == 0x32);

    // A first $1F that stays within its ROM script and remains visible
    // leaves a full ten-record list. Check both a live timer and a cursor
    // advance, plus the $0D projectile gate and an ordinary frame.
    for (const std::uint8_t target_slot :
         {std::uint8_t{0}, std::uint8_t{1}, std::uint8_t{5}})
    for (const std::uint8_t timer :
         {std::uint8_t{0}, std::uint8_t{1}, std::uint8_t{2}})
    for (const std::uint8_t tick :
         {std::uint8_t{0}, std::uint8_t{0x0D}})
    for (const bool visible : {true, false}) {
        MemoryBus full_type31;
        load_bank_six(full_type31, path);
        load_fixed_bank(full_type31, path);
        full_type31.memory[0x0301] = 10;
        full_type31.memory[0xB500] = 0xAA;
        full_type31.memory[0xB501] = 0xB5;
        full_type31.memory[0xB5AA] = 0;
        full_type31.memory[0xB5AB] = 0;
        full_type31.memory[0xB5AD] = 0;
        for (std::uint8_t slot = 0; slot < 10; ++slot) {
            const std::uint16_t record = static_cast<std::uint16_t>(
                0x0310 + slot * 16);
            full_type31.memory[record] = 0xF0;
            full_type31.memory[record + 6] = 1;
        }
        const std::uint16_t target = static_cast<std::uint16_t>(
            0x0310 + target_slot * 16);
        full_type31.memory[target] = 0xDF;
        full_type31.memory[target + 2] = 0x80;
        full_type31.memory[target + 8] = timer;
        full_type31.memory[target + 10] = 0x80;
        full_type31.memory[target + 11] = visible ? 0x80 : 0xF0;
        BankSixFrameContext full_type31_frame{};
        full_type31_frame.gameplay_phase = 3;
        full_type31_frame.held_buttons = 0x40;
        full_type31_frame.frame_counter = tick;
        RoomCodeZeroActionManager actions;
        SpriteMotionManager sprites;
        AudioSequenceManager audio;
        actions.import_legacy_state(full_type31);
        sprites.import_legacy_state(full_type31);
        audio.import_legacy_state(full_type31);
        expect(actions.supports_native_bank_six_objects(full_type31, tick,
                   &full_type31_frame, &sprites) == visible);
        expect(actions.supports_aligned_bank_six_spawn(full_type31,
                   full_type31_frame, &sprites) == visible);
        if (visible && timer == 0 && tick == 0) {
            MemoryBus altered_script = full_type31;
            altered_script.memory[0xA286] = 0xFF;
            altered_script.memory[0xA287] = 0xFF;
            RoomCodeZeroActionManager altered_actions;
            SpriteMotionManager altered_sprites;
            altered_actions.import_legacy_state(altered_script);
            altered_sprites.import_legacy_state(altered_script);
            expect(!altered_actions.supports_native_bank_six_objects(
                altered_script, tick, &full_type31_frame,
                &altered_sprites));
        }
        if (visible) {
            expect(actions.advance_bank_six_body(full_type31, sprites, audio,
                       full_type31_frame) == BankSixBodyResult::Complete);
            if (!(full_type31.memory[0x0301] == 10 &&
                  full_type31.memory[0x0108] == 0 &&
                  (timer == 0 ||
                   full_type31.memory[target + 8] ==
                       timer - (((target_slot + 1 + tick) & 1) == 0 ? 1 : 0))))
                throw std::runtime_error("full type31: timer=" +
                    std::to_string(timer) + " tick=" + std::to_string(tick) +
                    " target=" + std::to_string(target_slot) +
                    " count=" + std::to_string(full_type31.memory[0x0301]) +
                    " rng=" + std::to_string(full_type31.memory[0x0108]) +
                    " next_timer=" +
                    std::to_string(full_type31.memory[target + 8]));
        }
    }

    // $A24A itself can supply X to a later $A24A. Its $A338 tail makes no
    // random draw on this tick, so the first surviving projection's $C3FC
    // pointer-low byte reaches the second object's cursor-end sound.
    {
        MemoryBus paired_type31;
        load_bank_six(paired_type31, path);
        load_fixed_bank(paired_type31, path);
        paired_type31.memory[0x0301] = 2;
        for (std::uint8_t slot = 0; slot < 2; ++slot) {
            const std::uint16_t record = static_cast<std::uint16_t>(
                0x0310 + slot * 16);
            paired_type31.memory[record] = 0xDF;
            paired_type31.memory[record + 2] = 0x80;
            paired_type31.memory[record + 6] = 1;
            paired_type31.memory[record + 8] = slot == 0 ? 1 : 0;
            paired_type31.memory[record + 10] = 0x80;
            paired_type31.memory[record + 11] = 0x80;
        }
        paired_type31.memory[0x032E] = 13;
        BankSixFrameContext frame{};
        frame.gameplay_phase = 3;
        frame.fine_scroll = 8; // $801F skips the separate room spawn.
        RoomCodeZeroActionManager actions;
        SpriteMotionManager sprites;
        AudioSequenceManager audio;
        actions.import_legacy_state(paired_type31);
        sprites.import_legacy_state(paired_type31);
        audio.import_legacy_state(paired_type31);
        const bool supported_pair = actions.supports_native_bank_six_objects(
            paired_type31, 0, &frame, &sprites);
        expect(actions.advance_bank_six_body(paired_type31, sprites, audio,
            frame) == BankSixBodyResult::Complete);
        const std::uint16_t word = 0xA800 + 31 * 2;
        const std::uint16_t table = static_cast<std::uint16_t>(
            paired_type31.memory[word] | (paired_type31.memory[word + 1] << 8));
        const std::uint8_t variant = paired_type31.memory[0x0315] & 0x1F;
        const std::uint8_t expected_x = paired_type31.memory[
            static_cast<std::uint16_t>(table + variant * 2)];
        expect(paired_type31.memory[0x0301] == 2 &&
               paired_type31.memory[0x0108] == 0 &&
               paired_type31.memory[0x06E1] == 0x32 &&
               paired_type31.memory[0x0118] == expected_x);
        expect(supported_pair);
    }

    // At the $0D projectile tick, $A338 does not draw once the initial
    // count reaches ten. The same projection X reaches the second $A24A
    // through a skipped inert tail, even at the 15-record dispatch limit.
    for (const std::uint8_t initial_count :
         {std::uint8_t{10}, std::uint8_t{15}}) {
        MemoryBus crowded_pair;
        load_bank_six(crowded_pair, path);
        load_fixed_bank(crowded_pair, path);
        crowded_pair.memory[0x0301] = initial_count;
        for (std::uint8_t slot = 0; slot < initial_count; ++slot) {
            const std::uint16_t record = static_cast<std::uint16_t>(
                0x0310 + slot * 16);
            crowded_pair.memory[record] = slot < 2 ? 0xDF : 0xF0;
            crowded_pair.memory[record + 6] = 1;
            if (slot < 2) {
                crowded_pair.memory[record + 2] = 0x80;
                crowded_pair.memory[record + 8] = slot == 0 ? 1 : 0;
                crowded_pair.memory[record + 10] = 0x80;
                crowded_pair.memory[record + 11] = 0x80;
            }
        }
        crowded_pair.memory[0x032E] = 13;
        BankSixFrameContext frame{};
        frame.gameplay_phase = 3;
        frame.frame_counter = 0x0D;
        frame.fine_scroll = 8;
        RoomCodeZeroActionManager actions;
        SpriteMotionManager sprites;
        AudioSequenceManager audio;
        actions.import_legacy_state(crowded_pair);
        sprites.import_legacy_state(crowded_pair);
        audio.import_legacy_state(crowded_pair);
        expect(actions.supports_native_bank_six_objects(crowded_pair,
            frame.frame_counter, &frame, &sprites));
        expect(actions.advance_bank_six_body(crowded_pair, sprites, audio,
            frame) == BankSixBodyResult::Complete);
        const std::uint16_t word = 0xA800 + 31 * 2;
        const std::uint16_t table = static_cast<std::uint16_t>(
            crowded_pair.memory[word] | (crowded_pair.memory[word + 1] << 8));
        const std::uint8_t variant = crowded_pair.memory[0x0315] & 0x1F;
        const std::uint8_t expected_x = crowded_pair.memory[
            static_cast<std::uint16_t>(table + variant * 2)];
        expect(crowded_pair.memory[0x0301] == initial_count &&
               crowded_pair.memory[0x0108] == 0 &&
               crowded_pair.memory[0x06E1] == 0x32 &&
               crowded_pair.memory[0x0118] == expected_x);
    }

    // With room below the cap, both $A338 calls draw on tick $0D. When
    // both low nibbles reject allocation, the first $C2A3 index reaches
    // the second cursor-end sound and no child changes dispatch order.
    unsigned rejected_pair_cases = 0;
    for (const std::uint8_t initial_count :
         {std::uint8_t{2}, std::uint8_t{9}})
    for (std::uint8_t initial_random = 0; initial_random < 32;
         ++initial_random) {
        MemoryBus rejected_pair;
        load_bank_six(rejected_pair, path);
        load_fixed_bank(rejected_pair, path);
        rejected_pair.memory[0x0108] = initial_random;
        rejected_pair.memory[0x0301] = initial_count;
        for (std::uint8_t slot = 0; slot < initial_count; ++slot) {
            const std::uint16_t record = static_cast<std::uint16_t>(
                0x0310 + slot * 16);
            rejected_pair.memory[record] = slot < 2 ? 0xDF : 0xF0;
            rejected_pair.memory[record + 6] = 1;
            if (slot < 2) {
                rejected_pair.memory[record + 2] = 0x80;
                rejected_pair.memory[record + 8] = slot == 0 ? 1 : 0;
                rejected_pair.memory[record + 10] = 0x80;
                rejected_pair.memory[record + 11] = 0x80;
            }
        }
        rejected_pair.memory[0x032E] = 13;
        BankSixFrameContext frame{};
        frame.gameplay_phase = 3;
        frame.frame_counter = 0x0D;
        frame.fine_scroll = 8;
        RoomCodeZeroActionManager actions;
        SpriteMotionManager sprites;
        AudioSequenceManager audio;
        actions.import_legacy_state(rejected_pair);
        sprites.import_legacy_state(rejected_pair);
        audio.import_legacy_state(rejected_pair);
        if ((sprites.peek_random_value_after(rejected_pair, 1) & 0x0F) >= 9 ||
            (sprites.peek_random_value_after(rejected_pair, 2) & 0x0F) >= 9)
            continue;
        ++rejected_pair_cases;
        expect(actions.supports_native_bank_six_objects(rejected_pair,
            frame.frame_counter, &frame, &sprites));
        expect(actions.advance_bank_six_body(rejected_pair, sprites, audio,
            frame) == BankSixBodyResult::Complete);
        expect(rejected_pair.memory[0x0301] == initial_count &&
               rejected_pair.memory[0x0108] ==
                   static_cast<std::uint8_t>((initial_random + 2) & 31) &&
               rejected_pair.memory[0x06E1] == 0x32 &&
               rejected_pair.memory[0x0118] ==
                   static_cast<std::uint8_t>((initial_random + 1) & 31));
    }
    expect(rejected_pair_cases > 0);

    // Either draw may append the sole child without executing its script:
    // the second $A24A expires off-screen, leaving the child behind
    // $8290's cursor after compaction and/or the second append.
    unsigned first_child_cases = 0;
    unsigned second_child_cases = 0;
    for (std::uint8_t initial_random = 0; initial_random < 32;
         ++initial_random) {
        MemoryBus skipped_child;
        load_bank_six(skipped_child, path);
        load_fixed_bank(skipped_child, path);
        skipped_child.memory[0x0108] = initial_random;
        skipped_child.memory[0x0301] = 2;
        for (std::uint8_t slot = 0; slot < 2; ++slot) {
            const std::uint16_t record = static_cast<std::uint16_t>(
                0x0310 + slot * 16);
            skipped_child.memory[record] = 0xDF;
            skipped_child.memory[record + 2] = 0x80;
            skipped_child.memory[record + 6] = 1;
            skipped_child.memory[record + 8] = slot == 0 ? 1 : 0;
            skipped_child.memory[record + 10] = 0x80;
            skipped_child.memory[record + 11] = slot == 0 ? 0x80 : 0xF0;
        }
        skipped_child.memory[0x032E] = 13;
        BankSixFrameContext frame{};
        frame.gameplay_phase = 3;
        frame.frame_counter = 0x0D;
        frame.fine_scroll = 8;
        RoomCodeZeroActionManager actions;
        SpriteMotionManager sprites;
        AudioSequenceManager audio;
        actions.import_legacy_state(skipped_child);
        sprites.import_legacy_state(skipped_child);
        audio.import_legacy_state(skipped_child);
        const bool first_spawns =
            (sprites.peek_random_value_after(skipped_child, 1) & 0x0F) >= 9;
        const bool second_spawns =
            (sprites.peek_random_value_after(skipped_child, 2) & 0x0F) >= 9;
        if (first_spawns == second_spawns)
            continue;
        if (first_spawns)
            ++first_child_cases;
        else
            ++second_child_cases;
        expect(actions.supports_native_bank_six_objects(skipped_child,
            frame.frame_counter, &frame, &sprites));
        expect(actions.advance_bank_six_body(skipped_child, sprites, audio,
            frame) == BankSixBodyResult::Complete);
        expect(skipped_child.memory[0x0301] == 2 &&
               skipped_child.memory[0x0320] == 0xE0 &&
               skipped_child.memory[0x0328] == 0x1C &&
               skipped_child.memory[0x0108] ==
                   static_cast<std::uint8_t>((initial_random + 2) & 31) &&
               skipped_child.memory[0x06E1] == 0x32 &&
               skipped_child.memory[0x0118] ==
                   static_cast<std::uint8_t>((initial_random + 1) & 31));
    }
    expect(first_child_cases > 0 && second_child_cases > 0);

    // When either draw succeeds and both $1F objects remain visible, the
    // sole type-$20 child occupies slot two and is dispatched this frame.
    // The preflight checks both possible child facing scripts against ROM.
    unsigned first_visited_child_cases = 0;
    unsigned second_visited_child_cases = 0;
    for (std::uint8_t initial_random = 0; initial_random < 32;
         ++initial_random) {
        MemoryBus visited_child;
        load_bank_six(visited_child, path);
        load_fixed_bank(visited_child, path);
        visited_child.memory[0x0108] = initial_random;
        visited_child.memory[0x0301] = 2;
        for (std::uint8_t slot = 0; slot < 2; ++slot) {
            const std::uint16_t record = static_cast<std::uint16_t>(
                0x0310 + slot * 16);
            visited_child.memory[record] = 0xDF;
            visited_child.memory[record + 2] = 0x80;
            visited_child.memory[record + 6] = 1;
            visited_child.memory[record + 8] = slot == 0 ? 1 : 0;
            visited_child.memory[record + 10] = 0x80;
            visited_child.memory[record + 11] = 0x80;
        }
        visited_child.memory[0x032E] = 13;
        BankSixFrameContext frame{};
        frame.gameplay_phase = 3;
        frame.frame_counter = 0x0D;
        frame.fine_scroll = 8;
        RoomCodeZeroActionManager actions;
        SpriteMotionManager sprites;
        AudioSequenceManager audio;
        actions.import_legacy_state(visited_child);
        sprites.import_legacy_state(visited_child);
        audio.import_legacy_state(visited_child);
        const bool first_spawns =
            (sprites.peek_random_value_after(visited_child, 1) & 0x0F) >= 9;
        const bool second_spawns =
            (sprites.peek_random_value_after(visited_child, 2) & 0x0F) >= 9;
        if (first_spawns == second_spawns)
            continue;
        if (first_spawns)
            ++first_visited_child_cases;
        else
            ++second_visited_child_cases;
        expect(actions.supports_native_bank_six_objects(visited_child,
            frame.frame_counter, &frame, &sprites));
        expect(actions.advance_bank_six_body(visited_child, sprites, audio,
            frame) == BankSixBodyResult::Complete);
        expect(visited_child.memory[0x0301] == 3 &&
               visited_child.memory[0x0330] == 0xE0 &&
               (visited_child.memory[0x033A] == 0x83 ||
                visited_child.memory[0x033A] == 0x7D) &&
               visited_child.memory[0x0108] ==
                   static_cast<std::uint8_t>((initial_random + 2) & 31) &&
               visited_child.memory[0x06E1] == 0x32 &&
               visited_child.memory[0x0118] ==
                   static_cast<std::uint8_t>((initial_random + 1) & 31));
    }
    expect(first_visited_child_cases > 0 &&
           second_visited_child_cases > 0);

    // Both successful $A338 draws append type-$20 children. The object
    // loop visits slots two and three after the two original $1F records.
    unsigned two_child_cases = 0;
    for (std::uint8_t initial_random = 0; initial_random < 32;
         ++initial_random) {
        MemoryBus two_children;
        load_bank_six(two_children, path);
        load_fixed_bank(two_children, path);
        two_children.memory[0x0108] = initial_random;
        two_children.memory[0x0301] = 2;
        for (std::uint8_t slot = 0; slot < 2; ++slot) {
            const std::uint16_t record = static_cast<std::uint16_t>(
                0x0310 + slot * 16);
            two_children.memory[record] = 0xDF;
            two_children.memory[record + 2] = 0x80;
            two_children.memory[record + 6] = 1;
            two_children.memory[record + 8] = slot == 0 ? 1 : 0;
            two_children.memory[record + 10] = 0x80;
            two_children.memory[record + 11] = 0x80;
        }
        two_children.memory[0x032E] = 13;
        BankSixFrameContext frame{};
        frame.gameplay_phase = 3;
        frame.frame_counter = 0x0D;
        frame.fine_scroll = 8;
        RoomCodeZeroActionManager actions;
        SpriteMotionManager sprites;
        AudioSequenceManager audio;
        actions.import_legacy_state(two_children);
        sprites.import_legacy_state(two_children);
        audio.import_legacy_state(two_children);
        if ((sprites.peek_random_value_after(two_children, 1) & 0x0F) < 9 ||
            (sprites.peek_random_value_after(two_children, 2) & 0x0F) < 9)
            continue;
        ++two_child_cases;
        expect(actions.supports_native_bank_six_objects(two_children,
            frame.frame_counter, &frame, &sprites));
        expect(actions.advance_bank_six_body(two_children, sprites, audio,
            frame) == BankSixBodyResult::Complete);
        expect(two_children.memory[0x0301] == 4 &&
               two_children.memory[0x0330] == 0xE0 &&
               two_children.memory[0x0340] == 0xE0 &&
               (two_children.memory[0x033A] == 0x83 ||
                two_children.memory[0x033A] == 0x7D) &&
               (two_children.memory[0x034A] == 0x83 ||
                two_children.memory[0x034A] == 0x7D) &&
               two_children.memory[0x0108] ==
                   static_cast<std::uint8_t>((initial_random + 2) & 31) &&
               two_children.memory[0x06E1] == 0x32 &&
               two_children.memory[0x0118] ==
                   static_cast<std::uint8_t>((initial_random + 1) & 31));
    }
    expect(two_child_cases > 0);

    // Inert original records delay, but do not alter, the two source
    // draws or the later child dispatch. At nine originals a successful
    // first draw fills the ten-object cap and suppresses draw two.
    for (const std::uint8_t initial_count :
         {std::uint8_t{3}, std::uint8_t{4}, std::uint8_t{5},
          std::uint8_t{6}, std::uint8_t{7}, std::uint8_t{8},
          std::uint8_t{9}})
    for (std::uint8_t initial_random = 0; initial_random < 32;
         ++initial_random) {
        MemoryBus tailed_pair;
        load_bank_six(tailed_pair, path);
        load_fixed_bank(tailed_pair, path);
        tailed_pair.memory[0x0108] = initial_random;
        tailed_pair.memory[0x0301] = initial_count;
        for (std::uint8_t slot = 0; slot < initial_count; ++slot) {
            const std::uint16_t record = static_cast<std::uint16_t>(
                0x0310 + slot * 16);
            tailed_pair.memory[record] = slot < 2 ? 0xDF : 0xF0;
            tailed_pair.memory[record + 6] = 1;
            if (slot < 2) {
                tailed_pair.memory[record + 2] = 0x80;
                tailed_pair.memory[record + 8] = slot == 0 ? 1 : 0;
                tailed_pair.memory[record + 10] = 0x80;
                tailed_pair.memory[record + 11] = 0x80;
            }
        }
        tailed_pair.memory[0x032E] = 13;
        BankSixFrameContext frame{};
        frame.gameplay_phase = 3;
        frame.frame_counter = 0x0D;
        frame.fine_scroll = 8;
        RoomCodeZeroActionManager actions;
        SpriteMotionManager sprites;
        AudioSequenceManager audio;
        actions.import_legacy_state(tailed_pair);
        sprites.import_legacy_state(tailed_pair);
        audio.import_legacy_state(tailed_pair);
        const bool first_spawns =
            (sprites.peek_random_value_after(tailed_pair, 1) & 0x0F) >= 9;
        const bool second_draws = initial_count < 9 || !first_spawns;
        const bool second_spawns = second_draws &&
            (sprites.peek_random_value_after(tailed_pair, 2) & 0x0F) >= 9;
        const std::uint8_t child_count = static_cast<std::uint8_t>(
            first_spawns + second_spawns);
        expect(actions.supports_native_bank_six_objects(tailed_pair,
            frame.frame_counter, &frame, &sprites));
        expect(actions.advance_bank_six_body(tailed_pair, sprites, audio,
            frame) == BankSixBodyResult::Complete);
        expect(tailed_pair.memory[0x0301] == initial_count + child_count &&
               tailed_pair.memory[0x0108] == static_cast<std::uint8_t>(
                   (initial_random + 1 + second_draws) & 31) &&
               tailed_pair.memory[0x06E1] == 0x32 &&
               tailed_pair.memory[0x0118] ==
                   static_cast<std::uint8_t>((initial_random + 1) & 31));
        for (std::uint8_t child = 0; child < child_count; ++child) {
            const std::uint16_t record = static_cast<std::uint16_t>(
                0x0310 + (initial_count + child) * 16);
            expect(tailed_pair.memory[record] == 0xE0 &&
                   (tailed_pair.memory[record + 10] == 0x83 ||
                    tailed_pair.memory[record + 10] == 0x7D));
        }
    }

    // A hidden second $1F removes slot one. $C43D backs up the physical
    // pointer, while $8290 advances the dispatch cursor. With exactly one
    // successful draw, the child ends at the last slot and is skipped.
    for (const std::uint8_t initial_count :
         {std::uint8_t{3}, std::uint8_t{4}, std::uint8_t{5},
          std::uint8_t{6}, std::uint8_t{7}, std::uint8_t{8},
          std::uint8_t{9}})
    for (std::uint8_t initial_random = 0; initial_random < 32;
         ++initial_random) {
        MemoryBus shifted_child;
        load_bank_six(shifted_child, path);
        load_fixed_bank(shifted_child, path);
        shifted_child.memory[0x0108] = initial_random;
        shifted_child.memory[0x0301] = initial_count;
        for (std::uint8_t slot = 0; slot < initial_count; ++slot) {
            const std::uint16_t record = static_cast<std::uint16_t>(
                0x0310 + slot * 16);
            shifted_child.memory[record] = slot < 2 ? 0xDF : 0xF0;
            shifted_child.memory[record + 6] = 1;
            if (slot < 2) {
                shifted_child.memory[record + 2] = 0x80;
                shifted_child.memory[record + 8] = slot == 0 ? 1 : 0;
                shifted_child.memory[record + 10] = 0x80;
                shifted_child.memory[record + 11] =
                    slot == 0 ? 0x80 : 0xF0;
            }
        }
        shifted_child.memory[0x032E] = 13;
        BankSixFrameContext frame{};
        frame.gameplay_phase = 3;
        frame.frame_counter = 0x0D;
        frame.fine_scroll = 8;
        RoomCodeZeroActionManager actions;
        SpriteMotionManager sprites;
        AudioSequenceManager audio;
        actions.import_legacy_state(shifted_child);
        sprites.import_legacy_state(shifted_child);
        audio.import_legacy_state(shifted_child);
        const bool first_spawns =
            (sprites.peek_random_value_after(shifted_child, 1) & 0x0F) >= 9;
        const bool second_spawns =
            (sprites.peek_random_value_after(shifted_child, 2) & 0x0F) >= 9;
        if (first_spawns == second_spawns)
            continue;
        expect(actions.supports_native_bank_six_objects(shifted_child,
            frame.frame_counter, &frame, &sprites));
        expect(actions.advance_bank_six_body(shifted_child, sprites, audio,
            frame) == BankSixBodyResult::Complete);
        const std::uint16_t child = static_cast<std::uint16_t>(
            0x0310 + (initial_count - 1) * 16);
        expect(shifted_child.memory[0x0301] == initial_count &&
               shifted_child.memory[child] == 0xE0 &&
               shifted_child.memory[child + 10] == 0x80 &&
               shifted_child.memory[0x0108] == static_cast<std::uint8_t>(
                   (initial_random + 2) & 31) &&
               shifted_child.memory[0x06E1] == 0x32 &&
               shifted_child.memory[0x0118] ==
                   static_cast<std::uint8_t>((initial_random + 1) & 31));
    }

    // A hidden second source can retire without appending a child. Check
    // ordinary ticks and every two-rejection tick-$0D random sequence.
    unsigned hidden_no_child_cases = 0;
    for (std::uint8_t initial_count = 2; initial_count <= 9;
         ++initial_count)
    for (const std::uint8_t tick :
         {std::uint8_t{0}, std::uint8_t{0x0D}})
    for (std::uint8_t initial_random = 0; initial_random < 32;
         ++initial_random) {
        MemoryBus hidden_no_child;
        load_bank_six(hidden_no_child, path);
        load_fixed_bank(hidden_no_child, path);
        hidden_no_child.memory[0x0108] = initial_random;
        hidden_no_child.memory[0x0301] = initial_count;
        for (std::uint8_t slot = 0; slot < initial_count; ++slot) {
            const std::uint16_t record = static_cast<std::uint16_t>(
                0x0310 + slot * 16);
            hidden_no_child.memory[record] = slot < 2 ? 0xDF : 0xF0;
            hidden_no_child.memory[record + 6] = 1;
            if (slot < 2) {
                hidden_no_child.memory[record + 2] = 0x80;
                hidden_no_child.memory[record + 8] = slot == 0 ? 1 : 0;
                hidden_no_child.memory[record + 10] = 0x80;
                hidden_no_child.memory[record + 11] =
                    slot == 0 ? 0x80 : 0xF0;
            }
        }
        hidden_no_child.memory[0x032E] = 13;
        BankSixFrameContext frame{};
        frame.gameplay_phase = 3;
        frame.frame_counter = tick;
        frame.fine_scroll = 8;
        RoomCodeZeroActionManager actions;
        SpriteMotionManager sprites;
        AudioSequenceManager audio;
        actions.import_legacy_state(hidden_no_child);
        sprites.import_legacy_state(hidden_no_child);
        audio.import_legacy_state(hidden_no_child);
        if (tick == 0x0D &&
            ((sprites.peek_random_value_after(hidden_no_child, 1) & 0x0F) >= 9 ||
             (sprites.peek_random_value_after(hidden_no_child, 2) & 0x0F) >= 9))
            continue;
        ++hidden_no_child_cases;
        expect(actions.supports_native_bank_six_objects(hidden_no_child,
            tick, &frame, &sprites));
        expect(actions.advance_bank_six_body(hidden_no_child, sprites, audio,
            frame) == BankSixBodyResult::Complete);
        expect(hidden_no_child.memory[0x0301] == initial_count - 1 &&
               hidden_no_child.memory[0x0108] ==
                   static_cast<std::uint8_t>((initial_random +
                       (tick == 0x0D ? 2 : 0)) & 31) &&
               hidden_no_child.memory[0x06E1] == 0x32);
        if (tick == 0x0D)
            expect(hidden_no_child.memory[0x0118] ==
                static_cast<std::uint8_t>((initial_random + 1) & 31));
        if (initial_count > 2)
            expect(hidden_no_child.memory[0x0320] == 0xF0);
    }
    expect(hidden_no_child_cases > 0);

    // Ten originals suppress the first $A338 draw. The second source
    // retires, reopens one slot, and makes exactly one draw. Any appended
    // child lands after the last physical record visited this frame.
    unsigned reopened_cap_spawns = 0;
    for (std::uint8_t initial_random = 0; initial_random < 32;
         ++initial_random) {
        MemoryBus reopened_cap;
        load_bank_six(reopened_cap, path);
        load_fixed_bank(reopened_cap, path);
        reopened_cap.memory[0x0108] = initial_random;
        reopened_cap.memory[0x0301] = 10;
        for (std::uint8_t slot = 0; slot < 10; ++slot) {
            const std::uint16_t record = static_cast<std::uint16_t>(
                0x0310 + slot * 16);
            reopened_cap.memory[record] = slot < 2 ? 0xDF : 0xF0;
            reopened_cap.memory[record + 6] = 1;
            if (slot < 2) {
                reopened_cap.memory[record + 2] = 0x80;
                reopened_cap.memory[record + 8] = slot == 0 ? 1 : 0;
                reopened_cap.memory[record + 10] = 0x80;
                reopened_cap.memory[record + 11] =
                    slot == 0 ? 0x80 : 0xF0;
            }
        }
        reopened_cap.memory[0x032E] = 13;
        BankSixFrameContext frame{};
        frame.gameplay_phase = 3;
        frame.frame_counter = 0x0D;
        frame.fine_scroll = 8;
        RoomCodeZeroActionManager actions;
        SpriteMotionManager sprites;
        AudioSequenceManager audio;
        actions.import_legacy_state(reopened_cap);
        sprites.import_legacy_state(reopened_cap);
        audio.import_legacy_state(reopened_cap);
        const bool appends =
            (sprites.peek_random_value_after(reopened_cap, 1) & 0x0F) >= 9;
        reopened_cap_spawns += appends;
        expect(actions.supports_native_bank_six_objects(reopened_cap,
            frame.frame_counter, &frame, &sprites));
        expect(actions.advance_bank_six_body(reopened_cap, sprites, audio,
            frame) == BankSixBodyResult::Complete);
        expect(reopened_cap.memory[0x0301] == (appends ? 10 : 9) &&
               reopened_cap.memory[0x0108] == static_cast<std::uint8_t>(
                   (initial_random + 1) & 31) &&
               reopened_cap.memory[0x06E1] == 0x32);
        if (appends)
            expect(reopened_cap.memory[0x03A0] == 0xE0 &&
                   reopened_cap.memory[0x03AA] == 0x80);
    }
    expect(reopened_cap_spawns > 0);

    // At eleven or more originals, retirement still leaves the $A278
    // count gate closed. Count ten is equivalent on ordinary ticks.
    for (std::uint8_t initial_count = 10; initial_count <= 15;
         ++initial_count)
    for (const std::uint8_t tick :
         {std::uint8_t{0}, std::uint8_t{0x0D}}) {
        if (initial_count == 10 && tick == 0x0D)
            continue; // The reopened-cap branch above covers this tick.
        MemoryBus capped_hidden;
        load_bank_six(capped_hidden, path);
        load_fixed_bank(capped_hidden, path);
        capped_hidden.memory[0x0108] = 7;
        capped_hidden.memory[0x0301] = initial_count;
        for (std::uint8_t slot = 0; slot < initial_count; ++slot) {
            const std::uint16_t record = static_cast<std::uint16_t>(
                0x0310 + slot * 16);
            capped_hidden.memory[record] = slot < 2 ? 0xDF : 0xF0;
            capped_hidden.memory[record + 6] = 1;
            if (slot < 2) {
                capped_hidden.memory[record + 2] = 0x80;
                capped_hidden.memory[record + 8] = slot == 0 ? 1 : 0;
                capped_hidden.memory[record + 10] = 0x80;
                capped_hidden.memory[record + 11] =
                    slot == 0 ? 0x80 : 0xF0;
            }
        }
        capped_hidden.memory[0x032E] = 13;
        BankSixFrameContext frame{};
        frame.gameplay_phase = 3;
        frame.frame_counter = tick;
        frame.fine_scroll = 8;
        RoomCodeZeroActionManager actions;
        SpriteMotionManager sprites;
        AudioSequenceManager audio;
        actions.import_legacy_state(capped_hidden);
        sprites.import_legacy_state(capped_hidden);
        audio.import_legacy_state(capped_hidden);
        expect(actions.supports_native_bank_six_objects(capped_hidden,
            tick, &frame, &sprites));
        expect(actions.advance_bank_six_body(capped_hidden, sprites, audio,
            frame) == BankSixBodyResult::Complete);
        expect(capped_hidden.memory[0x0301] == initial_count - 1 &&
               capped_hidden.memory[0x0108] == 7 &&
               capped_hidden.memory[0x06E1] == 0x32);
    }

    // Two accepted draws can straddle the second source's retirement.
    // $C43D shifts child one left; $8290 visits it but skips child two.
    unsigned shifted_two_child_cases = 0;
    for (std::uint8_t initial_count = 2; initial_count <= 9;
         ++initial_count)
    for (std::uint8_t initial_random = 0; initial_random < 32;
         ++initial_random) {
        MemoryBus shifted_pair;
        load_bank_six(shifted_pair, path);
        load_fixed_bank(shifted_pair, path);
        shifted_pair.memory[0x0108] = initial_random;
        shifted_pair.memory[0x0301] = initial_count;
        for (std::uint8_t slot = 0; slot < initial_count; ++slot) {
            const std::uint16_t record = static_cast<std::uint16_t>(
                0x0310 + slot * 16);
            shifted_pair.memory[record] = slot < 2 ? 0xDF : 0xF0;
            shifted_pair.memory[record + 6] = 1;
            if (slot < 2) {
                shifted_pair.memory[record + 2] = 0x80;
                shifted_pair.memory[record + 8] = slot == 0 ? 1 : 0;
                shifted_pair.memory[record + 10] = 0x80;
                shifted_pair.memory[record + 11] =
                    slot == 0 ? 0x80 : 0xF0;
            }
        }
        shifted_pair.memory[0x032E] = 13;
        BankSixFrameContext frame{};
        frame.gameplay_phase = 3;
        frame.frame_counter = 0x0D;
        frame.fine_scroll = 8;
        RoomCodeZeroActionManager actions;
        SpriteMotionManager sprites;
        AudioSequenceManager audio;
        actions.import_legacy_state(shifted_pair);
        sprites.import_legacy_state(shifted_pair);
        audio.import_legacy_state(shifted_pair);
        if ((sprites.peek_random_value_after(shifted_pair, 1) & 0x0F) < 9 ||
            (sprites.peek_random_value_after(shifted_pair, 2) & 0x0F) < 9)
            continue;
        ++shifted_two_child_cases;
        expect(actions.supports_native_bank_six_objects(shifted_pair,
            frame.frame_counter, &frame, &sprites));
        expect(actions.advance_bank_six_body(shifted_pair, sprites, audio,
            frame) == BankSixBodyResult::Complete);
        const std::uint16_t first_child = static_cast<std::uint16_t>(
            0x0310 + (initial_count - 1) * 16);
        const std::uint16_t second_child = static_cast<std::uint16_t>(
            first_child + 16);
        expect(shifted_pair.memory[0x0301] == initial_count + 1 &&
               shifted_pair.memory[first_child] == 0xE0 &&
               shifted_pair.memory[second_child] == 0xE0 &&
               (shifted_pair.memory[first_child + 10] == 0x83 ||
                shifted_pair.memory[first_child + 10] == 0x7D) &&
               shifted_pair.memory[second_child + 10] == 0x80 &&
               shifted_pair.memory[0x0108] == static_cast<std::uint8_t>(
                   (initial_random + 2) & 31) &&
               shifted_pair.memory[0x06E1] == 0x32 &&
               shifted_pair.memory[0x0118] == static_cast<std::uint8_t>(
                   (initial_random + 1) & 31));
    }
    expect(shifted_two_child_cases > 0);

    // A cursor-expiring first $1F inherits the OAM allocation pass's X. With ten
    // originals and an inert tail, the count remains at least nine even
    // when $A278 allocates a child after the original record retires.
    for (const std::uint8_t target_slot :
         {std::uint8_t{0}, std::uint8_t{1}, std::uint8_t{5}})
    for (const std::uint8_t tick :
         {std::uint8_t{0}, std::uint8_t{0x0D}})
    for (const bool visible : {true, false})
    for (const std::uint8_t random_index :
         {std::uint8_t{0}, std::uint8_t{2}})
    for (const std::uint8_t player_x :
         {std::uint8_t{0}, std::uint8_t{0xF0}}) {
        MemoryBus first_reset;
        load_bank_six(first_reset, path);
        load_fixed_bank(first_reset, path);
        first_reset.memory[0x0301] = 10;
        first_reset.memory[0x023B] = player_x;
        first_reset.memory[0x0108] = random_index;
        first_reset.memory[0xB500] = 0xAA;
        first_reset.memory[0xB501] = 0xB5;
        first_reset.memory[0xB5AA] = 0;
        first_reset.memory[0xB5AB] = 0;
        first_reset.memory[0xB5AD] = 0;
        for (std::uint8_t slot = 0; slot < 10; ++slot) {
            const std::uint16_t record = static_cast<std::uint16_t>(
                0x0310 + slot * 16);
            first_reset.memory[record] = 0xF0;
            first_reset.memory[record + 6] = 1;
        }
        const std::uint16_t target = static_cast<std::uint16_t>(
            0x0310 + target_slot * 16);
        first_reset.memory[target] = 0xDF;
        first_reset.memory[target + 2] = 0x80;
        first_reset.memory[target + 10] = 0x80;
        first_reset.memory[target + 11] = visible ? 0x80 : 0xF0;
        first_reset.memory[target + 14] = 13;
        BankSixFrameContext frame{};
        frame.gameplay_phase = 3;
        frame.held_buttons = 0x40;
        frame.frame_counter = tick;
        RoomCodeZeroActionManager actions;
        SpriteMotionManager sprites;
        AudioSequenceManager audio;
        actions.import_legacy_state(first_reset);
        sprites.import_legacy_state(first_reset);
        audio.import_legacy_state(first_reset);
        expect(actions.supports_native_bank_six_objects(first_reset, tick,
                   &frame, &sprites));
        expect(actions.supports_aligned_bank_six_spawn(first_reset, frame,
                   &sprites));
        if (tick == 0x0D && !visible && random_index == 2 && player_x == 0) {
            MemoryBus altered_child = first_reset;
            altered_child.memory[0x82A3 + 32 * 2] = 0xFF;
            RoomCodeZeroActionManager altered_actions;
            SpriteMotionManager altered_sprites;
            altered_actions.import_legacy_state(altered_child);
            altered_sprites.import_legacy_state(altered_child);
            expect(!altered_actions.supports_native_bank_six_objects(
                altered_child, 0x0D, &frame, &altered_sprites));
        }
        expect(actions.advance_bank_six_body(first_reset, sprites, audio,
                   frame) == BankSixBodyResult::Complete);
        const bool allocation_attempted = !visible && tick == 0x0D;
        if (!(first_reset.memory[0x0108] ==
                  random_index + (allocation_attempted ? 1 : 0) &&
              first_reset.memory[0x0301] ==
                  (visible || (tick == 0x0D && random_index == 2) ? 10 : 9) &&
              first_reset.memory[0x06E1] == 0x32 &&
              first_reset.memory[0x0118] == 10))
            throw std::runtime_error("first reset: visible=" +
                std::to_string(visible) + " tick=" +
                std::to_string(tick) + " target=" +
                std::to_string(target_slot) + " random=" +
                std::to_string(random_index) + " player_x=" +
                std::to_string(player_x) + " count=" +
                std::to_string(first_reset.memory[0x0301]) + " rng=" +
                std::to_string(first_reset.memory[0x0108]) + " sound=" +
                std::to_string(first_reset.memory[0x06E1]) + " x=" +
                std::to_string(first_reset.memory[0x0118]));
    }

    // Active $9C1E and visible scripted handlers with or without bit seven
    // project pointer-low X to $A24A across inert neighbors.
    for (const std::uint8_t prefix_type :
         {std::uint8_t{0x52}, std::uint8_t{0x09}, std::uint8_t{0xC9},
          std::uint8_t{0x00}, std::uint8_t{0xC0}, std::uint8_t{0x0D},
          std::uint8_t{0xCD}, std::uint8_t{0x10}, std::uint8_t{0xD0}})
    for (const std::uint8_t prefix_slot :
         {std::uint8_t{0}, std::uint8_t{1}, std::uint8_t{5}})
    for (const std::uint8_t timer :
         {std::uint8_t{0}, std::uint8_t{2}})
    for (const std::uint8_t tick :
         {std::uint8_t{0}, std::uint8_t{0x0D}})
    for (const bool visible : {true, false})
    for (const std::uint8_t random_index :
         {std::uint8_t{0}, std::uint8_t{2}}) {
        if (timer != 0 && !visible)
            continue; // A hidden live-timer projection is still guarded.
        MemoryBus projected_prefix;
        load_bank_six(projected_prefix, path);
        load_fixed_bank(projected_prefix, path);
        projected_prefix.memory[0x0301] = 10;
        projected_prefix.memory[0x0108] = random_index;
        projected_prefix.memory[0xB500] = 0xAA;
        projected_prefix.memory[0xB501] = 0xB5;
        projected_prefix.memory[0xB5AA] = 0;
        projected_prefix.memory[0xB5AB] = 0;
        projected_prefix.memory[0xB5AD] = 0;
        for (std::uint8_t slot = 0; slot < 10; ++slot) {
            const std::uint16_t record = static_cast<std::uint16_t>(
                0x0310 + slot * 16);
            projected_prefix.memory[record] = 0xF0;
            projected_prefix.memory[record + 6] = 1;
        }
        const std::uint16_t prefix = static_cast<std::uint16_t>(
            0x0310 + prefix_slot * 16);
        const std::uint16_t target = static_cast<std::uint16_t>(prefix + 16);
        projected_prefix.memory[prefix] = prefix_type;
        projected_prefix.memory[prefix + 2] = 0x80;
        projected_prefix.memory[prefix + 8] =
            prefix_type == 0x52 ? 0 : 1;
        projected_prefix.memory[prefix + 9] =
            (prefix_type & 0x3F) == 9 ? 0x40 : 0;
        projected_prefix.memory[prefix + 10] =
            (prefix_type & 0x3F) == 9 ? 0x50 : 0x80;
        projected_prefix.memory[prefix + 11] = 0x80;
        projected_prefix.memory[target] = 0xDF;
        projected_prefix.memory[target + 2] = 0x80;
        projected_prefix.memory[target + 8] = timer;
        projected_prefix.memory[target + 10] = 0x80;
        projected_prefix.memory[target + 11] = visible ? 0x80 : 0xF0;
        projected_prefix.memory[target + 14] = timer == 0 ? 13 : 0;
        BankSixFrameContext frame{};
        frame.gameplay_phase = 3;
        frame.held_buttons = 0x40;
        frame.frame_counter = tick;
        RoomCodeZeroActionManager actions;
        SpriteMotionManager sprites;
        AudioSequenceManager audio;
        actions.import_legacy_state(projected_prefix);
        sprites.import_legacy_state(projected_prefix);
        audio.import_legacy_state(projected_prefix);
        if (!actions.supports_native_bank_six_objects(projected_prefix,
                tick, &frame, &sprites))
            throw std::runtime_error("projected prefix rejected: type=" +
                std::to_string(prefix_type) + " slot=" +
                std::to_string(prefix_slot) + " timer=" +
                std::to_string(timer) + " tick=" + std::to_string(tick) +
                " visible=" + std::to_string(visible) + " random=" +
                std::to_string(random_index));
        expect(actions.supports_aligned_bank_six_spawn(projected_prefix,
                   frame, &sprites));
        if (timer == 0 && tick == 0 && visible && random_index == 0) {
            MemoryBus altered_prefix = projected_prefix;
            altered_prefix.memory[0x82A3 + (prefix_type & 0x3F) * 2] = 0xFF;
            RoomCodeZeroActionManager altered_actions;
            SpriteMotionManager altered_sprites;
            altered_actions.import_legacy_state(altered_prefix);
            altered_sprites.import_legacy_state(altered_prefix);
            expect(!altered_actions.supports_native_bank_six_objects(
                altered_prefix, tick, &frame, &altered_sprites));
        }
        if ((prefix_type & 0x3F) == 0 && timer == 2 && tick == 0 &&
            visible && random_index == 0) {
            MemoryBus expiring_direction = projected_prefix;
            expiring_direction.memory[prefix + 8] = 0;
            RoomCodeZeroActionManager expiring_actions;
            SpriteMotionManager expiring_sprites;
            expiring_actions.import_legacy_state(expiring_direction);
            expiring_sprites.import_legacy_state(expiring_direction);
            expect(!expiring_actions.supports_native_bank_six_objects(
                expiring_direction, tick, &frame, &expiring_sprites));
        }
        const std::uint16_t type_word = static_cast<std::uint16_t>(
            0xA800 + (prefix_type & 0x3F) * 2);
        const std::uint16_t table = static_cast<std::uint16_t>(
            projected_prefix.memory[type_word] |
            (projected_prefix.memory[type_word + 1] << 8));
        const std::uint8_t initial_variant =
            projected_prefix.memory[prefix + 5] & 0x1F;
        expect(actions.advance_bank_six_body(projected_prefix, sprites,
                   audio, frame) == BankSixBodyResult::Complete);
        const std::uint8_t selected_variant = (prefix_type & 0x3F) == 9 ?
            initial_variant :
            static_cast<std::uint8_t>(projected_prefix.memory[prefix + 5] & 0x1F);
        const std::uint8_t expected_x = projected_prefix.memory[
            static_cast<std::uint16_t>(table + selected_variant * 2)];
        const bool draw = timer == 0 && !visible && tick == 0x0D;
        if (!(projected_prefix.memory[0x0301] ==
                  (visible || (draw && random_index == 2) ? 10 : 9) &&
              projected_prefix.memory[0x0108] == random_index + (draw ? 1 : 0) &&
              (timer != 0 || projected_prefix.memory[0x06E1] == 0x32) &&
              (timer != 0 || projected_prefix.memory[0x0118] == expected_x)))
            throw std::runtime_error("projected prefix: type=" +
                std::to_string(prefix_type) + " slot=" +
                std::to_string(prefix_slot) + " timer=" +
                std::to_string(timer) + " tick=" + std::to_string(tick) +
                " visible=" + std::to_string(visible) + " random=" +
                std::to_string(random_index) + " count=" +
                std::to_string(projected_prefix.memory[0x0301]) + " rng=" +
                std::to_string(projected_prefix.memory[0x0108]) + " sound=" +
                std::to_string(projected_prefix.memory[0x06E1]) + " x=" +
                std::to_string(projected_prefix.memory[0x0118]) +
                " expected_x=" + std::to_string(expected_x));
    }

    // Two surviving ROM projections can precede $A24A. The second $C3FC
    // result, rather than the first projection or the OAM allocation pass, supplies
    // the X value used by the cursor-end sound queue.
    for (const std::uint8_t second_slot :
         {std::uint8_t{1}, std::uint8_t{3}})
    for (const std::uint8_t second_type :
         {std::uint8_t{0x0D}, std::uint8_t{0xCD}}) {
        MemoryBus projected_chain;
        load_bank_six(projected_chain, path);
        load_fixed_bank(projected_chain, path);
        projected_chain.memory[0x0301] = 10;
        projected_chain.memory[0xB500] = 0xAA;
        projected_chain.memory[0xB501] = 0xB5;
        projected_chain.memory[0xB5AA] = 0;
        projected_chain.memory[0xB5AB] = 0;
        projected_chain.memory[0xB5AD] = 0;
        for (std::uint8_t slot = 0; slot < 10; ++slot) {
            const std::uint16_t record = static_cast<std::uint16_t>(
                0x0310 + slot * 16);
            projected_chain.memory[record] = 0xF0;
            projected_chain.memory[record + 6] = 1;
        }
        for (const std::uint8_t slot :
             {std::uint8_t{0}, second_slot}) {
            const std::uint16_t record = static_cast<std::uint16_t>(
                0x0310 + slot * 16);
            projected_chain.memory[record] = slot == 0 ? 0xC0 : second_type;
            projected_chain.memory[record + 2] = 0x80;
            projected_chain.memory[record + 8] = 1;
            projected_chain.memory[record + 9] = 0;
            projected_chain.memory[record + 10] = 0x80;
            projected_chain.memory[record + 11] = 0x80;
        }
        const std::uint16_t second = static_cast<std::uint16_t>(
            0x0310 + second_slot * 16);
        const std::uint16_t target = static_cast<std::uint16_t>(
            second + 16);
        projected_chain.memory[target] = 0xDF;
        projected_chain.memory[target + 2] = 0x80;
        projected_chain.memory[target + 8] = 0;
        projected_chain.memory[target + 10] = 0x80;
        projected_chain.memory[target + 11] = 0x80;
        projected_chain.memory[target + 14] = 13;
        BankSixFrameContext frame{};
        frame.gameplay_phase = 3;
        frame.held_buttons = 0x40;
        RoomCodeZeroActionManager actions;
        SpriteMotionManager sprites;
        AudioSequenceManager audio;
        actions.import_legacy_state(projected_chain);
        sprites.import_legacy_state(projected_chain);
        audio.import_legacy_state(projected_chain);
        expect(actions.supports_native_bank_six_objects(projected_chain,
            0, &frame, &sprites));
        expect(actions.supports_aligned_bank_six_spawn(projected_chain,
            frame, &sprites));
        MemoryBus hidden_chain = projected_chain;
        hidden_chain.memory[second + 11] = 0xF0;
        RoomCodeZeroActionManager hidden_actions;
        hidden_actions.import_legacy_state(hidden_chain);
        expect(!hidden_actions.supports_native_bank_six_objects(hidden_chain,
            0, &frame, &sprites));
        expect(actions.advance_bank_six_body(projected_chain, sprites,
            audio, frame) == BankSixBodyResult::Complete);
        const std::uint16_t type_word = 0xA800 + 13 * 2;
        const std::uint16_t table = static_cast<std::uint16_t>(
            projected_chain.memory[type_word] |
            (projected_chain.memory[type_word + 1] << 8));
        const std::uint8_t variant = projected_chain.memory[second + 5] & 0x1F;
        const std::uint8_t expected_x = projected_chain.memory[
            static_cast<std::uint16_t>(table + variant * 2)];
        const std::uint16_t first_table = static_cast<std::uint16_t>(
            projected_chain.memory[0xA800] |
            (projected_chain.memory[0xA801] << 8));
        const std::uint8_t first_variant = projected_chain.memory[0x0315] & 0x1F;
        const std::uint8_t first_x = projected_chain.memory[
            static_cast<std::uint16_t>(first_table + first_variant * 2)];
        expect(first_x != expected_x);
        expect(projected_chain.memory[0x0301] == 10 &&
               projected_chain.memory[0x0108] == 0 &&
               projected_chain.memory[0x06E1] == 0x32 &&
               projected_chain.memory[0x0118] == expected_x);
    }

    // A first or second $1F handler can retire from eleven or more records
    // without opening either $A278's projectile gate or $8117's room spawn.
    for (const std::uint8_t count :
         {std::uint8_t{11}, std::uint8_t{15}})
    for (const std::uint8_t target_slot :
         {std::uint8_t{0}, std::uint8_t{1}})
    for (const bool target_visible : {true, false}) {
        MemoryBus crowded_target;
        load_bank_six(crowded_target, path);
        load_fixed_bank(crowded_target, path);
        crowded_target.memory[0x0301] = count;
        crowded_target.memory[0xB500] = 0xAA;
        crowded_target.memory[0xB501] = 0xB5;
        crowded_target.memory[0xB5AA] = 0;
        crowded_target.memory[0xB5AB] = 0;
        crowded_target.memory[0xB5AD] = 0;
        for (std::uint8_t slot = 0; slot < count; ++slot) {
            const std::uint16_t record = static_cast<std::uint16_t>(
                0x0310 + slot * 16);
            crowded_target.memory[record] = 0xF0;
            crowded_target.memory[record + 6] = 1;
        }
        if (target_slot == 1) {
            crowded_target.memory[0x0310] = 0x52; // Active $9C1E.
            crowded_target.memory[0x031A] = 0x80;
            crowded_target.memory[0x031B] = 0x80;
        }
        const std::uint16_t target = static_cast<std::uint16_t>(
            0x0310 + target_slot * 16);
        crowded_target.memory[target] = 0xDF;
        crowded_target.memory[target + 2] = 0x80;
        crowded_target.memory[target + 10] = 0x80;
        crowded_target.memory[target + 11] = target_visible ? 0x80 : 0xF0;
        crowded_target.memory[target + 14] = 13;
        BankSixFrameContext crowded_target_frame{};
        crowded_target_frame.gameplay_phase = 3;
        crowded_target_frame.fine_scroll = 0;
        crowded_target_frame.frame_counter = 0x0D;
        crowded_target_frame.held_buttons = 0x40;
        RoomCodeZeroActionManager crowded_target_actions;
        SpriteMotionManager crowded_target_sprites;
        AudioSequenceManager crowded_target_audio;
        crowded_target_actions.import_legacy_state(crowded_target);
        crowded_target_sprites.import_legacy_state(crowded_target);
        crowded_target_audio.import_legacy_state(crowded_target);
        expect(crowded_target_actions.supports_native_bank_six_objects(
            crowded_target, crowded_target_frame.frame_counter,
            &crowded_target_frame, &crowded_target_sprites));
        expect(crowded_target_actions.supports_aligned_bank_six_spawn(
            crowded_target, crowded_target_frame, &crowded_target_sprites));
        expect(crowded_target_actions.advance_bank_six_body(crowded_target,
            crowded_target_sprites, crowded_target_audio,
            crowded_target_frame) == BankSixBodyResult::Complete);
        expect(crowded_target.memory[0x0301] ==
                   count - (target_visible ? 0 : 1) &&
               crowded_target.memory[0x0108] == 0 &&
               crowded_target.memory[0x06E1] == 0x32);
    }

    // The same inherited X reaches $86CB when a following reverse type
    // $18 crosses $C0 after its ROM script motion. That branch converts
    // without drawing another random byte.
    for (const bool append_child : {false, true}) {
        MemoryBus pair;
        load_bank_six(pair, path);
        load_fixed_bank(pair, path);
        pair.memory[0x0301] = 2;
        pair.memory[0xC2BA] = append_child ? 0 : 0x0C;
        pair.memory[0xC2BB] = 0x18;
        pair.memory[0x0310] = 0xD6;
        pair.memory[0x0316] = 1;
        pair.memory[0x0318] = 0x0A;
        pair.memory[0x0319] = 0;
        pair.memory[0x031A] = 0x50;
        pair.memory[0x031B] = 0x80;
        pair.memory[0x0320] = 0xD8;
        pair.memory[0x0326] = 1;
        pair.memory[0x0328] = 1;
        pair.memory[0x0329] = 0x80;
        pair.memory[0x032A] = 0x80;
        pair.memory[0x032B] = 0xBF; // Reverse $9D77 frame adds one.
        BankSixFrameContext frame{};
        frame.gameplay_phase = 3;
        frame.fine_scroll = 8;
        RoomCodeZeroActionManager actions;
        SpriteMotionManager sprites;
        AudioSequenceManager audio;
        actions.import_legacy_state(pair);
        sprites.import_legacy_state(pair);
        audio.import_legacy_state(pair);
        expect(actions.supports_native_bank_six_objects(pair, 0, &frame));
        for (const std::uint8_t timer : {std::uint8_t{0x0B},
                                         std::uint8_t{0},
                                         std::uint8_t{0x0A}}) {
            MemoryBus no_draw = pair;
            no_draw.memory[0x0318] = timer;
            BankSixFrameContext no_draw_frame = frame;
            no_draw_frame.frame_counter = timer == 0x0A ? 1 : 0;
            RoomCodeZeroActionManager no_draw_actions;
            SpriteMotionManager no_draw_sprites;
            AudioSequenceManager no_draw_audio;
            no_draw_actions.import_legacy_state(no_draw);
            no_draw_sprites.import_legacy_state(no_draw);
            no_draw_audio.import_legacy_state(no_draw);
            expect(no_draw_actions.supports_native_bank_six_objects(
                no_draw, no_draw_frame.frame_counter, &no_draw_frame));
            expect(no_draw_actions.advance_bank_six_body(no_draw,
                no_draw_sprites, no_draw_audio, no_draw_frame) ==
                BankSixBodyResult::Complete);
            const std::uint16_t type_pointer = static_cast<std::uint16_t>(
                no_draw.memory[0xA82C] | (no_draw.memory[0xA82D] << 8));
            const std::uint8_t variant = static_cast<std::uint8_t>(
                no_draw.memory[0x0315] & 0x1F);
            const std::uint8_t projection_x = no_draw.memory[
                static_cast<std::uint16_t>(type_pointer + variant * 2)];
            expect(no_draw.memory[0x0320] == 0xD0 &&
                   no_draw.memory[0x032B] == 0xC0 &&
                   no_draw.memory[0x0108] == 0 &&
                   no_draw.memory[0x06E1] == 0x10 &&
                   no_draw.memory[0x0118] == projection_x);
        }
        MemoryBus below_gate = pair;
        below_gate.memory[0x032B] = 0xBE;
        RoomCodeZeroActionManager below_actions;
        below_actions.import_legacy_state(below_gate);
        expect(below_actions.supports_native_bank_six_objects(
            below_gate, 0, &frame));
        SpriteMotionManager below_sprites;
        AudioSequenceManager below_audio;
        below_sprites.import_legacy_state(below_gate);
        below_audio.import_legacy_state(below_gate);
        expect(below_actions.advance_bank_six_body(below_gate,
            below_sprites, below_audio, frame) == BankSixBodyResult::Complete);
        expect(below_gate.memory[0x0320] == 0xD8 &&
               below_gate.memory[0x032B] == 0xBF &&
               below_gate.memory[0x06E0] == 0);
        for (const bool transform : {false, true}) {
            MemoryBus random_gate = pair;
            random_gate.memory[0x032B] = 0x8F; // Reverse +1 reaches $90.
            random_gate.memory[0xC2BB] = append_child ? 0x18 :
                (transform ? 0 : 1);
            random_gate.memory[0xC2BC] = transform ? 0 : 1;
            RoomCodeZeroActionManager random_actions;
            SpriteMotionManager random_sprites;
            AudioSequenceManager random_audio;
            random_actions.import_legacy_state(random_gate);
            random_sprites.import_legacy_state(random_gate);
            random_audio.import_legacy_state(random_gate);
            expect(random_actions.supports_native_bank_six_objects(
                random_gate, 0, &frame));
            expect(random_actions.advance_bank_six_body(random_gate,
                random_sprites, random_audio, frame) ==
                BankSixBodyResult::Complete);
            const std::uint8_t expected_index = append_child ? 3 : 2;
            expect(random_gate.memory[0x0108] == expected_index &&
                   random_gate.memory[0x032B] == 0x90 &&
                   random_gate.memory[0x0320] ==
                       (transform ? 0xD0 : 0xD8));
            if (transform)
                expect(random_gate.memory[0x06E1] == 0x10 &&
                       random_gate.memory[0x0118] == expected_index);
            else
                expect(random_gate.memory[0x06E0] == 0);
        }
        expect(actions.advance_bank_six_body(pair, sprites, audio, frame) ==
            BankSixBodyResult::Complete);
        expect(pair.memory[0x0320] == 0xD0 &&
               pair.memory[0x032B] == 0xC0 &&
               pair.memory[0x06E1] == 0x10 &&
               pair.memory[0x0118] == (append_child ? 2 : 1) &&
               pair.memory[0x0108] == (append_child ? 2 : 1));
    }
}

void check_type_thirty_seven_handler(const char* path) {
    MemoryBus bus;
    load_bank_six(bus, path);
    load_fixed_bank(bus, path);
    expect(bus.memory[0xA5F5] == 0x20 && bus.memory[0xA618] == 0xA9 &&
           bus.memory[0xA621] == 5 && bus.memory[0xA636] == 0xA0);
    bus.memory[0x0000] = 0x10;
    bus.memory[0x0001] = 3;
    bus.memory[0x0301] = 1;
    bus.memory[0x0310] = 0x65;
    bus.memory[0x0318] = 1;
    bus.memory[0x0319] = 0;
    bus.memory[0x031A] = 0x40;
    bus.memory[0x031B] = 0x60;
    RoomCodeZeroActionManager actions;
    actions.import_legacy_state(bus);
    actions.advance_bank_six_type_thirty_seven_object(bus, 0, 0, 3, 3);
    expect(bus.memory[0x0310] == 0xE5 && bus.memory[0x0311] == 0x5F &&
           bus.memory[0x031B] == 0x5F && bus.memory[0x0318] == 0 &&
           bus.memory[0x031E] == 0 && bus.memory[0x0301] == 1);

    actions.advance_bank_six_type_thirty_seven_object(bus, 0, 0, 3, 0);
    expect(bus.memory[0x031E] == 1 && bus.memory[0x0318] == 0x17 &&
           bus.memory[0x031B] == 0x5F && bus.memory[0x0301] == 1);

    bus.memory[0x0318] = 0;
    bus.memory[0x031E] = 4;
    actions.import_legacy_state(bus);
    actions.advance_bank_six_type_thirty_seven_object(bus, 0, 0, 3, 0);
    expect(bus.memory[0x031E] == 0 && bus.memory[0x0318] == 0x10 &&
           bus.memory[0x0301] == 1 && actions.state().active_object_count == 1);
}

void check_type_twenty_five_handler(const char* path) {
    MemoryBus bus;
    load_bank_six(bus, path);
    load_fixed_bank(bus, path);
    expect(bus.memory[0x9E05] == 0x20 && bus.memory[0x9E75] == 0xA0 &&
           bus.memory[0x9EB1] == 0xAD && bus.memory[0x9E41] == 1);
    bus.memory[0x0000] = 0x10;
    bus.memory[0x0001] = 3;
    bus.memory[0x0301] = 1;
    bus.memory[0x0108] = 0;
    bus.memory[0xC2BA] = 0x10;
    bus.memory[0x0238] = 0x50;
    bus.memory[0x023B] = 0x70;
    bus.memory[0x0310] = 0x59;
    bus.memory[0x0311] = 0x50;
    bus.memory[0x0312] = 0x40;
    bus.memory[0x0318] = 0x31;
    bus.memory[0x0319] = 2;
    bus.memory[0x031A] = 0x40;
    bus.memory[0x031B] = 0x60;
    RoomCodeZeroActionManager actions;
    SpriteMotionManager sprites;
    AudioSequenceManager audio;
    actions.import_legacy_state(bus);
    sprites.import_legacy_state(bus);
    audio.import_legacy_state(bus);
    expect(actions.spawn_bank_six_type_twenty_five_projectile(
        bus, sprites, audio));
    expect(bus.memory[0x0301] == 2 && bus.memory[0x0320] == 0xDA &&
           bus.memory[0x032B] == 0x70 && bus.memory[0x032A] == 0x40 &&
           bus.memory[0x0329] == 0x12 && bus.memory[0x0328] == 0x3F &&
           bus.memory[0x032E] == 0 && bus.memory[0x0326] == 1 &&
           bus.memory[0x0108] == 1 && audio.state().saved_cpu_x == 1 &&
           audio.state().queue_count == 1 &&
           audio.state().queue_slots[0] == 0x36);

    MemoryBus alternate;
    load_fixed_bank(alternate, path);
    alternate.memory[0x0000] = 0x10;
    alternate.memory[0x0001] = 3;
    alternate.memory[0x0301] = 1;
    alternate.memory[0xC2BA] = 0;
    alternate.memory[0x0238] = 0x50;
    alternate.memory[0x0311] = 0x50;
    alternate.memory[0x0318] = 0x31;
    alternate.memory[0x0319] = 0x23;
    alternate.memory[0x031B] = 0x60;
    RoomCodeZeroActionManager alternate_actions;
    SpriteMotionManager alternate_sprites;
    AudioSequenceManager alternate_audio;
    alternate_actions.import_legacy_state(alternate);
    alternate_sprites.import_legacy_state(alternate);
    alternate_audio.import_legacy_state(alternate);
    expect(alternate_actions.spawn_bank_six_type_twenty_five_projectile(
        alternate, alternate_sprites, alternate_audio));
    expect(alternate.memory[0x0329] == 3 && alternate.memory[0x032B] == 0x60);

    MemoryBus gated;
    gated.memory[0x0000] = 0x10;
    gated.memory[0x0001] = 3;
    gated.memory[0x0301] = 14;
    gated.memory[0x0318] = 0x31;
    gated.memory[0x0311] = 0x50;
    gated.memory[0x0238] = 0x50;
    RoomCodeZeroActionManager gated_actions;
    SpriteMotionManager gated_sprites;
    AudioSequenceManager gated_audio;
    gated_actions.import_legacy_state(gated);
    gated_sprites.import_legacy_state(gated);
    gated_audio.import_legacy_state(gated);
    expect(!gated_actions.spawn_bank_six_type_twenty_five_projectile(
        gated, gated_sprites, gated_audio));
    gated.memory[0x0301] = 1;
    gated.memory[0x0311] = 0x68; // Exactly $18 from the player.
    gated_actions.import_legacy_state(gated);
    expect(!gated_actions.spawn_bank_six_type_twenty_five_projectile(
        gated, gated_sprites, gated_audio));
    gated.memory[0x0311] = 0x50;
    gated.memory[0x0318] = 0x30;
    gated_actions.import_legacy_state(gated);
    expect(!gated_actions.spawn_bank_six_type_twenty_five_projectile(
        gated, gated_sprites, gated_audio));

    MemoryBus full;
    load_bank_six(full, path);
    load_fixed_bank(full, path);
    full.memory[0x0000] = 0x10;
    full.memory[0x0001] = 3;
    full.memory[0x0301] = 1;
    full.memory[0xC2BA] = 0;
    full.memory[0x0238] = 0x50;
    full.memory[0x023B] = 0x70;
    full.memory[0x0310] = 0x59;
    full.memory[0x0311] = 0x50;
    full.memory[0x0312] = 0x40;
    full.memory[0x0318] = 0x32;
    full.memory[0x0319] = 0;
    full.memory[0x031A] = 0x40;
    full.memory[0x031B] = 0x50;
    RoomCodeZeroActionManager full_actions;
    SpriteMotionManager full_sprites;
    AudioSequenceManager full_audio;
    full_actions.import_legacy_state(full);
    full_sprites.import_legacy_state(full);
    full_audio.import_legacy_state(full);
    full_actions.advance_bank_six_type_twenty_five_object(
        full, full_sprites, full_audio, 0, 0, 3, 0);
    expect(full.memory[0x0310] == 0xD9 && full.memory[0x0318] == 0x31 &&
           full.memory[0x0301] == 2 && full.memory[0x0320] == 0xDA &&
           full.memory[0x0329] == 0x10 && full_audio.state().queue_count == 1);

    full.memory[0x0301] = 1;
    full.memory[0x0318] = 0;
    full.memory[0x031E] = 0;
    full_actions.import_legacy_state(full);
    full_sprites.import_legacy_state(full);
    full_audio.import_legacy_state(full);
    full_actions.advance_bank_six_type_twenty_five_object(
        full, full_sprites, full_audio, 0, 0, 3, 0);
    expect(full.memory[0x0319] == 0 && full.memory[0x031E] == 0 &&
           full.memory[0x0318] == 0x3E && full.memory[0x0301] == 1);
}

void check_type_twenty_nine_handler(const char* path) {
    MemoryBus bus;
    load_bank_six(bus, path);
    load_fixed_bank(bus, path);
    expect(bus.memory[0xA0C2] == 0x20 && bus.memory[0xA132] == 0xA0 &&
           bus.memory[0xA15D] == 0xAD && bus.memory[0xA106] == 1);
    bus.memory[0x0000] = 0x10;
    bus.memory[0x0001] = 3;
    bus.memory[0x0301] = 1;
    bus.memory[0xC2BA] = 0x20;
    bus.memory[0x0318] = 1;
    bus.memory[0x0319] = 0x13;
    bus.memory[0x031A] = 0xF8;
    bus.memory[0x031B] = 0x50;
    bus.memory[0x031E] = 1;
    RoomCodeZeroActionManager actions;
    SpriteMotionManager sprites;
    AudioSequenceManager audio;
    actions.import_legacy_state(bus);
    sprites.import_legacy_state(bus);
    audio.import_legacy_state(bus);
    expect(actions.spawn_bank_six_type_twenty_nine_projectile(
        bus, sprites, audio));
    expect(bus.memory[0x0301] == 2 && bus.memory[0x0320] == 0xDE &&
           bus.memory[0x0328] == 0x3F && bus.memory[0x032A] == 4 &&
           bus.memory[0x0329] == 0x64 && bus.memory[0x032B] == 0x4E &&
           bus.memory[0x032E] == 0 && bus.memory[0x0326] == 2 &&
           audio.state().queue_count == 1 &&
           audio.state().queue_slots[0] == 0x3F &&
           audio.state().saved_cpu_x == 1);

    MemoryBus left;
    load_fixed_bank(left, path);
    left.memory[0x0000] = 0x10;
    left.memory[0x0001] = 3;
    left.memory[0x0301] = 1;
    left.memory[0xC2BA] = 0x20;
    left.memory[0x0318] = 1;
    left.memory[0x0319] = 0x52;
    left.memory[0x031A] = 3;
    left.memory[0x031B] = 0x50;
    left.memory[0x031E] = 1;
    RoomCodeZeroActionManager left_actions;
    SpriteMotionManager left_sprites;
    AudioSequenceManager left_audio;
    left_actions.import_legacy_state(left);
    left_sprites.import_legacy_state(left);
    left_audio.import_legacy_state(left);
    expect(left_actions.spawn_bank_six_type_twenty_nine_projectile(
        left, left_sprites, left_audio));
    expect(left.memory[0x032A] == 0xFF && left.memory[0x0329] == 0x21 &&
           left.memory[0x032B] == 0x4E);

    MemoryBus gated;
    gated.memory[0x0000] = 0x10;
    gated.memory[0x0001] = 3;
    gated.memory[0x0301] = 10;
    gated.memory[0x0318] = 1;
    gated.memory[0x0319] = 0x10;
    gated.memory[0x031E] = 1;
    RoomCodeZeroActionManager gated_actions;
    SpriteMotionManager gated_sprites;
    AudioSequenceManager gated_audio;
    gated_actions.import_legacy_state(gated);
    gated_sprites.import_legacy_state(gated);
    gated_audio.import_legacy_state(gated);
    expect(!gated_actions.spawn_bank_six_type_twenty_nine_projectile(
        gated, gated_sprites, gated_audio));
    gated.memory[0x0301] = 1;
    gated.memory[0x0319] = 0;
    gated_actions.import_legacy_state(gated);
    expect(!gated_actions.spawn_bank_six_type_twenty_nine_projectile(
        gated, gated_sprites, gated_audio));
    gated.memory[0x0319] = 0x10;
    gated.memory[0x031E] = 0;
    gated_actions.import_legacy_state(gated);
    expect(!gated_actions.spawn_bank_six_type_twenty_nine_projectile(
        gated, gated_sprites, gated_audio));
    gated.memory[0x031E] = 1;
    gated.memory[0x0318] = 2;
    gated_actions.import_legacy_state(gated);
    expect(!gated_actions.spawn_bank_six_type_twenty_nine_projectile(
        gated, gated_sprites, gated_audio));

    MemoryBus full;
    load_bank_six(full, path);
    load_fixed_bank(full, path);
    full.memory[0x0000] = 0x10;
    full.memory[0x0001] = 3;
    full.memory[0x0301] = 1;
    full.memory[0xC2BA] = 0;
    full.memory[0x0310] = 0x5D;
    full.memory[0x0318] = 2;
    full.memory[0x0319] = 0x10;
    full.memory[0x031A] = 0x40;
    full.memory[0x031B] = 0x50;
    full.memory[0x031E] = 1;
    RoomCodeZeroActionManager full_actions;
    SpriteMotionManager full_sprites;
    AudioSequenceManager full_audio;
    full_actions.import_legacy_state(full);
    full_sprites.import_legacy_state(full);
    full_audio.import_legacy_state(full);
    full_actions.advance_bank_six_type_twenty_nine_object(
        full, full_sprites, full_audio, 0, 0, 3, 0);
    expect(full.memory[0x0310] == 0xDD && full.memory[0x0318] == 1 &&
           full.memory[0x031E] == 1 && full.memory[0x031A] == 0x3F &&
           full.memory[0x0301] == 2 && full.memory[0x0320] == 0xDE &&
           full.memory[0x032A] == 0x4B && full.memory[0x0329] == 0x40 &&
           full_audio.state().queue_count == 1);

    MemoryBus expired;
    load_bank_six(expired, path);
    load_fixed_bank(expired, path);
    expired.memory[0x0000] = 0x10;
    expired.memory[0x0001] = 3;
    expired.memory[0x0301] = 1;
    expired.memory[0xC2BA] = 0x20;
    expired.memory[0x0310] = 0x5D;
    expired.memory[0x0312] = 0x40;
    expired.memory[0x0318] = 0;
    expired.memory[0x0319] = 0;
    expired.memory[0x031A] = 0x40;
    expired.memory[0x031B] = 0x50;
    RoomCodeZeroActionManager expired_actions;
    SpriteMotionManager expired_sprites;
    AudioSequenceManager expired_audio;
    expired_actions.import_legacy_state(expired);
    expired_sprites.import_legacy_state(expired);
    expired_audio.import_legacy_state(expired);
    expired_actions.advance_bank_six_type_twenty_nine_object(
        expired, expired_sprites, expired_audio, 0, 0, 3, 0);
    expect(expired.memory[0x0319] == 0x60 && expired.memory[0x031E] == 0 &&
           expired.memory[0x0108] == 1 && expired.memory[0x0301] == 1 &&
           expired_audio.state().queue_count == 0);
}

void check_type_thirty_five_handler(const char* path) {
    MemoryBus bus;
    load_bank_six(bus, path);
    load_fixed_bank(bus, path);
    expect(bus.memory[0xA467] == 0x20 && bus.memory[0xA513] == 0xA0 &&
           bus.memory[0xA53E] == 0xAD && bus.memory[0xA4AB] == 2);
    bus.memory[0x0000] = 0x10;
    bus.memory[0x0001] = 3;
    bus.memory[0x0301] = 1;
    bus.memory[0xC2BA] = 0;
    bus.memory[0x0312] = 0x40;
    bus.memory[0x0315] = 3;
    bus.memory[0x0318] = 0x20;
    bus.memory[0x0319] = 2;
    bus.memory[0x031A] = 0xFD;
    bus.memory[0x031B] = 0xFC;
    RoomCodeZeroActionManager actions;
    SpriteMotionManager sprites;
    AudioSequenceManager audio;
    actions.import_legacy_state(bus);
    sprites.import_legacy_state(bus);
    audio.import_legacy_state(bus);
    expect(actions.spawn_bank_six_type_thirty_five_projectile(
        bus, sprites, audio));
    expect(bus.memory[0x0301] == 2 && bus.memory[0x0320] == 0xE4 &&
           bus.memory[0x0328] == 0x3F && bus.memory[0x0329] == 0x32 &&
           bus.memory[0x032A] == 3 && bus.memory[0x032B] == 2 &&
           bus.memory[0x032E] == 0 && bus.memory[0x0326] == 1 &&
           audio.state().queue_count == 1 &&
           audio.state().queue_slots[0] == 0x3F &&
           audio.state().saved_cpu_x == 1);

    MemoryBus gated;
    gated.memory[0x0000] = 0x10;
    gated.memory[0x0001] = 3;
    gated.memory[0x0301] = 12;
    gated.memory[0x0312] = 0x40;
    gated.memory[0x0318] = 0x20;
    RoomCodeZeroActionManager gated_actions;
    SpriteMotionManager gated_sprites;
    AudioSequenceManager gated_audio;
    gated_actions.import_legacy_state(gated);
    gated_sprites.import_legacy_state(gated);
    gated_audio.import_legacy_state(gated);
    expect(!gated_actions.spawn_bank_six_type_thirty_five_projectile(
        gated, gated_sprites, gated_audio));
    gated.memory[0x0301] = 1;
    gated.memory[0x0312] = 0x27;
    gated_actions.import_legacy_state(gated);
    expect(!gated_actions.spawn_bank_six_type_thirty_five_projectile(
        gated, gated_sprites, gated_audio));
    gated.memory[0x0312] = 0xC8;
    gated_actions.import_legacy_state(gated);
    expect(!gated_actions.spawn_bank_six_type_thirty_five_projectile(
        gated, gated_sprites, gated_audio));
    gated.memory[0x0312] = 0x40;
    gated.memory[0x0318] = 0x1F;
    gated_actions.import_legacy_state(gated);
    expect(!gated_actions.spawn_bank_six_type_thirty_five_projectile(
        gated, gated_sprites, gated_audio));
    gated.memory[0x0318] = 0x20;
    gated.memory[0xC2BA] = 1;
    gated_actions.import_legacy_state(gated);
    expect(!gated_actions.spawn_bank_six_type_thirty_five_projectile(
        gated, gated_sprites, gated_audio));
    expect(gated.memory[0x0108] == 1 && gated.memory[0x0301] == 1);

    MemoryBus full;
    load_bank_six(full, path);
    load_fixed_bank(full, path);
    full.memory[0x0000] = 0x10;
    full.memory[0x0001] = 3;
    full.memory[0x0301] = 1;
    full.memory[0xC2BA] = 0;
    full.memory[0x0310] = 0x63;
    full.memory[0x0315] = 3;
    full.memory[0x0318] = 0x21;
    full.memory[0x0319] = 0;
    full.memory[0x031A] = 0x40;
    full.memory[0x031B] = 0x50;
    RoomCodeZeroActionManager full_actions;
    SpriteMotionManager full_sprites;
    AudioSequenceManager full_audio;
    full_actions.import_legacy_state(full);
    full_sprites.import_legacy_state(full);
    full_audio.import_legacy_state(full);
    full_actions.advance_bank_six_type_thirty_five_object(
        full, full_sprites, full_audio, 0, 0, 3, 0);
    expect(full.memory[0x0310] == 0xE3 && full.memory[0x0318] == 0x20 &&
           full.memory[0x0301] == 2 && full.memory[0x0320] == 0xE4 &&
           full.memory[0x0329] == 0x30 && full.memory[0x032A] == 0x46 &&
           full.memory[0x032B] == 0x56 && full_audio.state().queue_count == 1);

    MemoryBus expired;
    load_bank_six(expired, path);
    load_fixed_bank(expired, path);
    expired.memory[0x0000] = 0x10;
    expired.memory[0x0001] = 3;
    expired.memory[0x0301] = 1;
    expired.memory[0xC2BA] = 0x20;
    expired.memory[0x0310] = 0x63;
    expired.memory[0x0312] = 0x40;
    expired.memory[0x0315] = 3;
    expired.memory[0x0318] = 0;
    expired.memory[0x0319] = 0;
    expired.memory[0x031A] = 0x40;
    expired.memory[0x031B] = 0x50;
    expired.memory[0x031E] = 1;
    RoomCodeZeroActionManager expired_actions;
    SpriteMotionManager expired_sprites;
    AudioSequenceManager expired_audio;
    expired_actions.import_legacy_state(expired);
    expired_sprites.import_legacy_state(expired);
    expired_audio.import_legacy_state(expired);
    expired_actions.advance_bank_six_type_thirty_five_object(
        expired, expired_sprites, expired_audio, 0, 0, 3, 0);
    expect(expired.memory[0x0319] == 0x60 && expired.memory[0x031E] == 0 &&
           expired.memory[0x0108] == 1 && expired.memory[0x0301] == 1 &&
           expired_audio.state().queue_count == 0);
}

void check_other_direct_handlers(const char* path) {
    struct Case {
        std::uint16_t handler;
        std::uint8_t type;
        std::uint8_t fine;
        std::uint8_t y;
        std::uint8_t variant;
    };
    constexpr std::array<Case, 6> cases{{
        {0x9F2D, 0x5A, 0x4A, 0x60, 7},
        {0xA099, 0x5C, 0x4C, 0x60, 7},
        {0xA1F7, 0x5E, 0x4E, 0x60, 0},
        {0xA44C, 0x62, 0x50, 0x60, 7},
        {0xA5B0, 0x64, 0x4C, 0x5F, 7},
        {0xA643, 0x67, 0x50, 0x60, 7}
    }};
    for (const Case& entry : cases) {
        MemoryBus bus;
        load_bank_six(bus, path);
        load_fixed_bank(bus, path);
        expect(bus.memory[entry.handler] == 0x20);
        bus.memory[0x0000] = 0x10;
        bus.memory[0x0001] = 3;
        bus.memory[0x0301] = 1;
        bus.memory[0x0310] = entry.type;
        bus.memory[0x0315] = 7;
        bus.memory[0x0318] = 1;
        bus.memory[0x0319] = 0;
        bus.memory[0x031A] = 0x50;
        bus.memory[0x031B] = 0x60;
        RoomCodeZeroActionManager actions;
        SpriteMotionManager sprites;
        actions.import_legacy_state(bus);
        sprites.import_legacy_state(bus);
        expect(actions.advance_bank_six_scripted_object(
            bus, sprites, entry.handler, 0, 0, 3, 0));
        expect(bus.memory[0x0310] == (entry.type | 0x80) &&
               bus.memory[0x0311] == entry.y &&
               bus.memory[0x0312] == entry.fine &&
               bus.memory[0x0315] == entry.variant &&
               bus.memory[0x0318] == 0 &&
               bus.memory[0x031A] == entry.fine &&
               bus.memory[0x031B] == entry.y &&
               bus.memory[0x031E] == 0 && bus.memory[0x0301] == 1);
    }
}

void check_cursor_scripted_handlers(const char* path) {
    struct Case {
        std::uint16_t handler;
        std::uint8_t type;
        std::uint8_t timer;
        std::uint8_t variant;
    };
    constexpr std::array<Case, 2> cases{{
        {0x9F56, 0x5B, 0x3E, 3},
        {0xA397, 0x60, 8, 2}
    }};
    for (const Case& entry : cases) {
        MemoryBus bus;
        load_bank_six(bus, path);
        load_fixed_bank(bus, path);
        expect(bus.memory[entry.handler] == 0x20);
        bus.memory[0x0000] = 0x10;
        bus.memory[0x0001] = 3;
        bus.memory[0x0301] = 1;
        bus.memory[0x0310] = entry.type;
        bus.memory[0x0318] = 0;
        bus.memory[0x0319] = 0;
        bus.memory[0x031A] = 0x40;
        bus.memory[0x031B] = 0x50;
        RoomCodeZeroActionManager actions;
        SpriteMotionManager sprites;
        actions.import_legacy_state(bus);
        sprites.import_legacy_state(bus);
        expect(actions.advance_bank_six_scripted_object(
            bus, sprites, entry.handler, 0, 0, 3, 0));
        expect(bus.memory[0x0310] == (entry.type | 0x80) &&
               bus.memory[0x0312] == 0x42 && bus.memory[0x0311] == 0x50 &&
               bus.memory[0x0315] == entry.variant &&
               bus.memory[0x0318] == entry.timer &&
               bus.memory[0x031E] == 1 && bus.memory[0x0301] == 1);
    }
}

void check_object_renderer(const char* path) {
    MemoryBus bus;
    load_bank_six(bus, path);
    load_fixed_bank(bus, path);
    expect(bus.memory[0xC309] == 0xAD && bus.memory[0xC355] == 0xA0 &&
           bus.memory[0xC3FC] == 0xA0 && bus.memory[0xA800] == 0x52 &&
           bus.memory[0xA852] == 0x70 && bus.memory[0xA971] == 0x92);
    bus.memory[0x0301] = 1;
    bus.memory[0x0310] = 0x80; // High-bit type zero selects $A800[0].
    bus.memory[0x0311] = 0x40;
    bus.memory[0x0312] = 0x80;
    bus.memory[0x0313] = 0x60;
    bus.memory[0x0314] = 2;
    bus.memory[0x0315] = 0;
    bus.memory[0x031F] = 0;
    RoomCodeZeroActionManager actions;
    actions.import_legacy_state(bus);
    bus.writes.clear();
    actions.render_bank_six_objects(bus, 0, 3);
    expect(bus.memory[0x031F] == 0x92 &&
           actions.state().object_packed_extent[0] == 0x92);
    expect(bus.memory[0x0260] == 0x40 && bus.memory[0x0261] == 0x78 &&
           bus.memory[0x0262] == 1 && bus.memory[0x0263] == 0x7C &&
           bus.memory[0x0264] == 0x40 && bus.memory[0x0265] == 0x7A &&
           bus.memory[0x0266] == 1 && bus.memory[0x0267] == 0x84 &&
           bus.memory[0x0268] == 0xF0);
    expect(bus.memory[0x0000] == 0x20 && bus.memory[0x0001] == 3 &&
           bus.memory[0x0002] == 0x72 && bus.memory[0x0003] == 0xA9 &&
           bus.memory[0x0004] == 0x60 && bus.memory[0x0005] == 2 &&
           bus.memory[0x0006] == 0x40 && bus.memory[0x0007] == 0x80 &&
           bus.memory[0x0008] == 0);
    expect(bus.writes[0].first == 0x0260 && bus.writes[0].second == 0xF0);
    MemoryBus snapshot;
    actions.export_legacy_state(snapshot);
    expect(snapshot.memory[0x0315] == 0 && snapshot.memory[0x031F] == 0x92);

    // A positive origin plus a negative sprite offset clips on sign
    // crossing. The X path overwrites Y with $F0 after tile/attribute.
    MemoryBus clipped;
    load_bank_six(clipped, path);
    load_fixed_bank(clipped, path);
    clipped.memory[0x0301] = 1;
    clipped.memory[0x0310] = 0x80;
    clipped.memory[0x0311] = 1;
    clipped.memory[0x0312] = 1;
    clipped.memory[0x0313] = 0x60;
    clipped.memory[0x0314] = 2;
    clipped.memory[0xA972] = 0xFE; // First sprite's negative Y offset.
    RoomCodeZeroActionManager clipped_actions;
    clipped_actions.import_legacy_state(clipped);
    clipped_actions.render_bank_six_objects(clipped, 0, 3);
    expect(clipped.memory[0x0260] == 0xF0 && clipped.memory[0x0261] == 0xF0 &&
           clipped.memory[0x0264] == 1 && clipped.memory[0x0265] == 0x7A);

    clipped.memory[0xA972] = 0; // Keep Y visible; first X offset remains $FC.
    clipped_actions.import_legacy_state(clipped);
    clipped_actions.render_bank_six_objects(clipped, 0, 3);
    expect(clipped.memory[0x0260] == 0xF0 && clipped.memory[0x0261] == 0x78 &&
           clipped.memory[0x0262] == 1 && clipped.memory[0x0263] == 0xF0 &&
           clipped.memory[0x0264] == 1 && clipped.memory[0x0267] == 5);

    clipped.memory[0x0311] = 0x40;
    clipped.memory[0x0312] = 0x80;
    clipped.memory[0xA972] = 0xE0; // $40 + $E0 = $120, Y remains visible.
    clipped_actions.import_legacy_state(clipped);
    clipped_actions.render_bank_six_objects(clipped, 0, 3);
    expect(clipped.memory[0x0260] == 0x20 && clipped.memory[0x0263] == 0x7D &&
           clipped.memory[0x0264] == 0x40 && clipped.memory[0x0267] == 0x84);

    MemoryBus idle;
    load_bank_six(idle, path);
    load_fixed_bank(idle, path);
    idle.memory[0x0301] = 1;
    idle.memory[0x0310] = 0; // Low-bit type does not use $C355.
    idle.memory[0x0313] = 0x60;
    idle.memory[0x0314] = 2;
    idle.memory[0x031F] = 0x44;
    RoomCodeZeroActionManager idle_actions;
    idle_actions.import_legacy_state(idle);
    idle_actions.render_bank_six_objects(idle, 0, 3);
    expect(idle.memory[0x0260] == 0xF0 && idle.memory[0x031F] == 0x44);
}

void check_spawn_cursors(const char* path) {
    MemoryBus bus;
    load_bank_six(bus, path);
    expect(bus.memory[0x80D8] == 0x20 && bus.memory[0x808E] == 0xA5 &&
           bus.memory[0xB502] == 0xA6 && bus.memory[0xB503] == 0xB5 &&
           bus.memory[0xB5AB] == 1 && bus.memory[0xB5AF] == 0x0F);
    RoomCodeZeroActionManager actions;
    actions.import_legacy_state(bus);
    bus.writes.clear();
    actions.refresh_bank_six_spawn_cursors(bus, 1, 0, 0);
    expect(actions.state().spawn_left_cursor == 0 &&
           actions.state().spawn_right_cursor == 12 &&
           bus.memory[0x0102] == 0 && bus.memory[0x0103] == 12 &&
           bus.memory[0x0000] == 0xA6 && bus.memory[0x0001] == 0xB5 &&
           bus.memory[0x0002] == 0x10);
    expect(bus.writes[0].first == 0 && bus.writes[0].second == 0xA6 &&
           bus.writes[1].first == 1 && bus.writes[1].second == 0xB5 &&
           bus.writes[2].first == 2 && bus.writes[2].second == 0 &&
           bus.writes[3].first == 2 && bus.writes[3].second == 0 &&
           bus.writes[4].first == 2 && bus.writes[4].second == 1);
    actions.refresh_bank_six_spawn_cursors(bus, 1, 1, 0);
    expect(actions.state().spawn_left_cursor == 8 &&
           actions.state().spawn_right_cursor == 16 &&
           bus.memory[0x0002] == 0x20);
    actions.refresh_bank_six_spawn_cursors(bus, 0, 0, 0);
    expect(actions.state().spawn_left_cursor == 0 &&
           actions.state().spawn_right_cursor == 4);
    MemoryBus snapshot;
    actions.export_legacy_state(snapshot);
    expect(snapshot.memory[0x0102] == 0 && snapshot.memory[0x0103] == 4);
}

void check_spawn_selection(const char* path) {
    MemoryBus bus;
    load_bank_six(bus, path);
    bus.memory[0x0102] = 4; // Room-one entry at $B5AA: type $0B, coord $01.
    bus.memory[0xB5AB] = 4; // Synthetic left-entry coordinate for fine scroll $40.
    RoomCodeZeroActionManager actions;
    actions.import_legacy_state(bus);
    bus.writes.clear();
    const auto spawn = actions.prepare_bank_six_spawn(
        bus, 1, 0, 0x40, 0x78, 3, 0x40);
    expect(spawn.has_value() && spawn->object_slot == 0 &&
           spawn->type_code == 0x0B && spawn->handler_address == 0x85FD);
    expect(actions.state().active_object_count == 1 &&
           bus.memory[0x0301] == 1 && bus.memory[0x0304] == 0xFD &&
           bus.memory[0x0305] == 0x85 && bus.memory[0x000A] == 0x10 &&
           bus.memory[0x000B] == 3 && bus.memory[0x0006] == 1 &&
           bus.memory[0x0008] == 0);
    MemoryBus saved;
    actions.export_legacy_state(saved);
    expect(saved.memory[0x0301] == 1 && saved.memory[0x0304] == 0xFD &&
           saved.memory[0x0305] == 0x85);

    bus.memory[0x0317] = 1; // Same marker already belongs to object zero.
    actions.import_legacy_state(bus);
    expect(!actions.prepare_bank_six_spawn(bus, 1, 0, 0x40, 0x78, 3, 0x40));
    expect(bus.memory[0x0301] == 1 && bus.memory[0x0004] == 0x17 &&
           bus.memory[0x0005] == 3);
    expect(!actions.prepare_bank_six_spawn(bus, 1, 0, 0x40, 0x78, 3, 0));

    MemoryBus edge;
    load_bank_six(edge, path);
    RoomCodeZeroActionManager edge_actions;
    edge_actions.import_legacy_state(edge);
    expect(!edge_actions.prepare_bank_six_spawn(edge, 1, 0, 0x11, 0x78, 3, 0x40));
    expect(edge.memory[0x0102] == 4 && edge.memory[0x0103] == 12 &&
           edge.memory[0x0301] == 0);

    MemoryBus forced_right;
    load_bank_six(forced_right, path);
    forced_right.memory[0x0103] = 8;
    forced_right.memory[0xB5AF] = 0x10; // Match the right edge for this branch.
    RoomCodeZeroActionManager right_actions;
    right_actions.import_legacy_state(forced_right);
    const auto right = right_actions.prepare_bank_six_spawn(
        forced_right, 1, 0, 0, 0x60, 4, 0);
    expect(right.has_value() && right->object_slot == 0 &&
           right->type_code == 0x0B && forced_right.memory[0x0008] == 1 &&
           forced_right.memory[0x0002] == 0x10);

    MemoryBus full;
    load_bank_six(full, path);
    full.memory[0x0102] = 4;
    full.memory[0xB5AB] = 4; // Synthetic left-entry coordinate for fine scroll $40.
    full.memory[0x0301] = 9;
    full.memory[0xB5AD] = 0; // Bypass duplicate scan, then hit $8117 cap.
    RoomCodeZeroActionManager full_actions;
    full_actions.import_legacy_state(full);
    expect(!full_actions.prepare_bank_six_spawn(full, 1, 0, 0x40, 0x78, 3, 0x40));
    expect(full_actions.state().active_object_count == 9 &&
           full.memory[0x0301] == 9);
}

void check_spawn_initializers(const char* path) {
    MemoryBus left;
    load_bank_six(left, path);
    load_fixed_bank(left, path);
    left.memory[0x0102] = 4;
    left.memory[0xB5AB] = 4; // Synthetic left-entry coordinate for fine scroll $40.
    RoomCodeZeroActionManager actions;
    SpriteMotionManager sprites;
    actions.import_legacy_state(left);
    sprites.import_legacy_state(left);
    const auto type_0b = actions.prepare_bank_six_spawn(
        left, 1, 0, 0x40, 0x78, 3, 0x40);
    expect(type_0b && type_0b->handler_address == 0x85FD);
    expect(actions.initialize_bank_six_spawn(left, sprites, *type_0b, 0, 0x40));
    expect(left.memory[0x0310] == 0xCB && left.memory[0x0317] == 1 &&
           left.memory[0x0318] == 1 && left.memory[0x0319] == 0x30 &&
           left.memory[0x031A] == 0x40 && left.memory[0x031B] == 0xA2 &&
           left.memory[0x031E] == 0 && left.memory[0x0108] == 1 &&
           sprites.state().random_index == 1);
    MemoryBus saved;
    actions.export_legacy_state(saved);
    expect(saved.memory[0x0310] == 0xCB && saved.memory[0x031A] == 0x40 &&
           saved.memory[0x031B] == 0xA2);

    MemoryBus right;
    load_bank_six(right, path);
    load_fixed_bank(right, path);
    right.memory[0x0103] = 8;
    right.memory[0xB5AF] = 0x10;
    actions.import_legacy_state(right);
    sprites.import_legacy_state(right);
    const auto right_spawn = actions.prepare_bank_six_spawn(
        right, 1, 0, 0, 0x60, 4, 0);
    expect(right_spawn && right_spawn->handler_address == 0x85FD);
    expect(actions.initialize_bank_six_spawn(right, sprites, *right_spawn, 0, 0));
    expect(right.memory[0x0310] == 0xCB && right.memory[0x0317] == 2 &&
           right.memory[0x0319] == 0x70 && right.memory[0x031A] == 0xFF &&
           right.memory[0x031B] == 0xA2 && right.memory[0x0008] == 0x40);

    MemoryBus zero;
    load_bank_six(zero, path);
    load_fixed_bank(zero, path);
    zero.memory[0x0102] = 16;
    zero.memory[0xB5B7] = 4; // Type-zero entry at room-one offset 16.
    actions.import_legacy_state(zero);
    sprites.import_legacy_state(zero);
    const auto type_zero = actions.prepare_bank_six_spawn(
        zero, 1, 0, 0x40, 0x78, 3, 0x40);
    expect(type_zero && type_zero->handler_address == 0x83A8);
    expect(actions.initialize_bank_six_spawn(zero, sprites, *type_zero, 0, 0x40));
    expect(zero.memory[0x0310] == 0xC0 && zero.memory[0x0317] == 0x83 &&
           zero.memory[0x0318] == 1 && zero.memory[0x0319] == 0 &&
           zero.memory[0x031A] == 0x40 && zero.memory[0x031B] == 0xA2 &&
           zero.memory[0x031E] == 2 && zero.memory[0x0108] == 1);

    MemoryBus zero_right;
    load_bank_six(zero_right, path);
    load_fixed_bank(zero_right, path);
    zero_right.memory[0x0103] = 16;
    zero_right.memory[0xB5B7] = 0x10;
    zero_right.memory[0x0108] = 0x1F;
    actions.import_legacy_state(zero_right);
    sprites.import_legacy_state(zero_right);
    const auto right_zero = actions.prepare_bank_six_spawn(
        zero_right, 1, 0, 0, 0x60, 4, 0);
    expect(right_zero && right_zero->handler_address == 0x83A8);
    expect(actions.initialize_bank_six_spawn(zero_right, sprites, *right_zero, 0, 0));
    expect(zero_right.memory[0x0310] == 0xC0 && zero_right.memory[0x0319] == 0x40 &&
           zero_right.memory[0x031A] == 0xFF && zero_right.memory[0x031E] == 2 &&
           zero_right.memory[0x0108] == 0 && sprites.state().random_index == 0);
}

void check_simple_spawn_handlers(const char* path) {
    for (const auto& choice : {
             std::array<std::uint16_t, 4>{2, 0x8417, 0xC2, 0x30},
             std::array<std::uint16_t, 4>{4, 0x8417, 0xC2, 0x30},
             std::array<std::uint16_t, 4>{3, 0x842A, 0xC3, 0x28},
             std::array<std::uint16_t, 4>{7, 0x851A, 0xC7, 0x3F}}) {
        MemoryBus bus;
        load_bank_six(bus, path);
        load_fixed_bank(bus, path);
        expect(bus.memory[0x8417] == 0x20 && bus.memory[0x842A] == 0x20 &&
               bus.memory[0x851A] == 0x20);
        bus.memory[0x0102] = 4;
        bus.memory[0xB5AB] = 4; // Synthetic left-entry coordinate for fine scroll $40.
        bus.memory[0xB5AA] = static_cast<std::uint8_t>(choice[0]);
        RoomCodeZeroActionManager actions;
        SpriteMotionManager sprites;
        actions.import_legacy_state(bus);
        sprites.import_legacy_state(bus);
        const auto spawn = actions.prepare_bank_six_spawn(
            bus, 1, 0, 0x40, 0x78, 3, 0x40);
        expect(spawn && spawn->handler_address == choice[1]);
        expect(actions.initialize_bank_six_spawn(bus, sprites, *spawn, 0, 0x40));
        expect(bus.memory[0x0310] == choice[2] && bus.memory[0x0318] == choice[3] &&
               bus.memory[0x0317] == 1 && bus.memory[0x0319] == 0 &&
               bus.memory[0x031A] == 0x40 && bus.memory[0x031B] == 0xA2 &&
               bus.memory[0x031E] == 0 && bus.memory[0x0108] == 0);
    }

    MemoryBus right;
    load_bank_six(right, path);
    right.memory[0x0103] = 8;
    right.memory[0xB5AE] = 3;
    right.memory[0xB5AF] = 0x10;
    RoomCodeZeroActionManager actions;
    SpriteMotionManager sprites;
    actions.import_legacy_state(right);
    sprites.import_legacy_state(right);
    const auto spawn = actions.prepare_bank_six_spawn(
        right, 1, 0, 0, 0x60, 4, 0);
    expect(spawn && spawn->handler_address == 0x842A);
    expect(actions.initialize_bank_six_spawn(right, sprites, *spawn, 0, 0));
    expect(right.memory[0x0310] == 0xC3 && right.memory[0x0318] == 0x28 &&
           right.memory[0x0319] == 0x40 && right.memory[0x031A] == 0xFF);
}

void check_type_thirty_five_spawn(const char* path) {
    for (bool from_right : {false, true}) {
        MemoryBus bus;
        load_bank_six(bus, path);
        load_fixed_bank(bus, path);
        expect(bus.memory[0x8158 + 35 * 2] == 0xCB &&
               bus.memory[0x8159 + 35 * 2] == 0x88 &&
               bus.memory[0x88CB] == 0x20);
        bus.memory[0x0301] = 1;
        bus.memory[0xB600] = 35;
        bus.memory[0xB602] = 0xA3;
        bus.memory[0xB603] = 0x5A;
        RoomCodeZeroActionManager actions;
        SpriteMotionManager sprites;
        actions.import_legacy_state(bus);
        sprites.import_legacy_state(bus);
        const BankSixSpawnDispatch spawn{0, 35, 0x88CB, 0xB600, 0,
                                         from_right};
        const std::uint8_t random_bits = bus.memory[0xC2BA] & 0x70;
        expect(actions.initialize_bank_six_spawn(bus, sprites, spawn,
                                                 0x12, 0x40, 0));
        expect(bus.memory[0x0310] == 0xE3 && bus.memory[0x0317] == 0x5A &&
               bus.memory[0x0318] == 0x0C &&
               bus.memory[0x0319] == static_cast<std::uint8_t>(
                   (from_right ? 0x13 : 0x12) | random_bits) &&
               bus.memory[0x031A] == (from_right ? 0x3F : 0x40) &&
               bus.memory[0x031B] == 0xA2 && bus.memory[0x031E] == 0 &&
               sprites.state().random_index == 1);
    }
}

void check_type_thirty_seven_spawn(const char* path) {
    for (bool from_right : {false, true}) {
        MemoryBus bus;
        load_bank_six(bus, path);
        expect(bus.memory[0x8158 + 37 * 2] == 0xE6 &&
               bus.memory[0x8159 + 37 * 2] == 0x88 &&
               bus.memory[0x88E6] == 0x20);
        bus.memory[0x0301] = 1;
        bus.memory[0xB602] = 0xA3;
        bus.memory[0xB603] = 0x5A;
        RoomCodeZeroActionManager actions;
        SpriteMotionManager sprites;
        actions.import_legacy_state(bus);
        sprites.import_legacy_state(bus);
        const BankSixSpawnDispatch spawn{0, 37, 0x88E6, 0xB600, 0,
                                         from_right};
        expect(actions.initialize_bank_six_spawn(bus, sprites, spawn,
                                                 0x12, 0x40, 0));
        expect(bus.memory[0x0310] == 0xE5 && bus.memory[0x0317] == 0x5A &&
               bus.memory[0x0318] == 0x0C &&
               bus.memory[0x0319] == (from_right ? 0x13 : 0x12) &&
               bus.memory[0x031A] == (from_right ? 0x3F : 0x40) &&
               bus.memory[0x031B] == 0xA2 && bus.memory[0x031E] == 0 &&
               sprites.state().random_index == 0);
    }
}

void check_fixed_timer_spawns(const char* path) {
    for (const auto& choice : {
             std::array<std::uint16_t, 3>{34, 0x88BB, 0xE2},
             std::array<std::uint16_t, 3>{39, 0x88F6, 0xE7}}) {
        for (bool from_right : {false, true}) {
            MemoryBus bus;
            load_bank_six(bus, path);
            expect(bus.memory[0x8158 + choice[0] * 2] ==
                   static_cast<std::uint8_t>(choice[1]) &&
                   bus.memory[0x8159 + choice[0] * 2] ==
                   static_cast<std::uint8_t>(choice[1] >> 8) &&
                   bus.memory[choice[1]] == (choice[0] == 39 ? 0xAD : 0x20));
            bus.memory[0x0301] = 1;
            bus.memory[0xB602] = 0xA3;
            bus.memory[0xB603] = 0x5A;
            RoomCodeZeroActionManager actions;
            SpriteMotionManager sprites;
            actions.import_legacy_state(bus);
            sprites.import_legacy_state(bus);
            const BankSixSpawnDispatch spawn{0,
                static_cast<std::uint8_t>(choice[0]), choice[1], 0xB600, 0,
                from_right};
            expect(actions.initialize_bank_six_spawn(bus, sprites, spawn,
                                                     0x12, 0x40, 0));
            expect(bus.memory[0x0310] == choice[2] &&
                   bus.memory[0x0317] == 0x5A &&
                   bus.memory[0x0318] == 0x3F &&
                   bus.memory[0x0319] == (from_right ? 0x13 : 0x12) &&
                   bus.memory[0x031A] == (from_right ? 0x3F : 0x40) &&
                   bus.memory[0x031B] == 0xA2 &&
                   sprites.state().random_index == 0);
        }
    }

    MemoryBus gated;
    load_bank_six(gated, path);
    gated.memory[0x0301] = 1;
    gated.memory[0x0138] = 1;
    gated.memory[0x0310] = 0xA5;
    RoomCodeZeroActionManager actions;
    SpriteMotionManager sprites;
    actions.import_legacy_state(gated);
    const BankSixSpawnDispatch spawn{0, 39, 0x88F6, 0xB600, 0, false};
    expect(actions.initialize_bank_six_spawn(gated, sprites, spawn,
                                             0x12, 0x40, 0));
    expect(actions.state().active_object_count == 0 &&
           gated.memory[0x0301] == 0 && gated.memory[0x0310] == 0xA5 &&
           sprites.state().random_index == 0);
}

void check_side_flag_spawns(const char* path) {
    for (const auto& choice : {
             std::array<std::uint16_t, 3>{27, 0x8858, 0xDB},
             std::array<std::uint16_t, 3>{29, 0x8880, 0xDD}}) {
        for (bool from_right : {false, true}) {
            MemoryBus bus;
            load_bank_six(bus, path);
            load_fixed_bank(bus, path);
            expect(bus.memory[0x8158 + choice[0] * 2] ==
                   static_cast<std::uint8_t>(choice[1]) &&
                   bus.memory[0x8159 + choice[0] * 2] ==
                   static_cast<std::uint8_t>(choice[1] >> 8) &&
                   bus.memory[choice[1]] == 0x20);
            bus.memory[0x0301] = 1;
            bus.memory[0x0008] = from_right ? 1 : 0;
            bus.memory[0xB602] = 0xA3;
            bus.memory[0xB603] = 0x5A;
            RoomCodeZeroActionManager actions;
            SpriteMotionManager sprites;
            actions.import_legacy_state(bus);
            sprites.import_legacy_state(bus);
            const BankSixSpawnDispatch spawn{0,
                static_cast<std::uint8_t>(choice[0]), choice[1], 0xB600, 0,
                from_right};
            const std::uint8_t side = from_right ?
                (choice[0] == 27 ? 0x20 : 0x10) : 0;
            const std::uint8_t random_bit = choice[0] == 27 ?
                static_cast<std::uint8_t>(bus.memory[0xC2BA] & 0x10) : 0;
            expect(actions.initialize_bank_six_spawn(bus, sprites, spawn,
                                                     0x12, 0x40, 0));
            expect(bus.memory[0x0310] == choice[2] &&
                   bus.memory[0x0317] == 0x5A &&
                   bus.memory[0x0318] == 0x20 &&
                   bus.memory[0x0319] == static_cast<std::uint8_t>(
                       (from_right ? 0x13 : 0x12) | side | random_bit) &&
                   bus.memory[0x031A] == (from_right ? 0x3F : 0x40) &&
                   bus.memory[0x031B] == 0xA2 &&
                   bus.memory[0x0008] == (choice[0] == 27 ? side :
                       (from_right ? 1 : 0)) &&
                   sprites.state().random_index == (choice[0] == 27 ? 1 : 0));
        }
    }
}

void check_type_thirty_one_spawn(const char* path) {
    for (bool from_right : {false, true}) {
        MemoryBus bus;
        load_bank_six(bus, path);
        load_fixed_bank(bus, path);
        expect(bus.memory[0x8158 + 31 * 2] == 0x9B &&
               bus.memory[0x8159 + 31 * 2] == 0x88 &&
               bus.memory[0x889B] == 0x20);
        bus.memory[0x0301] = 1;
        bus.memory[0x0008] = from_right ? 1 : 0;
        bus.memory[0xB602] = 0xA3;
        bus.memory[0xB603] = 0x5A;
        RoomCodeZeroActionManager actions;
        SpriteMotionManager sprites;
        AudioSequenceManager audio;
        actions.import_legacy_state(bus);
        sprites.import_legacy_state(bus);
        audio.import_legacy_state(bus);
        const BankSixSpawnDispatch spawn{0, 31, 0x889B, 0xB600, 0,
                                         from_right};
        expect(!actions.initialize_bank_six_spawn(bus, sprites, spawn,
                                                  0x12, 0x40, 0));
        expect(actions.initialize_bank_six_spawn(bus, sprites, spawn,
                                                 0x12, 0x40, 0, &audio));
        expect(bus.memory[0x0310] == 0xDF && bus.memory[0x0317] == 0x5A &&
               bus.memory[0x0318] == 8 &&
               bus.memory[0x0319] == static_cast<std::uint8_t>(
                   (from_right ? 0x13 : 0x12) |
                   (from_right ? 0x10 : 0)) &&
               bus.memory[0x031A] == (from_right ? 0x3F : 0x40) &&
               bus.memory[0x031B] == 0xA2 &&
               bus.memory[0x06E0] == 1 && bus.memory[0x06E1] == 0x32 &&
               bus.memory[0x0118] == 0x3E &&
               sprites.state().random_index == 0);
    }
}

void check_type_twenty_five_spawn(const char* path) {
    for (bool from_right : {false, true}) {
        MemoryBus bus;
        load_bank_six(bus, path);
        expect(bus.memory[0x8158 + 25 * 2] == 0x37 &&
               bus.memory[0x8159 + 25 * 2] == 0x88 &&
               bus.memory[0x8837] == 0x20);
        bus.memory[0x0301] = 1;
        bus.memory[0x0008] = from_right ? 1 : 0;
        bus.memory[0xB602] = 0xA3;
        bus.memory[0xB603] = 0x5A;
        RoomCodeZeroActionManager actions;
        SpriteMotionManager sprites;
        actions.import_legacy_state(bus);
        sprites.import_legacy_state(bus);
        const BankSixSpawnDispatch spawn{0, 25, 0x8837, 0xB600, 0,
                                         from_right};
        expect(actions.initialize_bank_six_spawn(bus, sprites, spawn,
                                                 0x12, 0x40, 0));
        expect(bus.memory[0x0310] == 0xD9 && bus.memory[0x0317] == 0x5A &&
               bus.memory[0x0318] == 0x0C &&
               bus.memory[0x0319] == static_cast<std::uint8_t>(
                   (from_right ? 0x13 : 0x12) |
                   (from_right ? 0x30 : 0x10)) &&
               bus.memory[0x031A] == (from_right ? 0x3F : 0x40) &&
               bus.memory[0x031B] == 0xA2 &&
               sprites.state().random_index == 0);
    }
}

void check_type_twenty_four_spawn(const char* path) {
    for (bool from_right : {false, true}) {
        for (std::uint8_t held : {std::uint8_t{0x40}, std::uint8_t{0x80}}) {
            MemoryBus bus;
            load_bank_six(bus, path);
            load_fixed_bank(bus, path);
            expect(bus.memory[0x8158 + 24 * 2] == 0x97 &&
                   bus.memory[0x8159 + 24 * 2] == 0x87 &&
                   bus.memory[0x8797] == 0xAD);
            bus.memory[0x0301] = 1;
            bus.memory[0x000A] = 0x10;
            bus.memory[0x0317] = 0xA5;
            bus.memory[0x031C] = 0x6B;
            RoomCodeZeroActionManager actions;
            SpriteMotionManager sprites;
            AudioSequenceManager audio;
            actions.import_legacy_state(bus);
            sprites.import_legacy_state(bus);
            audio.import_legacy_state(bus);
            const BankSixSpawnDispatch spawn{0, 24, 0x8797, 0xB600, 0,
                                             from_right};
            const std::uint8_t random_a = bus.memory[0xC2BA] & 0x70;
            const std::uint8_t random_b = bus.memory[0xC2BB] & 0x70;
            expect(actions.initialize_bank_six_spawn(bus, sprites, spawn,
                                                     0x12, 0x40, held, &audio));
            const std::uint16_t origin = from_right ? 0x133F : 0x1240;
            const std::uint16_t moved = static_cast<std::uint16_t>(
                origin + (held == 0x40 ? 0x50 : -0x60));
            const std::uint8_t coarse = static_cast<std::uint8_t>(moved >> 8);
            expect(bus.memory[0x0301] == 2 &&
                   bus.memory[0x0310] == 0xD8 && bus.memory[0x0320] == 0xD8 &&
                   bus.memory[0x0316] == 1 && bus.memory[0x0326] == 1 &&
                   bus.memory[0x0317] == 0xA5 && bus.memory[0x0327] == 0xA5 &&
                   bus.memory[0x0318] == 0x3F && bus.memory[0x0328] == 0x3F &&
                   bus.memory[0x0319] == static_cast<std::uint8_t>(coarse | random_a) &&
                   bus.memory[0x0329] == static_cast<std::uint8_t>(coarse | random_b) &&
                   bus.memory[0x031A] == static_cast<std::uint8_t>(moved) &&
                   bus.memory[0x032A] == static_cast<std::uint8_t>(moved) &&
                   bus.memory[0x031B] == 0x10 && bus.memory[0x032B] == 0x2D &&
                   bus.memory[0x031C] == 0x6B && bus.memory[0x032C] == 0x6B &&
                   bus.memory[0x0004] == 0x20 && bus.memory[0x0005] == 3 &&
                   bus.memory[0x06E1] == 0x3D && bus.memory[0x0118] == 2 &&
                   sprites.state().random_index == 2);
        }
    }

    for (const auto& rejection : {
             std::array<std::uint8_t, 2>{1, 0},
             std::array<std::uint8_t, 2>{13, 0x40}}) {
        MemoryBus bus;
        load_bank_six(bus, path);
        bus.memory[0x0301] = rejection[0];
        bus.memory[0x0310] = 0xA5;
        RoomCodeZeroActionManager actions;
        SpriteMotionManager sprites;
        AudioSequenceManager audio;
        actions.import_legacy_state(bus);
        const BankSixSpawnDispatch spawn{
            static_cast<std::uint8_t>(rejection[0] - 1), 24, 0x8797,
            0xB600, 0, false};
        expect(actions.initialize_bank_six_spawn(bus, sprites, spawn,
                                                 0x12, 0x40, rejection[1],
                                                 &audio));
        expect(bus.memory[0x0301] == rejection[0] - 1 &&
               bus.memory[0x0310] == 0xA5 &&
               sprites.state().random_index == 0);
    }
}

void check_type_six_spawn(const char* path) {
    for (bool from_right : {false, true}) {
        MemoryBus bus;
        load_bank_six(bus, path);
        load_fixed_bank(bus, path);
        expect(bus.memory[0x84EC] == 0x20 && bus.memory[0x84FC] == 0x20);
        const std::uint8_t cursor = from_right ? 8 : 4;
        bus.memory[from_right ? 0x0103 : 0x0102] = cursor;
        bus.memory[0xB5AB] = 4; // Synthetic coordinate for the left fine-$40 case.
        bus.memory[from_right ? 0xB5AE : 0xB5AA] = 6;
        if (from_right)
            bus.memory[0xB5AF] = 0x10;
        RoomCodeZeroActionManager actions;
        SpriteMotionManager sprites;
        actions.import_legacy_state(bus);
        sprites.import_legacy_state(bus);
        const auto spawn = actions.prepare_bank_six_spawn(bus, 1, 0,
            from_right ? 0 : 0x40, from_right ? 0x60 : 0x78,
            from_right ? 4 : 3, from_right ? 0 : 0x40);
        expect(spawn && spawn->handler_address == 0x84EC);
        expect(actions.initialize_bank_six_spawn(bus, sprites, *spawn, 0,
                                                 from_right ? 0 : 0x40));
        expect(bus.memory[0x0310] == 0xC6 && bus.memory[0x0318] == 0 &&
               bus.memory[0x0319] == (from_right ? 0x80 : 0) &&
               bus.memory[0x031A] == (from_right ? 0xFF : 0x40) &&
               bus.memory[0x031E] == 0 && bus.memory[0x0004] == 0 &&
               bus.memory[0x0108] == 2 && sprites.state().random_index == 2);
    }
}

void check_type_five_clone_spawn(const char* path) {
    for (bool two_clones : {false, true}) {
        MemoryBus bus;
        load_bank_six(bus, path);
        load_fixed_bank(bus, path);
        expect(bus.memory[0x843D] == 0xAD && bus.memory[0x84A5] == 0xB1);
        bus.memory[0x0102] = 4;
        bus.memory[0xB5AB] = 4; // Synthetic left-entry coordinate for fine scroll $40.
        bus.memory[0xB5AA] = 5;
        bus.memory[0x0108] = two_clones ? 1 : 0;
        bus.memory[0x0313] = 0x55; // Untouched timer is part of the clone.
        bus.memory[0x031C] = 0xCA;
        bus.memory[0x031D] = 0xCB;
        bus.memory[0x031F] = 0x69;
        RoomCodeZeroActionManager actions;
        SpriteMotionManager sprites;
        actions.import_legacy_state(bus);
        sprites.import_legacy_state(bus);
        const auto spawn = actions.prepare_bank_six_spawn(
            bus, 1, 0, 0x40, 0x78, 3, 0x40);
        expect(spawn && spawn->handler_address == 0x843D &&
               spawn->object_slot == 0);
        expect(actions.initialize_bank_six_spawn(bus, sprites, *spawn, 0, 0x40));
        expect(actions.state().active_object_count == (two_clones ? 3 : 2));
        expect(bus.memory[0x0301] == (two_clones ? 3 : 2));
        expect(bus.memory[0x0310] == 0xC5 && bus.memory[0x0316] == 1 &&
               bus.memory[0x0318] == 8 &&
               bus.memory[0x0319] == (two_clones ? 0 : 0x30));
        expect(bus.memory[0x0320] == 0xC5 && bus.memory[0x0323] == 0x55 &&
               bus.memory[0x0327] == 1 && bus.memory[0x0328] == 8 &&
               bus.memory[0x032B] == 0xBF && bus.memory[0x032C] == 0xCA &&
               bus.memory[0x032D] == 0xCB && bus.memory[0x032F] == 0x69 &&
               bus.memory[0x032E] == (two_clones ? 3 : 1));
        if (two_clones)
            expect(bus.memory[0x0330] == 0xC5 && bus.memory[0x033B] == 0xDC &&
                   bus.memory[0x033C] == 0xCA && bus.memory[0x033D] == 0xCB &&
                   bus.memory[0x033E] == 1);
        expect(bus.memory[0x0108] == (two_clones ? 5 : 3));
        expect(bus.memory[0x000C] == 0x20 &&
               bus.memory[0x000E] == (two_clones ? 0x30 : 0x20) &&
               bus.memory[0x000D] == 3 && bus.memory[0x000F] == 3);
        MemoryBus saved;
        actions.export_legacy_state(saved);
        expect(saved.memory[0x032C] == 0xCA && saved.memory[0x032D] == 0xCB &&
               saved.memory[0x032B] == 0xBF);
    }

    MemoryBus capped;
    load_bank_six(capped, path);
    capped.memory[0x0102] = 4;
    capped.memory[0xB5AB] = 4; // Synthetic left-entry coordinate for fine scroll $40.
    capped.memory[0xB5AA] = 5;
    capped.memory[0x0301] = 7;
    capped.memory[0x0380] = 0xAA;
    RoomCodeZeroActionManager actions;
    SpriteMotionManager sprites;
    actions.import_legacy_state(capped);
    sprites.import_legacy_state(capped);
    const auto spawn = actions.prepare_bank_six_spawn(
        capped, 1, 0, 0x40, 0x78, 3, 0x40);
    expect(spawn && spawn->object_slot == 7 && spawn->handler_address == 0x843D);
    expect(actions.initialize_bank_six_spawn(capped, sprites, *spawn, 0, 0x40));
    expect(actions.state().active_object_count == 7 && capped.memory[0x0301] == 7 &&
           capped.memory[0x0380] == 0xAA && capped.memory[0x0108] == 0);
}

void check_type_nine_spawn(const char* path) {
    for (bool table_variant : {false, true}) {
        MemoryBus bus;
        load_bank_six(bus, path);
        load_fixed_bank(bus, path);
        expect(bus.memory[0x852A] == 0xAD && bus.memory[0x863C] == 0x20);
        bus.memory[0x0102] = 4;
        bus.memory[0xB5AB] = 4; // Synthetic left-entry coordinate for fine scroll $40.
        bus.memory[0xB5AA] = 9;
        bus.memory[0x0108] = table_variant ? 1 : 0;
        bus.memory[0x0238] = 0x20;
        RoomCodeZeroActionManager actions;
        SpriteMotionManager sprites;
        actions.import_legacy_state(bus);
        sprites.import_legacy_state(bus);
        const auto spawn = actions.prepare_bank_six_spawn(
            bus, 1, 0, 0x40, 0x78, 3, 0x40);
        expect(spawn && spawn->handler_address == 0x852A);
        expect(actions.initialize_bank_six_spawn(bus, sprites, *spawn,
                                                 0, 0x40, 0x40));
        expect(bus.memory[0x0310] == 0xC9 && bus.memory[0x0318] == 0x18 &&
               bus.memory[0x0319] == (table_variant ? 1 : 0x31) &&
               bus.memory[0x031A] == 0x3F &&
               bus.memory[0x031B] == (table_variant ? 0x50 : 0x18) &&
               bus.memory[0x031E] == (table_variant ? 3 : 0) &&
               bus.memory[0x0108] == (table_variant ? 3 : 2));
    }

    MemoryBus no_direction;
    load_bank_six(no_direction, path);
    no_direction.memory[0x0103] = 8;
    no_direction.memory[0xB5AE] = 9;
    no_direction.memory[0xB5AF] = 0x10;
    RoomCodeZeroActionManager actions;
    SpriteMotionManager sprites;
    actions.import_legacy_state(no_direction);
    sprites.import_legacy_state(no_direction);
    const auto spawn = actions.prepare_bank_six_spawn(
        no_direction, 1, 0, 0, 0x60, 4, 0);
    expect(spawn && spawn->handler_address == 0x852A);
    expect(actions.initialize_bank_six_spawn(no_direction, sprites, *spawn,
                                             0, 0, 0));
    expect(actions.state().active_object_count == 1 &&
           no_direction.memory[0x0310] == 0 && no_direction.memory[0x0108] == 0);

    MemoryBus right;
    load_bank_six(right, path);
    load_fixed_bank(right, path);
    right.memory[0x0103] = 8;
    right.memory[0xB5AE] = 9;
    right.memory[0xB5AF] = 0x10;
    right.memory[0x0238] = 0x80;
    actions.import_legacy_state(right);
    sprites.import_legacy_state(right);
    const auto right_spawn = actions.prepare_bank_six_spawn(
        right, 1, 0, 0, 0x60, 4, 0x80);
    expect(right_spawn && right_spawn->handler_address == 0x852A &&
           right_spawn->from_right);
    expect(actions.initialize_bank_six_spawn(right, sprites, *right_spawn,
                                             0, 0, 0x80));
    expect(right.memory[0x0310] == 0xC9 && right.memory[0x0319] == 0x70 &&
           right.memory[0x031A] == 0 && right.memory[0x031B] == 0x68 &&
           right.memory[0x0004] == 0x40);
}

void check_type_ten_clone_spawn(const char* path) {
    MemoryBus bus;
    load_bank_six(bus, path);
    load_fixed_bank(bus, path);
    expect(bus.memory[0x8591] == 0xAD && bus.memory[0x85EB] == 0x24);
    bus.memory[0x0102] = 4;
    bus.memory[0xB5AB] = 4; // Synthetic left-entry coordinate for fine scroll $40.
    bus.memory[0xB5AA] = 10;
    bus.memory[0x031C] = 0xA7;
    bus.memory[0x031D] = 0xB8;
    RoomCodeZeroActionManager actions;
    SpriteMotionManager sprites;
    actions.import_legacy_state(bus);
    sprites.import_legacy_state(bus);
    const auto spawn = actions.prepare_bank_six_spawn(
        bus, 1, 0, 0x40, 0x78, 3, 0x40);
    expect(spawn && spawn->handler_address == 0x8591);
    expect(actions.initialize_bank_six_spawn(bus, sprites, *spawn,
                                             0, 0x40, 0x40));
    expect(actions.state().active_object_count == 3 && bus.memory[0x0301] == 3 &&
           bus.memory[0x0310] == 0xCA && bus.memory[0x0316] == 1 &&
           bus.memory[0x0317] == 1 && bus.memory[0x0318] == 0x28 &&
           bus.memory[0x0319] == 1 && bus.memory[0x031A] == 0x3F &&
           bus.memory[0x031B] == 0x84 && bus.memory[0x031E] == 0);
    expect(bus.memory[0x0320] == 0xCA && bus.memory[0x032B] == 0xA1 &&
           bus.memory[0x032C] == 0xA7 && bus.memory[0x032D] == 0xB8 &&
           bus.memory[0x032E] == 3 && bus.memory[0x0330] == 0xCA &&
           bus.memory[0x033B] == 0xBE && bus.memory[0x033E] == 1 &&
           bus.memory[0x0108] == 5);
    expect(bus.memory[0x000C] == 0x20 && bus.memory[0x000E] == 0x30);

    MemoryBus capped;
    load_bank_six(capped, path);
    capped.memory[0x0102] = 4;
    capped.memory[0xB5AB] = 4; // Synthetic left-entry coordinate for fine scroll $40.
    capped.memory[0xB5AA] = 10;
    capped.memory[0x0301] = 6;
    actions.import_legacy_state(capped);
    sprites.import_legacy_state(capped);
    const auto full = actions.prepare_bank_six_spawn(
        capped, 1, 0, 0x40, 0x78, 3, 0x40);
    expect(full && full->object_slot == 6);
    expect(actions.initialize_bank_six_spawn(capped, sprites, *full,
                                             0, 0x40, 0x40));
    expect(actions.state().active_object_count == 6 && capped.memory[0x0301] == 6 &&
           capped.memory[0x0108] == 0);

    MemoryBus no_direction;
    load_bank_six(no_direction, path);
    no_direction.memory[0x0103] = 8;
    no_direction.memory[0xB5AE] = 10;
    no_direction.memory[0xB5AF] = 0x10;
    actions.import_legacy_state(no_direction);
    sprites.import_legacy_state(no_direction);
    const auto forced = actions.prepare_bank_six_spawn(
        no_direction, 1, 0, 0, 0x60, 4, 0);
    expect(forced && forced->handler_address == 0x8591);
    expect(actions.initialize_bank_six_spawn(no_direction, sprites, *forced,
                                             0, 0, 0));
    expect(actions.state().active_object_count == 0 &&
           no_direction.memory[0x0301] == 0 &&
           no_direction.memory[0x0108] == 0);

    MemoryBus right;
    load_bank_six(right, path);
    load_fixed_bank(right, path);
    right.memory[0x0103] = 8;
    right.memory[0xB5AE] = 10;
    right.memory[0xB5AF] = 0x10;
    right.memory[0x0108] = 7; // Third random byte is even: one clone.
    actions.import_legacy_state(right);
    sprites.import_legacy_state(right);
    const auto right_spawn = actions.prepare_bank_six_spawn(
        right, 1, 0, 0, 0x60, 4, 0x80);
    expect(right_spawn && right_spawn->handler_address == 0x8591 &&
           right_spawn->from_right);
    expect(actions.initialize_bank_six_spawn(right, sprites, *right_spawn,
                                             0, 0, 0x80));
    expect(actions.state().active_object_count == 2 &&
           right.memory[0x0310] == 0xCA && right.memory[0x0317] == 2 &&
           right.memory[0x0319] == 0x60 && right.memory[0x031A] == 0 &&
           right.memory[0x031B] == 0x74 && right.memory[0x0320] == 0xCA &&
           right.memory[0x032B] == 0x91 && right.memory[0x032E] == 0 &&
           right.memory[0x0108] == 11);
    expect(right.memory[0x000C] == 0x20 && right.memory[0x000E] == 0x20);
}

void check_type_twelve_spawn(const char* path) {
    for (bool from_right : {false, true}) {
        MemoryBus bus;
        load_bank_six(bus, path);
        load_fixed_bank(bus, path);
        expect(bus.memory[0x8621] == 0x20 && bus.memory[0x863C] == 0x20);
        bus.memory[from_right ? 0x0103 : 0x0102] = from_right ? 8 : 4;
        bus.memory[0xB5AB] = 4; // Synthetic coordinate for the left fine-$40 case.
        bus.memory[from_right ? 0xB5AE : 0xB5AA] = 12;
        if (from_right)
            bus.memory[0xB5AF] = 0x10;
        bus.memory[0x0238] = 0x20;
        bus.memory[0x0108] = from_right ? 1 : 0;
        RoomCodeZeroActionManager actions;
        SpriteMotionManager sprites;
        AudioSequenceManager audio;
        actions.import_legacy_state(bus);
        sprites.import_legacy_state(bus);
        audio.import_legacy_state(bus);
        const auto spawn = actions.prepare_bank_six_spawn(bus, 1, 0,
            from_right ? 0 : 0x40, from_right ? 0x60 : 0x78,
            from_right ? 4 : 3, from_right ? 0 : 0x40);
        expect(spawn && spawn->handler_address == 0x8621);
        expect(actions.initialize_bank_six_spawn(bus, sprites, *spawn, 0,
            from_right ? 0 : 0x40, from_right ? 0 : 0x40, &audio));
        expect(bus.memory[0x0310] == 0xCC && bus.memory[0x0318] == 6 &&
               bus.memory[0x0319] == (from_right ? 0x60 : 0) &&
               bus.memory[0x031A] == (from_right ? 0xFF : 0x40) &&
               bus.memory[0x031B] == (from_right ? 0x18 : 0x38) &&
               bus.memory[0x0108] == (from_right ? 3 : 2));
        expect(audio.state().queue_count == 1 &&
               audio.state().queue_slots[0] == 0x16 &&
               audio.state().saved_cpu_x == (from_right ? 3 : 2) &&
               bus.memory[0x06E0] == 1 && bus.memory[0x06E1] == 0x16);
    }
}

void check_type_fourteen_spawn(const char* path) {
    for (bool from_right : {false, true}) {
        MemoryBus bus;
        load_bank_six(bus, path);
        load_fixed_bank(bus, path);
        expect(bus.memory[0x8668] == 0xA5 && bus.memory[0x86BA] == 0xA0);
        bus.memory[from_right ? 0x0103 : 0x0102] = from_right ? 8 : 4;
        bus.memory[0xB5AB] = 4; // Synthetic coordinate for the left fine-$40 case.
        bus.memory[from_right ? 0xB5AE : 0xB5AA] = 14;
        if (from_right)
            bus.memory[0xB5AF] = 0x10;
        bus.memory[0x0238] = from_right ? 0x80 : 0x20;
        bus.memory[0x0108] = from_right ? 1 : 0;
        RoomCodeZeroActionManager actions;
        SpriteMotionManager sprites;
        AudioSequenceManager audio;
        actions.import_legacy_state(bus);
        sprites.import_legacy_state(bus);
        audio.import_legacy_state(bus);
        const auto spawn = actions.prepare_bank_six_spawn(bus, 1, 0,
            from_right ? 0 : 0x40, from_right ? 0x60 : 0x78,
            from_right ? 4 : 3, from_right ? 0 : 0x40);
        expect(spawn && spawn->handler_address == 0x8668);
        expect(actions.initialize_bank_six_spawn(bus, sprites, *spawn, 0,
            from_right ? 0 : 0x40, from_right ? 0 : 0x40, &audio, 0));
        expect(bus.memory[0x0310] == 0xCE && bus.memory[0x0315] ==
               (from_right ? 0 : 15) && bus.memory[0x0318] == 2 && // $C1F8 shifts four times.
               bus.memory[0x0319] == (from_right ? 0 : 0xFF) &&
               bus.memory[0x031A] == (from_right ? 3 : 0x44) &&
               bus.memory[0x031B] == (from_right ? 0x89 : 0x59));
        expect(audio.state().queue_count == 1 &&
               audio.state().queue_slots[0] == 0x33 &&
               audio.state().saved_cpu_x == (from_right ? 2 : 1));
    }

    MemoryBus odd;
    load_bank_six(odd, path);
    odd.memory[0x0102] = 4;
    odd.memory[0xB5AB] = 4; // Synthetic left-entry coordinate for fine scroll $40.
    odd.memory[0xB5AA] = 14;
    odd.memory[0x0310] = 0x55;
    RoomCodeZeroActionManager actions;
    SpriteMotionManager sprites;
    AudioSequenceManager audio;
    actions.import_legacy_state(odd);
    sprites.import_legacy_state(odd);
    audio.import_legacy_state(odd);
    const auto spawn = actions.prepare_bank_six_spawn(
        odd, 1, 0, 0x40, 0x78, 3, 0x40);
    expect(spawn && spawn->handler_address == 0x8668);
    expect(actions.initialize_bank_six_spawn(odd, sprites, *spawn,
                                             0, 0x40, 0x40, &audio, 1));
    expect(actions.state().active_object_count == 1 && odd.memory[0x0310] == 0x55 &&
           odd.memory[0x0108] == 0 && audio.state().queue_count == 0);
}

void check_type_twenty_two_spawn(const char* path) {
    for (bool from_right : {false, true}) {
        MemoryBus bus;
        load_bank_six(bus, path);
        expect(bus.memory[0x877B] == 0xA5 && bus.memory[0x8781] == 0x20);
        bus.memory[from_right ? 0x0103 : 0x0102] = from_right ? 8 : 4;
        bus.memory[0xB5AB] = 4; // Synthetic coordinate for the left fine-$40 case.
        bus.memory[from_right ? 0xB5AE : 0xB5AA] = 22;
        if (from_right)
            bus.memory[0xB5AF] = 0x10;
        RoomCodeZeroActionManager actions;
        SpriteMotionManager sprites;
        actions.import_legacy_state(bus);
        sprites.import_legacy_state(bus);
        const auto spawn = actions.prepare_bank_six_spawn(bus, 1, 0,
            from_right ? 0 : 0x40, from_right ? 0x60 : 0x78,
            from_right ? 4 : 3, from_right ? 0 : 0x40);
        expect(spawn && spawn->handler_address == 0x877B);
        expect(actions.initialize_bank_six_spawn(bus, sprites, *spawn, 0,
            from_right ? 0 : 0x40, from_right ? 0 : 0x40, nullptr, 0));
        expect(bus.memory[0x0310] == 0xD6 && bus.memory[0x0318] == 0x3F &&
               bus.memory[0x0319] == 0 &&
               bus.memory[0x031A] == (from_right ? 0xFF : 0x40) &&
               bus.memory[0x031B] == 0xC8 && bus.memory[0x0108] == 0);
    }

    MemoryBus odd;
    load_bank_six(odd, path);
    odd.memory[0x0102] = 4;
    odd.memory[0xB5AB] = 4; // Synthetic left-entry coordinate for fine scroll $40.
    odd.memory[0xB5AA] = 22;
    odd.memory[0x0310] = 0x55;
    RoomCodeZeroActionManager actions;
    SpriteMotionManager sprites;
    actions.import_legacy_state(odd);
    sprites.import_legacy_state(odd);
    const auto spawn = actions.prepare_bank_six_spawn(
        odd, 1, 0, 0x40, 0x78, 3, 0x40);
    expect(spawn && spawn->handler_address == 0x877B);
    expect(actions.initialize_bank_six_spawn(odd, sprites, *spawn,
                                             0, 0x40, 0x40, nullptr, 1));
    expect(actions.state().active_object_count == 1 && odd.memory[0x0310] == 0x55);
}

void check_type_seventeen_spawn(const char* path) {
    for (bool from_right : {false, true}) {
        MemoryBus bus;
        load_bank_six(bus, path);
        expect(bus.memory[0x8708] == 0xA5 && bus.memory[0x8756] == 0xA9);
        bus.memory[from_right ? 0x0103 : 0x0102] = from_right ? 8 : 4;
        bus.memory[0xB5AB] = 4; // Synthetic coordinate for the left fine-$40 case.
        bus.memory[from_right ? 0xB5AE : 0xB5AA] = 17;
        if (from_right)
            bus.memory[0xB5AF] = 0x10;
        bus.memory[0x0238] = 0x65;
        bus.memory[0x0328] = 0xA4; // Satellite byte eight is untouched.
        RoomCodeZeroActionManager actions;
        SpriteMotionManager sprites;
        actions.import_legacy_state(bus);
        sprites.import_legacy_state(bus);
        const auto spawn = actions.prepare_bank_six_spawn(bus, 1, 0,
            from_right ? 0 : 0x40, from_right ? 0x60 : 0x78,
            from_right ? 4 : 3, from_right ? 0 : 0x40);
        expect(spawn && spawn->handler_address == 0x8708);
        expect(actions.initialize_bank_six_spawn(bus, sprites, *spawn, 0,
            from_right ? 0 : 0x40, from_right ? 0 : 0x40, nullptr, 1));
        expect(actions.state().active_object_count == 5 && bus.memory[0x0301] == 5 &&
               bus.memory[0x0310] == 0x51 && bus.memory[0x0318] == 0x3F &&
               bus.memory[0x0319] == (from_right ? 1 : 0) &&
               bus.memory[0x031A] == (from_right ? 0x17 : 0x58) &&
               bus.memory[0x031B] == 0x65);
        for (std::uint16_t satellite : {0x0320, 0x0330, 0x0340, 0x0350})
            expect(bus.memory[satellite] == 0x52 &&
                   bus.memory[satellite + 6] == 0x0F);
        expect(bus.memory[0x0328] == 0xA4 && bus.memory[0x0108] == 0);
        std::vector<std::uint8_t> counts;
        for (const auto& write : bus.writes)
            if (write.first == 0x0301)
                counts.push_back(write.second);
        expect(counts == std::vector<std::uint8_t>({1, 2, 3, 4, 5}));
    }

    for (const auto& gate : {std::array<std::uint8_t, 2>{0, 0},
                             std::array<std::uint8_t, 2>{8, 1}}) {
        MemoryBus bus;
        load_bank_six(bus, path);
        bus.memory[0x0102] = 4;
        bus.memory[0xB5AB] = 4; // Synthetic left-entry coordinate for fine scroll $40.
        bus.memory[0xB5AA] = 17;
        bus.memory[0x0301] = gate[0];
        RoomCodeZeroActionManager actions;
        SpriteMotionManager sprites;
        actions.import_legacy_state(bus);
        sprites.import_legacy_state(bus);
        const auto spawn = actions.prepare_bank_six_spawn(
            bus, 1, 0, 0x40, 0x78, 3, 0x40);
        expect(spawn && spawn->handler_address == 0x8708);
        expect(actions.initialize_bank_six_spawn(bus, sprites, *spawn,
                                                 0, 0x40, 0x40, nullptr, gate[1]));
        expect(actions.state().active_object_count == gate[0] &&
               bus.memory[0x0301] == gate[0] &&
               bus.memory[static_cast<std::uint16_t>(0x0310 + gate[0] * 16)] == 0);
    }

    MemoryBus carry;
    load_bank_six(carry, path);
    carry.memory[0x0103] = 8;
    carry.memory[0xB5AE] = 17;
    carry.memory[0xB5AF] = 4; // Wrapped coarse page plus fine $40 >> 4.
    RoomCodeZeroActionManager actions;
    SpriteMotionManager sprites;
    actions.import_legacy_state(carry);
    sprites.import_legacy_state(carry);
    const auto spawn = actions.prepare_bank_six_spawn(
        carry, 1, 0xFF, 0x40, 0x60, 4, 0);
    expect(spawn && spawn->handler_address == 0x8708);
    expect(actions.initialize_bank_six_spawn(carry, sprites, *spawn,
                                             0xFF, 0x40, 0, nullptr, 1));
    expect(carry.memory[0x0319] == 0 && carry.memory[0x031A] == 0x58);
}
void check_composed_bank_six_body(const char* path) {
    RoomCodeZeroActionManager dispatch_gate;
    MemoryBus single_object_rom;
    load_bank_six(single_object_rom, path);
    expect(dispatch_gate.supports_native_bank_six_objects(single_object_rom, 0));
    RoomCodeZeroActionState gate_state = dispatch_gate.state();
    gate_state.active_object_count = 1;
    gate_state.object_type_codes[0] = 0x72; // Masked type $32 is skipped.
    gate_state.object_damage_bytes[0] = 1;
    dispatch_gate.restore(gate_state);
    expect(dispatch_gate.supports_native_bank_six_objects(single_object_rom, 0));
    gate_state.object_damage_bytes[0] = 0; // $82F5 makes type $D0 before dispatch.
    dispatch_gate.restore(gate_state);
    expect(dispatch_gate.supports_native_bank_six_objects(single_object_rom, 0));
    gate_state.object_damage_bytes[0] = 1;
    gate_state.object_type_codes[0] = 0xD8; // Masked type $18 dispatches.
    dispatch_gate.restore(gate_state);
    expect(dispatch_gate.supports_native_bank_six_objects(single_object_rom, 0));
    gate_state.object_type_codes[0] = 0x52; // Type $12 selects $9C1E.
    dispatch_gate.restore(gate_state);
    expect(dispatch_gate.supports_native_bank_six_objects(single_object_rom, 0));
    gate_state.object_type_codes[0] = 0xD6; // $9C2E can fire on even frames.
    dispatch_gate.restore(gate_state);
    expect(dispatch_gate.supports_native_bank_six_objects(single_object_rom, 0));
    expect(dispatch_gate.supports_native_bank_six_objects(single_object_rom, 1));
    expect(dispatch_gate.supports_native_bank_six_objects(single_object_rom, 2));
    single_object_rom.memory[0x82A3 + 23 * 2] = 0xFF;
    expect(!dispatch_gate.supports_native_bank_six_objects(single_object_rom, 0));
    expect(dispatch_gate.supports_native_bank_six_objects(single_object_rom, 1));
    single_object_rom.memory[0x82A3 + 23 * 2] = 0xD5;
    for (std::uint8_t type : {std::uint8_t{0xCC}, std::uint8_t{0xCE}}) {
        gate_state.object_type_codes[0] = type;
        dispatch_gate.restore(gate_state);
        expect(dispatch_gate.supports_native_bank_six_objects(single_object_rom, 0));
    }
    gate_state.object_type_codes[0] = 0x52;
    dispatch_gate.restore(gate_state);
    single_object_rom.memory[0x82A3 + 0x12 * 2] = 0xFF;
    expect(!dispatch_gate.supports_native_bank_six_objects(single_object_rom, 0));
    gate_state.object_type_codes[0] = 0xD8; // $9D24 uses timer-pass X.
    dispatch_gate.restore(gate_state);
    expect(dispatch_gate.supports_native_bank_six_objects(single_object_rom, 0));
    gate_state.object_type_codes[0] = 0xDF; // $A24A may append on tick $0D.
    dispatch_gate.restore(gate_state);
    expect(dispatch_gate.supports_native_bank_six_objects(single_object_rom, 0));
    expect(dispatch_gate.supports_native_bank_six_objects(single_object_rom, 0x0D));
    single_object_rom.memory[0x82A3 + 32 * 2] = 0xFF;
    expect(dispatch_gate.supports_native_bank_six_objects(single_object_rom, 0));
    expect(!dispatch_gate.supports_native_bank_six_objects(single_object_rom, 0x0D));
    single_object_rom.memory[0x82A3 + 32 * 2] = 0x97;
    for (std::uint8_t type : {
            std::uint8_t{0xC6}, std::uint8_t{0xCA}, std::uint8_t{0xCB},
            std::uint8_t{0xCC}, std::uint8_t{0xCE}, std::uint8_t{0xD1},
            std::uint8_t{0xD6}, std::uint8_t{0xD9}, std::uint8_t{0xDD},
            std::uint8_t{0xE3}}) {
        gate_state.object_type_codes[0] = type;
        dispatch_gate.restore(gate_state);
        expect(dispatch_gate.supports_native_bank_six_objects(single_object_rom, 0));
    }
    gate_state.object_type_codes[0] = 0xC0; // Scripted type zero -> $890F.
    dispatch_gate.restore(gate_state);
    expect(dispatch_gate.supports_native_bank_six_objects(single_object_rom, 0));
    single_object_rom.memory[0x82A3] = 0xFF;
    expect(!dispatch_gate.supports_native_bank_six_objects(single_object_rom, 0));
    single_object_rom.memory[0x82A3] = 0x0F; // Restore $890F pointer.
    single_object_rom.memory[0x82A3 + 0x12 * 2] = 0x1E; // Restore $9C1E.
    gate_state.active_object_count = 2;
    gate_state.object_type_codes[1] = 0x52;
    gate_state.object_damage_bytes[1] = 1;
    dispatch_gate.restore(gate_state);
    expect(dispatch_gate.supports_native_bank_six_objects(single_object_rom, 0));
    gate_state.object_type_codes[0] = 0xCC;
    gate_state.object_type_codes[1] = 0xCE;
    dispatch_gate.restore(gate_state);
    expect(dispatch_gate.supports_native_bank_six_objects(single_object_rom, 0));
    gate_state.object_type_codes[1] = 0xD8;
    dispatch_gate.restore(gate_state);
    expect(!dispatch_gate.supports_native_bank_six_objects(single_object_rom, 0));
    gate_state.object_type_codes[0] = 0xD8;
    gate_state.object_type_codes[1] = 0x52;
    dispatch_gate.restore(gate_state);
    expect(dispatch_gate.supports_native_bank_six_objects(single_object_rom, 0));
    // $9C1E retains its slot; a following $A24A with a live animation
    // timer skips the only branch that consumes inherited CPU X.
    gate_state.object_type_codes[0] = 0xD2;
    gate_state.object_type_codes[1] = 0xDF;
    gate_state.object_byte_08[1] = 1;
    dispatch_gate.restore(gate_state);
    expect(dispatch_gate.supports_native_bank_six_objects(single_object_rom, 0));
    gate_state.object_byte_08[1] = 0;
    dispatch_gate.restore(gate_state);
    expect(dispatch_gate.supports_native_bank_six_objects(single_object_rom, 0));
    gate_state.object_type_codes[0] = 0xC9; // Needs a script-frame forecast.
    dispatch_gate.restore(gate_state);
    expect(!dispatch_gate.supports_native_bank_six_objects(single_object_rom, 0));

    auto empty = std::make_unique<MemoryBus>();
    load_bank_six(*empty, path);
    load_fixed_bank(*empty, path);
    RoomCodeZeroActionManager empty_actions;
    SpriteMotionManager empty_sprites;
    AudioSequenceManager empty_audio;
    empty_actions.import_legacy_state(*empty);
    BankSixFrameContext frame;
    frame.fine_scroll = 8; // Mid-tile: $801F does not inspect a spawn entry.
    expect(empty_actions.advance_bank_six_body(*empty, empty_sprites,
           empty_audio, frame) == BankSixBodyResult::Complete);
    expect(empty->memory[0x0301] == 0 && empty->memory[0x0303] == 0);
    expect(empty->memory[0x0260] == 0xF0); // $C309 OAM clear still runs.

    // $8264's masked-type skip remains valid after the ninth record. The
    // translated timer, dispatch, and renderer passes must finish together.
    for (const std::uint8_t count : {std::uint8_t{10}, std::uint8_t{15}}) {
        auto crowded = std::make_unique<MemoryBus>();
        load_bank_six(*crowded, path);
        load_fixed_bank(*crowded, path);
        crowded->memory[0x0301] = count;
        for (std::uint8_t slot = 0; slot < count; ++slot) {
            const std::uint16_t record = static_cast<std::uint16_t>(
                0x0310 + slot * 0x10);
            crowded->memory[record] = 0xF0; // Masked type $30 has no handler.
            crowded->memory[record + 6] = 1;
        }
        RoomCodeZeroActionManager actions;
        SpriteMotionManager sprites;
        AudioSequenceManager audio;
        actions.import_legacy_state(*crowded);
        sprites.import_legacy_state(*crowded);
        audio.import_legacy_state(*crowded);
        expect(actions.supports_native_bank_six_objects(*crowded, 0));
        expect(actions.advance_bank_six_body(*crowded, sprites, audio, frame) ==
               BankSixBodyResult::Complete);
        expect(actions.state().active_object_count == count);
        RoomCodeZeroActionState changed = actions.state();
        for (std::uint8_t type : {
                 std::uint8_t{0xC0}, std::uint8_t{0xC9}, std::uint8_t{0xD0},
                 std::uint8_t{0xD2}, std::uint8_t{0xD7},
                 std::uint8_t{0xE5}, std::uint8_t{0xE7}}) {
            changed.object_type_codes[0] = type;
            actions.restore(changed);
            expect(actions.supports_native_bank_six_objects(*crowded, 0));
        }
        changed.object_type_codes[0] = 0xD8; // $9D24 transforms in place.
        actions.restore(changed);
        expect(actions.supports_native_bank_six_objects(*crowded, 0));
        changed.object_type_codes[0] = 0xD1; // $9A84 repositions four existing satellites.
        actions.restore(changed);
        expect(actions.supports_native_bank_six_objects(*crowded, 0));
        changed.object_type_codes[0] = 0xF0;
        changed.object_type_codes[count - 4] = 0xD1;
        actions.restore(changed);
        expect(!actions.supports_native_bank_six_objects(*crowded, 0));
    }

    MemoryBus capacity_rom;
    load_bank_six(capacity_rom, path);
    RoomCodeZeroActionManager capacity_actions;
    RoomCodeZeroActionState capacity_state;
    capacity_state.object_type_codes.fill(0xF0);
    capacity_state.object_damage_bytes.fill(1);
    for (const auto [type, gate] : std::array<std::pair<std::uint8_t,
            std::uint8_t>, 9>{{
            {0xC6, 13}, {0xCA, 10}, {0xCB, 13}, {0xCC, 8},
            {0xCE, 8}, {0xD6, 10}, {0xD9, 14}, {0xDD, 10},
            {0xE3, 12}}}) {
        capacity_state.object_type_codes[0] = type;
        if (gate >= 10) {
            capacity_state.active_object_count = gate;
            capacity_actions.restore(capacity_state);
            expect(!capacity_actions.supports_native_bank_six_objects(
                capacity_rom, 0));
        }
        capacity_state.active_object_count = static_cast<std::uint8_t>(
            gate < 10 ? 10 : gate + 1);
        capacity_actions.restore(capacity_state);
        expect(capacity_actions.supports_native_bank_six_objects(
            capacity_rom, 0));
    }
    capacity_state.object_type_codes[0] = 0xDF;
    capacity_state.active_object_count = 11;
    capacity_actions.restore(capacity_state);
    expect(capacity_actions.supports_native_bank_six_objects(
        capacity_rom, 0x0D));

    auto crowded_satellites = std::make_unique<MemoryBus>();
    load_bank_six(*crowded_satellites, path);
    load_fixed_bank(*crowded_satellites, path);
    crowded_satellites->memory[0x0301] = 10;
    for (std::uint8_t slot = 0; slot < 10; ++slot) {
        const std::uint16_t record = static_cast<std::uint16_t>(
            0x0310 + slot * 0x10);
        crowded_satellites->memory[record] = slot == 0 ? 0xD1 : 0xF0;
        crowded_satellites->memory[record + 6] = slot == 0 ? 5 : 1;
    }
    crowded_satellites->memory[0x0318] = 1;
    crowded_satellites->memory[0x031A] = 0x40;
    crowded_satellites->memory[0x031B] = 0x50;
    RoomCodeZeroActionManager satellite_actions;
    SpriteMotionManager satellite_sprites;
    AudioSequenceManager satellite_audio;
    satellite_actions.import_legacy_state(*crowded_satellites);
    satellite_sprites.import_legacy_state(*crowded_satellites);
    satellite_audio.import_legacy_state(*crowded_satellites);
    expect(satellite_actions.supports_native_bank_six_objects(
        *crowded_satellites, 0));
    expect(satellite_actions.advance_bank_six_body(*crowded_satellites,
        satellite_sprites, satellite_audio, frame) == BankSixBodyResult::Complete);
    expect(satellite_actions.state().active_object_count == 10 &&
           crowded_satellites->memory[0x0301] == 10 &&
           crowded_satellites->memory[0x0320] == 0xF0);

    auto capped_projectile = std::make_unique<MemoryBus>();
    load_bank_six(*capped_projectile, path);
    load_fixed_bank(*capped_projectile, path);
    capped_projectile->memory[0x0301] = 10;
    for (std::uint8_t slot = 0; slot < 10; ++slot) {
        const std::uint16_t record = static_cast<std::uint16_t>(
            0x0310 + slot * 0x10);
        capped_projectile->memory[record] = slot == 0 ? 0xCE : 0xF0;
        capped_projectile->memory[record + 6] = 1;
    }
    capped_projectile->memory[0x0318] = 1;
    capped_projectile->memory[0x031A] = 0x40;
    capped_projectile->memory[0x031B] = 0x50;
    RoomCodeZeroActionManager capped_actions;
    SpriteMotionManager capped_sprites;
    AudioSequenceManager capped_audio;
    capped_actions.import_legacy_state(*capped_projectile);
    capped_sprites.import_legacy_state(*capped_projectile);
    capped_audio.import_legacy_state(*capped_projectile);
    expect(capped_actions.supports_native_bank_six_objects(
        *capped_projectile, 0));
    expect(capped_actions.advance_bank_six_body(*capped_projectile,
        capped_sprites, capped_audio, frame) == BankSixBodyResult::Complete);
    expect(capped_actions.state().active_object_count <= 10 &&
           capped_projectile->memory[0x0301] <= 10);

    auto crowded_action = std::make_unique<MemoryBus>();
    load_bank_six(*crowded_action, path);
    load_fixed_bank(*crowded_action, path);
    crowded_action->memory[0x0301] = 15;
    for (std::uint8_t slot = 0; slot < 15; ++slot) {
        const std::uint16_t record = static_cast<std::uint16_t>(
            0x0310 + slot * 0x10);
        crowded_action->memory[record] = slot == 0 ? 0x52 : 0xF0;
        crowded_action->memory[record + 6] = 1;
    }
    crowded_action->memory[0x031A] = 8;
    crowded_action->memory[0x031B] = 0x40;
    RoomCodeZeroActionManager crowded_actions;
    SpriteMotionManager crowded_sprites;
    AudioSequenceManager crowded_audio;
    crowded_actions.import_legacy_state(*crowded_action);
    crowded_sprites.import_legacy_state(*crowded_action);
    crowded_audio.import_legacy_state(*crowded_action);
    expect(crowded_actions.supports_native_bank_six_objects(*crowded_action, 0));
    expect(crowded_actions.advance_bank_six_body(*crowded_action,
        crowded_sprites, crowded_audio, frame) == BankSixBodyResult::Complete);
    expect(crowded_actions.state().active_object_count == 15 &&
           crowded_action->memory[0x0310] == 0xD2 &&
           crowded_action->memory[0x0311] == 0x40);

    auto spent_record = std::make_unique<MemoryBus>();
    load_bank_six(*spent_record, path);
    load_fixed_bank(*spent_record, path);
    spent_record->memory[0x0301] = 1;
    spent_record->memory[0x0310] = 0xC0;
    spent_record->memory[0x0316] = 0;
    spent_record->memory[0x031A] = 8;
    spent_record->memory[0x031B] = 0x40;
    RoomCodeZeroActionManager spent_actions;
    SpriteMotionManager spent_sprites;
    AudioSequenceManager spent_audio;
    spent_actions.import_legacy_state(*spent_record);
    spent_sprites.import_legacy_state(*spent_record);
    spent_audio.import_legacy_state(*spent_record);
    expect(spent_actions.supports_native_bank_six_objects(*spent_record, 0));
    expect(spent_actions.advance_bank_six_body(*spent_record,
        spent_sprites, spent_audio, frame) == BankSixBodyResult::Complete);
    expect((spent_record->memory[0x0310] & 0x3F) == 0x10 &&
           spent_record->memory[0x0316] == 0x0F &&
           spent_record->memory[0x06E1] == 0x10);

    auto crowded_script = std::make_unique<MemoryBus>();
    load_bank_six(*crowded_script, path);
    load_fixed_bank(*crowded_script, path);
    crowded_script->memory[0x0301] = 10;
    for (std::uint8_t slot = 0; slot < 10; ++slot) {
        const std::uint16_t record = static_cast<std::uint16_t>(
            0x0310 + slot * 0x10);
        crowded_script->memory[record] = slot == 0 ? 0xE7 : 0xF0;
        crowded_script->memory[record + 6] = 1;
    }
    crowded_script->memory[0x0318] = 1;
    crowded_script->memory[0x031A] = 8;
    crowded_script->memory[0x031B] = 0x40;
    RoomCodeZeroActionManager script_actions;
    SpriteMotionManager script_sprites;
    AudioSequenceManager script_audio;
    script_actions.import_legacy_state(*crowded_script);
    script_sprites.import_legacy_state(*crowded_script);
    script_audio.import_legacy_state(*crowded_script);
    expect(script_actions.supports_native_bank_six_objects(*crowded_script, 0));
    expect(script_actions.advance_bank_six_body(*crowded_script,
        script_sprites, script_audio, frame) == BankSixBodyResult::Complete);
    expect(script_actions.state().active_object_count <= 10);

    auto appended = std::make_unique<MemoryBus>();
    load_bank_six(*appended, path);
    load_fixed_bank(*appended, path);
    appended->memory[0x0301] = 1;
    appended->memory[0x023B] = 0x21;
    appended->memory[0xC2BA] = 0;
    appended->memory[0x0310] = 0x4C;
    appended->memory[0x0316] = 1;
    appended->memory[0x0318] = 2;
    appended->memory[0x0319] = 0;
    appended->memory[0x031A] = 0x60;
    appended->memory[0x031B] = 0x50;
    RoomCodeZeroActionManager appended_actions;
    SpriteMotionManager appended_sprites;
    AudioSequenceManager appended_audio;
    appended_actions.import_legacy_state(*appended);
    appended_sprites.import_legacy_state(*appended);
    appended_audio.import_legacy_state(*appended);
    BankSixFrameContext appended_frame;
    appended_frame.player_x = 0x21;
    appended_frame.gameplay_phase = 3;
    expect(appended_actions.supports_native_bank_six_objects(*appended, 0));
    expect(appended_actions.advance_bank_six_body(*appended, appended_sprites,
           appended_audio, appended_frame) == BankSixBodyResult::Complete);
    expect(appended->memory[0x0301] == 4 && appended->memory[0x0320] == 0xCD &&
           appended->memory[0x0302] == 4);

    auto appended_multi = std::make_unique<MemoryBus>();
    load_bank_six(*appended_multi, path);
    load_fixed_bank(*appended_multi, path);
    appended_multi->memory[0x0301] = 2;
    appended_multi->memory[0x023B] = 0x21;
    appended_multi->memory[0xC2BA] = 0;
    appended_multi->memory[0x0310] = 0x4C;
    appended_multi->memory[0x0316] = 1;
    appended_multi->memory[0x0318] = 2;
    appended_multi->memory[0x0319] = 0;
    appended_multi->memory[0x031A] = 0x60;
    appended_multi->memory[0x031B] = 0x50;
    appended_multi->memory[0x0320] = 0xFF; // Existing inert record.
    appended_multi->memory[0x0326] = 1;
    RoomCodeZeroActionManager multi_actions;
    SpriteMotionManager multi_sprites;
    AudioSequenceManager multi_audio;
    multi_actions.import_legacy_state(*appended_multi);
    multi_sprites.import_legacy_state(*appended_multi);
    multi_audio.import_legacy_state(*appended_multi);
    expect(multi_actions.supports_native_bank_six_objects(*appended_multi, 0));
    expect(multi_actions.advance_bank_six_body(*appended_multi, multi_sprites,
           multi_audio, appended_frame) == BankSixBodyResult::Complete);
    expect(appended_multi->memory[0x0301] == 5 &&
           appended_multi->memory[0x0330] == 0xCD &&
           appended_multi->memory[0x0302] == 5);

    MemoryBus active;
    load_bank_six(active, path);
    load_fixed_bank(active, path);
    active.memory[0x0301] = 1;
    active.memory[0x0310] = 0x52; // Type $12 selects $9C1E.
    active.memory[0x0316] = 1;    // Avoid the $82F5 resource retirement.
    active.memory[0x031A] = 0x45;
    active.memory[0x031B] = 0x50;
    RoomCodeZeroActionManager actions;
    SpriteMotionManager sprites;
    AudioSequenceManager audio;
    actions.import_legacy_state(active);
    sprites.import_legacy_state(active);
    audio.import_legacy_state(active);
    expect(static_cast<std::uint16_t>(active.memory[0x82A3 + 0x12 * 2] |
           (active.memory[0x82A4 + 0x12 * 2] << 8)) == 0x9C1E);
    expect(actions.advance_bank_six_body(active, sprites, audio, frame) ==
           BankSixBodyResult::Complete);
    expect(active.memory[0x0310] == 0xD2 && active.memory[0x0312] == 0x3D &&
           active.memory[0x0311] == 0x50 && active.memory[0x0301] == 1);
    // Byte four was zero during allocation, before projection populated it.
    // This frame has no OAM allocation even though the object now projects.
    expect(active.memory[0x0260] == 0xF0 && active.memory[0x0313] == 0 &&
           actions.state().active_object_count == 1);

    MemoryBus later_x;
    load_bank_six(later_x, path);
    load_fixed_bank(later_x, path);
    later_x.memory[0x0301] = 2;
    later_x.memory[0x0310] = 0xD2;
    later_x.memory[0x0316] = 1;
    later_x.memory[0x031A] = 0x40;
    later_x.memory[0x031B] = 0x50;
    later_x.memory[0x0320] = 0xDF;
    later_x.memory[0x0326] = 1;
    later_x.memory[0x0328] = 1;
    later_x.memory[0x032A] = 0x40;
    later_x.memory[0x032B] = 0x50;
    RoomCodeZeroActionManager later_actions;
    SpriteMotionManager later_sprites;
    AudioSequenceManager later_audio;
    later_actions.import_legacy_state(later_x);
    later_sprites.import_legacy_state(later_x);
    later_audio.import_legacy_state(later_x);
    expect(later_actions.supports_native_bank_six_objects(later_x, 0));
    expect(later_actions.advance_bank_six_body(later_x, later_sprites,
           later_audio, frame) == BankSixBodyResult::Complete);
    expect(later_x.memory[0x0301] == 2 && later_x.memory[0x06E0] == 0);

    MemoryBus later_type24;
    load_bank_six(later_type24, path);
    load_fixed_bank(later_type24, path);
    later_type24.memory[0x0301] = 2;
    later_type24.memory[0x0310] = 0x52; // $9C1E preserves the first slot.
    later_type24.memory[0x0316] = 1;
    later_type24.memory[0x031A] = 0x40;
    later_type24.memory[0x031B] = 0x45;
    later_type24.memory[0x0320] = 0xD8; // $9D24's forward arm ignores X.
    later_type24.memory[0x0326] = 1;
    later_type24.memory[0x0328] = 1;
    later_type24.memory[0x0329] = 0;
    later_type24.memory[0x032A] = 0x42;
    later_type24.memory[0x032B] = 0x42;
    MemoryBus reverse_later_type24 = later_type24;
    reverse_later_type24.memory[0x0329] = 0x80;
    MemoryBus offscreen_later_type24 = reverse_later_type24;
    offscreen_later_type24.memory[0x0329] = 0x81;
    MemoryBus random_later_type24 = reverse_later_type24;
    random_later_type24.memory[0x032B] = 0x8F;
    random_later_type24.memory[0xC2BA] = 0; // $C2A3 supplies X=1.
    MemoryBus unconditional_later_type24 = reverse_later_type24;
    unconditional_later_type24.memory[0x032B] = 0xBF; // +1 reaches $C0.
    RoomCodeZeroActionManager later_type24_actions;
    SpriteMotionManager later_type24_sprites;
    AudioSequenceManager later_type24_audio;
    later_type24_actions.import_legacy_state(later_type24);
    later_type24_sprites.import_legacy_state(later_type24);
    later_type24_audio.import_legacy_state(later_type24);
    expect(later_type24_actions.supports_native_bank_six_objects(
        later_type24, 0));
    RoomCodeZeroActionState reverse_type24 = later_type24_actions.state();
    reverse_type24.object_byte_09[1] = 0x80;
    later_type24_actions.restore(reverse_type24);
    expect(!later_type24_actions.supports_native_bank_six_objects(
        later_type24, 0));
    expect(later_type24_actions.supports_native_bank_six_objects(
        later_type24, 0, &frame));
    reverse_type24.object_byte_0b[1] = 0x8F; // $9D77 reaches $90.
    later_type24_actions.restore(reverse_type24);
    expect(later_type24_actions.supports_native_bank_six_objects(
        later_type24, 0, &frame));
    reverse_type24.object_byte_0b[1] = 0xBF; // Unconditional $C0 gate.
    later_type24_actions.restore(reverse_type24);
    expect(later_type24_actions.supports_native_bank_six_objects(
        later_type24, 0, &frame));
    later_type24_actions.import_legacy_state(later_type24);
    expect(later_type24_actions.advance_bank_six_body(later_type24,
        later_type24_sprites, later_type24_audio, frame) ==
        BankSixBodyResult::Complete);
    expect(later_type24.memory[0x0301] == 2 &&
           later_type24.memory[0x0320] == 0xD8 &&
           later_type24.memory[0x032A] == 0x40 &&
           later_type24.memory[0x032B] == 0x45);

    RoomCodeZeroActionManager reverse_later_actions;
    SpriteMotionManager reverse_later_sprites;
    AudioSequenceManager reverse_later_audio;
    reverse_later_actions.import_legacy_state(reverse_later_type24);
    reverse_later_sprites.import_legacy_state(reverse_later_type24);
    reverse_later_audio.import_legacy_state(reverse_later_type24);
    expect(reverse_later_actions.supports_native_bank_six_objects(
        reverse_later_type24, 0, &frame));
    expect(reverse_later_actions.advance_bank_six_body(reverse_later_type24,
        reverse_later_sprites, reverse_later_audio, frame) ==
        BankSixBodyResult::Complete);
    expect(reverse_later_type24.memory[0x0301] == 2 &&
           reverse_later_type24.memory[0x0320] == 0xD8 &&
           reverse_later_type24.memory[0x0329] == 0x80 &&
           reverse_later_type24.memory[0x032B] == 0x43 &&
           reverse_later_type24.memory[0x06E0] == 0);

    // The reverse AI still returns before conversion when its world X
    // projects outside this scroll band. The later projection then removes
    // the record; no inherited CPU X or spawn forecast is needed mid-tile.
    RoomCodeZeroActionManager offscreen_later_actions;
    SpriteMotionManager offscreen_later_sprites;
    AudioSequenceManager offscreen_later_audio;
    offscreen_later_actions.import_legacy_state(offscreen_later_type24);
    offscreen_later_sprites.import_legacy_state(offscreen_later_type24);
    offscreen_later_audio.import_legacy_state(offscreen_later_type24);
    expect(offscreen_later_actions.supports_native_bank_six_objects(
        offscreen_later_type24, 0, &frame));
    expect(offscreen_later_actions.advance_bank_six_body(offscreen_later_type24,
        offscreen_later_sprites, offscreen_later_audio, frame) ==
        BankSixBodyResult::Complete);
    expect(offscreen_later_type24.memory[0x0301] == 1 &&
           offscreen_later_type24.memory[0x0320] == 0 &&
           offscreen_later_type24.memory[0x0330] == 0 &&
           offscreen_later_type24.memory[0x06E0] == 0);

    // A later reverse object reaches $90 after its +1 script step. The
    // random helper supplies CPU X before $86CB queues its conversion
    // sound, so this route needs no inherited register from the first
    // object's $9C1E projection.
    RoomCodeZeroActionManager random_later_actions;
    SpriteMotionManager random_later_sprites;
    AudioSequenceManager random_later_audio;
    random_later_actions.import_legacy_state(random_later_type24);
    random_later_sprites.import_legacy_state(random_later_type24);
    random_later_audio.import_legacy_state(random_later_type24);
    expect(random_later_actions.supports_native_bank_six_objects(
        random_later_type24, 0, &frame));
    expect(random_later_actions.advance_bank_six_body(random_later_type24,
        random_later_sprites, random_later_audio, frame) ==
        BankSixBodyResult::Complete);
    expect(random_later_type24.memory[0x0301] == 2 &&
           random_later_type24.memory[0x0320] == 0xD0 &&
           random_later_type24.memory[0x0108] == 1 &&
           random_later_type24.memory[0x0118] == 1 &&
           random_later_type24.memory[0x06E1] == 0x10);

    // The preceding $9C1E projection ends with X equal to the low byte
    // of its selected sprite-template pointer. $9D81's unconditional
    // reverse conversion at $C0 must queue that exact inherited value.
    const std::uint16_t type18_table = static_cast<std::uint16_t>(
        unconditional_later_type24.memory[0xA824] |
        (unconditional_later_type24.memory[0xA825] << 8));
    const std::uint8_t projection_x =
        unconditional_later_type24.memory[type18_table];
    RoomCodeZeroActionManager unconditional_later_actions;
    SpriteMotionManager unconditional_later_sprites;
    AudioSequenceManager unconditional_later_audio;
    unconditional_later_actions.import_legacy_state(unconditional_later_type24);
    unconditional_later_sprites.import_legacy_state(unconditional_later_type24);
    unconditional_later_audio.import_legacy_state(unconditional_later_type24);
    expect(unconditional_later_actions.supports_native_bank_six_objects(
        unconditional_later_type24, 0, &frame));
    expect(unconditional_later_actions.advance_bank_six_body(
        unconditional_later_type24, unconditional_later_sprites,
        unconditional_later_audio, frame) == BankSixBodyResult::Complete);
    expect(unconditional_later_type24.memory[0x0301] == 2 &&
           unconditional_later_type24.memory[0x0320] == 0xD0 &&
           unconditional_later_type24.memory[0x0108] == 0 &&
           unconditional_later_type24.memory[0x0118] == projection_x &&
           unconditional_later_type24.memory[0x06E1] == 0x10);

    // A visible type-sixteen script also ends in $8A76/$8B08, preserving
    // $C3FC's X for a later unconditional type-twenty-four conversion.
    auto scripted_projection_type24 =
        std::make_unique<MemoryBus>(reverse_later_type24);
    scripted_projection_type24->memory[0x0310] = 0xD0;
    scripted_projection_type24->memory[0x0318] = 1;
    scripted_projection_type24->memory[0x032B] = 0xBF;
    RoomCodeZeroActionManager scripted_projection_actions;
    SpriteMotionManager scripted_projection_sprites;
    AudioSequenceManager scripted_projection_audio;
    scripted_projection_actions.import_legacy_state(*scripted_projection_type24);
    scripted_projection_sprites.import_legacy_state(*scripted_projection_type24);
    scripted_projection_audio.import_legacy_state(*scripted_projection_type24);
    expect(scripted_projection_actions.supports_native_bank_six_objects(
        *scripted_projection_type24, 0, &frame));
    expect(scripted_projection_actions.advance_bank_six_body(
        *scripted_projection_type24, scripted_projection_sprites,
        scripted_projection_audio, frame) == BankSixBodyResult::Complete);
    const std::uint16_t type16_table = static_cast<std::uint16_t>(
        scripted_projection_type24->memory[0xA820] |
        (scripted_projection_type24->memory[0xA821] << 8));
    const std::uint8_t type16_variant = static_cast<std::uint8_t>(
        scripted_projection_type24->memory[0x0315] & 0x1F);
    const std::uint8_t type16_projection_x = scripted_projection_type24->memory[
        static_cast<std::uint16_t>(type16_table + type16_variant * 2)];
    expect(scripted_projection_type24->memory[0x0301] == 2 &&
           scripted_projection_type24->memory[0x0320] == 0xD0 &&
           scripted_projection_type24->memory[0x0108] == 0 &&
           scripted_projection_type24->memory[0x0118] == type16_projection_x &&
           scripted_projection_type24->memory[0x06E1] == 0x10);
    auto hidden_script_projection =
        std::make_unique<MemoryBus>(reverse_later_type24);
    hidden_script_projection->memory[0x0310] = 0xD0;
    hidden_script_projection->memory[0x0318] = 1;
    hidden_script_projection->memory[0x0319] = 1; // Projected coarse band differs.
    hidden_script_projection->memory[0x032B] = 0xBF;
    RoomCodeZeroActionManager hidden_script_actions;
    hidden_script_actions.import_legacy_state(*hidden_script_projection);
    expect(hidden_script_actions.supports_native_bank_six_objects(
        *hidden_script_projection, 0, &frame));
    SpriteMotionManager hidden_script_sprites;
    AudioSequenceManager hidden_script_audio;
    hidden_script_sprites.import_legacy_state(*hidden_script_projection);
    hidden_script_audio.import_legacy_state(*hidden_script_projection);
    expect(hidden_script_actions.advance_bank_six_body(*hidden_script_projection,
        hidden_script_sprites, hidden_script_audio, frame) ==
        BankSixBodyResult::Complete);
    expect(hidden_script_projection->memory[0x0301] == 1 &&
           hidden_script_projection->memory[0x0310] == 0xD8);

    // The translated scripted handlers and types nine, twenty-three, and
    // thirty-seven share a projection that can supply the next handler's X.
    for (const std::uint8_t scripted_type : {
             std::uint8_t{0}, std::uint8_t{2}, std::uint8_t{3},
             std::uint8_t{4}, std::uint8_t{5}, std::uint8_t{7},
             std::uint8_t{9}, std::uint8_t{13}, std::uint8_t{15},
             std::uint8_t{23}, std::uint8_t{26}, std::uint8_t{27},
             std::uint8_t{28}, std::uint8_t{30}, std::uint8_t{32},
             std::uint8_t{34}, std::uint8_t{36}, std::uint8_t{37},
             std::uint8_t{39}}) {
        auto preceding_script = std::make_unique<MemoryBus>(reverse_later_type24);
        preceding_script->memory[0x0310] = static_cast<std::uint8_t>(
            0xC0 | scripted_type);
        preceding_script->memory[0x0318] = 1;
        preceding_script->memory[0x032B] = 0xBF;
        auto actions = std::make_unique<RoomCodeZeroActionManager>();
        auto sprites = std::make_unique<SpriteMotionManager>();
        auto audio = std::make_unique<AudioSequenceManager>();
        actions->import_legacy_state(*preceding_script);
        sprites->import_legacy_state(*preceding_script);
        audio->import_legacy_state(*preceding_script);
        expect(actions->supports_native_bank_six_objects(
            *preceding_script, 0, &frame));
        expect(actions->advance_bank_six_body(*preceding_script, *sprites,
            *audio, frame) == BankSixBodyResult::Complete);
        const std::uint16_t type_pointer = static_cast<std::uint16_t>(
            preceding_script->memory[0xA800 + scripted_type * 2] |
            (preceding_script->memory[0xA801 + scripted_type * 2] << 8));
        const std::uint8_t variant = static_cast<std::uint8_t>(
            preceding_script->memory[0x0315] & 0x1F);
        const std::uint8_t expected_x = preceding_script->memory[
            static_cast<std::uint16_t>(type_pointer + variant * 2)];
        expect(preceding_script->memory[0x0301] == 2 &&
               preceding_script->memory[0x0320] == 0xD0 &&
               preceding_script->memory[0x0108] == 0 &&
               preceding_script->memory[0x0118] == expected_x &&
               preceding_script->memory[0x06E1] == 0x10);
    }

    // $A24A's cursor-end sound inherits X. A preceding active $9C1E
    // projection provides it even though this is not the first handler.
    auto later_type31_sound = std::make_unique<MemoryBus>(later_type24);
    later_type31_sound->memory[0x0320] = 0xDF;
    later_type31_sound->memory[0x0322] = 0x80;
    later_type31_sound->memory[0x0328] = 0;
    later_type31_sound->memory[0x0329] = 0;
    later_type31_sound->memory[0x032E] = 13;
    auto later_type31_actions = std::make_unique<RoomCodeZeroActionManager>();
    auto later_type31_sprites = std::make_unique<SpriteMotionManager>();
    auto later_type31_audio = std::make_unique<AudioSequenceManager>();
    later_type31_actions->import_legacy_state(*later_type31_sound);
    later_type31_sprites->import_legacy_state(*later_type31_sound);
    later_type31_audio->import_legacy_state(*later_type31_sound);
    expect(later_type31_actions->supports_native_bank_six_objects(
        *later_type31_sound, 0, &frame));
    expect(later_type31_actions->advance_bank_six_body(
        *later_type31_sound, *later_type31_sprites, *later_type31_audio,
        frame) == BankSixBodyResult::Complete);
    expect(later_type31_sound->memory[0x0301] == 2 &&
           later_type31_sound->memory[0x06E1] == 0x32 &&
           later_type31_sound->memory[0x0118] == projection_x);
    // A type-one table pointer is $FFFF in the shipped ROM. The composed
    // frame reports that unresolved target instead of calling it as native.
    MemoryBus unresolved;
    load_bank_six(unresolved, path);
    load_fixed_bank(unresolved, path);
    unresolved.memory[0x0301] = 1;
    unresolved.memory[0x0310] = 0xC1;
    unresolved.memory[0x0316] = 1;
    RoomCodeZeroActionManager unresolved_actions;
    unresolved_actions.import_legacy_state(unresolved);
    expect(unresolved_actions.advance_bank_six_body(unresolved, sprites,
           audio, frame) == BankSixBodyResult::UnsupportedObject);
    unresolved.memory[0x0310] = 0xD8; // Type $18 inherits timer-pass X.
    unresolved.memory[0x0316] = 1;
    unresolved_actions.import_legacy_state(unresolved);
    expect(unresolved_actions.advance_bank_six_body(unresolved, sprites,
           audio, frame) == BankSixBodyResult::Complete);

    // Type $18's transform calls the sound queue with X inherited from
    // $81E3. With one object and no allocation carry, the first handler sees 1.
    MemoryBus inherited_x;
    load_bank_six(inherited_x, path);
    load_fixed_bank(inherited_x, path);
    inherited_x.memory[0x0301] = 1;
    inherited_x.memory[0x0310] = 0xD8;
    inherited_x.memory[0x0316] = 1;
    inherited_x.memory[0x0319] = 0x80;
    inherited_x.memory[0x031B] = 0xC0;
    RoomCodeZeroActionManager inherited_actions;
    SpriteMotionManager inherited_sprites;
    AudioSequenceManager inherited_audio;
    inherited_actions.import_legacy_state(inherited_x);
    inherited_sprites.import_legacy_state(inherited_x);
    inherited_audio.import_legacy_state(inherited_x);
    expect(inherited_actions.advance_bank_six_body(inherited_x,
           inherited_sprites, inherited_audio, frame) == BankSixBodyResult::Complete);
    expect(inherited_x.memory[0x06E1] == 0x10 &&
           inherited_x.memory[0x0118] == 1);

    MemoryBus spawned;
    load_bank_six(spawned, path);
    load_fixed_bank(spawned, path);
    spawned.memory[0x0102] = 4; // Room one's type-$0B entry at coordinate one.
    spawned.memory[0xB5AB] = 4; // Synthetic left-entry coordinate for fine scroll $40.
    RoomCodeZeroActionManager spawn_actions;
    SpriteMotionManager spawn_sprites;
    AudioSequenceManager spawn_audio;
    spawn_actions.import_legacy_state(spawned);
    spawn_sprites.import_legacy_state(spawned);
    spawn_audio.import_legacy_state(spawned);
    BankSixFrameContext spawning_frame = frame;
    spawning_frame.active_room = 1;
    spawning_frame.fine_scroll = 0x40;
    spawning_frame.player_x = 0x78;
    spawning_frame.held_buttons = 0x40;
    // All non-$FFFF entries in the ROM's bounded type 0-39 spawn table
    // now have native initializers and pass the aligned-frame preflight.
    for (std::uint8_t type : std::array<std::uint8_t, 23>{
             0, 2, 3, 4, 5, 6, 7, 9, 10, 11, 12, 14,
             17, 22, 24, 25, 27, 29, 31, 34, 35, 37, 39}) {
        MemoryBus table_case;
        load_bank_six(table_case, path);
        table_case.memory[0x0102] = 4;
        table_case.memory[0xB5AB] = 4; // Synthetic left-entry coordinate for fine scroll $40.
        table_case.memory[0xB5AA] = type;
        RoomCodeZeroActionManager table_actions;
        table_actions.import_legacy_state(table_case);
        expect(table_actions.supports_aligned_bank_six_spawn(
            table_case, spawning_frame));
    }

    MemoryBus occupied_no_spawn;
    load_bank_six(occupied_no_spawn, path);
    load_fixed_bank(occupied_no_spawn, path);
    occupied_no_spawn.memory[0x0102] = 4;
    occupied_no_spawn.memory[0xB5AB] = 4; // Synthetic left-entry coordinate for fine scroll $40.
    occupied_no_spawn.memory[0xB5AB] = 2; // Next entry misses coordinate one.
    occupied_no_spawn.memory[0x0301] = 1;
    occupied_no_spawn.memory[0x0310] = 0xF0; // Masked type $30 is skipped.
    occupied_no_spawn.memory[0x0316] = 1;
    RoomCodeZeroActionManager occupied_actions;
    SpriteMotionManager occupied_sprites;
    AudioSequenceManager occupied_audio;
    occupied_actions.import_legacy_state(occupied_no_spawn);
    occupied_sprites.import_legacy_state(occupied_no_spawn);
    occupied_audio.import_legacy_state(occupied_no_spawn);
    expect(occupied_actions.supports_native_bank_six_objects(
        occupied_no_spawn, 0));
    expect(occupied_actions.supports_aligned_bank_six_spawn(
        occupied_no_spawn, spawning_frame));
    occupied_no_spawn.memory[0xB5AB] = 1;
    expect(occupied_actions.supports_aligned_bank_six_spawn(
        occupied_no_spawn, spawning_frame));
    RoomCodeZeroActionState unstable = occupied_actions.state();
    unstable.object_type_codes[0] = 0x92; // Final inactive $9C1E removes its record.
    occupied_actions.restore(unstable);
    expect(occupied_actions.supports_aligned_bank_six_spawn(
        occupied_no_spawn, spawning_frame));
    unstable.object_type_codes[0] = 0xF0;
    expect(occupied_no_spawn.memory[0xB5AD] != 0);
    unstable.object_byte_07[0] = occupied_no_spawn.memory[0xB5AD];
    occupied_actions.restore(unstable);
    expect(occupied_actions.supports_aligned_bank_six_spawn(
        occupied_no_spawn, spawning_frame)); // Duplicate marker blocks spawn.
    unstable.object_byte_07[0] = 0;
    occupied_actions.restore(unstable);
    occupied_no_spawn.memory[0xB5AB] = 2;
    expect(occupied_actions.advance_bank_six_body(occupied_no_spawn,
        occupied_sprites, occupied_audio, spawning_frame) ==
        BankSixBodyResult::Complete);
    expect(occupied_no_spawn.memory[0x0301] == 1 &&
           occupied_no_spawn.memory[0x0310] == 0xF0);

    MemoryBus occupied_match;
    load_bank_six(occupied_match, path);
    load_fixed_bank(occupied_match, path);
    occupied_match.memory[0x0102] = 4;
    occupied_match.memory[0xB5AB] = 4; // Synthetic left-entry coordinate for fine scroll $40.
    occupied_match.memory[0x0301] = 1;
    occupied_match.memory[0x0310] = 0xF0;
    occupied_match.memory[0x0316] = 1;
    RoomCodeZeroActionManager match_actions;
    SpriteMotionManager match_sprites;
    AudioSequenceManager match_audio;
    match_actions.import_legacy_state(occupied_match);
    match_sprites.import_legacy_state(occupied_match);
    match_audio.import_legacy_state(occupied_match);
    expect(match_actions.supports_aligned_bank_six_spawn(
        occupied_match, spawning_frame));
    expect(match_actions.advance_bank_six_body(occupied_match,
        match_sprites, match_audio, spawning_frame) ==
        BankSixBodyResult::Complete);
    expect(occupied_match.memory[0x0301] == 2 &&
           occupied_match.memory[0x0320] == 0xCB);

    // $82F5 converts a spent object to $D0 before $8264 runs its type-16
    // script. Its stable, visible frame leaves room for the aligned spawn.
    MemoryBus spent_match;
    load_bank_six(spent_match, path);
    load_fixed_bank(spent_match, path);
    spent_match.memory[0x0102] = 4;
    spent_match.memory[0xB5AB] = 4; // Synthetic left-entry coordinate for fine scroll $40.
    spent_match.memory[0x0301] = 1;
    spent_match.memory[0x0310] = 0xC0;
    spent_match.memory[0x0316] = 0;
    spent_match.memory[0x0317] = 0x80;
    spent_match.memory[0x0319] = 0;
    spent_match.memory[0x031A] = 0x40;
    spent_match.memory[0x031B] = 0x40;
    RoomCodeZeroActionManager spent_match_actions;
    SpriteMotionManager spent_match_sprites;
    AudioSequenceManager spent_match_audio;
    spent_match_actions.import_legacy_state(spent_match);
    spent_match_sprites.import_legacy_state(spent_match);
    spent_match_audio.import_legacy_state(spent_match);
    expect(spent_match_actions.supports_native_bank_six_objects(spent_match, 0));
    expect(spent_match_actions.supports_aligned_bank_six_spawn(
        spent_match, spawning_frame, &spent_match_sprites));
    // A spent first record is converted before the dispatch loop. Its
    // type-sixteen script preserves the random cursor and projected CPU X,
    // allowing a following reverse type-twenty-four $90 conversion.
    auto spent_then_transform = std::make_unique<MemoryBus>(spent_match);
    spent_then_transform->memory[0x0301] = 2;
    spent_then_transform->memory[0x0108] = 1; // Next ROM random byte is $00.
    spent_then_transform->memory[0x0320] = 0xD8;
    spent_then_transform->memory[0x0326] = 1;
    spent_then_transform->memory[0x0328] = 1;
    spent_then_transform->memory[0x0329] = 0x80;
    spent_then_transform->memory[0x032A] = 0x50;
    spent_then_transform->memory[0x032B] = 0x8F;
    RoomCodeZeroActionManager spent_transform_actions;
    SpriteMotionManager spent_transform_sprites;
    AudioSequenceManager spent_transform_audio;
    spent_transform_actions.import_legacy_state(*spent_then_transform);
    spent_transform_sprites.import_legacy_state(*spent_then_transform);
    spent_transform_audio.import_legacy_state(*spent_then_transform);
    expect(spent_transform_actions.supports_native_bank_six_objects(
        *spent_then_transform, 0, &spawning_frame));
    expect(spent_transform_actions.supports_aligned_bank_six_spawn(
        *spent_then_transform, spawning_frame, &spent_transform_sprites));
    expect(spent_transform_actions.advance_bank_six_body(*spent_then_transform,
        spent_transform_sprites, spent_transform_audio, spawning_frame) ==
        BankSixBodyResult::Complete);
    expect(spent_then_transform->memory[0x0301] == 3 &&
           spent_then_transform->memory[0x0310] == 0xD0 &&
           spent_then_transform->memory[0x0320] == 0xD0 &&
           spent_then_transform->memory[0x032B] == 0x90 &&
           spent_then_transform->memory[0x0108] == 3 &&
           spent_then_transform->memory[0x0330] == 0xCB);
    RoomCodeZeroActionState hidden_spent = spent_match_actions.state();
    hidden_spent.object_byte_0b[0] = 0xF0;
    spent_match_actions.restore(hidden_spent);
    expect(!spent_match_actions.supports_aligned_bank_six_spawn(
        spent_match, spawning_frame, &spent_match_sprites));
    spent_match_actions.import_legacy_state(spent_match);
    MemoryBus spent_duplicate = spent_match;
    const std::uint8_t spawn_marker = spent_duplicate.memory[0xB5AD];
    expect(spawn_marker != 0);
    spent_duplicate.memory[0x0317] = static_cast<std::uint8_t>(0x80 | spawn_marker);
    RoomCodeZeroActionManager duplicate_actions;
    SpriteMotionManager duplicate_sprites;
    AudioSequenceManager duplicate_audio;
    duplicate_actions.import_legacy_state(spent_duplicate);
    duplicate_sprites.import_legacy_state(spent_duplicate);
    duplicate_audio.import_legacy_state(spent_duplicate);
    expect(duplicate_actions.supports_aligned_bank_six_spawn(
        spent_duplicate, spawning_frame, &duplicate_sprites));
    expect(duplicate_actions.advance_bank_six_body(spent_duplicate,
        duplicate_sprites, duplicate_audio, spawning_frame) ==
        BankSixBodyResult::Complete);
    expect(spent_duplicate.memory[0x0301] == 1 &&
           spent_duplicate.memory[0x0317] == spawn_marker);
    expect(spent_match_actions.advance_bank_six_body(spent_match,
        spent_match_sprites, spent_match_audio, spawning_frame) ==
        BankSixBodyResult::Complete);
    expect(spent_match.memory[0x0301] == 2 &&
           spent_match.memory[0x0310] == 0xD0 &&
           spent_match.memory[0x0317] == 0 &&
           spent_match.memory[0x0320] == 0xCB);

    // Type twenty-four's $9D81 AI preserves the spawn list on every
    // forward-direction branch and on reverse Y values outside its
    // conversion gates. The first $9D59 frame moves X by -2 and Y by +3.
    MemoryBus type24_match;
    load_bank_six(type24_match, path);
    load_fixed_bank(type24_match, path);
    type24_match.memory[0x0102] = 4;
    type24_match.memory[0xB5AB] = 4; // Synthetic left-entry coordinate for fine scroll $40.
    type24_match.memory[0x0301] = 1;
    type24_match.memory[0x0310] = 0xD8;
    type24_match.memory[0x0316] = 1;
    type24_match.memory[0x0318] = 1;
    type24_match.memory[0x0319] = 0;
    type24_match.memory[0x031A] = 0x42;
    type24_match.memory[0x031B] = 0x42;
    RoomCodeZeroActionManager type24_match_actions;
    SpriteMotionManager type24_match_sprites;
    AudioSequenceManager type24_match_audio;
    type24_match_actions.import_legacy_state(type24_match);
    type24_match_sprites.import_legacy_state(type24_match);
    type24_match_audio.import_legacy_state(type24_match);
    expect(type24_match_actions.supports_native_bank_six_objects(type24_match, 0));
    expect(type24_match_actions.supports_aligned_bank_six_spawn(
        type24_match, spawning_frame, &type24_match_sprites));
    MemoryBus forward_turn_type24 = type24_match;
    MemoryBus reverse_safe_type24 = type24_match;
    auto reverse_random_safe_type24 = std::make_unique<MemoryBus>(type24_match);
    auto projected_then_random = std::make_unique<MemoryBus>(type24_match);
    auto type_sixteen_then_random = std::make_unique<MemoryBus>(type24_match);
    auto directional_then_random = std::make_unique<MemoryBus>(type24_match);
    auto unconditional_type24 = std::make_unique<MemoryBus>(type24_match);
    auto duplicate_unconditional_type24 = std::make_unique<MemoryBus>(type24_match);
    auto random_transform_type24 = std::make_unique<MemoryBus>(type24_match);
    auto duplicate_random_type24 = std::make_unique<MemoryBus>(type24_match);
    RoomCodeZeroActionState turning_type24 = type24_match_actions.state();
    turning_type24.object_byte_0b[0] = 0x82;
    type24_match_actions.restore(turning_type24);
    expect(type24_match_actions.supports_aligned_bank_six_spawn(
        type24_match, spawning_frame, &type24_match_sprites));
    turning_type24.object_byte_0b[0] = 0x42;
    turning_type24.object_byte_09[0] = 0x80;
    type24_match_actions.restore(turning_type24);
    expect(type24_match_actions.supports_aligned_bank_six_spawn(
        type24_match, spawning_frame, &type24_match_sprites));
    turning_type24.object_byte_0b[0] = 0x8F; // Reverse script +1 enters $90.
    type24_match_actions.restore(turning_type24);
    // The first ROM random byte is $F6: low bits two, so $9D81 keeps the
    // record and the spawn list can still be forecast exactly.
    expect(type24_match_actions.supports_aligned_bank_six_spawn(
        type24_match, spawning_frame, &type24_match_sprites));
    SpriteMotionState conversion_random = type24_match_sprites.state();
    conversion_random.random_index = 1; // Next ROM byte is $00: transforms.
    type24_match_sprites.restore(conversion_random);
    type24_match.memory[0x0108] = 1;
    expect(type24_match_actions.supports_aligned_bank_six_spawn(
        type24_match, spawning_frame, &type24_match_sprites));
    conversion_random.random_index = 0;
    type24_match_sprites.restore(conversion_random);
    type24_match.memory[0x0108] = 0;
    turning_type24.object_byte_0b[0] = 0xBF; // Reverse script +1 reaches $C0.
    type24_match_actions.restore(turning_type24);
    expect(type24_match_actions.supports_aligned_bank_six_spawn(
        type24_match, spawning_frame, &type24_match_sprites));
    type24_match_actions.import_legacy_state(type24_match);
    expect(type24_match_actions.advance_bank_six_body(type24_match,
        type24_match_sprites, type24_match_audio, spawning_frame) ==
        BankSixBodyResult::Complete);
    expect(type24_match.memory[0x0301] == 2 &&
           type24_match.memory[0x0310] == 0xD8 &&
           type24_match.memory[0x031A] == 0x40 &&
           type24_match.memory[0x031B] == 0x45 &&
           type24_match.memory[0x0320] == 0xCB);

    forward_turn_type24.memory[0x031B] = 0x8D;
    RoomCodeZeroActionManager forward_turn_actions;
    SpriteMotionManager forward_turn_sprites;
    AudioSequenceManager forward_turn_audio;
    forward_turn_actions.import_legacy_state(forward_turn_type24);
    forward_turn_sprites.import_legacy_state(forward_turn_type24);
    forward_turn_audio.import_legacy_state(forward_turn_type24);
    expect(forward_turn_actions.supports_aligned_bank_six_spawn(
        forward_turn_type24, spawning_frame, &forward_turn_sprites));
    expect(forward_turn_actions.advance_bank_six_body(forward_turn_type24,
        forward_turn_sprites, forward_turn_audio, spawning_frame) ==
        BankSixBodyResult::Complete);
    expect(forward_turn_type24.memory[0x0301] == 2 &&
           forward_turn_type24.memory[0x0310] == 0xD8 &&
           forward_turn_type24.memory[0x031B] == 0x90 &&
           (forward_turn_type24.memory[0x0319] & 0x80) != 0 &&
           forward_turn_type24.memory[0x0320] == 0xCB);

    reverse_safe_type24.memory[0x0319] = 0x80;
    reverse_safe_type24.memory[0x031B] = 0x92;
    RoomCodeZeroActionManager reverse_safe_actions;
    SpriteMotionManager reverse_safe_sprites;
    AudioSequenceManager reverse_safe_audio;
    reverse_safe_actions.import_legacy_state(reverse_safe_type24);
    reverse_safe_sprites.import_legacy_state(reverse_safe_type24);
    reverse_safe_audio.import_legacy_state(reverse_safe_type24);
    expect(reverse_safe_actions.supports_aligned_bank_six_spawn(
        reverse_safe_type24, spawning_frame, &reverse_safe_sprites));
    expect(reverse_safe_actions.advance_bank_six_body(reverse_safe_type24,
        reverse_safe_sprites, reverse_safe_audio, spawning_frame) ==
        BankSixBodyResult::Complete);
    expect(reverse_safe_type24.memory[0x0301] == 2 &&
           reverse_safe_type24.memory[0x0310] == 0xD8 &&
           reverse_safe_type24.memory[0x0319] == 0x80 &&
           reverse_safe_type24.memory[0x031B] == 0x93 &&
           reverse_safe_type24.memory[0x0320] == 0xCB);

    reverse_random_safe_type24->memory[0x0319] = 0x80;
    reverse_random_safe_type24->memory[0x031B] = 0x8F;
    RoomCodeZeroActionManager reverse_random_actions;
    SpriteMotionManager reverse_random_sprites;
    AudioSequenceManager reverse_random_audio;
    reverse_random_actions.import_legacy_state(*reverse_random_safe_type24);
    reverse_random_sprites.import_legacy_state(*reverse_random_safe_type24);
    reverse_random_audio.import_legacy_state(*reverse_random_safe_type24);
    expect(reverse_random_actions.supports_aligned_bank_six_spawn(
        *reverse_random_safe_type24, spawning_frame, &reverse_random_sprites));
    expect(reverse_random_actions.advance_bank_six_body(*reverse_random_safe_type24,
        reverse_random_sprites, reverse_random_audio, spawning_frame) ==
        BankSixBodyResult::Complete);
    expect(reverse_random_safe_type24->memory[0x0301] == 2 &&
           reverse_random_safe_type24->memory[0x0310] == 0xD8 &&
           reverse_random_safe_type24->memory[0x031B] == 0x90 &&
           reverse_random_safe_type24->memory[0x0108] == 2 &&
           reverse_random_safe_type24->memory[0x0320] == 0xCB);

    unconditional_type24->memory[0x0319] = 0x80;
    unconditional_type24->memory[0x031B] = 0xBF;
    RoomCodeZeroActionManager unconditional_actions;
    SpriteMotionManager unconditional_sprites;
    AudioSequenceManager unconditional_audio;
    unconditional_actions.import_legacy_state(*unconditional_type24);
    unconditional_sprites.import_legacy_state(*unconditional_type24);
    unconditional_audio.import_legacy_state(*unconditional_type24);
    expect(unconditional_actions.supports_aligned_bank_six_spawn(
        *unconditional_type24, spawning_frame, &unconditional_sprites));
    expect(unconditional_actions.advance_bank_six_body(*unconditional_type24,
        unconditional_sprites, unconditional_audio, spawning_frame) ==
        BankSixBodyResult::Complete);
    expect(unconditional_type24->memory[0x0301] == 2 &&
           unconditional_type24->memory[0x0310] == 0xD0 &&
           unconditional_type24->memory[0x031B] == 0xC0 &&
           unconditional_type24->memory[0x0320] == 0xCB);

    const std::uint8_t marker_after_transform =
        duplicate_unconditional_type24->memory[0xB5AD];
    expect(marker_after_transform != 0);
    duplicate_unconditional_type24->memory[0x0317] =
        static_cast<std::uint8_t>(0x80 | marker_after_transform);
    duplicate_unconditional_type24->memory[0x0319] = 0x80;
    duplicate_unconditional_type24->memory[0x031B] = 0xBF;
    RoomCodeZeroActionManager duplicate_unconditional_actions;
    SpriteMotionManager duplicate_unconditional_sprites;
    AudioSequenceManager duplicate_unconditional_audio;
    duplicate_unconditional_actions.import_legacy_state(*duplicate_unconditional_type24);
    duplicate_unconditional_sprites.import_legacy_state(*duplicate_unconditional_type24);
    duplicate_unconditional_audio.import_legacy_state(*duplicate_unconditional_type24);
    expect(duplicate_unconditional_actions.supports_aligned_bank_six_spawn(
        *duplicate_unconditional_type24, spawning_frame,
        &duplicate_unconditional_sprites));
    expect(duplicate_unconditional_actions.advance_bank_six_body(
        *duplicate_unconditional_type24, duplicate_unconditional_sprites,
        duplicate_unconditional_audio, spawning_frame) ==
        BankSixBodyResult::Complete);
    expect(duplicate_unconditional_type24->memory[0x0301] == 1 &&
           duplicate_unconditional_type24->memory[0x0310] == 0xD0 &&
           duplicate_unconditional_type24->memory[0x0317] ==
               marker_after_transform);

    // The next ROM random byte at cursor one is $00. $9D81 consumes it,
    // supplies X to $86CB, and transforms at the $90 gate before spawning.
    random_transform_type24->memory[0x0108] = 1;
    random_transform_type24->memory[0x0319] = 0x80;
    random_transform_type24->memory[0x031B] = 0x8F;
    RoomCodeZeroActionManager random_transform_actions;
    SpriteMotionManager random_transform_sprites;
    AudioSequenceManager random_transform_audio;
    random_transform_actions.import_legacy_state(*random_transform_type24);
    random_transform_sprites.import_legacy_state(*random_transform_type24);
    random_transform_audio.import_legacy_state(*random_transform_type24);
    expect(random_transform_actions.supports_aligned_bank_six_spawn(
        *random_transform_type24, spawning_frame, &random_transform_sprites));
    expect(random_transform_actions.advance_bank_six_body(
        *random_transform_type24, random_transform_sprites,
        random_transform_audio, spawning_frame) == BankSixBodyResult::Complete);
    expect(random_transform_type24->memory[0x0301] == 2 &&
           random_transform_type24->memory[0x0310] == 0xD0 &&
           random_transform_type24->memory[0x031B] == 0x90 &&
           random_transform_type24->memory[0x0108] == 3 &&
           random_transform_type24->memory[0x0320] == 0xCB);

    duplicate_random_type24->memory[0x0108] = 1;
    duplicate_random_type24->memory[0x0317] =
        static_cast<std::uint8_t>(0x80 | marker_after_transform);
    duplicate_random_type24->memory[0x0319] = 0x80;
    duplicate_random_type24->memory[0x031B] = 0x8F;
    RoomCodeZeroActionManager duplicate_random_actions;
    SpriteMotionManager duplicate_random_sprites;
    AudioSequenceManager duplicate_random_audio;
    duplicate_random_actions.import_legacy_state(*duplicate_random_type24);
    duplicate_random_sprites.import_legacy_state(*duplicate_random_type24);
    duplicate_random_audio.import_legacy_state(*duplicate_random_type24);
    expect(duplicate_random_actions.supports_aligned_bank_six_spawn(
        *duplicate_random_type24, spawning_frame, &duplicate_random_sprites));
    expect(duplicate_random_actions.advance_bank_six_body(*duplicate_random_type24,
        duplicate_random_sprites, duplicate_random_audio, spawning_frame) ==
        BankSixBodyResult::Complete);
    expect(duplicate_random_type24->memory[0x0301] == 1 &&
           duplicate_random_type24->memory[0x0310] == 0xD0 &&
           duplicate_random_type24->memory[0x0317] == marker_after_transform);

    // A preceding active type-eighteen handler only projects its record.
    // It preserves both the list and random cursor, so type twenty-four's
    // following $F6 draw is still predictable before aligned spawning.
    for (unsigned byte = 0; byte < 16; ++byte)
        projected_then_random->memory[0x0320 + byte] =
            projected_then_random->memory[0x0310 + byte];
    projected_then_random->memory[0x0301] = 2;
    projected_then_random->memory[0x0310] = 0xD2;
    projected_then_random->memory[0x0316] = 1;
    projected_then_random->memory[0x031A] = 0x80;
    projected_then_random->memory[0x031B] = 0x50;
    projected_then_random->memory[0x0329] = 0x80;
    projected_then_random->memory[0x032B] = 0x8F;
    auto projected_then_transform = std::make_unique<MemoryBus>(*projected_then_random);
    projected_then_transform->memory[0x0108] = 1; // Next draw is ROM $00.
    auto projected_then_duplicate = std::make_unique<MemoryBus>(*projected_then_transform);
    projected_then_duplicate->memory[0x0327] =
        static_cast<std::uint8_t>(0x80 | marker_after_transform);
    auto projected_then_unconditional =
        std::make_unique<MemoryBus>(*projected_then_random);
    projected_then_unconditional->memory[0x032B] = 0xBF;
    RoomCodeZeroActionManager projected_random_actions;
    SpriteMotionManager projected_random_sprites;
    AudioSequenceManager projected_random_audio;
    projected_random_actions.import_legacy_state(*projected_then_random);
    projected_random_sprites.import_legacy_state(*projected_then_random);
    projected_random_audio.import_legacy_state(*projected_then_random);
    RoomCodeZeroActionState safe_y_probe = projected_random_actions.state();
    safe_y_probe.object_byte_0b[1] = 0x92;
    projected_random_actions.restore(safe_y_probe);
    expect(projected_random_actions.supports_aligned_bank_six_spawn(
        *projected_then_random, spawning_frame, &projected_random_sprites));
    projected_random_actions.import_legacy_state(*projected_then_random);
    expect(projected_random_actions.supports_native_bank_six_objects(
        *projected_then_random, 0, &spawning_frame));
    expect(projected_random_actions.supports_aligned_bank_six_spawn(
        *projected_then_random, spawning_frame, &projected_random_sprites));
    expect(projected_random_actions.advance_bank_six_body(*projected_then_random,
        projected_random_sprites, projected_random_audio, spawning_frame) ==
        BankSixBodyResult::Complete);
    expect(projected_then_random->memory[0x0301] == 3 &&
           projected_then_random->memory[0x0310] == 0xD2 &&
           projected_then_random->memory[0x0320] == 0xD8 &&
           projected_then_random->memory[0x032B] == 0x90 &&
           projected_then_random->memory[0x0330] == 0xCB);

    RoomCodeZeroActionManager projected_transform_actions;
    SpriteMotionManager projected_transform_sprites;
    AudioSequenceManager projected_transform_audio;
    projected_transform_actions.import_legacy_state(*projected_then_transform);
    projected_transform_sprites.import_legacy_state(*projected_then_transform);
    projected_transform_audio.import_legacy_state(*projected_then_transform);
    expect(projected_transform_actions.supports_native_bank_six_objects(
        *projected_then_transform, 0, &spawning_frame));
    expect(projected_transform_actions.supports_aligned_bank_six_spawn(
        *projected_then_transform, spawning_frame, &projected_transform_sprites));
    expect(projected_transform_actions.advance_bank_six_body(*projected_then_transform,
        projected_transform_sprites, projected_transform_audio,
        spawning_frame) == BankSixBodyResult::Complete);
    expect(projected_then_transform->memory[0x0301] == 3 &&
           projected_then_transform->memory[0x0310] == 0xD2 &&
           projected_then_transform->memory[0x0320] == 0xD0 &&
           projected_then_transform->memory[0x032B] == 0x90 &&
           projected_then_transform->memory[0x0330] == 0xCB);

    RoomCodeZeroActionManager projected_duplicate_actions;
    SpriteMotionManager projected_duplicate_sprites;
    AudioSequenceManager projected_duplicate_audio;
    projected_duplicate_actions.import_legacy_state(*projected_then_duplicate);
    projected_duplicate_sprites.import_legacy_state(*projected_then_duplicate);
    projected_duplicate_audio.import_legacy_state(*projected_then_duplicate);
    expect(projected_duplicate_actions.supports_native_bank_six_objects(
        *projected_then_duplicate, 0, &spawning_frame));
    expect(projected_duplicate_actions.supports_aligned_bank_six_spawn(
        *projected_then_duplicate, spawning_frame, &projected_duplicate_sprites));
    expect(projected_duplicate_actions.advance_bank_six_body(*projected_then_duplicate,
        projected_duplicate_sprites, projected_duplicate_audio,
        spawning_frame) == BankSixBodyResult::Complete);
    expect(projected_then_duplicate->memory[0x0301] == 2 &&
           projected_then_duplicate->memory[0x0320] == 0xD0 &&
           projected_then_duplicate->memory[0x0327] == marker_after_transform);

    // The preceding $9C1E projection leaves CPU X at its template pointer.
    // The later $9D81 $C0 gate can inherit it and transform without a draw.
    RoomCodeZeroActionManager projected_unconditional_actions;
    SpriteMotionManager projected_unconditional_sprites;
    AudioSequenceManager projected_unconditional_audio;
    projected_unconditional_actions.import_legacy_state(*projected_then_unconditional);
    projected_unconditional_sprites.import_legacy_state(*projected_then_unconditional);
    projected_unconditional_audio.import_legacy_state(*projected_then_unconditional);
    expect(projected_unconditional_actions.supports_native_bank_six_objects(
        *projected_then_unconditional, 0, &spawning_frame));
    expect(projected_unconditional_actions.supports_aligned_bank_six_spawn(
        *projected_then_unconditional, spawning_frame,
        &projected_unconditional_sprites));
    expect(projected_unconditional_actions.advance_bank_six_body(
        *projected_then_unconditional, projected_unconditional_sprites,
        projected_unconditional_audio, spawning_frame) == BankSixBodyResult::Complete);
    expect(projected_then_unconditional->memory[0x0301] == 3 &&
           projected_then_unconditional->memory[0x0310] == 0xD2 &&
           projected_then_unconditional->memory[0x0320] == 0xD0 &&
           projected_then_unconditional->memory[0x032B] == 0xC0 &&
           projected_then_unconditional->memory[0x0330] == 0xCB);

    for (unsigned byte = 0; byte < 16; ++byte)
        type_sixteen_then_random->memory[0x0320 + byte] =
            type_sixteen_then_random->memory[0x0310 + byte];
    type_sixteen_then_random->memory[0x0301] = 2;
    type_sixteen_then_random->memory[0x0310] = 0xD0;
    type_sixteen_then_random->memory[0x0318] = 1;
    type_sixteen_then_random->memory[0x0319] = 0;
    type_sixteen_then_random->memory[0x031A] = 0x50;
    type_sixteen_then_random->memory[0x031B] = 0x40;
    type_sixteen_then_random->memory[0x0329] = 0x80;
    type_sixteen_then_random->memory[0x032B] = 0x8F;
    RoomCodeZeroActionManager type_sixteen_random_actions;
    SpriteMotionManager type_sixteen_random_sprites;
    AudioSequenceManager type_sixteen_random_audio;
    type_sixteen_random_actions.import_legacy_state(*type_sixteen_then_random);
    type_sixteen_random_sprites.import_legacy_state(*type_sixteen_then_random);
    type_sixteen_random_audio.import_legacy_state(*type_sixteen_then_random);
    expect(type_sixteen_random_actions.supports_native_bank_six_objects(
        *type_sixteen_then_random, 0, &spawning_frame));
    expect(type_sixteen_random_actions.supports_aligned_bank_six_spawn(
        *type_sixteen_then_random, spawning_frame, &type_sixteen_random_sprites));
    expect(type_sixteen_random_actions.advance_bank_six_body(
        *type_sixteen_then_random, type_sixteen_random_sprites,
        type_sixteen_random_audio, spawning_frame) == BankSixBodyResult::Complete);
    expect(type_sixteen_then_random->memory[0x0301] == 3 &&
           type_sixteen_then_random->memory[0x0310] == 0xD0 &&
           type_sixteen_then_random->memory[0x0320] == 0xD8 &&
           type_sixteen_then_random->memory[0x032B] == 0x90 &&
           type_sixteen_then_random->memory[0x0330] == 0xCB);

    for (unsigned byte = 0; byte < 16; ++byte)
        directional_then_random->memory[0x0320 + byte] =
            directional_then_random->memory[0x0310 + byte];
    directional_then_random->memory[0x0301] = 2;
    directional_then_random->memory[0x0310] = 0xC2;
    directional_then_random->memory[0x0318] = 2; // Live timer skips direction RNG.
    directional_then_random->memory[0x0319] = 0;
    directional_then_random->memory[0x031A] = 0x50;
    directional_then_random->memory[0x031B] = 0x50;
    directional_then_random->memory[0x0329] = 0x80;
    directional_then_random->memory[0x032B] = 0x8F;
    RoomCodeZeroActionManager directional_random_actions;
    SpriteMotionManager directional_random_sprites;
    AudioSequenceManager directional_random_audio;
    directional_random_actions.import_legacy_state(*directional_then_random);
    directional_random_sprites.import_legacy_state(*directional_then_random);
    directional_random_audio.import_legacy_state(*directional_then_random);
    expect(directional_random_actions.supports_native_bank_six_objects(
        *directional_then_random, 0, &spawning_frame));
    expect(directional_random_actions.supports_aligned_bank_six_spawn(
        *directional_then_random, spawning_frame, &directional_random_sprites));
    expect(directional_random_actions.advance_bank_six_body(
        *directional_then_random, directional_random_sprites,
        directional_random_audio, spawning_frame) == BankSixBodyResult::Complete);
    expect(directional_then_random->memory[0x0301] == 3 &&
           directional_then_random->memory[0x0310] == 0xC2 &&
           directional_then_random->memory[0x0320] == 0xD8 &&
           directional_then_random->memory[0x032B] == 0x90 &&
           directional_then_random->memory[0x0330] == 0xCB);

    MemoryBus projected_match;
    load_bank_six(projected_match, path);
    load_fixed_bank(projected_match, path);
    projected_match.memory[0x0102] = 4;
    projected_match.memory[0xB5AB] = 4; // Synthetic left-entry coordinate for fine scroll $40.
    projected_match.memory[0x0301] = 1;
    projected_match.memory[0x0310] = 0xD2; // Live $9C1E keeps count and marker.
    projected_match.memory[0x0316] = 1;
    projected_match.memory[0x031A] = 0x80;
    projected_match.memory[0x031B] = 0x50;
    RoomCodeZeroActionManager projected_actions;
    SpriteMotionManager projected_sprites;
    AudioSequenceManager projected_audio;
    projected_actions.import_legacy_state(projected_match);
    projected_sprites.import_legacy_state(projected_match);
    projected_audio.import_legacy_state(projected_match);
    expect(projected_actions.supports_aligned_bank_six_spawn(
        projected_match, spawning_frame));
    RoomCodeZeroActionState inactive_projected = projected_actions.state();
    inactive_projected.object_type_codes[0] = 0x92;
    projected_actions.restore(inactive_projected);
    expect(projected_actions.supports_aligned_bank_six_spawn(
        projected_match, spawning_frame));
    inactive_projected.object_type_codes[0] = 0xD2;
    projected_actions.restore(inactive_projected);
    expect(projected_actions.advance_bank_six_body(projected_match,
        projected_sprites, projected_audio, spawning_frame) ==
        BankSixBodyResult::Complete);
    expect(projected_match.memory[0x0301] == 2 &&
           projected_match.memory[0x0310] == 0xD2 &&
           projected_match.memory[0x0320] == 0xCB);

    MemoryBus moving_match;
    load_bank_six(moving_match, path);
    load_fixed_bank(moving_match, path);
    moving_match.memory[0x0102] = 4;
    moving_match.memory[0xB5AB] = 4; // Synthetic left-entry coordinate for fine scroll $40.
    moving_match.memory[0x0301] = 1;
    moving_match.memory[0x0310] = 0xC9; // Type nine, visible after $91C6.
    moving_match.memory[0x0316] = 1;
    moving_match.memory[0x0318] = 1; // Keep the current script cursor.
    moving_match.memory[0x0319] = 0x40; // $926B script moves right three.
    moving_match.memory[0x031A] = 0x50;
    moving_match.memory[0x031B] = 0x80;
    auto moving_then_random = std::make_unique<MemoryBus>(moving_match);
    moving_then_random->memory[0x0301] = 2;
    moving_then_random->memory[0x0320] = 0xD8;
    moving_then_random->memory[0x0326] = 1;
    moving_then_random->memory[0x0328] = 1;
    moving_then_random->memory[0x0329] = 0x80;
    moving_then_random->memory[0x032A] = 0x42;
    moving_then_random->memory[0x032B] = 0x8F;
    RoomCodeZeroActionManager moving_actions;
    SpriteMotionManager moving_sprites;
    AudioSequenceManager moving_audio;
    moving_actions.import_legacy_state(moving_match);
    moving_sprites.import_legacy_state(moving_match);
    moving_audio.import_legacy_state(moving_match);
    expect(moving_actions.supports_native_bank_six_objects(moving_match, 0));
    expect(moving_actions.supports_aligned_bank_six_spawn(
        moving_match, spawning_frame));
    RoomCodeZeroActionState offscreen = moving_actions.state();
    offscreen.object_byte_09[0] = 0x41;
    moving_actions.restore(offscreen);
    expect(moving_actions.supports_aligned_bank_six_spawn(
        moving_match, spawning_frame));
    offscreen = moving_actions.state();
    offscreen.object_byte_09[0] = 0x40;
    offscreen.object_byte_0b[0] = 0xE7; // Script adds two: $E9 is hidden.
    moving_actions.restore(offscreen);
    expect(moving_actions.supports_aligned_bank_six_spawn(
        moving_match, spawning_frame));
    moving_actions.import_legacy_state(moving_match);
    expect(moving_actions.advance_bank_six_body(moving_match,
        moving_sprites, moving_audio, spawning_frame) ==
        BankSixBodyResult::Complete);
    expect(moving_match.memory[0x0301] == 2 &&
           moving_match.memory[0x0310] == 0xC9 &&
           moving_match.memory[0x031A] == 0x53 &&
           moving_match.memory[0x0320] == 0xCB);

    // $91C6 never advances the random cursor. Its projected record can
    // precede a reverse type-twenty-four $90 gate without losing the
    // exact next-byte forecast or the aligned spawn.
    RoomCodeZeroActionManager moving_random_actions;
    SpriteMotionManager moving_random_sprites;
    AudioSequenceManager moving_random_audio;
    moving_random_actions.import_legacy_state(*moving_then_random);
    moving_random_sprites.import_legacy_state(*moving_then_random);
    moving_random_audio.import_legacy_state(*moving_then_random);
    expect(moving_random_actions.supports_native_bank_six_objects(
        *moving_then_random, 0, &spawning_frame));
    expect(moving_random_actions.supports_aligned_bank_six_spawn(
        *moving_then_random, spawning_frame, &moving_random_sprites));
    expect(moving_random_actions.advance_bank_six_body(*moving_then_random,
        moving_random_sprites, moving_random_audio, spawning_frame) ==
        BankSixBodyResult::Complete);
    expect(moving_then_random->memory[0x0301] == 3 &&
           moving_then_random->memory[0x0310] == 0xC9 &&
           moving_then_random->memory[0x0320] == 0xD8 &&
           moving_then_random->memory[0x032B] == 0x90 &&
           moving_then_random->memory[0x0330] == 0xCB);

    MemoryBus next_frame_match;
    load_bank_six(next_frame_match, path);
    load_fixed_bank(next_frame_match, path);
    next_frame_match.memory[0x0102] = 4;
    next_frame_match.memory[0xB5AB] = 4; // Synthetic left-entry coordinate for fine scroll $40.
    next_frame_match.memory[0x0301] = 1;
    next_frame_match.memory[0x0310] = 0xC9;
    next_frame_match.memory[0x0316] = 1;
    next_frame_match.memory[0x0319] = 0x40;
    next_frame_match.memory[0x031A] = 0x50;
    next_frame_match.memory[0x031B] = 0x80;
    RoomCodeZeroActionManager next_frame_actions;
    SpriteMotionManager next_frame_sprites;
    AudioSequenceManager next_frame_audio;
    next_frame_actions.import_legacy_state(next_frame_match);
    next_frame_sprites.import_legacy_state(next_frame_match);
    next_frame_audio.import_legacy_state(next_frame_match);
    expect(next_frame_actions.supports_aligned_bank_six_spawn(
        next_frame_match, spawning_frame));
    RoomCodeZeroActionState past_script = next_frame_actions.state();
    past_script.object_byte_0e[0] = 12; // $926B has thirteen frames.
    next_frame_actions.restore(past_script);
    expect(!next_frame_actions.supports_aligned_bank_six_spawn(
        next_frame_match, spawning_frame));
    next_frame_actions.import_legacy_state(next_frame_match);
    expect(next_frame_actions.advance_bank_six_body(next_frame_match,
        next_frame_sprites, next_frame_audio, spawning_frame) ==
        BankSixBodyResult::Complete);
    expect(next_frame_match.memory[0x0301] == 2 &&
           next_frame_match.memory[0x031E] == 1 &&
           next_frame_match.memory[0x0320] == 0xCB);

    for (const std::uint8_t existing_type : {
             std::uint8_t{0xC0}, std::uint8_t{0xC2},
             std::uint8_t{0xC3}, std::uint8_t{0xC4},
             std::uint8_t{0xC5}, std::uint8_t{0xC7},
             std::uint8_t{0xCD}, std::uint8_t{0xCF},
             std::uint8_t{0xD0}, std::uint8_t{0xD7},
             std::uint8_t{0xDA}, std::uint8_t{0xDB},
             std::uint8_t{0xDC}, std::uint8_t{0xDE},
             std::uint8_t{0xE0}, std::uint8_t{0xE2},
             std::uint8_t{0xE4}, std::uint8_t{0xE5},
             std::uint8_t{0xE7}}) {
        MemoryBus fixed_script_match;
        load_bank_six(fixed_script_match, path);
        load_fixed_bank(fixed_script_match, path);
        fixed_script_match.memory[0x0102] = 4;
        fixed_script_match.memory[0xB5AB] = 4; // Synthetic left-entry coordinate for fine scroll $40.
        fixed_script_match.memory[0x0301] = 1;
        fixed_script_match.memory[0x0310] = existing_type;
        fixed_script_match.memory[0x0316] = 1;
        fixed_script_match.memory[0x0318] = 1;
        fixed_script_match.memory[0x031A] = 0x50;
        fixed_script_match.memory[0x031B] = 0x80;
        RoomCodeZeroActionManager fixed_script_actions;
        SpriteMotionManager fixed_script_sprites;
        AudioSequenceManager fixed_script_audio;
        fixed_script_actions.import_legacy_state(fixed_script_match);
        fixed_script_sprites.import_legacy_state(fixed_script_match);
        fixed_script_audio.import_legacy_state(fixed_script_match);
        expect(fixed_script_actions.supports_native_bank_six_objects(
            fixed_script_match, 0));
        expect(fixed_script_actions.supports_aligned_bank_six_spawn(
            fixed_script_match, spawning_frame));
        if (existing_type == 0xC0 || existing_type == 0xC2 ||
            existing_type == 0xD0 || existing_type == 0xD7 ||
            existing_type == 0xDB || existing_type == 0xE5) {
            RoomCodeZeroActionState changing_cursor = fixed_script_actions.state();
            changing_cursor.object_byte_08[0] = 0;
            fixed_script_actions.restore(changing_cursor);
            expect(fixed_script_actions.supports_aligned_bank_six_spawn(
                fixed_script_match, spawning_frame) != (existing_type == 0xC2));
            fixed_script_actions.import_legacy_state(fixed_script_match);
        }
        if (existing_type == 0xD0) {
            RoomCodeZeroActionState retiring = fixed_script_actions.state();
            retiring.object_byte_08[0] = 0;
            retiring.object_byte_0e[0] = 4; // The fifth frame ends $9A4A.
            fixed_script_actions.restore(retiring);
            expect(fixed_script_actions.supports_aligned_bank_six_spawn(
                fixed_script_match, spawning_frame));
            fixed_script_actions.import_legacy_state(fixed_script_match);
        }
        RoomCodeZeroActionState other_screen = fixed_script_actions.state();
        other_screen.object_byte_09[0] = 1;
        fixed_script_actions.restore(other_screen);
        expect(fixed_script_actions.supports_aligned_bank_six_spawn(
            fixed_script_match, spawning_frame));
        fixed_script_actions.import_legacy_state(fixed_script_match);
        if (existing_type == 0xC0 || existing_type == 0xD0 ||
            existing_type == 0xD7 || existing_type == 0xDB ||
            existing_type == 0xE5) {
            fixed_script_match.memory[0x0318] = 0;
            if (existing_type == 0xE5)
                fixed_script_match.memory[0x031E] = 4; // Reset after frame 5.
            fixed_script_actions.import_legacy_state(fixed_script_match);
            expect(fixed_script_actions.supports_aligned_bank_six_spawn(
                fixed_script_match, spawning_frame));
        }
        expect(fixed_script_actions.advance_bank_six_body(fixed_script_match,
            fixed_script_sprites, fixed_script_audio, spawning_frame) ==
            BankSixBodyResult::Complete);
        expect(fixed_script_match.memory[0x0301] == 2 &&
               fixed_script_match.memory[0x0310] == existing_type &&
               fixed_script_match.memory[0x0320] == 0xCB);
        if (existing_type == 0xE5)
            expect(fixed_script_match.memory[0x031E] == 0);
    }
    MemoryBus odd_projectile;
    load_bank_six(odd_projectile, path);
    load_fixed_bank(odd_projectile, path);
    odd_projectile.memory[0x0102] = 4;
    odd_projectile.memory[0xB5AB] = 4; // Synthetic left-entry coordinate for fine scroll $40.
    odd_projectile.memory[0x0301] = 1;
    odd_projectile.memory[0x0310] = 0xD6; // $9C2E/$9C55, type twenty-two.
    odd_projectile.memory[0x0316] = 1;
    odd_projectile.memory[0x0318] = 1;
    odd_projectile.memory[0x031A] = 0x50;
    odd_projectile.memory[0x031B] = 0x80;
    RoomCodeZeroActionManager odd_actions;
    SpriteMotionManager odd_sprites;
    AudioSequenceManager odd_audio;
    odd_actions.import_legacy_state(odd_projectile);
    odd_sprites.import_legacy_state(odd_projectile);
    odd_audio.import_legacy_state(odd_projectile);
    BankSixFrameContext odd_frame = spawning_frame;
    odd_frame.frame_counter = 1;
    expect(odd_actions.supports_native_bank_six_objects(odd_projectile, 1));
    expect(odd_actions.supports_aligned_bank_six_spawn(
        odd_projectile, spawning_frame));
    RoomCodeZeroActionState firing_timer = odd_actions.state();
    firing_timer.object_byte_08[0] = 0x0A;
    odd_actions.restore(firing_timer);
    expect(!odd_actions.supports_aligned_bank_six_spawn(
        odd_projectile, spawning_frame));
    odd_actions.import_legacy_state(odd_projectile);
    expect(odd_actions.supports_aligned_bank_six_spawn(
        odd_projectile, odd_frame));
    MemoryBus even_projectile = odd_projectile;
    RoomCodeZeroActionManager even_actions;
    SpriteMotionManager even_sprites;
    AudioSequenceManager even_audio;
    even_actions.import_legacy_state(even_projectile);
    even_sprites.import_legacy_state(even_projectile);
    even_audio.import_legacy_state(even_projectile);
    expect(even_actions.advance_bank_six_body(even_projectile,
        even_sprites, even_audio, spawning_frame) == BankSixBodyResult::Complete);
    expect(even_projectile.memory[0x0301] == 2 &&
           even_projectile.memory[0x0310] == 0xD6 &&
           even_projectile.memory[0x0320] == 0xCB);
    MemoryBus no_projectile = odd_projectile;
    no_projectile.memory[0x0318] = 0x0A; // $9C55 sees timer nine.
    no_projectile.memory[0x0108] = 8; // Next $C2B9 byte is $EC.
    RoomCodeZeroActionManager no_projectile_actions;
    SpriteMotionManager no_projectile_sprites;
    AudioSequenceManager no_projectile_audio;
    no_projectile_actions.import_legacy_state(no_projectile);
    no_projectile_sprites.import_legacy_state(no_projectile);
    no_projectile_audio.import_legacy_state(no_projectile);
    expect(no_projectile_sprites.peek_next_random_value(no_projectile) == 0xEC);
    expect(no_projectile_sprites.state().random_index == 8 &&
           no_projectile.memory[0x0108] == 8);
    expect(!no_projectile_actions.supports_aligned_bank_six_spawn(
        no_projectile, spawning_frame));
    SpriteMotionState risky_random = no_projectile_sprites.state();
    risky_random.random_index = 0; // Next $C2B9 byte is $F6.
    no_projectile_sprites.restore(risky_random);
    expect(no_projectile_actions.supports_aligned_bank_six_spawn(
        no_projectile, spawning_frame, &no_projectile_sprites));
    MemoryBus predicted_projectile = no_projectile;
    RoomCodeZeroActionManager predicted_actions;
    SpriteMotionManager predicted_sprites;
    AudioSequenceManager predicted_audio;
    predicted_actions.import_legacy_state(predicted_projectile);
    predicted_sprites.restore(risky_random);
    predicted_audio.import_legacy_state(predicted_projectile);
    expect(predicted_actions.advance_bank_six_body(predicted_projectile,
        predicted_sprites, predicted_audio, spawning_frame) ==
        BankSixBodyResult::Complete);
    expect(predicted_projectile.memory[0x0301] == 3 &&
           predicted_projectile.memory[0x0320] == 0xD7 &&
           predicted_projectile.memory[0x0330] == 0xCB);
    no_projectile_sprites.import_legacy_state(no_projectile);
    expect(no_projectile_actions.supports_aligned_bank_six_spawn(
        no_projectile, spawning_frame, &no_projectile_sprites));
    expect(no_projectile_sprites.state().random_index == 8 &&
           no_projectile.memory[0x0108] == 8);
    expect(no_projectile_actions.advance_bank_six_body(no_projectile,
        no_projectile_sprites, no_projectile_audio, spawning_frame) ==
        BankSixBodyResult::Complete);
    expect(no_projectile.memory[0x0301] == 2 &&
           no_projectile.memory[0x0310] == 0xD6 &&
           no_projectile.memory[0x0320] == 0xCB &&
           no_projectile.memory[0x0108] == 10);
    expect(odd_actions.advance_bank_six_body(odd_projectile,
        odd_sprites, odd_audio, odd_frame) == BankSixBodyResult::Complete);
    expect(odd_projectile.memory[0x0301] == 2 &&
           odd_projectile.memory[0x0310] == 0xD6 &&
           odd_projectile.memory[0x0320] == 0xCB);
    expect(spawn_actions.supports_aligned_bank_six_spawn(spawned, spawning_frame));
    expect(spawn_actions.advance_bank_six_body(spawned, spawn_sprites,
           spawn_audio, spawning_frame) == BankSixBodyResult::Complete);
    expect(spawned.memory[0x0301] == 1 && spawned.memory[0x0310] == 0xCB &&
           spawned.memory[0x0317] == 1 && spawned.memory[0x0318] == 1 &&
           spawned.memory[0x0319] == 0x30 && spawned.memory[0x031A] == 0x40);

    MemoryBus spawned_type35;
    load_bank_six(spawned_type35, path);
    load_fixed_bank(spawned_type35, path);
    spawned_type35.memory[0x0102] = 4;
    spawned_type35.memory[0xB5AB] = 4; // Synthetic left-entry coordinate for fine scroll $40.
    spawned_type35.memory[0xB5AA] = 35;
    RoomCodeZeroActionManager type35_actions;
    SpriteMotionManager type35_sprites;
    AudioSequenceManager type35_audio;
    type35_actions.import_legacy_state(spawned_type35);
    type35_sprites.import_legacy_state(spawned_type35);
    type35_audio.import_legacy_state(spawned_type35);
    expect(type35_actions.supports_aligned_bank_six_spawn(
        spawned_type35, spawning_frame));
    expect(type35_actions.advance_bank_six_body(spawned_type35,
        type35_sprites, type35_audio, spawning_frame) ==
        BankSixBodyResult::Complete);
    expect(spawned_type35.memory[0x0301] == 1 &&
           spawned_type35.memory[0x0310] == 0xE3 &&
           spawned_type35.memory[0x0318] == 0x0C);

    MemoryBus spawned_type37;
    load_bank_six(spawned_type37, path);
    load_fixed_bank(spawned_type37, path);
    spawned_type37.memory[0x0102] = 4;
    spawned_type37.memory[0xB5AB] = 4; // Synthetic left-entry coordinate for fine scroll $40.
    spawned_type37.memory[0xB5AA] = 37;
    RoomCodeZeroActionManager type37_actions;
    SpriteMotionManager type37_sprites;
    AudioSequenceManager type37_audio;
    type37_actions.import_legacy_state(spawned_type37);
    type37_sprites.import_legacy_state(spawned_type37);
    type37_audio.import_legacy_state(spawned_type37);
    expect(type37_actions.supports_aligned_bank_six_spawn(
        spawned_type37, spawning_frame));
    expect(type37_actions.advance_bank_six_body(spawned_type37,
        type37_sprites, type37_audio, spawning_frame) ==
        BankSixBodyResult::Complete);
    expect(spawned_type37.memory[0x0301] == 1 &&
           spawned_type37.memory[0x0310] == 0xE5 &&
           spawned_type37.memory[0x0318] == 0x0C);

    for (const auto& choice : {
             std::array<std::uint8_t, 2>{34, 0xE2},
             std::array<std::uint8_t, 2>{39, 0xE7}}) {
        MemoryBus spawned_fixed;
        load_bank_six(spawned_fixed, path);
        load_fixed_bank(spawned_fixed, path);
        spawned_fixed.memory[0x0102] = 4;
        spawned_fixed.memory[0xB5AB] = 4; // Synthetic left-entry coordinate for fine scroll $40.
        spawned_fixed.memory[0xB5AA] = choice[0];
        RoomCodeZeroActionManager fixed_actions;
        SpriteMotionManager fixed_sprites;
        AudioSequenceManager fixed_audio;
        fixed_actions.import_legacy_state(spawned_fixed);
        fixed_sprites.import_legacy_state(spawned_fixed);
        fixed_audio.import_legacy_state(spawned_fixed);
        expect(fixed_actions.supports_aligned_bank_six_spawn(
            spawned_fixed, spawning_frame));
        expect(fixed_actions.advance_bank_six_body(spawned_fixed,
            fixed_sprites, fixed_audio, spawning_frame) ==
            BankSixBodyResult::Complete);
        expect(spawned_fixed.memory[0x0301] == 1 &&
               spawned_fixed.memory[0x0310] == choice[1] &&
               spawned_fixed.memory[0x0318] == 0x3F);
    }

    for (const auto& choice : {
             std::array<std::uint8_t, 3>{25, 0xD9, 0x0C},
             std::array<std::uint8_t, 3>{27, 0xDB, 0x20},
             std::array<std::uint8_t, 3>{29, 0xDD, 0x20},
             std::array<std::uint8_t, 3>{31, 0xDF, 0x08}}) {
        MemoryBus spawned_side;
        load_bank_six(spawned_side, path);
        load_fixed_bank(spawned_side, path);
        spawned_side.memory[0x0102] = 4;
        spawned_side.memory[0xB5AB] = 4; // Synthetic left-entry coordinate for fine scroll $40.
        spawned_side.memory[0xB5AA] = choice[0];
        RoomCodeZeroActionManager side_actions;
        SpriteMotionManager side_sprites;
        AudioSequenceManager side_audio;
        side_actions.import_legacy_state(spawned_side);
        side_sprites.import_legacy_state(spawned_side);
        side_audio.import_legacy_state(spawned_side);
        expect(side_actions.supports_aligned_bank_six_spawn(
            spawned_side, spawning_frame));
        expect(side_actions.advance_bank_six_body(spawned_side,
            side_sprites, side_audio, spawning_frame) ==
            BankSixBodyResult::Complete);
        expect(spawned_side.memory[0x0301] == 1 &&
               spawned_side.memory[0x0310] == choice[1] &&
               spawned_side.memory[0x0318] == choice[2]);
        if (choice[0] == 31)
            expect(spawned_side.memory[0x06E1] == 0x32 &&
                   spawned_side.memory[0x0118] == 0x3E);
    }

    MemoryBus spawned_pair;
    load_bank_six(spawned_pair, path);
    load_fixed_bank(spawned_pair, path);
    spawned_pair.memory[0x0102] = 4;
    spawned_pair.memory[0xB5AB] = 4; // Synthetic left-entry coordinate for fine scroll $40.
    spawned_pair.memory[0xB5AA] = 24;
    RoomCodeZeroActionManager pair_actions;
    SpriteMotionManager pair_sprites;
    AudioSequenceManager pair_audio;
    pair_actions.import_legacy_state(spawned_pair);
    pair_sprites.import_legacy_state(spawned_pair);
    pair_audio.import_legacy_state(spawned_pair);
    expect(pair_actions.supports_aligned_bank_six_spawn(
        spawned_pair, spawning_frame));
    expect(pair_actions.advance_bank_six_body(spawned_pair, pair_sprites,
        pair_audio, spawning_frame) == BankSixBodyResult::Complete);
    expect(spawned_pair.memory[0x0301] == 2 &&
           spawned_pair.memory[0x0310] == 0xD8 &&
           spawned_pair.memory[0x0320] == 0xD8 &&
           spawned_pair.memory[0x06E1] == 0x3D &&
           spawned_pair.memory[0x0118] == 2);

    MemoryBus unsupported_spawn;
    load_bank_six(unsupported_spawn, path);
    unsupported_spawn.memory[0x0102] = 4;
    unsupported_spawn.memory[0xB5AB] = 4; // Synthetic left-entry coordinate for fine scroll $40.
    unsupported_spawn.memory[0x8158 + 0x0B * 2] = 0xFF;
    unsupported_spawn.memory[0x8159 + 0x0B * 2] = 0xFF;
    RoomCodeZeroActionManager unsupported_actions;
    unsupported_actions.import_legacy_state(unsupported_spawn);
    expect(!unsupported_actions.supports_aligned_bank_six_spawn(
        unsupported_spawn, spawning_frame));
}

void check_final_object_retirement_before_spawn(const char* path) {
    BankSixFrameContext frame{};
    frame.active_room = 1;
    frame.fine_scroll = 0x40;
    frame.player_x = 0x78;
    frame.held_buttons = 0x40;
    for (const std::uint8_t initial_count : {std::uint8_t{1}, std::uint8_t{9}})
    for (const std::uint8_t retiring_type : {
             std::uint8_t{0x92}, std::uint8_t{0xE5}, std::uint8_t{0xD0}}) {
        auto bus = std::make_unique<MemoryBus>();
        load_bank_six(*bus, path);
        load_fixed_bank(*bus, path);
        bus->memory[0x0102] = 4;
        bus->memory[0xB5AB] = 4; // Synthetic left-entry coordinate for fine scroll $40.
        bus->memory[0x0301] = initial_count;
        const std::uint8_t spawn_marker = bus->memory[0xB5AD];
        expect(spawn_marker != 0);
        for (std::uint8_t slot = 0; slot < initial_count; ++slot) {
            const auto record = static_cast<std::uint16_t>(0x0310 + slot * 16);
            bus->memory[record] = slot + 1 == initial_count ? retiring_type : 0xF0;
            bus->memory[record + 6] = 1;
            bus->memory[record + 7] = slot + 1 == initial_count ? spawn_marker : 0;
            if (slot + 1 == initial_count && retiring_type == 0xE5) {
                bus->memory[record + 8] = 1; // Live $A621 script frame.
                bus->memory[record + 9] = 0;
                bus->memory[record + 10] = 0x40;
                bus->memory[record + 11] = 0xF0; // Outside visible Y.
                bus->memory[record + 14] = 0;
            }
            if (slot + 1 == initial_count && retiring_type == 0xD0) {
                bus->memory[record + 8] = 0;
                bus->memory[record + 9] = 0;
                bus->memory[record + 14] = 4; // Fifth $9A4A frame ends.
            }
        }
        RoomCodeZeroActionManager actions;
        SpriteMotionManager sprites;
        AudioSequenceManager audio;
        actions.import_legacy_state(*bus);
        sprites.import_legacy_state(*bus);
        audio.import_legacy_state(*bus);
        expect(actions.supports_native_bank_six_objects(*bus, 0, &frame));
        expect(actions.supports_aligned_bank_six_spawn(*bus, frame, &sprites));
        expect(actions.advance_bank_six_body(*bus, sprites, audio, frame) ==
            BankSixBodyResult::Complete);
        const auto replacement = static_cast<std::uint16_t>(
            0x0310 + (initial_count - 1) * 16);
        expect(bus->memory[0x0301] == initial_count &&
               bus->memory[replacement] == 0xCB);
    }
}

void check_final_script_cull_before_spawn(const char* path) {
    BankSixFrameContext frame{};
    frame.active_room = 1;
    frame.fine_scroll = 0x40;
    frame.player_x = 0x78;
    frame.held_buttons = 0x40;
    constexpr std::array<std::uint8_t, 20> scripted_types{
        0xC0, 0xC2, 0xC3, 0xC4, 0xC5, 0xC7, 0xC9, 0xCD, 0xCF, 0xD0,
        0xD7, 0xDA, 0xDB, 0xDC, 0xDE, 0xE0, 0xE2, 0xE4, 0xE5, 0xE7};
    for (const std::uint8_t count : {std::uint8_t{1}, std::uint8_t{9}})
    for (const std::uint8_t type : scripted_types) {
        auto bus = std::make_unique<MemoryBus>();
        load_bank_six(*bus, path);
        load_fixed_bank(*bus, path);
        bus->memory[0x0102] = 4;
        bus->memory[0xB5AB] = 4; // Synthetic left-entry coordinate for fine scroll $40.
        bus->memory[0x0301] = count;
        const std::uint8_t marker = bus->memory[0xB5AD];
        expect(marker != 0);
        for (std::uint8_t slot = 0; slot < count; ++slot) {
            const auto record = static_cast<std::uint16_t>(0x0310 + slot * 16);
            bus->memory[record] = slot + 1 == count ? type : 0xF0;
            bus->memory[record + 6] = 1;
            if (slot + 1 != count)
                continue;
            bus->memory[record + 7] = marker;
            bus->memory[record + 8] = 1; // Stay on the current script frame.
            bus->memory[record + 9] = 1; // World coarse one, screen coarse zero.
            bus->memory[record + 10] = 0x80;
            bus->memory[record + 11] = 0x80;
            bus->memory[record + 14] = 0;
        }
        RoomCodeZeroActionManager actions;
        SpriteMotionManager sprites;
        AudioSequenceManager audio;
        actions.import_legacy_state(*bus);
        sprites.import_legacy_state(*bus);
        audio.import_legacy_state(*bus);
        expect(actions.supports_native_bank_six_objects(*bus, 0, &frame));
        expect(actions.supports_aligned_bank_six_spawn(*bus, frame, &sprites));
        expect(actions.advance_bank_six_body(*bus, sprites, audio, frame) ==
            BankSixBodyResult::Complete);
        const auto replacement = static_cast<std::uint16_t>(
            0x0310 + (count - 1) * 16);
        expect(bus->memory[0x0301] == count &&
               bus->memory[replacement] == 0xCB);
    }
}

void check_first_object_compaction_before_spawn(const char* path) {
    BankSixFrameContext frame{};
    frame.active_room = 1;
    frame.fine_scroll = 0x40;
    frame.player_x = 0x78;
    frame.held_buttons = 0x40;
    constexpr std::uint8_t initial_count = 2;
    for (const bool spent_second : {false, true}) {
        auto bus = std::make_unique<MemoryBus>();
        load_bank_six(*bus, path);
        load_fixed_bank(*bus, path);
        bus->memory[0x0102] = 4;
        bus->memory[0xB5AB] = 4; // Synthetic left-entry coordinate for fine scroll $40.
        bus->memory[0x0301] = initial_count;
        bus->memory[0x0310] = 0xC9; // $91C6 projects offscreen and removes.
        bus->memory[0x0316] = 1;
        bus->memory[0x0318] = 1;
        bus->memory[0x0319] = 1;
        bus->memory[0x031A] = 0x80;
        bus->memory[0x031B] = 0x80;
        bus->memory[0x0320] = 0xD8; // Shifted into slot zero, then skipped.
        bus->memory[0x0326] = spent_second ? 0 : 1;
        bus->memory[0x0327] = spent_second ?
            static_cast<std::uint8_t>(0x80 | bus->memory[0xB5AD]) : 0;
        for (std::uint8_t slot = 2; slot < initial_count; ++slot) {
            const auto record = static_cast<std::uint16_t>(0x0310 + slot * 16);
            bus->memory[record] = 0xF0; // Masked type $30 is skipped.
            bus->memory[record + 6] = 1;
            bus->memory[record + 7] = 0;
        }
        RoomCodeZeroActionManager actions;
        SpriteMotionManager sprites;
        AudioSequenceManager audio;
        actions.import_legacy_state(*bus);
        sprites.import_legacy_state(*bus);
        audio.import_legacy_state(*bus);
        expect(actions.supports_native_bank_six_objects(*bus, 0, &frame));
        expect(actions.supports_aligned_bank_six_spawn(*bus, frame, &sprites));
        expect(actions.advance_bank_six_body(*bus, sprites, audio, frame) ==
            BankSixBodyResult::Complete);
        expect(bus->memory[0x0301] == static_cast<std::uint8_t>(
                   initial_count - (spent_second ? 1 : 0)) &&
               bus->memory[0x0310] == (spent_second ? 0xD0 : 0xD8));
        if (!spent_second)
            expect(bus->memory[0x0310 + (initial_count - 1) * 16] == 0xCB);
    }
}

void check_first_object_compaction_with_inert_tail(const char* path) {
    BankSixFrameContext frame{};
    frame.active_room = 1;
    frame.fine_scroll = 0x40;
    frame.player_x = 0x78;
    frame.held_buttons = 0x40;
    for (const std::uint8_t initial_count : {std::uint8_t{3}, std::uint8_t{9}})
    for (const bool duplicate : {false, true}) {
        auto bus = std::make_unique<MemoryBus>();
        load_bank_six(*bus, path);
        load_fixed_bank(*bus, path);
        // $8290 adds $10 to the pointer and increments the cursor;
        // $C479-$C480 backs the pointer up after compaction.
        expect(bus->memory[0x8290] == 0xA5 &&
               bus->memory[0x8293] == 0x69 && bus->memory[0x8294] == 0x10 &&
               bus->memory[0x8296] == 0x00 && bus->memory[0x8297] == 0xEE &&
               bus->memory[0xC479] == 0xA5 && bus->memory[0xC47C] == 0xE9 &&
               bus->memory[0xC47D] == 0x10);
        bus->memory[0x0102] = 4;
        bus->memory[0xB5AB] = 4; // Synthetic left-entry coordinate for fine scroll $40.
        bus->memory[0x0301] = initial_count;
        bus->memory[0x0310] = 0xC9; // $91C6 removes the hidden first object.
        bus->memory[0x0316] = 1;
        bus->memory[0x0318] = 1;
        bus->memory[0x0319] = 1;
        bus->memory[0x031A] = 0x80;
        bus->memory[0x031B] = 0x80;
        for (std::uint8_t slot = 1; slot < initial_count; ++slot) {
            const auto record = static_cast<std::uint16_t>(0x0310 + slot * 16);
            bus->memory[record] = 0xF0; // Masked type $30: dispatch skip.
            bus->memory[record + 6] = 1;
            bus->memory[record + 7] = duplicate && slot == 1 ?
                bus->memory[0xB5AD] : 0;
        }
        RoomCodeZeroActionManager actions;
        SpriteMotionManager sprites;
        AudioSequenceManager audio;
        actions.import_legacy_state(*bus);
        sprites.import_legacy_state(*bus);
        audio.import_legacy_state(*bus);
        expect(actions.supports_native_bank_six_objects(*bus, 0, &frame));
        expect(actions.supports_aligned_bank_six_spawn(*bus, frame, &sprites));
        expect(actions.advance_bank_six_body(*bus, sprites, audio, frame) ==
            BankSixBodyResult::Complete);
        expect(bus->memory[0x0301] == static_cast<std::uint8_t>(
            initial_count - (duplicate ? 1 : 0)));
        expect(bus->memory[0x0310] == 0xF0);
        if (!duplicate)
            expect(bus->memory[0x0310 + (initial_count - 1) * 16] == 0xCB);
    }
}

void check_two_object_retirements_before_spawn(const char* path) {
    BankSixFrameContext frame{};
    frame.active_room = 1;
    frame.fine_scroll = 0x40;
    frame.player_x = 0x78;
    frame.held_buttons = 0x40;
    for (const std::uint8_t initial_count : {std::uint8_t{3}, std::uint8_t{9}})
    for (const bool duplicate : {false, true})
    for (const bool spent_survivor : {false, true}) {
        if (spent_survivor && initial_count != 3)
            continue;
        auto bus = std::make_unique<MemoryBus>();
        load_bank_six(*bus, path);
        load_fixed_bank(*bus, path);
        bus->memory[0x0102] = 4;
        bus->memory[0xB5AB] = 4; // Synthetic left-entry coordinate for fine scroll $40.
        bus->memory[0x0301] = initial_count;
        bus->memory[0x0310] = 0xC9; // Hidden type $09 retires first.
        bus->memory[0x0316] = 1;
        bus->memory[0x0318] = 1;
        bus->memory[0x0319] = 1;
        bus->memory[0x031A] = 0x80;
        bus->memory[0x031B] = 0x80;
        bus->memory[0x0320] = 0x92; // Inactive type $12 retires second.
        bus->memory[0x0326] = 1;
        for (std::uint8_t slot = 2; slot < initial_count; ++slot) {
            const auto record = static_cast<std::uint16_t>(0x0310 + slot * 16);
            bus->memory[record] = initial_count == 3 ? 0xD8 : 0xF0;
            bus->memory[record + 6] = spent_survivor && slot == 2 ? 0 : 1;
            bus->memory[record + 7] = duplicate && slot == 2 ?
                static_cast<std::uint8_t>(bus->memory[0xB5AD] |
                    (spent_survivor ? 0x80 : 0)) : 0;
        }
        RoomCodeZeroActionManager actions;
        SpriteMotionManager sprites;
        AudioSequenceManager audio;
        actions.import_legacy_state(*bus);
        sprites.import_legacy_state(*bus);
        audio.import_legacy_state(*bus);
        expect(actions.supports_native_bank_six_objects(*bus, 0, &frame));
        expect(actions.supports_aligned_bank_six_spawn(*bus, frame, &sprites));
        expect(actions.advance_bank_six_body(*bus, sprites, audio, frame) ==
            BankSixBodyResult::Complete);
        const std::uint8_t survivors = static_cast<std::uint8_t>(initial_count - 2);
        expect(bus->memory[0x0301] == static_cast<std::uint8_t>(
            survivors + (duplicate ? 0 : 1)));
        expect(bus->memory[0x0310] == (spent_survivor ? 0xD0 :
            initial_count == 3 ? 0xD8 : 0xF0));
        if (!duplicate)
            expect(bus->memory[0x0310 + survivors * 16] == 0xCB);
    }
}

void check_chained_retirements_before_spawn(const char* path) {
    BankSixFrameContext frame{};
    frame.active_room = 1;
    frame.fine_scroll = 0x40;
    frame.player_x = 0x78;
    frame.held_buttons = 0x40;
    for (const auto [initial_count, retired] : {
             std::pair<std::uint8_t, std::uint8_t>{4, 2},
             std::pair<std::uint8_t, std::uint8_t>{5, 3},
             std::pair<std::uint8_t, std::uint8_t>{9, 5},
             std::pair<std::uint8_t, std::uint8_t>{15, 8}})
    for (const bool duplicate : {false, true})
    for (const bool spent_survivor : {false, true}) {
        auto bus = std::make_unique<MemoryBus>();
        load_bank_six(*bus, path);
        load_fixed_bank(*bus, path);
        // $9C1E tests bit six and its inactive branch calls $C43D.
        expect(bus->memory[0x9C22] == 0x29 &&
               bus->memory[0x9C23] == 0x40 &&
               bus->memory[0x9C24] == 0xF0 &&
               bus->memory[0x9C2A] == 0x20 &&
               bus->memory[0x9C2B] == 0x3D &&
               bus->memory[0x9C2C] == 0xC4);
        bus->memory[0x0102] = 4;
        bus->memory[0xB5AB] = 4; // Synthetic left-entry coordinate for fine scroll $40.
        bus->memory[0x0301] = initial_count;
        bus->memory[0x0310] = 0xC9; // The first script retires offscreen.
        bus->memory[0x0316] = 1;
        bus->memory[0x0318] = 1;
        bus->memory[0x0319] = 1;
        bus->memory[0x031A] = 0x80;
        bus->memory[0x031B] = 0x80;
        for (std::uint8_t slot = 1; slot < initial_count; ++slot) {
            const auto record = static_cast<std::uint16_t>(0x0310 + slot * 16);
            const bool survivor = slot >= retired;
            bus->memory[record] = survivor ? 0xD8 : 0x92;
            bus->memory[record + 6] = survivor && slot == retired &&
                spent_survivor ? 0 : 1;
            bus->memory[record + 7] = survivor && slot == retired && duplicate ?
                static_cast<std::uint8_t>(bus->memory[0xB5AD] |
                    (spent_survivor ? 0x80 : 0)) : 0;
        }
        RoomCodeZeroActionManager actions;
        SpriteMotionManager sprites;
        AudioSequenceManager audio;
        actions.import_legacy_state(*bus);
        sprites.import_legacy_state(*bus);
        audio.import_legacy_state(*bus);
        expect(actions.supports_native_bank_six_objects(*bus, 0, &frame));
        expect(actions.supports_aligned_bank_six_spawn(*bus, frame, &sprites));
        expect(actions.advance_bank_six_body(*bus, sprites, audio, frame) ==
            BankSixBodyResult::Complete);
        const std::uint8_t survivors = static_cast<std::uint8_t>(
            initial_count - retired);
        expect(bus->memory[0x0301] == static_cast<std::uint8_t>(
            survivors + (duplicate ? 0 : 1)));
        expect(bus->memory[0x0310] == (spent_survivor ? 0xD0 : 0xD8));
        if (!duplicate)
            expect(bus->memory[0x0310 + survivors * 16] == 0xCB);
    }
}

void check_shifted_script_retirement_before_spawn(const char* path) {
    constexpr std::array<std::uint8_t, 20> scripted_types{
        0xC0, 0xC2, 0xC3, 0xC4, 0xC5, 0xC7, 0xC9, 0xCD, 0xCF, 0xD0,
        0xD7, 0xDA, 0xDB, 0xDC, 0xDE, 0xE0, 0xE2, 0xE4, 0xE5, 0xE7};
    BankSixFrameContext frame{};
    frame.active_room = 1;
    frame.fine_scroll = 0x40;
    frame.player_x = 0x78;
    frame.held_buttons = 0x40;
    for (const std::uint8_t type : scripted_types)
    for (const bool duplicate : {false, true}) {
        auto bus = std::make_unique<MemoryBus>();
        load_bank_six(*bus, path);
        load_fixed_bank(*bus, path);
        bus->memory[0x0102] = 4;
        bus->memory[0xB5AB] = 4; // Synthetic left-entry coordinate for fine scroll $40.
        bus->memory[0x0301] = 4;
        bus->memory[0x0310] = 0xC9; // Retires before the shifted script.
        bus->memory[0x0316] = 1;
        bus->memory[0x0318] = 1;
        bus->memory[0x0319] = 1;
        bus->memory[0x031A] = 0x80;
        bus->memory[0x031B] = 0x80;
        bus->memory[0x0320] = type;
        bus->memory[0x0326] = 1;
        bus->memory[0x0328] = 1; // Stay on the current script frame.
        bus->memory[0x0329] = 1;
        bus->memory[0x032A] = 0x80;
        bus->memory[0x032B] = 0x80;
        bus->memory[0x0330] = 0xD8;
        bus->memory[0x0336] = 1;
        bus->memory[0x0337] = duplicate ? bus->memory[0xB5AD] : 0;
        bus->memory[0x0340] = 0xD8;
        bus->memory[0x0346] = 1;
        RoomCodeZeroActionManager actions;
        SpriteMotionManager sprites;
        AudioSequenceManager audio;
        actions.import_legacy_state(*bus);
        sprites.import_legacy_state(*bus);
        audio.import_legacy_state(*bus);
        if (!actions.supports_native_bank_six_objects(*bus, 0, &frame) ||
            !actions.supports_aligned_bank_six_spawn(*bus, frame, &sprites))
            throw std::runtime_error("shifted script preflight type " +
                                     std::to_string(type));
        if (actions.advance_bank_six_body(*bus, sprites, audio, frame) !=
            BankSixBodyResult::Complete)
            throw std::runtime_error("shifted script body type " +
                                     std::to_string(type));
        if (bus->memory[0x0301] != (duplicate ? 2 : 3) ||
            bus->memory[0x0310] != 0xD8 ||
            (!duplicate && bus->memory[0x0330] != 0xCB))
            throw std::runtime_error("shifted script result type " +
                                     std::to_string(type));
    }
}

void check_mixed_shifted_script_chain(const char* path) {
    BankSixFrameContext frame{};
    frame.active_room = 1;
    frame.fine_scroll = 0x40;
    frame.player_x = 0x78;
    frame.held_buttons = 0x40;
    constexpr std::array<std::uint8_t, 4> retiring_types{
        0xC9, 0xC0, 0xC9, 0xE5};
    for (const bool duplicate : {false, true}) {
        auto bus = std::make_unique<MemoryBus>();
        load_bank_six(*bus, path);
        load_fixed_bank(*bus, path);
        bus->memory[0x0102] = 4;
        bus->memory[0xB5AB] = 4; // Synthetic left-entry coordinate for fine scroll $40.
        bus->memory[0x0301] = 7;
        for (std::uint8_t slot = 0; slot < 7; ++slot) {
            const auto record = static_cast<std::uint16_t>(0x0310 + slot * 16);
            bus->memory[record] = slot < retiring_types.size() ?
                retiring_types[slot] : 0xD8;
            bus->memory[record + 6] = 1;
            bus->memory[record + 8] = 1;
            bus->memory[record + 9] = 1;
            bus->memory[record + 10] = 0x80;
            bus->memory[record + 11] = 0x80;
        }
        bus->memory[0x0357] = duplicate ? bus->memory[0xB5AD] : 0;
        RoomCodeZeroActionManager actions;
        SpriteMotionManager sprites;
        AudioSequenceManager audio;
        actions.import_legacy_state(*bus);
        sprites.import_legacy_state(*bus);
        audio.import_legacy_state(*bus);
        expect(actions.supports_native_bank_six_objects(*bus, 0, &frame));
        expect(actions.supports_aligned_bank_six_spawn(*bus, frame, &sprites));
        expect(actions.advance_bank_six_body(*bus, sprites, audio, frame) ==
            BankSixBodyResult::Complete);
        expect(bus->memory[0x0301] == (duplicate ? 3 : 4));
        expect(bus->memory[0x0310] == 0xD8);
        if (!duplicate)
            expect(bus->memory[0x0340] == 0xCB);
    }
}

void check_shifted_terminal_type_sixteen(const char* path) {
    BankSixFrameContext frame{};
    frame.active_room = 1;
    frame.fine_scroll = 0x40;
    frame.player_x = 0x78;
    frame.held_buttons = 0x40;
    for (const std::uint8_t initial_count : {std::uint8_t{4}, std::uint8_t{9}})
    for (const bool duplicate : {false, true}) {
        auto bus = std::make_unique<MemoryBus>();
        load_bank_six(*bus, path);
        load_fixed_bank(*bus, path);
        bus->memory[0x0102] = 4;
        bus->memory[0xB5AB] = 4; // Synthetic left-entry coordinate for fine scroll $40.
        bus->memory[0x0301] = initial_count;
        bus->memory[0x0310] = 0xC9;
        bus->memory[0x0316] = 1;
        bus->memory[0x0318] = 1;
        bus->memory[0x0319] = 1;
        bus->memory[0x031A] = 0x80;
        bus->memory[0x031B] = 0x80;
        bus->memory[0x0320] = 0xD0; // $9A14 retires at script end.
        bus->memory[0x0326] = 1;
        bus->memory[0x0328] = 0;
        bus->memory[0x0329] = 0;
        bus->memory[0x032E] = 4;
        for (std::uint8_t slot = 2; slot < initial_count; ++slot) {
            const auto record = static_cast<std::uint16_t>(0x0310 + slot * 16);
            bus->memory[record] = initial_count == 4 ? 0xD8 : 0xF0;
            bus->memory[record + 6] = 1;
            bus->memory[record + 7] = duplicate && slot == 2 ?
                bus->memory[0xB5AD] : 0;
        }
        RoomCodeZeroActionManager actions;
        SpriteMotionManager sprites;
        AudioSequenceManager audio;
        actions.import_legacy_state(*bus);
        sprites.import_legacy_state(*bus);
        audio.import_legacy_state(*bus);
        expect(actions.supports_native_bank_six_objects(*bus, 0, &frame));
        expect(actions.supports_aligned_bank_six_spawn(*bus, frame, &sprites));
        expect(actions.advance_bank_six_body(*bus, sprites, audio, frame) ==
            BankSixBodyResult::Complete);
        const std::uint8_t survivors = static_cast<std::uint8_t>(initial_count - 2);
        expect(bus->memory[0x0301] == static_cast<std::uint8_t>(
            survivors + (duplicate ? 0 : 1)));
        expect(bus->memory[0x0310] == (initial_count == 4 ? 0xD8 : 0xF0));
        if (!duplicate)
            expect(bus->memory[0x0310 + survivors * 16] == 0xCB);
    }
}

void check_shifted_spent_resource_retirement(const char* path) {
    BankSixFrameContext frame{};
    frame.active_room = 1;
    frame.fine_scroll = 0x40;
    frame.player_x = 0x78;
    frame.held_buttons = 0x40;
    for (const bool duplicate : {false, true}) {
        auto bus = std::make_unique<MemoryBus>();
        load_bank_six(*bus, path);
        load_fixed_bank(*bus, path);
        bus->memory[0x0102] = 4;
        bus->memory[0xB5AB] = 4; // Synthetic left-entry coordinate for fine scroll $40.
        bus->memory[0x0301] = 4;
        bus->memory[0x0310] = 0xC9;
        bus->memory[0x0316] = 1;
        bus->memory[0x0318] = 1;
        bus->memory[0x0319] = 1;
        bus->memory[0x031A] = 0x80;
        bus->memory[0x031B] = 0x80;
        bus->memory[0x0320] = 0xD8; // $82F5 converts this spent record to $D0.
        bus->memory[0x0326] = 0;
        bus->memory[0x0329] = 1;
        bus->memory[0x032A] = 0x80;
        bus->memory[0x032B] = 0x80;
        for (std::uint8_t slot = 2; slot < 4; ++slot) {
            const auto record = static_cast<std::uint16_t>(0x0310 + slot * 16);
            bus->memory[record] = 0xD8;
            bus->memory[record + 6] = 1;
            bus->memory[record + 7] = duplicate && slot == 2 ?
                bus->memory[0xB5AD] : 0;
        }
        RoomCodeZeroActionManager actions;
        SpriteMotionManager sprites;
        AudioSequenceManager audio;
        actions.import_legacy_state(*bus);
        sprites.import_legacy_state(*bus);
        audio.import_legacy_state(*bus);
        expect(actions.supports_native_bank_six_objects(*bus, 0, &frame));
        expect(actions.supports_aligned_bank_six_spawn(*bus, frame, &sprites));
        expect(actions.advance_bank_six_body(*bus, sprites, audio, frame) ==
            BankSixBodyResult::Complete);
        expect(bus->memory[0x0301] == (duplicate ? 2 : 3) &&
               bus->memory[0x0310] == 0xD8);
        if (!duplicate)
            expect(bus->memory[0x0330] == 0xCB);
    }
}

void check_middle_script_retirement_before_spawn(const char* path) {
    constexpr std::array<std::uint8_t, 21> retiring_types{
        0xC0, 0xC2, 0xC3, 0xC4, 0xC5, 0xC7, 0xC9, 0xCD, 0xCF, 0xD0,
        0xD7, 0xDA, 0xDB, 0xDC, 0xDE, 0xE0, 0xE2, 0xE4, 0xE5, 0xE7,
        0x92};
    BankSixFrameContext frame{};
    frame.active_room = 1;
    frame.fine_scroll = 0x40;
    frame.player_x = 0x78;
    frame.held_buttons = 0x40;
    for (const std::uint8_t count : {std::uint8_t{4}, std::uint8_t{9}})
    for (const std::uint8_t slot : {std::uint8_t{1}, std::uint8_t{2},
                                   std::uint8_t{4}})
    for (const std::uint8_t type : retiring_types)
    for (const bool duplicate : {false, true}) {
        if (slot + 1 >= count)
            continue;
        auto bus = std::make_unique<MemoryBus>();
        load_bank_six(*bus, path);
        load_fixed_bank(*bus, path);
        bus->memory[0x0102] = 4;
        bus->memory[0xB5AB] = 4; // Synthetic left-entry coordinate for fine scroll $40.
        bus->memory[0x0301] = count;
        for (std::uint8_t index = 0; index < count; ++index) {
            const auto record = static_cast<std::uint16_t>(0x0310 + index * 16);
            bus->memory[record] = index == slot ? type : 0xF0;
            bus->memory[record + 6] = 1;
            if (index != slot)
                continue;
            bus->memory[record + 8] = 1;
            bus->memory[record + 9] = 1;
            bus->memory[record + 10] = 0x80;
            bus->memory[record + 11] = 0x80;
        }
        const std::uint8_t marked_slot = slot == 1 ?
            static_cast<std::uint8_t>(slot + 1) :
            static_cast<std::uint8_t>(slot - 1);
        if (duplicate)
            bus->memory[0x0317 + marked_slot * 16] = bus->memory[0xB5AD];
        RoomCodeZeroActionManager actions;
        SpriteMotionManager sprites;
        AudioSequenceManager audio;
        actions.import_legacy_state(*bus);
        sprites.import_legacy_state(*bus);
        audio.import_legacy_state(*bus);
        if (!actions.supports_native_bank_six_objects(*bus, 0, &frame) ||
            !actions.supports_aligned_bank_six_spawn(*bus, frame, &sprites))
            throw std::runtime_error("middle preflight type/slot " +
                std::to_string(type) + "/" + std::to_string(slot));
        if (actions.advance_bank_six_body(*bus, sprites, audio, frame) !=
            BankSixBodyResult::Complete ||
            bus->memory[0x0301] != static_cast<std::uint8_t>(
                count - (duplicate ? 1 : 0)))
            throw std::runtime_error("middle result type/slot " +
                std::to_string(type) + "/" + std::to_string(slot));
        if (!duplicate)
            expect(bus->memory[0x0310 + (count - 1) * 16] == 0xCB);
    }
}

void check_middle_type_sixteen_retirement(const char* path) {
    BankSixFrameContext frame{};
    frame.active_room = 1;
    frame.fine_scroll = 0x40;
    frame.player_x = 0x78;
    frame.held_buttons = 0x40;
    for (const bool spent : {false, true})
    for (const bool duplicate : {false, true}) {
        auto bus = std::make_unique<MemoryBus>();
        load_bank_six(*bus, path);
        load_fixed_bank(*bus, path);
        bus->memory[0x0102] = 4;
        bus->memory[0xB5AB] = 4; // Synthetic left-entry coordinate for fine scroll $40.
        bus->memory[0x0301] = 4;
        for (std::uint8_t slot = 0; slot < 4; ++slot) {
            const auto record = static_cast<std::uint16_t>(0x0310 + slot * 16);
            bus->memory[record] = 0xF0;
            bus->memory[record + 6] = 1;
        }
        bus->memory[0x0330] = spent ? 0xD8 : 0xD0;
        bus->memory[0x0336] = spent ? 0 : 1;
        bus->memory[0x0338] = 0;
        bus->memory[0x0339] = spent ? 1 : 0;
        bus->memory[0x033A] = 0x80;
        bus->memory[0x033B] = 0x80;
        bus->memory[0x033E] = spent ? 0 : 4;
        bus->memory[0x0327] = duplicate ? bus->memory[0xB5AD] : 0;
        RoomCodeZeroActionManager actions;
        SpriteMotionManager sprites;
        AudioSequenceManager audio;
        actions.import_legacy_state(*bus);
        sprites.import_legacy_state(*bus);
        audio.import_legacy_state(*bus);
        expect(actions.supports_native_bank_six_objects(*bus, 0, &frame));
        expect(actions.supports_aligned_bank_six_spawn(*bus, frame, &sprites));
        expect(actions.advance_bank_six_body(*bus, sprites, audio, frame) ==
            BankSixBodyResult::Complete);
        expect(bus->memory[0x0301] == (duplicate ? 3 : 4));
        if (!duplicate)
            expect(bus->memory[0x0340] == 0xCB);
    }
}

void check_two_middle_retirements_before_spawn(const char* path) {
    BankSixFrameContext frame{};
    frame.active_room = 1;
    frame.fine_scroll = 0x40;
    frame.player_x = 0x78;
    frame.held_buttons = 0x40;
    for (const std::uint8_t count : {std::uint8_t{6}, std::uint8_t{9}})
    for (const bool second_script : {false, true})
    for (const bool duplicate : {false, true})
    for (const bool marker_after_both : {false, true}) {
        const std::uint8_t first_slot = 1;
        const std::uint8_t second_slot = count == 6 ? 3 : 4;
        auto bus = std::make_unique<MemoryBus>();
        load_bank_six(*bus, path);
        load_fixed_bank(*bus, path);
        bus->memory[0x0102] = 4;
        bus->memory[0xB5AB] = 4; // Synthetic left-entry coordinate for fine scroll $40.
        bus->memory[0x0301] = count;
        for (std::uint8_t slot = 0; slot < count; ++slot) {
            const auto record = static_cast<std::uint16_t>(0x0310 + slot * 16);
            bus->memory[record] = 0xF0;
            bus->memory[record + 6] = 1;
        }
        const auto first = static_cast<std::uint16_t>(0x0310 + first_slot * 16);
        const auto second = static_cast<std::uint16_t>(0x0310 + second_slot * 16);
        bus->memory[first] = second_script ? 0x92 : 0xC9;
        bus->memory[second] = second_script ? 0xE5 : 0x92;
        for (const auto record : {first, second}) {
            bus->memory[record + 8] = 1;
            bus->memory[record + 9] = 1;
            bus->memory[record + 10] = 0x80;
            bus->memory[record + 11] = 0x80;
        }
        const std::uint8_t marked_slot = marker_after_both ?
            static_cast<std::uint8_t>(count - 1) : 2;
        if (duplicate)
            bus->memory[0x0317 + marked_slot * 16] = bus->memory[0xB5AD];
        RoomCodeZeroActionManager actions;
        SpriteMotionManager sprites;
        AudioSequenceManager audio;
        actions.import_legacy_state(*bus);
        sprites.import_legacy_state(*bus);
        audio.import_legacy_state(*bus);
        expect(actions.supports_native_bank_six_objects(*bus, 0, &frame));
        expect(actions.supports_aligned_bank_six_spawn(*bus, frame, &sprites));
        expect(actions.advance_bank_six_body(*bus, sprites, audio, frame) ==
            BankSixBodyResult::Complete);
        expect(bus->memory[0x0301] == static_cast<std::uint8_t>(
            count - (duplicate ? 2 : 1)));
        expect(bus->memory[0x0310] == 0xF0);
        if (!duplicate)
            expect(bus->memory[0x0310 + (count - 2) * 16] == 0xCB);
    }
}

void check_multiple_middle_retirements_before_spawn(const char* path) {
    BankSixFrameContext frame{};
    frame.active_room = 1;
    frame.fine_scroll = 0x40;
    frame.player_x = 0x78;
    frame.held_buttons = 0x40;
    for (const std::uint8_t count :
         {std::uint8_t{8}, std::uint8_t{9}, std::uint8_t{12}})
    for (const std::uint8_t survivor_type :
         {std::uint8_t{0}, std::uint8_t{0xD2}, std::uint8_t{0xD8},
          std::uint8_t{0xC0}, std::uint8_t{0xC2},
          std::uint8_t{0xC3}, std::uint8_t{0xC4},
          std::uint8_t{0xC5}, std::uint8_t{0xC7},
          std::uint8_t{0xC9},
          std::uint8_t{0xCD}, std::uint8_t{0xCF}, std::uint8_t{0xD0},
          std::uint8_t{0xD7}, std::uint8_t{0xDA}, std::uint8_t{0xDB},
          std::uint8_t{0xDC}, std::uint8_t{0xDE}, std::uint8_t{0xE0},
          std::uint8_t{0xE2}, std::uint8_t{0xE4}, std::uint8_t{0xE5},
          std::uint8_t{0xE7}})
    for (const bool expired_timer : {false, true})
    for (const bool duplicate : {false, true})
    for (const std::uint8_t marker_position : {std::uint8_t{2},
                                               std::uint8_t{4},
                                               std::uint8_t{0xFF}}) {
        const std::uint8_t retired = count == 12 ? 4 : 3;
        if (expired_timer && survivor_type != 0xD0 &&
            survivor_type != 0xDB && survivor_type != 0xE0 &&
            survivor_type != 0xE5)
            continue;
        const std::uint8_t marked_slot = marker_position == 0xFF ?
            static_cast<std::uint8_t>(count - 1) : marker_position;
        auto bus = std::make_unique<MemoryBus>();
        load_bank_six(*bus, path);
        load_fixed_bank(*bus, path);
        bus->memory[0x0102] = 4;
        bus->memory[0xB5AB] = 4; // Synthetic left-entry coordinate for fine scroll $40.
        bus->memory[0x0301] = count;
        for (std::uint8_t slot = 0; slot < count; ++slot) {
            const auto record = static_cast<std::uint16_t>(0x0310 + slot * 16);
            bus->memory[record] = 0xF0;
            bus->memory[record + 6] = 1;
        }
        if (survivor_type != 0) {
            // Active type $12 and visible script handlers preserve the
            // list before and between retirements.
            for (const std::uint8_t slot : {std::uint8_t{0}, std::uint8_t{4}}) {
                const auto record = static_cast<std::uint16_t>(0x0310 + slot * 16);
                bus->memory[record] = survivor_type;
                if (survivor_type == 0xD8)
                    bus->memory[record + 6] = 0; // $82F5 converts to type $10.
                if (survivor_type != 0xD2) {
                    bus->memory[record + 8] = expired_timer ? 0 : 1;
                    bus->memory[record + 9] = 0;
                    bus->memory[record + 10] = 0x80;
                    bus->memory[record + 11] = 0x80;
                }
            }
        }
        // The third record is projected two slots lower after the first
        // two $C43D compactions. $8290 still visits it at cursor five.
        for (const auto [slot, type] : {
                 std::pair<std::uint8_t, std::uint8_t>{1, 0xC9},
                 {3, 0x92}, {5, 0xE5}}) {
            const auto record = static_cast<std::uint16_t>(0x0310 + slot * 16);
            bus->memory[record] = type;
            bus->memory[record + 8] = 1;
            bus->memory[record + 9] = 1;
            bus->memory[record + 10] = 0x80;
            bus->memory[record + 11] = 0x80;
        }
        if (retired == 4)
            bus->memory[0x0310 + 7 * 16] = 0x92;
        if (duplicate) {
            const std::uint8_t marker = bus->memory[0xB5AD];
            bus->memory[0x0317 + marked_slot * 16] =
                survivor_type == 0xD8 && marked_slot == 4 ?
                    static_cast<std::uint8_t>(marker | 0x80) : marker;
        }
        RoomCodeZeroActionManager actions;
        SpriteMotionManager sprites;
        AudioSequenceManager audio;
        actions.import_legacy_state(*bus);
        sprites.import_legacy_state(*bus);
        audio.import_legacy_state(*bus);
        if (survivor_type == 0xDC && count == 8 && !duplicate &&
            marker_position == 2) {
            bus->memory[0x035E] = 0xFE; // No validated $A0B4 script frame.
            actions.import_legacy_state(*bus);
            expect(!actions.supports_aligned_bank_six_spawn(
                *bus, frame, &sprites));
            bus->memory[0x035E] = 0;
            actions.import_legacy_state(*bus);
        }
        if (survivor_type == 0xC0 && count == 8 && !duplicate &&
            marker_position == 2) {
            bus->memory[0x0358] = 0; // Expired base timer may choose direction.
            actions.import_legacy_state(*bus);
            expect(!actions.supports_aligned_bank_six_spawn(
                *bus, frame, &sprites));
            bus->memory[0x0358] = 1;
            actions.import_legacy_state(*bus);
        }
        expect(actions.supports_native_bank_six_objects(*bus, 0, &frame));
        expect(actions.supports_aligned_bank_six_spawn(*bus, frame, &sprites));
        expect(actions.advance_bank_six_body(*bus, sprites, audio, frame) ==
            BankSixBodyResult::Complete);
        expect(bus->memory[0x0301] == static_cast<std::uint8_t>(
            count - retired + (duplicate ? 0 : 1)));
        if (!duplicate)
            expect(bus->memory[0x0310 + (count - retired) * 16] == 0xCB);
    }
}

void check_first_retirement_with_visible_tail(const char* path) {
    BankSixFrameContext frame{};
    frame.active_room = 1;
    frame.fine_scroll = 0x40;
    frame.player_x = 0x78;
    frame.held_buttons = 0x40;
    for (const std::uint8_t count : {std::uint8_t{8}, std::uint8_t{9}})
    for (const bool first_spent : {false, true})
    for (const bool duplicate : {false, true})
    for (const bool marker_at_end : {false, true}) {
        auto bus = std::make_unique<MemoryBus>();
        load_bank_six(*bus, path);
        load_fixed_bank(*bus, path);
        bus->memory[0x0102] = 4;
        bus->memory[0xB5AB] = 4; // Synthetic left-entry coordinate for fine scroll $40.
        bus->memory[0x0301] = count;
        for (std::uint8_t slot = 0; slot < count; ++slot) {
            const auto record = static_cast<std::uint16_t>(0x0310 + slot * 16);
            bus->memory[record] = 0xF0;
            bus->memory[record + 6] = 1;
        }
        for (const std::uint8_t slot : {std::uint8_t{0}, std::uint8_t{5}}) {
            const auto record = static_cast<std::uint16_t>(0x0310 + slot * 16);
            bus->memory[record] = slot == 0 ?
                (first_spent ? 0xD8 : 0xC9) : 0xE5;
            if (slot == 0 && first_spent)
                bus->memory[record + 6] = 0;
            bus->memory[record + 8] = 1;
            bus->memory[record + 9] = 1;
            bus->memory[record + 10] = 0x80;
            bus->memory[record + 11] = 0x80;
        }
        bus->memory[0x0330] = 0x92; // Inactive type $12 retires in the middle.
        bus->memory[0x0320] = 0xDC; // Shifted direct script survives at slot zero.
        bus->memory[0x0328] = 1;
        bus->memory[0x0329] = 0;
        bus->memory[0x032A] = 0x80;
        bus->memory[0x032B] = 0x80;
        bus->memory[0x0350] = 0xD2; // Active projection survives both removals.
        if (duplicate) {
            const std::uint8_t marked_slot = marker_at_end ?
                static_cast<std::uint8_t>(count - 1) : 1;
            bus->memory[0x0317 + marked_slot * 16] = bus->memory[0xB5AD];
        }
        RoomCodeZeroActionManager actions;
        SpriteMotionManager sprites;
        AudioSequenceManager audio;
        actions.import_legacy_state(*bus);
        sprites.import_legacy_state(*bus);
        audio.import_legacy_state(*bus);
        expect(actions.supports_native_bank_six_objects(*bus, 0, &frame));
        expect(actions.supports_aligned_bank_six_spawn(*bus, frame, &sprites));
        expect(actions.advance_bank_six_body(*bus, sprites, audio, frame) ==
            BankSixBodyResult::Complete);
        expect(bus->memory[0x0301] == static_cast<std::uint8_t>(
            count - 3 + (duplicate ? 0 : 1)));
        expect(bus->memory[0x0310] == 0xDC);
        if (!duplicate)
            expect(bus->memory[0x0310 + (count - 3) * 16] == 0xCB);
    }
}

void check_scripted_survivor_before_retirements(const char* path) {
    BankSixFrameContext frame{};
    frame.active_room = 1;
    frame.fine_scroll = 0x40;
    frame.player_x = 0x78;
    frame.held_buttons = 0x40;
    struct SurvivorCase {
        std::uint8_t type;
        std::uint8_t frame_counter;
    };
    for (const SurvivorCase scenario :
         {SurvivorCase{0xD8, 0}, {0xD6, 1}, {0xD6, 0}})
    for (const std::uint8_t middle_type :
         {std::uint8_t{0xC9}, std::uint8_t{0xD6}, std::uint8_t{0xD8}})
    for (const bool duplicate : {false, true}) {
        const std::uint8_t survivor_type = scenario.type;
        frame.frame_counter = scenario.frame_counter;
        auto bus = std::make_unique<MemoryBus>();
        load_bank_six(*bus, path);
        load_fixed_bank(*bus, path);
        bus->memory[0x0102] = 4;
        bus->memory[0xB5AB] = 4; // Synthetic left-entry coordinate for fine scroll $40.
        bus->memory[0x0301] = 8;
        for (std::uint8_t slot = 0; slot < 8; ++slot) {
            const auto record = static_cast<std::uint16_t>(0x0310 + slot * 16);
            bus->memory[record] = 0xF0; // Inert record.
            bus->memory[record + 6] = 1; // Live resource.
        }
        bus->memory[0x0310] = survivor_type; // $9D24 forward or odd $9C2E.
        bus->memory[0x0318] = 1;
        bus->memory[0x0319] = 0;
        bus->memory[0x031A] = 0x80;
        bus->memory[0x031B] = 0x81; // Skip $9D81's random draw.
        for (const std::uint8_t slot : {std::uint8_t{1},
                                        std::uint8_t{3}, std::uint8_t{5}}) {
            const auto record = static_cast<std::uint16_t>(0x0310 + slot * 16);
            bus->memory[record] = slot == 3 ? middle_type : 0xC9;
            // All three use a ROM-validated hidden script frame.
            bus->memory[record + 8] = 1;
            bus->memory[record + 9] = 1;
            bus->memory[record + 10] = 0x80;
            bus->memory[record + 11] = slot == 3 && middle_type == 0xD8 ?
                0x81 : 0x80; // Forward $9D81 skips its random draw.
        }
        if (duplicate)
            bus->memory[0x0317] = bus->memory[0xB5AD];
        RoomCodeZeroActionManager actions;
        SpriteMotionManager sprites;
        AudioSequenceManager audio;
        actions.import_legacy_state(*bus);
        sprites.import_legacy_state(*bus);
        audio.import_legacy_state(*bus);
        if (!duplicate && survivor_type == 0xD8) {
            // ROM $9D59 frame zero adds Y=$03 before $9D81. $7D lands
            // exactly on the forward arm's random gate at $80.
            bus->memory[0x031B] = 0x7D;
            actions.import_legacy_state(*bus);
            expect(!actions.supports_aligned_bank_six_spawn(
                *bus, frame, &sprites));
            bus->memory[0x031B] = 0x81;
            actions.import_legacy_state(*bus);
        }
        if (!duplicate && survivor_type == 0xD6) {
            frame.frame_counter = 0;
            bus->memory[0x0318] = 0x0A; // Decrements to $09, projectile gate.
            actions.import_legacy_state(*bus);
            expect(!actions.supports_aligned_bank_six_spawn(
                *bus, frame, &sprites));
            bus->memory[0x0318] = 1;
            frame.frame_counter = scenario.frame_counter;
            actions.import_legacy_state(*bus);
        }
        if (!duplicate && middle_type == 0xD8) {
            bus->memory[0x034B] = 0x7D; // Projected Y=$80 random gate.
            actions.import_legacy_state(*bus);
            expect(!actions.supports_aligned_bank_six_spawn(
                *bus, frame, &sprites));
            bus->memory[0x034B] = 0x81;
            actions.import_legacy_state(*bus);
        }
        expect(actions.supports_native_bank_six_objects(
            *bus, frame.frame_counter, &frame));
        expect(actions.supports_aligned_bank_six_spawn(*bus, frame, &sprites));
        expect(actions.advance_bank_six_body(*bus, sprites, audio, frame) ==
            BankSixBodyResult::Complete);
        expect(bus->memory[0x0301] == (duplicate ? 5 : 6));
        expect(bus->memory[0x0310] == survivor_type);
        if (!duplicate)
            expect(bus->memory[0x0310 + 5 * 16] == 0xCB);
    }
}

void check_type_twenty_two_projectile_duplicate_gate(const char* path) {
    auto bus = std::make_unique<MemoryBus>();
    load_bank_six(*bus, path);
    load_fixed_bank(*bus, path);
    BankSixFrameContext frame{};
    frame.active_room = 1;
    frame.fine_scroll = 0x40;
    frame.player_x = 0x78;
    frame.held_buttons = 0x40;
    bus->memory[0x0102] = 4;
    bus->memory[0xB5AB] = 4; // Synthetic left-entry coordinate for fine scroll $40.
    bus->memory[0x0108] = 0; // ROM RNG's next low nibble permits $9C55.
    bus->memory[0x0301] = 1;
    bus->memory[0x0310] = 0xD6;
    bus->memory[0x0316] = 1;
    bus->memory[0x0317] = bus->memory[0xB5AD];
    bus->memory[0x0318] = 0x0A; // $8932 decrements to $09.
    bus->memory[0x0319] = 0;
    bus->memory[0x031A] = 0x50;
    bus->memory[0x031B] = 0x80;
    RoomCodeZeroActionManager actions;
    SpriteMotionManager sprites;
    AudioSequenceManager audio;
    actions.import_legacy_state(*bus);
    sprites.import_legacy_state(*bus);
    audio.import_legacy_state(*bus);
    expect(sprites.peek_next_random_value(*bus) == 0xF6);
    bus->memory[0x0317] = 0; // Forecast child, then the aligned spawn.
    actions.import_legacy_state(*bus);
    expect(actions.supports_aligned_bank_six_spawn(*bus, frame, &sprites));
    auto no_marker_bus = std::make_unique<MemoryBus>(*bus);
    RoomCodeZeroActionManager no_marker_actions;
    SpriteMotionManager no_marker_sprites;
    AudioSequenceManager no_marker_audio;
    no_marker_actions.import_legacy_state(*no_marker_bus);
    no_marker_sprites.import_legacy_state(*no_marker_bus);
    no_marker_audio.import_legacy_state(*no_marker_bus);
    expect(no_marker_actions.advance_bank_six_body(*no_marker_bus,
        no_marker_sprites, no_marker_audio, frame) == BankSixBodyResult::Complete);
    expect(no_marker_bus->memory[0x0301] == 3 &&
           no_marker_bus->memory[0x0317] == 0 &&
           no_marker_bus->memory[0x0320] == 0xD7 &&
           no_marker_bus->memory[0x0330] == 0xCB);
    auto child_duplicate = std::make_unique<MemoryBus>(*bus);
    child_duplicate->memory[0x0327] = child_duplicate->memory[0xB5AD];
    RoomCodeZeroActionManager child_duplicate_actions;
    SpriteMotionManager child_duplicate_sprites;
    AudioSequenceManager child_duplicate_audio;
    child_duplicate_actions.import_legacy_state(*child_duplicate);
    child_duplicate_sprites.import_legacy_state(*child_duplicate);
    child_duplicate_audio.import_legacy_state(*child_duplicate);
    expect(child_duplicate_actions.supports_aligned_bank_six_spawn(
        *child_duplicate, frame, &child_duplicate_sprites));
    expect(child_duplicate_actions.advance_bank_six_body(*child_duplicate,
        child_duplicate_sprites, child_duplicate_audio, frame) ==
        BankSixBodyResult::Complete);
    expect(child_duplicate->memory[0x0301] == 2 &&
           child_duplicate->memory[0x0320] == 0xD7);
    auto changed_child_script = std::make_unique<MemoryBus>(*bus);
    changed_child_script->memory[0x9CFD] = 0;
    RoomCodeZeroActionManager changed_child_actions;
    SpriteMotionManager changed_child_sprites;
    changed_child_actions.import_legacy_state(*changed_child_script);
    changed_child_sprites.import_legacy_state(*changed_child_script);
    expect(!changed_child_actions.supports_aligned_bank_six_spawn(
        *changed_child_script, frame, &changed_child_sprites));
    bus->memory[0x0317] = bus->memory[0xB5AD];
    actions.import_legacy_state(*bus);
    expect(actions.supports_native_bank_six_objects(*bus, 0, &frame));
    expect(actions.supports_aligned_bank_six_spawn(*bus, frame, &sprites));
    auto with_tail_seed = std::make_unique<MemoryBus>(*bus);
    // Forward $9D81 aiming without a projectile source leaves every
    // original record and marker in place. The aligned initializer sees
    // the random cursor after one to three aim draws.
    for (const std::uint8_t aim_count : {std::uint8_t{1},
                                       std::uint8_t{2},
                                       std::uint8_t{3}})
    for (std::uint8_t random_index = 0; random_index < 32; ++random_index)
    for (const bool duplicate_aim : {false, true}) {
        auto aiming = std::make_unique<MemoryBus>(*with_tail_seed);
        aiming->memory[0x0301] = aim_count;
        aiming->memory[0x0108] = random_index;
        for (std::uint8_t slot = 0; slot < aim_count; ++slot) {
            const std::uint16_t record = static_cast<std::uint16_t>(
                0x0310 + slot * 16);
            aiming->memory[record] = 0xD8;
            aiming->memory[record + 6] = 1;
            aiming->memory[record + 7] =
                duplicate_aim && slot + 1 == aim_count ?
                    aiming->memory[0xB5AD] : 0;
            aiming->memory[record + 8] = 1;
            aiming->memory[record + 9] = 0;
            aiming->memory[record + 10] = 0x80;
            aiming->memory[record + 11] = 0x7D;
        }
        RoomCodeZeroActionManager aiming_actions;
        SpriteMotionManager aiming_sprites;
        AudioSequenceManager aiming_audio;
        aiming_actions.import_legacy_state(*aiming);
        aiming_sprites.import_legacy_state(*aiming);
        aiming_audio.import_legacy_state(*aiming);
        expect(aiming_actions.supports_native_bank_six_objects(
            *aiming, frame.frame_counter, &frame));
        expect(aiming_actions.supports_aligned_bank_six_spawn(
            *aiming, frame, &aiming_sprites));
        expect(aiming_actions.advance_bank_six_body(*aiming,
            aiming_sprites, aiming_audio, frame) ==
            BankSixBodyResult::Complete);
        const std::uint8_t expected_count = static_cast<std::uint8_t>(
            aim_count + (duplicate_aim ? 0 : 1));
        const std::uint8_t expected_random = static_cast<std::uint8_t>(
            (random_index + aim_count + (duplicate_aim ? 0 : 1)) & 31);
        expect(aiming->memory[0x0301] == expected_count &&
               aiming->memory[0x0108] == expected_random);
        for (std::uint8_t slot = 0; slot < aim_count; ++slot)
            expect(aiming->memory[0x0310 + slot * 16] == 0xD8 &&
                   aiming->memory[0x031B + slot * 16] == 0x80);
        if (!duplicate_aim)
            expect(aiming->memory[0x0310 + aim_count * 16] == 0xCB);
    }
    // $9D81 spends one random byte per forward aim before the final
    // inactive $9C1E record calls $C43D. The retired marker cannot block
    // $80B5, and a nine-record list becomes eligible for $8117.
    for (const std::uint8_t count :
         {std::uint8_t{2}, std::uint8_t{3},
          std::uint8_t{9}, std::uint8_t{10}})
    for (const std::uint8_t aim_count :
         {std::uint8_t{1}, std::uint8_t{2}})
    for (const std::uint8_t random_index :
         {std::uint8_t{0}, std::uint8_t{17}, std::uint8_t{31}})
    for (const std::uint8_t marker_case :
         {std::uint8_t{0}, std::uint8_t{1}, std::uint8_t{2}}) {
        if (aim_count >= count)
            continue;
        auto retiring_tail = std::make_unique<MemoryBus>(*with_tail_seed);
        retiring_tail->memory[0x0301] = count;
        retiring_tail->memory[0x0108] = random_index;
        for (std::uint8_t slot = 0; slot < count; ++slot) {
            const std::uint16_t record = static_cast<std::uint16_t>(
                0x0310 + slot * 16);
            retiring_tail->memory[record] = 0xF0;
            retiring_tail->memory[record + 6] = 1;
            retiring_tail->memory[record + 7] = 0;
        }
        for (std::uint8_t slot = 0; slot < aim_count; ++slot) {
            const std::uint16_t record = static_cast<std::uint16_t>(
                0x0310 + slot * 16);
            retiring_tail->memory[record] = 0xD8;
            retiring_tail->memory[record + 8] = 1;
            retiring_tail->memory[record + 9] = 0;
            retiring_tail->memory[record + 10] = 0x80;
            retiring_tail->memory[record + 11] = 0x7D;
        }
        const std::uint16_t tail = static_cast<std::uint16_t>(
            0x0310 + (count - 1) * 16);
        retiring_tail->memory[tail] = 0x92;
        retiring_tail->memory[tail + 7] = marker_case == 1 ?
            retiring_tail->memory[0xB5AD] : 0;
        retiring_tail->memory[0x0317] = marker_case == 2 ?
            retiring_tail->memory[0xB5AD] : 0;
        RoomCodeZeroActionManager tail_actions;
        SpriteMotionManager tail_sprites;
        AudioSequenceManager tail_audio;
        tail_actions.import_legacy_state(*retiring_tail);
        tail_sprites.import_legacy_state(*retiring_tail);
        tail_audio.import_legacy_state(*retiring_tail);
        const bool spawns = count <= 9 && marker_case != 2;
        expect(tail_actions.supports_native_bank_six_objects(
            *retiring_tail, frame.frame_counter, &frame));
        expect(tail_actions.supports_aligned_bank_six_spawn(
            *retiring_tail, frame, &tail_sprites));
        expect(tail_actions.advance_bank_six_body(*retiring_tail,
            tail_sprites, tail_audio, frame) == BankSixBodyResult::Complete);
        expect(retiring_tail->memory[0x0301] ==
               count - 1 + (spawns ? 1 : 0));
        expect(retiring_tail->memory[0x0108] ==
               ((random_index + aim_count + (spawns ? 1 : 0)) & 31));
        if (spawns)
            expect(retiring_tail->memory[0x0310 + (count - 1) * 16] == 0xCB);
    }
    // The shipped hidden-script paths also retire a final record without
    // drawing randomness. Test them after aim draws, including the marker
    // on the retired record and the ninth-slot capacity edge.
    constexpr std::array<std::uint8_t, 21> aimed_retiring_scripts{
        0xC0, 0xC2, 0xC3, 0xC4, 0xC5, 0xC7, 0xC9, 0xCD, 0xCF, 0xD0,
        0xD7, 0xD8, 0xDA, 0xDB, 0xDC, 0xDE, 0xE0, 0xE2, 0xE4, 0xE5,
        0xE7};
    for (const std::uint8_t tail_type : aimed_retiring_scripts)
    for (const std::uint8_t count :
         {std::uint8_t{2}, std::uint8_t{9}, std::uint8_t{10}})
    for (const std::uint8_t aim_count :
         {std::uint8_t{1}, std::uint8_t{2}})
    for (const std::uint8_t marker_case :
         {std::uint8_t{0}, std::uint8_t{1}, std::uint8_t{2}})
    for (const std::uint8_t random_index :
         {std::uint8_t{0}, std::uint8_t{31}}) {
        if (aim_count >= count)
            continue;
        auto retiring_script = std::make_unique<MemoryBus>(*with_tail_seed);
        retiring_script->memory[0x0301] = count;
        retiring_script->memory[0x0108] = random_index;
        for (std::uint8_t slot = 0; slot < count; ++slot) {
            const std::uint16_t record = static_cast<std::uint16_t>(
                0x0310 + slot * 16);
            retiring_script->memory[record] = 0xF0;
            retiring_script->memory[record + 6] = 1;
            retiring_script->memory[record + 7] = 0;
        }
        for (std::uint8_t slot = 0; slot < aim_count; ++slot) {
            const std::uint16_t record = static_cast<std::uint16_t>(
                0x0310 + slot * 16);
            retiring_script->memory[record] = 0xD8;
            retiring_script->memory[record + 8] = 1;
            retiring_script->memory[record + 9] = 0;
            retiring_script->memory[record + 10] = 0x80;
            retiring_script->memory[record + 11] = 0x7D;
        }
        const std::uint16_t tail = static_cast<std::uint16_t>(
            0x0310 + (count - 1) * 16);
        retiring_script->memory[tail] = tail_type;
        retiring_script->memory[tail + 8] = 1;
        retiring_script->memory[tail + 9] = 1;
        retiring_script->memory[tail + 10] = 0x80;
        retiring_script->memory[tail + 11] = 0x80;
        retiring_script->memory[tail + 14] = 0;
        retiring_script->memory[tail + 7] = marker_case == 1 ?
            retiring_script->memory[0xB5AD] : 0;
        retiring_script->memory[0x0317] = marker_case == 2 ?
            retiring_script->memory[0xB5AD] : 0;
        RoomCodeZeroActionManager script_actions;
        SpriteMotionManager script_sprites;
        AudioSequenceManager script_audio;
        script_actions.import_legacy_state(*retiring_script);
        script_sprites.import_legacy_state(*retiring_script);
        script_audio.import_legacy_state(*retiring_script);
        const bool spawns = count <= 9 && marker_case != 2;
        if (!script_actions.supports_native_bank_six_objects(
                *retiring_script, frame.frame_counter, &frame))
            throw std::runtime_error("aimed retirement object preflight: type=" +
                std::to_string(tail_type) + " count=" + std::to_string(count) +
                " aims=" + std::to_string(aim_count));
        expect(script_actions.supports_aligned_bank_six_spawn(
            *retiring_script, frame, &script_sprites));
        expect(script_actions.advance_bank_six_body(*retiring_script,
            script_sprites, script_audio, frame) == BankSixBodyResult::Complete);
        expect(retiring_script->memory[0x0301] ==
               count - 1 + (spawns ? 1 : 0));
        expect(retiring_script->memory[0x0108] ==
               ((random_index + aim_count + (spawns ? 1 : 0)) & 31));
        if (spawns)
            expect(retiring_script->memory[0x0310 + (count - 1) * 16] == 0xCB);
    }
    // $C43D can retire a $12 or validated hidden script before a live inert
    // tail. $8290 may visit shifted tail slots, but every $F0 is skipped.
    // Each tail marker must still block duplicates after compaction.
    constexpr std::array<std::uint8_t, 22> penultimate_retiring_types{
        0x92, 0xC0, 0xC2, 0xC3, 0xC4, 0xC5, 0xC7, 0xC9, 0xCD, 0xCF,
        0xD0, 0xD7, 0xD8, 0xDA, 0xDB, 0xDC, 0xDE, 0xE0, 0xE2, 0xE4,
        0xE5, 0xE7};
    for (const std::uint8_t tail_type : penultimate_retiring_types)
    for (const std::uint8_t count :
         {std::uint8_t{3}, std::uint8_t{4},
          std::uint8_t{9}, std::uint8_t{10}})
    for (const std::uint8_t inert_tail_length :
         {std::uint8_t{1}, std::uint8_t{2}, std::uint8_t{3}})
    for (const std::uint8_t aim_count :
         {std::uint8_t{1}, std::uint8_t{2}})
    for (const std::uint8_t marker_case :
         {std::uint8_t{0}, std::uint8_t{1},
          std::uint8_t{2}, std::uint8_t{3}, std::uint8_t{4}})
    for (const std::uint8_t random_index :
         {std::uint8_t{0}, std::uint8_t{31}}) {
        if (aim_count + inert_tail_length + 1 > count)
            continue;
        auto compacting_tail = std::make_unique<MemoryBus>(*with_tail_seed);
        compacting_tail->memory[0x0301] = count;
        compacting_tail->memory[0x0108] = random_index;
        for (std::uint8_t slot = 0; slot < count; ++slot) {
            const std::uint16_t record = static_cast<std::uint16_t>(
                0x0310 + slot * 16);
            compacting_tail->memory[record] = 0xF0;
            compacting_tail->memory[record + 6] = 1;
            compacting_tail->memory[record + 7] = 0;
        }
        for (std::uint8_t slot = 0; slot < aim_count; ++slot) {
            const std::uint16_t record = static_cast<std::uint16_t>(
                0x0310 + slot * 16);
            compacting_tail->memory[record] = 0xD8;
            compacting_tail->memory[record + 8] = 1;
            compacting_tail->memory[record + 9] = 0;
            compacting_tail->memory[record + 10] = 0x80;
            compacting_tail->memory[record + 11] = 0x7D;
        }
        const std::uint8_t retiring_slot = static_cast<std::uint8_t>(
            count - inert_tail_length - 1);
        const std::uint16_t retiring = static_cast<std::uint16_t>(
            0x0310 + retiring_slot * 16);
        const std::uint16_t final = static_cast<std::uint16_t>(
            0x0310 + (count - 1) * 16);
        compacting_tail->memory[retiring] = tail_type;
        compacting_tail->memory[retiring + 8] = 1;
        compacting_tail->memory[retiring + 9] = 1;
        compacting_tail->memory[retiring + 10] = 0x80;
        compacting_tail->memory[retiring + 11] = 0x80;
        compacting_tail->memory[retiring + 14] = 0;
        compacting_tail->memory[retiring + 7] = marker_case == 1 ?
            compacting_tail->memory[0xB5AD] : 0;
        compacting_tail->memory[0x0317] = marker_case == 2 ?
            compacting_tail->memory[0xB5AD] : 0;
        compacting_tail->memory[final + 7] = marker_case == 3 ?
            compacting_tail->memory[0xB5AD] : 0;
        if (marker_case == 4)
            compacting_tail->memory[retiring + 16 + 7] =
                compacting_tail->memory[0xB5AD];
        RoomCodeZeroActionManager compact_actions;
        SpriteMotionManager compact_sprites;
        AudioSequenceManager compact_audio;
        compact_actions.import_legacy_state(*compacting_tail);
        compact_sprites.import_legacy_state(*compacting_tail);
        compact_audio.import_legacy_state(*compacting_tail);
        const bool spawns = count <= 9 && marker_case <= 1;
        expect(compact_actions.supports_native_bank_six_objects(
            *compacting_tail, frame.frame_counter, &frame));
        expect(compact_actions.supports_aligned_bank_six_spawn(
            *compacting_tail, frame, &compact_sprites));
        expect(compact_actions.advance_bank_six_body(*compacting_tail,
            compact_sprites, compact_audio, frame) == BankSixBodyResult::Complete);
        expect(compacting_tail->memory[0x0301] ==
               count - 1 + (spawns ? 1 : 0));
        for (std::uint8_t old_slot = static_cast<std::uint8_t>(
                 retiring_slot + 1); old_slot < count; ++old_slot) {
            const std::uint16_t shifted = static_cast<std::uint16_t>(
                0x0310 + (old_slot - 1) * 16);
            const bool marked = (marker_case == 3 && old_slot + 1 == count) ||
                (marker_case == 4 && old_slot == retiring_slot + 1);
            expect(compacting_tail->memory[shifted] == 0xF0 &&
                   compacting_tail->memory[shifted + 7] ==
                       (marked ? compacting_tail->memory[0xB5AD] : 0));
        }
        expect(compacting_tail->memory[0x0108] ==
               ((random_index + aim_count + (spawns ? 1 : 0)) & 31));
        if (spawns)
            expect(compacting_tail->memory[final] == 0xCB);
    }
    // A visible $16 source can precede the retirement. Aim-before-source
    // and source-before-aim use different allocation bytes. When it appends
    // $D7, $C43D shifts the child left but $8290 skips its handler.
    for (const std::uint8_t source_slot :
         {std::uint8_t{0}, std::uint8_t{1}})
    for (const std::uint8_t retiring_type :
         {std::uint8_t{0x92}, std::uint8_t{0xC9}})
    for (const std::uint8_t count :
         {std::uint8_t{4}, std::uint8_t{5},
          std::uint8_t{9}, std::uint8_t{10}})
    for (const std::uint8_t inert_tail_length :
         {std::uint8_t{1}, std::uint8_t{2}, std::uint8_t{3}})
    for (const std::uint8_t source_timer :
         {std::uint8_t{0x0A}, std::uint8_t{0x08}, std::uint8_t{0x0B}})
    for (const std::uint8_t marker_case :
         {std::uint8_t{0}, std::uint8_t{1},
          std::uint8_t{2}, std::uint8_t{3}, std::uint8_t{4}})
    for (std::uint8_t random_index = 0; random_index < 32; ++random_index) {
        if (count < inert_tail_length + 3)
            continue; // Source, aim, and retiring record precede the tail.
        auto source_tail = std::make_unique<MemoryBus>(*with_tail_seed);
        source_tail->memory[0x0301] = count;
        source_tail->memory[0x0108] = random_index;
        for (std::uint8_t slot = 0; slot < count; ++slot) {
            const std::uint16_t record = static_cast<std::uint16_t>(
                0x0310 + slot * 16);
            source_tail->memory[record] = 0xF0;
            source_tail->memory[record + 6] = 1;
            source_tail->memory[record + 7] = 0;
        }
        const std::uint8_t aim_slot = static_cast<std::uint8_t>(1 - source_slot);
        const std::uint16_t source = static_cast<std::uint16_t>(
            0x0310 + source_slot * 16);
        const std::uint16_t aim = static_cast<std::uint16_t>(
            0x0310 + aim_slot * 16);
        const std::uint8_t retiring_slot = static_cast<std::uint8_t>(
            count - inert_tail_length - 1);
        const std::uint16_t retiring = static_cast<std::uint16_t>(
            0x0310 + retiring_slot * 16);
        const std::uint16_t inert = static_cast<std::uint16_t>(
            0x0310 + (count - 1) * 16);
        source_tail->memory[source] = 0xD6;
        source_tail->memory[source + 8] = source_timer;
        source_tail->memory[source + 9] = 0;
        source_tail->memory[source + 10] = 0x50;
        source_tail->memory[source + 11] = 0x80;
        source_tail->memory[aim] = 0xD8;
        source_tail->memory[aim + 8] = 1;
        source_tail->memory[aim + 9] = 0;
        source_tail->memory[aim + 10] = 0x80;
        source_tail->memory[aim + 11] = 0x7D;
        source_tail->memory[retiring] = retiring_type;
        source_tail->memory[retiring + 8] = 1;
        source_tail->memory[retiring + 9] = 1;
        source_tail->memory[retiring + 10] = 0x80;
        source_tail->memory[retiring + 11] = 0x80;
        source_tail->memory[retiring + 14] = 0;
        source_tail->memory[retiring + 7] = marker_case == 1 ?
            source_tail->memory[0xB5AD] : 0;
        source_tail->memory[source + 7] = marker_case == 2 ?
            source_tail->memory[0xB5AD] : 0;
        source_tail->memory[inert + 7] = marker_case == 3 ?
            source_tail->memory[0xB5AD] : 0;
        source_tail->memory[0x0317 + count * 16] = marker_case == 4 ?
            source_tail->memory[0xB5AD] : 0;
        RoomCodeZeroActionManager source_actions;
        SpriteMotionManager source_sprites;
        AudioSequenceManager source_audio;
        source_actions.import_legacy_state(*source_tail);
        source_sprites.import_legacy_state(*source_tail);
        source_audio.import_legacy_state(*source_tail);
        const unsigned allocation_draw = source_slot == 0 ? 1 : 2;
        const bool source_draws = source_timer == 0x0A;
        const bool allocation_passes = source_draws &&
            (source_sprites.peek_random_value_after(
                 *source_tail, allocation_draw) & 0x0F) < 0x0C;
        if (count == 10 && allocation_passes) {
            expect(!source_actions.supports_native_bank_six_objects(
                *source_tail, frame.frame_counter, &frame, &source_sprites));
            continue;
        }
        const bool child_appends = allocation_passes;
        const std::uint8_t before_spawn = static_cast<std::uint8_t>(
            count - 1 + (child_appends ? 1 : 0));
        const bool duplicate = marker_case == 2 || marker_case == 3 ||
            (child_appends && marker_case == 4);
        const bool spawns = before_spawn < 9 && !duplicate;
        if (!source_actions.supports_native_bank_six_objects(
                *source_tail, frame.frame_counter, &frame, &source_sprites))
            throw std::runtime_error("source and retirement object preflight: source=" +
                std::to_string(source_slot) + " type=" +
                std::to_string(retiring_type) + " count=" +
                std::to_string(count) + " random=" +
                std::to_string(random_index));
        expect(source_actions.supports_aligned_bank_six_spawn(
            *source_tail, frame, &source_sprites));
        expect(source_actions.advance_bank_six_body(*source_tail,
            source_sprites, source_audio, frame) == BankSixBodyResult::Complete);
        expect(source_tail->memory[0x0301] ==
               before_spawn + (spawns ? 1 : 0));
        expect(source_tail->memory[0x0108] ==
               ((random_index + 1 + (source_draws ? 1 : 0) +
                 (child_appends ? 1 : 0) +
                 (spawns ? 1 : 0)) & 31));
        for (std::uint8_t old_slot = static_cast<std::uint8_t>(
                 retiring_slot + 1); old_slot < count; ++old_slot) {
            const std::uint16_t shifted = static_cast<std::uint16_t>(
                0x0310 + (old_slot - 1) * 16);
            expect(source_tail->memory[shifted] == 0xF0 &&
                   source_tail->memory[shifted + 7] ==
                       (marker_case == 3 && old_slot + 1 == count ?
                           source_tail->memory[0xB5AD] : 0));
        }
        if (child_appends)
            expect(source_tail->memory[inert] == 0xD7 &&
                   source_tail->memory[inert + 7] ==
                       (marker_case == 4 ? source_tail->memory[0xB5AD] : 0));
        if (spawns)
            expect(source_tail->memory[0x0310 + before_spawn * 16] == 0xCB);
    }
    for (const std::uint8_t aim_count : {std::uint8_t{9},
                                       std::uint8_t{10},
                                       std::uint8_t{15}})
    for (const std::uint8_t random_index :
         {std::uint8_t{0}, std::uint8_t{31}}) {
        auto full_aims = std::make_unique<MemoryBus>(*with_tail_seed);
        full_aims->memory[0x0301] = aim_count;
        full_aims->memory[0x0108] = random_index;
        for (std::uint8_t slot = 0; slot < aim_count; ++slot) {
            const std::uint16_t record = static_cast<std::uint16_t>(
                0x0310 + slot * 16);
            full_aims->memory[record] = 0xD8;
            full_aims->memory[record + 6] = 1;
            full_aims->memory[record + 7] = 0;
            full_aims->memory[record + 8] = 1;
            full_aims->memory[record + 9] = 0;
            full_aims->memory[record + 10] = 0x80;
            full_aims->memory[record + 11] = 0x7D;
        }
        RoomCodeZeroActionManager full_aim_actions;
        SpriteMotionManager full_aim_sprites;
        AudioSequenceManager full_aim_audio;
        full_aim_actions.import_legacy_state(*full_aims);
        full_aim_sprites.import_legacy_state(*full_aims);
        full_aim_audio.import_legacy_state(*full_aims);
        expect(full_aim_actions.supports_native_bank_six_objects(
            *full_aims, frame.frame_counter, &frame));
        expect(full_aim_actions.supports_aligned_bank_six_spawn(
            *full_aims, frame, &full_aim_sprites));
        expect(full_aim_actions.advance_bank_six_body(*full_aims,
            full_aim_sprites, full_aim_audio, frame) ==
            BankSixBodyResult::Complete);
        expect(full_aims->memory[0x0301] == aim_count &&
               full_aims->memory[0x0108] ==
                   ((random_index + aim_count) & 31));
    }
    // A forward aim can also precede the sole projectile source. Its $C2A3
    // draw shifts the source's allocation byte by one ROM-table position.
    // A later child may retire, but the aligned spawn still sees the final
    // marker and count after the original records have dispatched.
    for (std::uint8_t random_index = 0; random_index < 32; ++random_index)
    for (const bool duplicate_aim : {false, true}) {
        auto leading_aim = std::make_unique<MemoryBus>(*with_tail_seed);
        leading_aim->memory[0x0301] = 2;
        leading_aim->memory[0x0108] = random_index;
        for (std::uint8_t byte = 0; byte < 16; ++byte)
            leading_aim->memory[0x0320 + byte] =
                leading_aim->memory[0x0310 + byte];
        leading_aim->memory[0x0310] = 0xD8;
        leading_aim->memory[0x0316] = 1;
        leading_aim->memory[0x0317] = duplicate_aim ?
            leading_aim->memory[0xB5AD] : 0;
        leading_aim->memory[0x0318] = 1;
        leading_aim->memory[0x0319] = 0;
        leading_aim->memory[0x031A] = 0x80;
        leading_aim->memory[0x031B] = 0x7D;
        leading_aim->memory[0x0327] = 0;
        leading_aim->memory[0x0337] = 0;
        RoomCodeZeroActionManager leading_actions;
        SpriteMotionManager leading_sprites;
        AudioSequenceManager leading_audio;
        leading_actions.import_legacy_state(*leading_aim);
        leading_sprites.import_legacy_state(*leading_aim);
        leading_audio.import_legacy_state(*leading_aim);
        const std::uint8_t allocation =
            leading_sprites.peek_random_value_after(*leading_aim, 2);
        const std::uint8_t expected_random = static_cast<std::uint8_t>(
            (random_index + 2 + ((allocation & 0x0F) < 0x0C ? 1 : 0) +
             (duplicate_aim ? 0 : 1)) & 31);
        expect(leading_actions.supports_native_bank_six_objects(
            *leading_aim, frame.frame_counter, &frame));
        expect(leading_actions.supports_aligned_bank_six_spawn(
            *leading_aim, frame, &leading_sprites));
        expect(leading_actions.advance_bank_six_body(*leading_aim,
            leading_sprites, leading_audio, frame) ==
            BankSixBodyResult::Complete);
        const std::uint8_t count = leading_aim->memory[0x0301];
        expect(count >= 2 && count <= 4 &&
               leading_aim->memory[0x0310] == 0xD8 &&
               leading_aim->memory[0x031B] == 0x80 &&
               leading_aim->memory[0x0108] == expected_random);
        if (!duplicate_aim)
            expect(leading_aim->memory[0x0310 + (count - 1) * 16] == 0xCB);
    }
    // Two visible forward aims can lead the source. The second aim cannot
    // inherit a CPU X value from the first, but its forward path never
    // needs one; both draws precede the source's allocation byte.
    for (std::uint8_t random_index = 0; random_index < 32; ++random_index)
    for (const bool duplicate_aim : {false, true}) {
        auto leading_pair = std::make_unique<MemoryBus>(*with_tail_seed);
        leading_pair->memory[0x0301] = 3;
        leading_pair->memory[0x0108] = random_index;
        for (std::uint8_t byte = 0; byte < 16; ++byte)
            leading_pair->memory[0x0330 + byte] =
                leading_pair->memory[0x0310 + byte];
        leading_pair->memory[0x0337] = 0;
        leading_pair->memory[0x0347] = 0;
        for (std::uint8_t slot = 0; slot < 2; ++slot) {
            const std::uint16_t record = static_cast<std::uint16_t>(
                0x0310 + slot * 16);
            leading_pair->memory[record] = 0xD8;
            leading_pair->memory[record + 6] = 1;
            leading_pair->memory[record + 7] =
                duplicate_aim && slot == 1 ?
                    leading_pair->memory[0xB5AD] : 0;
            leading_pair->memory[record + 8] = 1;
            leading_pair->memory[record + 9] = 0;
            leading_pair->memory[record + 10] = 0x80;
            leading_pair->memory[record + 11] = 0x7D;
        }
        RoomCodeZeroActionManager pair_actions;
        SpriteMotionManager pair_sprites;
        AudioSequenceManager pair_audio;
        pair_actions.import_legacy_state(*leading_pair);
        pair_sprites.import_legacy_state(*leading_pair);
        pair_audio.import_legacy_state(*leading_pair);
        const std::uint8_t allocation =
            pair_sprites.peek_random_value_after(*leading_pair, 3);
        const std::uint8_t expected_random = static_cast<std::uint8_t>(
            (random_index + 3 + ((allocation & 0x0F) < 0x0C ? 1 : 0) +
             (duplicate_aim ? 0 : 1)) & 31);
        expect(pair_actions.supports_native_bank_six_objects(
            *leading_pair, frame.frame_counter, &frame));
        expect(pair_actions.supports_aligned_bank_six_spawn(
            *leading_pair, frame, &pair_sprites));
        expect(pair_actions.advance_bank_six_body(*leading_pair,
            pair_sprites, pair_audio, frame) == BankSixBodyResult::Complete);
        const std::uint8_t count = leading_pair->memory[0x0301];
        expect(count >= 3 && count <= 5 &&
               leading_pair->memory[0x031B] == 0x80 &&
               leading_pair->memory[0x032B] == 0x80 &&
               leading_pair->memory[0x0108] == expected_random);
        if (!duplicate_aim)
            expect(leading_pair->memory[0x0310 + (count - 1) * 16] == 0xCB);
    }
    // With eight originals, the leading aim shifts the only source's
    // allocation byte. Cursors seven and fifteen put opposite objects in
    // slot nine: a surviving $D7 child blocks $8117; otherwise $CB spawns.
    for (const std::uint8_t random_index :
         {std::uint8_t{7}, std::uint8_t{15}})
    for (const bool aim_draws : {false, true}) {
        auto crowded = std::make_unique<MemoryBus>(*with_tail_seed);
        crowded->memory[0x0301] = 8;
        crowded->memory[0x0108] = random_index;
        for (std::uint8_t byte = 0; byte < 16; ++byte)
            crowded->memory[0x0320 + byte] = crowded->memory[0x0310 + byte];
        crowded->memory[0x0310] = 0xD8;
        crowded->memory[0x0316] = 1;
        crowded->memory[0x0317] = 0;
        crowded->memory[0x0318] = 1;
        crowded->memory[0x0319] = 0;
        crowded->memory[0x031A] = 0x80;
        crowded->memory[0x031B] = aim_draws ? 0x7D : 0x7C;
        crowded->memory[0x0327] = 0;
        for (std::uint8_t slot = 2; slot < 8; ++slot) {
            const std::uint16_t record = static_cast<std::uint16_t>(
                0x0310 + slot * 16);
            crowded->memory[record] = 0xF0;
            crowded->memory[record + 6] = 1;
            crowded->memory[record + 7] = 0;
        }
        for (std::uint8_t byte = 0; byte < 16; ++byte)
            crowded->memory[0x0390 + byte] = 0;
        RoomCodeZeroActionManager crowded_actions;
        SpriteMotionManager crowded_sprites;
        AudioSequenceManager crowded_audio;
        crowded_actions.import_legacy_state(*crowded);
        crowded_sprites.import_legacy_state(*crowded);
        crowded_audio.import_legacy_state(*crowded);
        expect(crowded_actions.supports_native_bank_six_objects(
            *crowded, frame.frame_counter, &frame));
        expect(crowded_actions.supports_aligned_bank_six_spawn(
            *crowded, frame, &crowded_sprites));
        expect(crowded_actions.advance_bank_six_body(*crowded,
            crowded_sprites, crowded_audio, frame) ==
            BankSixBodyResult::Complete);
        const bool child_blocks_spawn = (random_index == 15) == aim_draws;
        expect(crowded->memory[0x0301] == 9 &&
               crowded->memory[0x0390] ==
                   (child_blocks_spawn ? 0xD7 : 0xCB));
    }
    // A forward type-$18 aim at projected Y=$80 draws after $9C55's
    // allocation and placement bytes. It preserves the original markers
    // and list count, so the aligned room spawn can use the same child
    // forecast while its initializer sees the advanced random cursor.
    for (const bool append_child : {false, true})
    for (const bool duplicate_aim : {false, true}) {
        auto aimed = std::make_unique<MemoryBus>(*with_tail_seed);
        aimed->memory[0x0301] = 2;
        aimed->memory[0x0108] = append_child ? 0 : 8;
        aimed->memory[0x0317] = 0;
        aimed->memory[0x0320] = 0xD8;
        aimed->memory[0x0326] = 1;
        aimed->memory[0x0327] = duplicate_aim ? aimed->memory[0xB5AD] : 0;
        aimed->memory[0x0328] = 1;
        aimed->memory[0x0329] = 0;
        aimed->memory[0x032A] = 0x80;
        aimed->memory[0x032B] = 0x7D; // $9D59 adds three to $80.
        aimed->memory[0x0337] = 0;
        const std::uint8_t aim_index = append_child ? 3 : 10;
        aimed->memory[0xC2B9 + aim_index] = 1; // Take the aim turn.
        RoomCodeZeroActionManager aimed_actions;
        SpriteMotionManager aimed_sprites;
        AudioSequenceManager aimed_audio;
        aimed_actions.import_legacy_state(*aimed);
        aimed_sprites.import_legacy_state(*aimed);
        aimed_audio.import_legacy_state(*aimed);
        expect(aimed_actions.supports_native_bank_six_objects(
            *aimed, frame.frame_counter, &frame));
        expect(aimed_actions.supports_aligned_bank_six_spawn(
            *aimed, frame, &aimed_sprites));
        expect(aimed_actions.advance_bank_six_body(*aimed, aimed_sprites,
            aimed_audio, frame) == BankSixBodyResult::Complete);
        const std::uint8_t expected_count = static_cast<std::uint8_t>(
            2 + (append_child ? 1 : 0) + (duplicate_aim ? 0 : 1));
        // The room-spawn initializer consumes one more random byte when its
        // marker was absent. The aim draw itself always advances the cursor.
        const std::uint8_t expected_random = static_cast<std::uint8_t>(
            aim_index + (duplicate_aim ? 0 : 1));
        if (aimed->memory[0x0301] != expected_count ||
            aimed->memory[0x0320] != 0xD8 ||
            aimed->memory[0x032B] != 0x80 ||
            aimed->memory[0x0108] != expected_random)
            throw std::runtime_error("aimed spawn mismatch: append=" +
                std::to_string(append_child) + " duplicate=" +
                std::to_string(duplicate_aim) + " count=" +
                std::to_string(aimed->memory[0x0301]) + " type=" +
                std::to_string(aimed->memory[0x0320]) + " y=" +
                std::to_string(aimed->memory[0x032B]) + " random=" +
                std::to_string(aimed->memory[0x0108]));
        if (!duplicate_aim)
            expect(aimed->memory[0x0310 +
                (2 + (append_child ? 1 : 0)) * 16] == 0xCB);
    }
    // Several projectile sources spend their allocation and placement draws
    // before the final original type-$18 record aims at projected Y=$80.
    // Compare every ROM cursor position with the same visible record one
    // pixel lower, where $9D81 does not draw. The aim must only advance
    // the cursor; child dispatch, duplicate checks, and aligned count agree.
    for (const std::uint8_t source_count : {std::uint8_t{2},
                                          std::uint8_t{3},
                                          std::uint8_t{4}})
    for (std::uint8_t random_index = 0; random_index < 32; ++random_index)
    for (const bool duplicate_aim : {false, true}) {
        auto aimed = std::make_unique<MemoryBus>(*with_tail_seed);
        aimed->memory[0x0301] = static_cast<std::uint8_t>(source_count + 1);
        aimed->memory[0x0108] = random_index;
        for (std::uint8_t source = 0; source < source_count; ++source) {
            const std::uint16_t record = static_cast<std::uint16_t>(
                0x0310 + source * 16);
            for (std::uint8_t byte = 0; byte < 16; ++byte)
                aimed->memory[record + byte] = aimed->memory[0x0310 + byte];
            aimed->memory[record + 7] = 0;
        }
        const std::uint16_t aim_record = static_cast<std::uint16_t>(
            0x0310 + source_count * 16);
        aimed->memory[aim_record] = 0xD8;
        aimed->memory[aim_record + 6] = 1;
        aimed->memory[aim_record + 7] =
            duplicate_aim ? aimed->memory[0xB5AD] : 0;
        aimed->memory[aim_record + 8] = 1;
        aimed->memory[aim_record + 9] = 0;
        aimed->memory[aim_record + 10] = 0x80;
        aimed->memory[aim_record + 11] = 0x7D;
        auto below_aim = std::make_unique<MemoryBus>(*aimed);
        below_aim->memory[aim_record + 11] = 0x7C;
        RoomCodeZeroActionManager aimed_actions;
        SpriteMotionManager aimed_sprites;
        AudioSequenceManager aimed_audio;
        aimed_actions.import_legacy_state(*aimed);
        aimed_sprites.import_legacy_state(*aimed);
        aimed_audio.import_legacy_state(*aimed);
        RoomCodeZeroActionManager below_actions;
        SpriteMotionManager below_sprites;
        AudioSequenceManager below_audio;
        below_actions.import_legacy_state(*below_aim);
        below_sprites.import_legacy_state(*below_aim);
        below_audio.import_legacy_state(*below_aim);
        expect(aimed_actions.supports_native_bank_six_objects(
            *aimed, frame.frame_counter, &frame));
        expect(aimed_actions.supports_aligned_bank_six_spawn(
            *aimed, frame, &aimed_sprites));
        expect(below_actions.supports_aligned_bank_six_spawn(
            *below_aim, frame, &below_sprites));
        expect(aimed_actions.advance_bank_six_body(*aimed, aimed_sprites,
            aimed_audio, frame) == BankSixBodyResult::Complete);
        expect(below_actions.advance_bank_six_body(*below_aim, below_sprites,
            below_audio, frame) == BankSixBodyResult::Complete);
        expect(aimed->memory[0x0301] == below_aim->memory[0x0301] &&
               aimed->memory[aim_record] == 0xD8 &&
               aimed->memory[aim_record + 11] == 0x80 &&
               aimed->memory[0x0108] ==
                   ((below_aim->memory[0x0108] + 1) & 31));
    }
    // The aim between sources shifts the second source's allocation draw.
    // Forecast the ROM random-table cursor in original dispatch order,
    // including placement and the final aligned-spawn initializer draw.
    auto interleaved_seed = std::make_unique<MemoryBus>(*with_tail_seed);
    interleaved_seed->memory[0x0301] = 3;
    for (std::uint8_t byte = 0; byte < 16; ++byte)
        interleaved_seed->memory[0x0330 + byte] =
            interleaved_seed->memory[0x0310 + byte];
    interleaved_seed->memory[0x0317] = 0;
    interleaved_seed->memory[0x0320] = 0xD8;
    interleaved_seed->memory[0x0326] = 1;
    interleaved_seed->memory[0x0327] = 0;
    interleaved_seed->memory[0x0328] = 1;
    interleaved_seed->memory[0x0329] = 0;
    interleaved_seed->memory[0x032A] = 0x80;
    interleaved_seed->memory[0x032B] = 0x7D;
    interleaved_seed->memory[0x0337] = 0;
    for (const bool second_aim : {false, true}) {
        auto interleaved_variant =
            std::make_unique<MemoryBus>(*interleaved_seed);
        if (second_aim) {
            interleaved_variant->memory[0x0301] = 4;
            for (std::uint8_t byte = 0; byte < 16; ++byte)
                interleaved_variant->memory[0x0340 + byte] =
                    interleaved_variant->memory[0x0320 + byte];
        }
        for (std::uint8_t random_index = 0; random_index < 32; ++random_index)
        for (const bool duplicate_aim : {false, true}) {
            auto interleaved = std::make_unique<MemoryBus>(*interleaved_variant);
            interleaved->memory[0x0108] = random_index;
            interleaved->memory[0x0327] = duplicate_aim ?
                interleaved->memory[0xB5AD] : 0;
            RoomCodeZeroActionManager interleaved_actions;
            SpriteMotionManager interleaved_sprites;
            AudioSequenceManager interleaved_audio;
            interleaved_actions.import_legacy_state(*interleaved);
            interleaved_sprites.import_legacy_state(*interleaved);
            interleaved_audio.import_legacy_state(*interleaved);
            unsigned draws = 0;
            const std::uint8_t first_allocation =
                interleaved_sprites.peek_random_value_after(*interleaved, ++draws);
            if ((first_allocation & 0x0F) < 0x0C)
                ++draws; // $9C55 placement.
            ++draws; // $9D81 aim.
            const std::uint8_t second_allocation =
                interleaved_sprites.peek_random_value_after(*interleaved, ++draws);
            if ((second_allocation & 0x0F) < 0x0C)
                ++draws;
            if (second_aim)
                ++draws; // The later $9D81 aim follows both sources.
            const std::uint8_t expected_random = static_cast<std::uint8_t>(
                (random_index + draws + (duplicate_aim ? 0 : 1)) & 31);
            expect(interleaved_actions.supports_native_bank_six_objects(
                *interleaved, frame.frame_counter, &frame));
            expect(interleaved_actions.supports_aligned_bank_six_spawn(
                *interleaved, frame, &interleaved_sprites));
            expect(interleaved_actions.advance_bank_six_body(*interleaved,
                interleaved_sprites, interleaved_audio, frame) ==
                BankSixBodyResult::Complete);
            const std::uint8_t count = interleaved->memory[0x0301];
            expect(count >= 3 + second_aim && count <= 6 + second_aim &&
                   interleaved->memory[0x0320] == 0xD8 &&
                   interleaved->memory[0x032B] == 0x80 &&
                   interleaved->memory[0x0108] == expected_random);
            if (second_aim)
                expect(interleaved->memory[0x0340] == 0xD8 &&
                       interleaved->memory[0x034B] == 0x80);
            if (!duplicate_aim)
                expect(interleaved->memory[0x0310 + (count - 1) * 16] == 0xCB);
        }
    }
    // At eight originals, one appended child fills the ninth slot and
    // prevents $8117 from reserving a room spawn. ROM cursors $0E/$12
    // make the second source's allocation differ depending on whether
    // the intervening type-$18 record draws at projected Y=$80.
    for (const std::uint8_t random_index :
         {std::uint8_t{14}, std::uint8_t{18}})
    for (const bool aim_draws : {false, true}) {
        auto crowded = std::make_unique<MemoryBus>(*interleaved_seed);
        crowded->memory[0x0301] = 8;
        crowded->memory[0x0108] = random_index;
        crowded->memory[0x032B] = aim_draws ? 0x7D : 0x7C;
        for (std::uint8_t slot = 3; slot < 8; ++slot) {
            const std::uint16_t record = static_cast<std::uint16_t>(
                0x0310 + slot * 16);
            crowded->memory[record] = 0xF0;
            crowded->memory[record + 6] = 1;
            crowded->memory[record + 7] = 0;
        }
        for (std::uint8_t byte = 0; byte < 16; ++byte)
            crowded->memory[0x0390 + byte] = 0;
        RoomCodeZeroActionManager crowded_actions;
        SpriteMotionManager crowded_sprites;
        AudioSequenceManager crowded_audio;
        crowded_actions.import_legacy_state(*crowded);
        crowded_sprites.import_legacy_state(*crowded);
        crowded_audio.import_legacy_state(*crowded);
        expect(crowded_actions.supports_native_bank_six_objects(
            *crowded, frame.frame_counter, &frame));
        expect(crowded_actions.supports_aligned_bank_six_spawn(
            *crowded, frame, &crowded_sprites));
        expect(crowded_actions.advance_bank_six_body(*crowded,
            crowded_sprites, crowded_audio, frame) ==
            BankSixBodyResult::Complete);
        const bool projectile_fills_ninth =
            (random_index == 14) == aim_draws;
        expect(crowded->memory[0x0301] == 9 &&
               crowded->memory[0x0390] ==
                   (projectile_fills_ninth ? 0xD7 : 0xCB));
    }
    auto rejected = std::make_unique<MemoryBus>(*bus);
    rejected->memory[0x0108] = 8; // Next ROM byte is $EC: no projectile.
    RoomCodeZeroActionManager rejected_actions;
    SpriteMotionManager rejected_sprites;
    AudioSequenceManager rejected_audio;
    rejected_actions.import_legacy_state(*rejected);
    rejected_sprites.import_legacy_state(*rejected);
    rejected_audio.import_legacy_state(*rejected);
    expect(rejected_actions.supports_aligned_bank_six_spawn(
        *rejected, frame, &rejected_sprites));
    expect(rejected_actions.advance_bank_six_body(*rejected,
        rejected_sprites, rejected_audio, frame) == BankSixBodyResult::Complete);
    expect(rejected->memory[0x0301] == 1 &&
           rejected->memory[0x0317] == rejected->memory[0xB5AD]);
    expect(actions.advance_bank_six_body(*bus, sprites, audio, frame) ==
        BankSixBodyResult::Complete);
    expect(bus->memory[0x0310] == 0xD6 &&
           bus->memory[0x0317] == bus->memory[0xB5AD] &&
           bus->memory[0x0301] == 2 && bus->memory[0x0320] == 0xD7);

    for (const std::uint8_t initial_count : {std::uint8_t{3},
                                             std::uint8_t{8},
                                             std::uint8_t{9}}) {
        for (const bool projectile : {false, true}) {
            auto tail_bus = std::make_unique<MemoryBus>(*with_tail_seed);
            tail_bus->memory[0x0301] = initial_count;
            tail_bus->memory[0x0108] = projectile ? 0 : 8;
            for (std::uint8_t slot = 1; slot < initial_count; ++slot) {
                const auto record = static_cast<std::uint16_t>(0x0310 + slot * 16);
                tail_bus->memory[record] = 0xF0;
                tail_bus->memory[record + 6] = 1;
            }
            RoomCodeZeroActionManager tail_actions;
            SpriteMotionManager tail_sprites;
            AudioSequenceManager tail_audio;
            tail_actions.import_legacy_state(*tail_bus);
            tail_sprites.import_legacy_state(*tail_bus);
            tail_audio.import_legacy_state(*tail_bus);
            expect(tail_actions.supports_native_bank_six_objects(
                *tail_bus, 0, &frame));
            expect(tail_actions.supports_aligned_bank_six_spawn(
                *tail_bus, frame, &tail_sprites));
            if (initial_count >= 8) {
                auto capacity_bus = std::make_unique<MemoryBus>(*tail_bus);
                capacity_bus->memory[0x0317] = 0; // No duplicate source marker.
                RoomCodeZeroActionManager capacity_actions;
                SpriteMotionManager capacity_sprites;
                AudioSequenceManager capacity_audio;
                capacity_actions.import_legacy_state(*capacity_bus);
                capacity_sprites.import_legacy_state(*capacity_bus);
                capacity_audio.import_legacy_state(*capacity_bus);
                expect(capacity_actions.supports_aligned_bank_six_spawn(
                    *capacity_bus, frame, &capacity_sprites));
                expect(capacity_actions.advance_bank_six_body(
                    *capacity_bus, capacity_sprites, capacity_audio,
                    frame) == BankSixBodyResult::Complete);
                expect(capacity_bus->memory[0x0301] == initial_count +
                       (projectile || initial_count < 9 ? 1 : 0));
                expect(capacity_bus->memory[0x0317] == 0);
            }
            auto active_tail = std::make_unique<MemoryBus>(*tail_bus);
            active_tail->memory[0x0320] = 0x80; // A dispatched tail needs its own forecast.
            RoomCodeZeroActionManager active_tail_actions;
            active_tail_actions.import_legacy_state(*active_tail);
            expect(!active_tail_actions.supports_aligned_bank_six_spawn(
                *active_tail, frame, &tail_sprites));
            expect(tail_actions.advance_bank_six_body(
                *tail_bus, tail_sprites, tail_audio, frame) ==
                BankSixBodyResult::Complete);
            expect(tail_bus->memory[0x0310] == 0xD6 &&
                   tail_bus->memory[0x0317] == tail_bus->memory[0xB5AD] &&
                   tail_bus->memory[0x0301] ==
                       initial_count + (projectile ? 1 : 0));
            if (projectile)
                expect(tail_bus->memory[0x0310 + initial_count * 16] == 0xD7);
        }
    }
    // The first ROM draw selects a projectile and the second places it.
    // Exhaust the 32-entry cursor for source plus inert-tail frames with no
    // duplicate marker; the preflight must match the full native body.
    for (const std::uint8_t initial_count : {std::uint8_t{1},
                                             std::uint8_t{3},
                                             std::uint8_t{7}}) {
        for (std::uint8_t random_index = 0; random_index < 32; ++random_index) {
            auto forecast_bus = std::make_unique<MemoryBus>(*with_tail_seed);
            forecast_bus->memory[0x0301] = initial_count;
            forecast_bus->memory[0x0317] = 0;
            forecast_bus->memory[0x0108] = random_index;
            for (std::uint8_t slot = 1; slot < initial_count; ++slot) {
                const auto record = static_cast<std::uint16_t>(0x0310 + slot * 16);
                forecast_bus->memory[record] = 0xF0;
                forecast_bus->memory[record + 6] = 1;
            }
            RoomCodeZeroActionManager forecast_actions;
            SpriteMotionManager forecast_sprites;
            AudioSequenceManager forecast_audio;
            forecast_actions.import_legacy_state(*forecast_bus);
            forecast_sprites.import_legacy_state(*forecast_bus);
            forecast_audio.import_legacy_state(*forecast_bus);
            expect(forecast_actions.supports_native_bank_six_objects(
                *forecast_bus, frame.frame_counter, &frame));
            expect(forecast_actions.supports_aligned_bank_six_spawn(
                *forecast_bus, frame, &forecast_sprites));
            expect(forecast_actions.advance_bank_six_body(
                *forecast_bus, forecast_sprites, forecast_audio, frame) ==
                BankSixBodyResult::Complete);
            const std::uint8_t first_draw = forecast_bus->memory[
                0xC2B9 + ((random_index + 1) & 31)];
            const std::uint8_t second_draw = forecast_bus->memory[
                0xC2B9 + ((random_index + 2) & 31)];
            const bool child_appends = (first_draw & 0x0F) < 0x0C;
            const std::uint8_t random_x = second_draw & 0x3F;
            const int child_world_x = random_x < 0x18 ?
                0x50 - random_x : 0x50 + random_x - 0x18;
            const bool child_visible = child_appends &&
                child_world_x >= frame.fine_scroll && child_world_x < 0x100;
            const std::uint8_t expected_count = static_cast<std::uint8_t>(
                initial_count + 1 + (child_visible ? 1 : 0));
            expect(forecast_bus->memory[0x0301] == expected_count &&
                   forecast_bus->memory[0x0310 + (expected_count - 1) * 16] == 0xCB);
        }
    }
    for (const std::uint8_t source_slot : {std::uint8_t{1},
                                           std::uint8_t{4},
                                           std::uint8_t{6}}) {
        constexpr std::uint8_t initial_count = 7;
        for (std::uint8_t random_index = 0; random_index < 32; ++random_index) {
            auto forecast_bus = std::make_unique<MemoryBus>(*with_tail_seed);
            std::array<std::uint8_t, 16> source_record{};
            for (std::uint8_t byte = 0; byte < 16; ++byte)
                source_record[byte] = forecast_bus->memory[0x0310 + byte];
            forecast_bus->memory[0x0301] = initial_count;
            forecast_bus->memory[0x0108] = random_index;
            for (std::uint8_t slot = 0; slot < initial_count; ++slot) {
                const auto record = static_cast<std::uint16_t>(0x0310 + slot * 16);
                forecast_bus->memory[record] = 0xF0;
                forecast_bus->memory[record + 6] = 1;
                forecast_bus->memory[record + 7] = 0;
            }
            const auto source_address = static_cast<std::uint16_t>(
                0x0310 + source_slot * 16);
            for (std::uint8_t byte = 0; byte < 16; ++byte)
                forecast_bus->memory[source_address + byte] = source_record[byte];
            forecast_bus->memory[source_address + 7] = 0;
            RoomCodeZeroActionManager forecast_actions;
            SpriteMotionManager forecast_sprites;
            AudioSequenceManager forecast_audio;
            forecast_actions.import_legacy_state(*forecast_bus);
            forecast_sprites.import_legacy_state(*forecast_bus);
            forecast_audio.import_legacy_state(*forecast_bus);
            expect(forecast_actions.supports_native_bank_six_objects(
                *forecast_bus, frame.frame_counter, &frame));
            expect(forecast_actions.supports_aligned_bank_six_spawn(
                *forecast_bus, frame, &forecast_sprites));
            expect(forecast_actions.advance_bank_six_body(
                *forecast_bus, forecast_sprites, forecast_audio, frame) ==
                BankSixBodyResult::Complete);
            const std::uint8_t first_draw = forecast_bus->memory[
                0xC2B9 + ((random_index + 1) & 31)];
            const std::uint8_t second_draw = forecast_bus->memory[
                0xC2B9 + ((random_index + 2) & 31)];
            const std::uint8_t random_x = second_draw & 0x3F;
            const int child_world_x = random_x < 0x18 ?
                0x50 - random_x : 0x50 + random_x - 0x18;
            const bool child_visible = (first_draw & 0x0F) < 0x0C &&
                child_world_x >= frame.fine_scroll;
            const std::uint8_t expected_count = static_cast<std::uint8_t>(
                initial_count + 1 + (child_visible ? 1 : 0));
            expect(forecast_bus->memory[0x0301] == expected_count &&
                   forecast_bus->memory[source_address] == 0xD6 &&
                   forecast_bus->memory[0x0310 + (expected_count - 1) * 16] == 0xCB);
        }
    }
    // Active type $12 and ROM-validated survivor handlers preserve the
    // source marker, count, and random cursor. This includes directional
    // scripts with live timers and one forward type-$18 AI before the source.
    // Exercise neighbors on both sides of the projectile source.
    for (const std::uint8_t neighbor_type : {std::uint8_t{0xD2},
                                             std::uint8_t{0xC0},
                                             std::uint8_t{0xC2},
                                             std::uint8_t{0xC3},
                                             std::uint8_t{0xC4},
                                             std::uint8_t{0xC5},
                                             std::uint8_t{0xC7},
                                             std::uint8_t{0xC9},
                                             std::uint8_t{0xCD},
                                             std::uint8_t{0xCF},
                                             std::uint8_t{0xD0},
                                             std::uint8_t{0xD7},
                                             std::uint8_t{0xD8},
                                             std::uint8_t{0xDA},
                                             std::uint8_t{0xDB},
                                             std::uint8_t{0xDC},
                                             std::uint8_t{0xDE},
                                             std::uint8_t{0xE0},
                                             std::uint8_t{0xE2},
                                             std::uint8_t{0xE4},
                                             std::uint8_t{0xE5},
                                             std::uint8_t{0xE7}})
    for (const std::uint8_t source_slot : {std::uint8_t{0},
                                           std::uint8_t{3},
                                           std::uint8_t{6}}) {
        if (neighbor_type == 0xD8 && source_slot != 6)
            continue; // A later AI handler needs separate CPU-X provenance.
        constexpr std::uint8_t initial_count = 7;
        for (std::uint8_t random_index = 0; random_index < 32; ++random_index) {
            auto forecast_bus = std::make_unique<MemoryBus>(*with_tail_seed);
            std::array<std::uint8_t, 16> source_record{};
            for (std::uint8_t byte = 0; byte < 16; ++byte)
                source_record[byte] = forecast_bus->memory[0x0310 + byte];
            forecast_bus->memory[0x0301] = initial_count;
            forecast_bus->memory[0x0108] = random_index;
            for (std::uint8_t slot = 0; slot < initial_count; ++slot) {
                const auto record = static_cast<std::uint16_t>(0x0310 + slot * 16);
                forecast_bus->memory[record] = 0xF0;
                forecast_bus->memory[record + 6] = 1;
                forecast_bus->memory[record + 7] = 0;
            }
            for (const std::uint8_t slot : {std::uint8_t{1}, std::uint8_t{5}}) {
                if (slot == source_slot || (neighbor_type == 0xD8 && slot == 5))
                    continue;
                const auto record = static_cast<std::uint16_t>(0x0310 + slot * 16);
                forecast_bus->memory[record] = neighbor_type;
                forecast_bus->memory[record + 6] = 1;
                forecast_bus->memory[record + 8] = 1;
                forecast_bus->memory[record + 9] = neighbor_type == 0xC9 ? 0x40 : 0;
                forecast_bus->memory[record + 10] = 0x50;
                forecast_bus->memory[record + 11] =
                    neighbor_type == 0xD8 ? 0x81 : 0x80;
            }
            const auto source_address = static_cast<std::uint16_t>(
                0x0310 + source_slot * 16);
            for (std::uint8_t byte = 0; byte < 16; ++byte)
                forecast_bus->memory[source_address + byte] = source_record[byte];
            forecast_bus->memory[source_address + 7] = 0;
            std::unique_ptr<MemoryBus> marked_neighbor;
            if (random_index == 0 && source_slot == 3) {
                marked_neighbor = std::make_unique<MemoryBus>(*forecast_bus);
                marked_neighbor->memory[0x0327] = marked_neighbor->memory[0xB5AD];
            }
            if (neighbor_type != 0xD2 && random_index == 0) {
                auto invalid_script = std::make_unique<MemoryBus>(*forecast_bus);
                invalid_script->memory[0x032E] = 0xFF;
                RoomCodeZeroActionManager invalid_actions;
                SpriteMotionManager invalid_sprites;
                invalid_actions.import_legacy_state(*invalid_script);
                invalid_sprites.import_legacy_state(*invalid_script);
                expect(!invalid_actions.supports_aligned_bank_six_spawn(
                    *invalid_script, frame, &invalid_sprites));
            }
            if (neighbor_type >= 0xC0 && neighbor_type <= 0xC7 &&
                random_index == 0 && source_slot == 3) {
                auto expired_timer = std::make_unique<MemoryBus>(*forecast_bus);
                expired_timer->memory[0x0328] = 0;
                RoomCodeZeroActionManager expired_actions;
                SpriteMotionManager expired_sprites;
                expired_actions.import_legacy_state(*expired_timer);
                expired_sprites.import_legacy_state(*expired_timer);
                expect(!expired_actions.supports_aligned_bank_six_spawn(
                    *expired_timer, frame, &expired_sprites));
            }
            if (neighbor_type == 0xD8 && random_index == 0) {
                auto random_ai = std::make_unique<MemoryBus>(*forecast_bus);
                random_ai->memory[0x032B] = 0x7D; // ROM frame moves to $80.
                RoomCodeZeroActionManager random_actions;
                SpriteMotionManager random_sprites;
                AudioSequenceManager random_audio;
                random_actions.import_legacy_state(*random_ai);
                random_sprites.import_legacy_state(*random_ai);
                random_audio.import_legacy_state(*random_ai);
                expect(random_actions.supports_native_bank_six_objects(
                    *random_ai, frame.frame_counter, &frame));
                expect(random_actions.supports_aligned_bank_six_spawn(
                    *random_ai, frame, &random_sprites));
                expect(random_actions.advance_bank_six_body(*random_ai,
                    random_sprites, random_audio, frame) ==
                    BankSixBodyResult::Complete);
                expect(random_ai->memory[0x0301] == 9 &&
                       random_ai->memory[0x0380] == 0xD7 &&
                       random_ai->memory[0x0390] == 0xCB &&
                       random_ai->memory[0x0108] == 4);
            }
            RoomCodeZeroActionManager forecast_actions;
            SpriteMotionManager forecast_sprites;
            AudioSequenceManager forecast_audio;
            forecast_actions.import_legacy_state(*forecast_bus);
            forecast_sprites.import_legacy_state(*forecast_bus);
            forecast_audio.import_legacy_state(*forecast_bus);
            expect(forecast_actions.supports_native_bank_six_objects(
                *forecast_bus, frame.frame_counter, &frame));
            expect(forecast_actions.supports_aligned_bank_six_spawn(
                *forecast_bus, frame, &forecast_sprites));
            expect(forecast_actions.advance_bank_six_body(
                *forecast_bus, forecast_sprites, forecast_audio, frame) ==
                BankSixBodyResult::Complete);
            const std::uint8_t first_draw = forecast_bus->memory[
                0xC2B9 + ((random_index + 1) & 31)];
            const std::uint8_t second_draw = forecast_bus->memory[
                0xC2B9 + ((random_index + 2) & 31)];
            const std::uint8_t random_x = second_draw & 0x3F;
            const int child_world_x = random_x < 0x18 ?
                0x50 - random_x : 0x50 + random_x - 0x18;
            const bool child_visible = (first_draw & 0x0F) < 0x0C &&
                child_world_x >= frame.fine_scroll;
            const std::uint8_t expected_count = static_cast<std::uint8_t>(
                initial_count + 1 + (child_visible ? 1 : 0));
            expect(forecast_bus->memory[0x0301] == expected_count &&
                   forecast_bus->memory[source_address] == 0xD6 &&
                   forecast_bus->memory[0x0310 + (expected_count - 1) * 16] == 0xCB);
            if (marked_neighbor) {
                RoomCodeZeroActionManager marked_actions;
                SpriteMotionManager marked_sprites;
                AudioSequenceManager marked_audio;
                marked_actions.import_legacy_state(*marked_neighbor);
                marked_sprites.import_legacy_state(*marked_neighbor);
                marked_audio.import_legacy_state(*marked_neighbor);
                expect(marked_actions.supports_aligned_bank_six_spawn(
                    *marked_neighbor, frame, &marked_sprites));
                expect(marked_actions.advance_bank_six_body(*marked_neighbor,
                    marked_sprites, marked_audio, frame) ==
                    BankSixBodyResult::Complete);
                expect(marked_neighbor->memory[0x0301] == expected_count - 1 &&
                       marked_neighbor->memory[0x0327] ==
                           marked_neighbor->memory[0xB5AD]);
            }
        }
    }
    // Two or three projectile sources may append children, but an original
    // record still carrying the aligned-spawn marker rejects that spawn.
    for (const std::uint8_t initial_count : {std::uint8_t{3},
                                             std::uint8_t{7},
                                             std::uint8_t{9}})
    for (const bool three_sources : {false, true}) {
        if (three_sources && initial_count == 3)
            continue;
        for (std::uint8_t random_index = 0; random_index < 32; ++random_index) {
            auto multiple = std::make_unique<MemoryBus>(*with_tail_seed);
            std::array<std::uint8_t, 16> source_record{};
            for (std::uint8_t byte = 0; byte < 16; ++byte)
                source_record[byte] = multiple->memory[0x0310 + byte];
            multiple->memory[0x0301] = initial_count;
            multiple->memory[0x0108] = random_index;
            for (std::uint8_t slot = 0; slot < initial_count; ++slot) {
                const auto record = static_cast<std::uint16_t>(0x0310 + slot * 16);
                multiple->memory[record] = 0xF0;
                multiple->memory[record + 6] = 1;
                multiple->memory[record + 7] = 0;
            }
            const std::array<std::uint8_t, 3> source_slots = initial_count == 3 ?
                std::array<std::uint8_t, 3>{{0, 2, 0xFF}} :
                (three_sources ? std::array<std::uint8_t, 3>{{0, 3, 6}} :
                                 std::array<std::uint8_t, 3>{{1, 4, 0xFF}});
            for (const std::uint8_t slot : source_slots) {
                if (slot == 0xFF)
                    continue;
                const auto record = static_cast<std::uint16_t>(0x0310 + slot * 16);
                for (std::uint8_t byte = 0; byte < 16; ++byte)
                    multiple->memory[record + byte] = source_record[byte];
                multiple->memory[record + 7] = 0;
            }
            const auto marked_record = static_cast<std::uint16_t>(
                0x0310 + source_slots[0] * 16);
            multiple->memory[marked_record + 7] = multiple->memory[0xB5AD];
            RoomCodeZeroActionManager multiple_actions;
            SpriteMotionManager multiple_sprites;
            AudioSequenceManager multiple_audio;
            multiple_actions.import_legacy_state(*multiple);
            multiple_sprites.import_legacy_state(*multiple);
            multiple_audio.import_legacy_state(*multiple);
            expect(multiple_actions.supports_native_bank_six_objects(
                *multiple, frame.frame_counter, &frame));
            expect(multiple_actions.supports_aligned_bank_six_spawn(
                *multiple, frame, &multiple_sprites));
            const std::uint8_t source_count = three_sources ? 3 : 2;
            std::uint8_t projected_count = initial_count;
            std::uint8_t draw_position = random_index;
            bool visible_children = true;
            for (std::uint8_t source = 0; source < source_count &&
                 projected_count < 9 && visible_children; ++source) {
                const std::uint8_t allocation = multiple->memory[
                    0xC2B9 + ((++draw_position) & 31)];
                if ((allocation & 0x0F) >= 0x0C)
                    continue;
                const std::uint8_t random_x = multiple->memory[
                    0xC2B9 + ((++draw_position) & 31)] & 0x3F;
                const int child_world_x = random_x < 0x18 ?
                    0x50 - random_x : 0x50 + random_x - 0x18;
                visible_children = child_world_x >= frame.fine_scroll;
                if (visible_children)
                    ++projected_count;
            }
            if (visible_children) {
                auto forecasted = std::make_unique<MemoryBus>(*multiple);
                forecasted->memory[marked_record + 7] = 0;
                RoomCodeZeroActionManager forecasted_actions;
                SpriteMotionManager forecasted_sprites;
                AudioSequenceManager forecasted_audio;
                forecasted_actions.import_legacy_state(*forecasted);
                forecasted_sprites.import_legacy_state(*forecasted);
                forecasted_audio.import_legacy_state(*forecasted);
                expect(forecasted_actions.supports_aligned_bank_six_spawn(
                    *forecasted, frame, &forecasted_sprites));
                expect(forecasted_actions.advance_bank_six_body(*forecasted,
                    forecasted_sprites, forecasted_audio, frame) ==
                    BankSixBodyResult::Complete);
                if (projected_count < 9)
                    expect(forecasted->memory[0x0301] == projected_count + 1 &&
                           forecasted->memory[0x0310 + projected_count * 16] ==
                               0xCB);
                else
                    for (std::uint8_t slot = 0;
                         slot < forecasted->memory[0x0301]; ++slot)
                        expect(forecasted->memory[0x0310 + slot * 16] != 0xCB);
            }
            if (initial_count == 3 && random_index == 0) {
                auto no_duplicate = std::make_unique<MemoryBus>(*multiple);
                no_duplicate->memory[marked_record + 7] = 0;
                RoomCodeZeroActionManager no_duplicate_actions;
                SpriteMotionManager no_duplicate_sprites;
                no_duplicate_actions.import_legacy_state(*no_duplicate);
                no_duplicate_sprites.import_legacy_state(*no_duplicate);
                no_duplicate->memory[0x0327] = no_duplicate->memory[0xB5AD];
                no_duplicate_actions.import_legacy_state(*no_duplicate);
                expect(no_duplicate_actions.supports_aligned_bank_six_spawn(
                    *no_duplicate, frame, &no_duplicate_sprites));
                AudioSequenceManager no_duplicate_audio;
                no_duplicate_audio.import_legacy_state(*no_duplicate);
                expect(no_duplicate_actions.advance_bank_six_body(
                    *no_duplicate, no_duplicate_sprites, no_duplicate_audio,
                    frame) == BankSixBodyResult::Complete);
                expect(no_duplicate->memory[0x0327] ==
                       no_duplicate->memory[0xB5AD]);
                for (std::uint8_t slot = 0;
                     slot < no_duplicate->memory[0x0301]; ++slot)
                    expect(no_duplicate->memory[0x0310 + slot * 16] != 0xCB);
                auto stale_child = std::make_unique<MemoryBus>(*multiple);
                stale_child->memory[marked_record + 7] = 0;
                stale_child->memory[0x0347] = stale_child->memory[0xB5AD];
                RoomCodeZeroActionManager stale_actions;
                SpriteMotionManager stale_sprites;
                AudioSequenceManager stale_audio;
                stale_actions.import_legacy_state(*stale_child);
                stale_sprites.import_legacy_state(*stale_child);
                stale_audio.import_legacy_state(*stale_child);
                expect(stale_actions.supports_aligned_bank_six_spawn(
                    *stale_child, frame, &stale_sprites));
                expect(stale_actions.advance_bank_six_body(*stale_child,
                    stale_sprites, stale_audio, frame) ==
                    BankSixBodyResult::Complete);
                expect(stale_child->memory[0x0347] ==
                       stale_child->memory[0xB5AD]);
                for (std::uint8_t slot = 0;
                     slot < stale_child->memory[0x0301]; ++slot)
                    expect(stale_child->memory[0x0310 + slot * 16] != 0xCB);
            }
            if (initial_count == 3 && random_index == 3) {
                auto hidden_child = std::make_unique<MemoryBus>(*multiple);
                hidden_child->memory[marked_record + 7] = 0;
                RoomCodeZeroActionManager hidden_actions;
                SpriteMotionManager hidden_sprites;
                AudioSequenceManager hidden_audio;
                hidden_actions.import_legacy_state(*hidden_child);
                hidden_sprites.import_legacy_state(*hidden_child);
                hidden_audio.import_legacy_state(*hidden_child);
                expect(hidden_actions.supports_aligned_bank_six_spawn(
                    *hidden_child, frame, &hidden_sprites));
                expect(hidden_actions.advance_bank_six_body(*hidden_child,
                    hidden_sprites, hidden_audio, frame) ==
                    BankSixBodyResult::Complete);
                expect(hidden_child->memory[0x0301] == 5 &&
                       hidden_child->memory[0x0340] == 0xD7 &&
                       hidden_child->memory[0x0350] == 0xCB);
                auto shifted_marker = std::make_unique<MemoryBus>(*multiple);
                shifted_marker->memory[marked_record + 7] = 0;
                shifted_marker->memory[0x033A] = 0x60;
                shifted_marker->memory[0x0357] = shifted_marker->memory[0xB5AD];
                RoomCodeZeroActionManager shifted_actions;
                SpriteMotionManager shifted_sprites;
                AudioSequenceManager shifted_audio;
                shifted_actions.import_legacy_state(*shifted_marker);
                shifted_sprites.import_legacy_state(*shifted_marker);
                shifted_audio.import_legacy_state(*shifted_marker);
                expect(shifted_actions.supports_aligned_bank_six_spawn(
                    *shifted_marker, frame, &shifted_sprites));
                expect(shifted_actions.advance_bank_six_body(*shifted_marker,
                    shifted_sprites, shifted_audio, frame) ==
                    BankSixBodyResult::Complete);
                expect(shifted_marker->memory[0x0301] == 4 &&
                       shifted_marker->memory[0x0340] == 0xD7 &&
                       shifted_marker->memory[0x0347] ==
                           shifted_marker->memory[0xB5AD]);
                auto last_hidden = std::make_unique<MemoryBus>(*multiple);
                last_hidden->memory[marked_record + 7] = 0;
                last_hidden->memory[0x031A] = 0x60;
                RoomCodeZeroActionManager last_actions;
                SpriteMotionManager last_sprites;
                AudioSequenceManager last_audio;
                last_actions.import_legacy_state(*last_hidden);
                last_sprites.import_legacy_state(*last_hidden);
                last_audio.import_legacy_state(*last_hidden);
                expect(last_actions.supports_aligned_bank_six_spawn(
                    *last_hidden, frame, &last_sprites));
                expect(last_actions.advance_bank_six_body(*last_hidden,
                    last_sprites, last_audio, frame) ==
                    BankSixBodyResult::Complete);
                expect(last_hidden->memory[0x0301] == 5 &&
                       last_hidden->memory[0x0340] == 0xD7 &&
                       last_hidden->memory[0x0350] == 0xCB);
            }
            if (initial_count == 3 && random_index == 8) {
                auto sole_hidden = std::make_unique<MemoryBus>(*multiple);
                sole_hidden->memory[marked_record + 7] = 0;
                sole_hidden->memory[0x033A] = 0x4F;
                // First source rejects; the second appends one child at
                // $3F, just left of this frame's visible scroll band.
                RoomCodeZeroActionManager hidden_actions;
                SpriteMotionManager hidden_sprites;
                AudioSequenceManager hidden_audio;
                hidden_actions.import_legacy_state(*sole_hidden);
                hidden_sprites.import_legacy_state(*sole_hidden);
                hidden_audio.import_legacy_state(*sole_hidden);
                expect(hidden_actions.supports_aligned_bank_six_spawn(
                    *sole_hidden, frame, &hidden_sprites));
                expect(hidden_actions.advance_bank_six_body(*sole_hidden,
                    hidden_sprites, hidden_audio, frame) ==
                    BankSixBodyResult::Complete);
                expect(sole_hidden->memory[0x0301] == 4 &&
                       sole_hidden->memory[0x0340] == 0xCB);
            }
            if (initial_count == 7 && three_sources && random_index == 3) {
                auto two_hidden = std::make_unique<MemoryBus>(*multiple);
                two_hidden->memory[marked_record + 7] = 0;
                RoomCodeZeroActionManager two_hidden_actions;
                SpriteMotionManager two_hidden_sprites;
                AudioSequenceManager two_hidden_audio;
                two_hidden_actions.import_legacy_state(*two_hidden);
                two_hidden_sprites.import_legacy_state(*two_hidden);
                two_hidden_audio.import_legacy_state(*two_hidden);
                expect(two_hidden_actions.supports_aligned_bank_six_spawn(
                    *two_hidden, frame, &two_hidden_sprites));
                expect(two_hidden_actions.advance_bank_six_body(*two_hidden,
                    two_hidden_sprites, two_hidden_audio, frame) ==
                    BankSixBodyResult::Complete);
                expect(two_hidden->memory[0x0301] == 9 &&
                       two_hidden->memory[0x0380] == 0xD7 &&
                       two_hidden->memory[0x0390] == 0xCB);
                auto shifted_third = std::make_unique<MemoryBus>(*multiple);
                shifted_third->memory[marked_record + 7] = 0;
                shifted_third->memory[0x03A7] = shifted_third->memory[0xB5AD];
                RoomCodeZeroActionManager shifted_actions;
                SpriteMotionManager shifted_sprites;
                AudioSequenceManager shifted_audio;
                shifted_actions.import_legacy_state(*shifted_third);
                shifted_sprites.import_legacy_state(*shifted_third);
                shifted_audio.import_legacy_state(*shifted_third);
                expect(shifted_actions.supports_aligned_bank_six_spawn(
                    *shifted_third, frame, &shifted_sprites));
                expect(shifted_actions.advance_bank_six_body(*shifted_third,
                    shifted_sprites, shifted_audio, frame) ==
                    BankSixBodyResult::Complete);
                expect(shifted_third->memory[0x0301] == 8 &&
                       shifted_third->memory[0x0380] == 0xD7 &&
                       shifted_third->memory[0x0387] ==
                           shifted_third->memory[0xB5AD]);
            }
            if (initial_count == 9 && random_index == 0) {
                auto capacity = std::make_unique<MemoryBus>(*multiple);
                capacity->memory[marked_record + 7] = 0;
                RoomCodeZeroActionManager capacity_actions;
                SpriteMotionManager capacity_sprites;
                AudioSequenceManager capacity_audio;
                capacity_actions.import_legacy_state(*capacity);
                capacity_sprites.import_legacy_state(*capacity);
                capacity_audio.import_legacy_state(*capacity);
                expect(capacity_actions.supports_aligned_bank_six_spawn(
                    *capacity, frame, &capacity_sprites));
                expect(capacity_actions.advance_bank_six_body(*capacity,
                    capacity_sprites, capacity_audio, frame) ==
                    BankSixBodyResult::Complete);
                for (std::uint8_t slot = 0;
                     slot < capacity->memory[0x0301]; ++slot)
                    expect(capacity->memory[0x0310 + slot * 16] != 0xCB);
            }
            expect(multiple_actions.advance_bank_six_body(*multiple,
                multiple_sprites, multiple_audio, frame) ==
                BankSixBodyResult::Complete);
            const auto final_count = multiple->memory[0x0301];
            expect(final_count >= initial_count &&
                   final_count <= initial_count + (three_sources ? 3 : 2) &&
                   multiple->memory[marked_record + 7] == multiple->memory[0xB5AD]);
            for (std::uint8_t slot = 0; slot < final_count; ++slot)
                expect(multiple->memory[0x0310 + slot * 16] != 0xCB);
        }
    }
    // A final inactive $12 retires after the projectile source. An
    // appended child shifts into that slot but $8290 skips its handler.
    for (std::uint8_t random_index = 0; random_index < 32; ++random_index) {
        auto shifted_child = std::make_unique<MemoryBus>(*with_tail_seed);
        shifted_child->memory[0x0301] = 2;
        shifted_child->memory[0x0108] = random_index;
        shifted_child->memory[0x0317] = 0;
        shifted_child->memory[0x0320] = 0x92;
        shifted_child->memory[0x0326] = 1;
        shifted_child->memory[0x0327] = shifted_child->memory[0xB5AD];
        RoomCodeZeroActionManager shifted_actions;
        SpriteMotionManager shifted_sprites;
        AudioSequenceManager shifted_audio;
        shifted_actions.import_legacy_state(*shifted_child);
        shifted_sprites.import_legacy_state(*shifted_child);
        shifted_audio.import_legacy_state(*shifted_child);
        expect(shifted_actions.supports_native_bank_six_objects(
            *shifted_child, frame.frame_counter, &frame));
        expect(shifted_actions.supports_aligned_bank_six_spawn(
            *shifted_child, frame, &shifted_sprites));
        const bool child_appends = (shifted_child->memory[
            0xC2B9 + ((random_index + 1) & 31)] & 0x0F) < 0x0C;
        expect(shifted_actions.advance_bank_six_body(*shifted_child,
            shifted_sprites, shifted_audio, frame) ==
            BankSixBodyResult::Complete);
        expect(shifted_child->memory[0x0301] == 2 + (child_appends ? 1 : 0) &&
               shifted_child->memory[0x0310 + (1 + (child_appends ? 1 : 0)) * 16] ==
                   0xCB);
        if (child_appends)
            expect(shifted_child->memory[0x0320] == 0xD7);
        if (random_index == 0) {
            auto stale_child = std::make_unique<MemoryBus>(*with_tail_seed);
            stale_child->memory[0x0301] = 2;
            stale_child->memory[0x0317] = 0;
            stale_child->memory[0x0320] = 0x92;
            stale_child->memory[0x0326] = 1;
            stale_child->memory[0x0337] = stale_child->memory[0xB5AD];
            RoomCodeZeroActionManager stale_actions;
            SpriteMotionManager stale_sprites;
            AudioSequenceManager stale_audio;
            stale_actions.import_legacy_state(*stale_child);
            stale_sprites.import_legacy_state(*stale_child);
            stale_audio.import_legacy_state(*stale_child);
            expect(stale_actions.supports_aligned_bank_six_spawn(
                *stale_child, frame, &stale_sprites));
            expect(stale_actions.advance_bank_six_body(*stale_child,
                stale_sprites, stale_audio, frame) ==
                BankSixBodyResult::Complete);
            expect(stale_child->memory[0x0301] == 2 &&
                   stale_child->memory[0x0320] == 0xD7 &&
                   stale_child->memory[0x0327] == stale_child->memory[0xB5AD]);
        }
    }
    // A hidden scripted handler can retire from the final original slot
    // after $9C55. The appended child then shifts left and is skipped by
    // $8290, just as it is after inactive $9C1E.
    constexpr std::array<std::uint8_t, 20> retiring_scripts{
        0xC0, 0xC2, 0xC3, 0xC4, 0xC5, 0xC7, 0xC9, 0xCD, 0xCF, 0xD0,
        0xD7, 0xDA, 0xDB, 0xDC, 0xDE, 0xE0, 0xE2, 0xE4, 0xE5, 0xE7};
    for (const std::uint8_t type : retiring_scripts)
    for (std::uint8_t random_index = 0; random_index < 32; ++random_index) {
        auto shifted_child = std::make_unique<MemoryBus>(*with_tail_seed);
        shifted_child->memory[0x0301] = 2;
        shifted_child->memory[0x0108] = random_index;
        shifted_child->memory[0x0317] = 0;
        shifted_child->memory[0x0320] = type;
        shifted_child->memory[0x0326] = 1;
        shifted_child->memory[0x0327] = shifted_child->memory[0xB5AD];
        shifted_child->memory[0x0328] = 1;
        shifted_child->memory[0x0329] = 1;
        shifted_child->memory[0x032A] = 0x80;
        shifted_child->memory[0x032B] = 0x80;
        shifted_child->memory[0x032E] = 0;
        RoomCodeZeroActionManager shifted_actions;
        SpriteMotionManager shifted_sprites;
        AudioSequenceManager shifted_audio;
        shifted_actions.import_legacy_state(*shifted_child);
        shifted_sprites.import_legacy_state(*shifted_child);
        shifted_audio.import_legacy_state(*shifted_child);
        expect(shifted_actions.supports_native_bank_six_objects(
            *shifted_child, frame.frame_counter, &frame));
        expect(shifted_actions.supports_aligned_bank_six_spawn(
            *shifted_child, frame, &shifted_sprites));
        const bool child_appends = (shifted_child->memory[
            0xC2B9 + ((random_index + 1) & 31)] & 0x0F) < 0x0C;
        expect(shifted_actions.advance_bank_six_body(*shifted_child,
            shifted_sprites, shifted_audio, frame) ==
            BankSixBodyResult::Complete);
        expect(shifted_child->memory[0x0301] == 2 + (child_appends ? 1 : 0) &&
               shifted_child->memory[0x0310 + (1 + (child_appends ? 1 : 0)) * 16] ==
                   0xCB);
        if (child_appends)
            expect(shifted_child->memory[0x0320] == 0xD7);
        if (type == 0xC9 && random_index == 0) {
            auto stale_child = std::make_unique<MemoryBus>(*with_tail_seed);
            stale_child->memory[0x0301] = 2;
            stale_child->memory[0x0317] = 0;
            stale_child->memory[0x0320] = type;
            stale_child->memory[0x0326] = 1;
            stale_child->memory[0x0328] = 1;
            stale_child->memory[0x0329] = 1;
            stale_child->memory[0x032A] = 0x80;
            stale_child->memory[0x032B] = 0x80;
            stale_child->memory[0x0337] = stale_child->memory[0xB5AD];
            RoomCodeZeroActionManager stale_actions;
            SpriteMotionManager stale_sprites;
            AudioSequenceManager stale_audio;
            stale_actions.import_legacy_state(*stale_child);
            stale_sprites.import_legacy_state(*stale_child);
            stale_audio.import_legacy_state(*stale_child);
            expect(stale_actions.supports_aligned_bank_six_spawn(
                *stale_child, frame, &stale_sprites));
            expect(stale_actions.advance_bank_six_body(*stale_child,
                stale_sprites, stale_audio, frame) ==
                BankSixBodyResult::Complete);
            expect(stale_child->memory[0x0301] == 2 &&
                   stale_child->memory[0x0320] == 0xD7 &&
                   stale_child->memory[0x0327] == stale_child->memory[0xB5AD]);
        }
    }
    // A live inert middle segment leaves the projectile source and final
    // retirement in the same dispatch order. Check count and marker results
    // at ordinary and nine-record capacity boundaries.
    for (const std::uint8_t count : {std::uint8_t{3}, std::uint8_t{8},
                                     std::uint8_t{9}})
    for (const std::uint8_t type : retiring_scripts)
    for (const std::uint8_t random_index : {std::uint8_t{0}, std::uint8_t{8}}) {
        auto tail = std::make_unique<MemoryBus>(*with_tail_seed);
        tail->memory[0x0301] = count;
        tail->memory[0x0108] = random_index;
        tail->memory[0x0317] = 0;
        for (std::uint8_t slot = 1; slot < count; ++slot) {
            const std::uint16_t record = static_cast<std::uint16_t>(
                0x0310 + slot * 16);
            tail->memory[record] = slot + 1 == count ? type : 0xF0;
            tail->memory[record + 6] = 1;
            tail->memory[record + 7] = slot + 1 == count ?
                tail->memory[0xB5AD] : 0;
            if (slot + 1 != count)
                continue;
            tail->memory[record + 8] = 1;
            tail->memory[record + 9] = 1;
            tail->memory[record + 10] = 0x80;
            tail->memory[record + 11] = 0x80;
            tail->memory[record + 14] = 0;
        }
        RoomCodeZeroActionManager tail_actions;
        SpriteMotionManager tail_sprites;
        AudioSequenceManager tail_audio;
        tail_actions.import_legacy_state(*tail);
        tail_sprites.import_legacy_state(*tail);
        tail_audio.import_legacy_state(*tail);
        expect(tail_actions.supports_native_bank_six_objects(
            *tail, frame.frame_counter, &frame));
        expect(tail_actions.supports_aligned_bank_six_spawn(
            *tail, frame, &tail_sprites));
        const bool child_appends = random_index == 0;
        const bool capacity_blocks = count == 9 && child_appends;
        expect(tail_actions.advance_bank_six_body(*tail,
            tail_sprites, tail_audio, frame) == BankSixBodyResult::Complete);
        expect(tail->memory[0x0301] ==
            count + (capacity_blocks ? 0 : 1) + (child_appends ? 0 : -1));
        if (child_appends)
            expect(tail->memory[0x0310 + (count - 1) * 16] == 0xD7);
        if (!capacity_blocks)
            expect(tail->memory[0x0310 +
                (count - 1 + (child_appends ? 1 : 0)) * 16] == 0xCB);
    }
    // Visible ROM-script neighbors preserve the list, duplicate marker,
    // and RNG cursor before the final hidden record retires.
    for (const std::uint8_t middle_type :
         {std::uint8_t{0xC0}, std::uint8_t{0xC9}, std::uint8_t{0xCD},
          std::uint8_t{0xD2}, std::uint8_t{0xD8}})
    for (const std::uint8_t random_index : {std::uint8_t{0}, std::uint8_t{8}}) {
        auto scripted_middle = std::make_unique<MemoryBus>(*with_tail_seed);
        scripted_middle->memory[0x0301] = 3;
        scripted_middle->memory[0x0108] = random_index;
        scripted_middle->memory[0x0317] = 0;
        scripted_middle->memory[0x0320] = middle_type;
        scripted_middle->memory[0x0326] = 1;
        scripted_middle->memory[0x0328] = 1;
        scripted_middle->memory[0x0329] = 0;
        scripted_middle->memory[0x032A] = 0x80;
        scripted_middle->memory[0x032B] = middle_type == 0xD8 ? 0x70 : 0x80;
        scripted_middle->memory[0x0330] = 0xC9;
        scripted_middle->memory[0x0336] = 1;
        scripted_middle->memory[0x0338] = 1;
        scripted_middle->memory[0x0339] = 1;
        scripted_middle->memory[0x033A] = 0x80;
        scripted_middle->memory[0x033B] = 0x80;
        RoomCodeZeroActionManager middle_actions;
        SpriteMotionManager middle_sprites;
        AudioSequenceManager middle_audio;
        middle_actions.import_legacy_state(*scripted_middle);
        middle_sprites.import_legacy_state(*scripted_middle);
        middle_audio.import_legacy_state(*scripted_middle);
        if (middle_type == 0xD8 && random_index == 0) {
            for (const std::uint8_t aim_random :
                 {std::uint8_t{0}, std::uint8_t{1}}) {
                auto random_ai = std::make_unique<MemoryBus>(*scripted_middle);
                random_ai->memory[0x032B] = 0x7D; // ROM frame adds $03.
                random_ai->memory[0xC2BC] = aim_random;
                RoomCodeZeroActionManager random_ai_actions;
                random_ai_actions.import_legacy_state(*random_ai);
                expect(random_ai_actions.supports_native_bank_six_objects(
                    *random_ai, frame.frame_counter, &frame));
                SpriteMotionManager random_ai_sprites;
                AudioSequenceManager random_ai_audio;
                random_ai_sprites.import_legacy_state(*random_ai);
                random_ai_audio.import_legacy_state(*random_ai);
                BankSixFrameContext random_frame = frame;
                random_frame.fine_scroll = 8; // Spawn guard is separate.
                expect(random_ai_actions.advance_bank_six_body(*random_ai,
                    random_ai_sprites, random_ai_audio, random_frame) ==
                    BankSixBodyResult::Complete);
                expect(random_ai->memory[0x0320] == 0xD8 &&
                       random_ai->memory[0x032B] == 0x80 &&
                       random_ai->memory[0x0108] == 3 &&
                       ((random_ai->memory[0x0329] & 0xF0) != 0) ==
                           (aim_random != 0));
            }
            auto reverse_ai = std::make_unique<MemoryBus>(*scripted_middle);
            reverse_ai->memory[0x0329] = 0x80;
            RoomCodeZeroActionManager reverse_ai_actions;
            reverse_ai_actions.import_legacy_state(*reverse_ai);
            expect(reverse_ai_actions.supports_native_bank_six_objects(
                *reverse_ai, frame.frame_counter, &frame));
            SpriteMotionManager reverse_ai_sprites;
            AudioSequenceManager reverse_ai_audio;
            reverse_ai_sprites.import_legacy_state(*reverse_ai);
            reverse_ai_audio.import_legacy_state(*reverse_ai);
            BankSixFrameContext reverse_frame = frame;
            reverse_frame.fine_scroll = 8; // Skip the separate spawn guard.
            expect(reverse_ai_actions.advance_bank_six_body(*reverse_ai,
                reverse_ai_sprites, reverse_ai_audio, reverse_frame) ==
                BankSixBodyResult::Complete);
            expect(reverse_ai->memory[0x0320] == 0xD8 &&
                   reverse_ai->memory[0x032B] == 0x71);
            auto hidden_source = std::make_unique<MemoryBus>(*scripted_middle);
            hidden_source->memory[0x0319] = 1;
            RoomCodeZeroActionManager hidden_source_actions;
            hidden_source_actions.import_legacy_state(*hidden_source);
            expect(!hidden_source_actions.supports_native_bank_six_objects(
                *hidden_source, frame.frame_counter, &frame));
        }
        expect(middle_actions.supports_native_bank_six_objects(
            *scripted_middle, frame.frame_counter, &frame));
        expect(middle_actions.supports_aligned_bank_six_spawn(
            *scripted_middle, frame, &middle_sprites));
        expect(middle_actions.advance_bank_six_body(*scripted_middle,
            middle_sprites, middle_audio, frame) == BankSixBodyResult::Complete);
        const bool child_appends = random_index == 0;
        expect(scripted_middle->memory[0x0301] == 3 + (child_appends ? 1 : 0) &&
               scripted_middle->memory[0x0320] == middle_type &&
               scripted_middle->memory[0x0310 +
                   (2 + (child_appends ? 1 : 0)) * 16] == 0xCB);
        if (child_appends)
            expect(scripted_middle->memory[0x0330] == 0xD7);
    }
    // The source can appear after stable records: their handlers leave the
    // random cursor at the allocation draw used by $9C55.
    for (const std::uint8_t count : {std::uint8_t{3}, std::uint8_t{8},
                                     std::uint8_t{9}})
    for (const std::uint8_t source_slot :
         {std::uint8_t{1}, std::uint8_t{4}, std::uint8_t{6}})
    for (const std::uint8_t random_index : {std::uint8_t{0}, std::uint8_t{8}}) {
        if (source_slot + 1 >= count)
            continue;
        auto later_source = std::make_unique<MemoryBus>(*with_tail_seed);
        later_source->memory[0x0301] = count;
        later_source->memory[0x0108] = random_index;
        for (std::uint8_t slot = 0; slot < count; ++slot) {
            const std::uint16_t record = static_cast<std::uint16_t>(
                0x0310 + slot * 16);
            later_source->memory[record] = slot == source_slot ? 0xD6 :
                slot + 1 == count ? 0xC9 : 0xF0;
            later_source->memory[record + 6] = 1;
            later_source->memory[record + 7] = slot + 1 == count ?
                later_source->memory[0xB5AD] : 0;
            if (slot == source_slot) {
                later_source->memory[record + 8] = 0x0A;
                later_source->memory[record + 9] = 0;
                later_source->memory[record + 10] = 0x50;
                later_source->memory[record + 11] = 0x80;
            } else if (slot + 1 == count) {
                later_source->memory[record + 8] = 1;
                later_source->memory[record + 9] = 1;
                later_source->memory[record + 10] = 0x80;
                later_source->memory[record + 11] = 0x80;
                later_source->memory[record + 14] = 0;
            }
        }
        RoomCodeZeroActionManager later_actions;
        SpriteMotionManager later_sprites;
        AudioSequenceManager later_audio;
        later_actions.import_legacy_state(*later_source);
        later_sprites.import_legacy_state(*later_source);
        later_audio.import_legacy_state(*later_source);
        expect(later_actions.supports_native_bank_six_objects(
            *later_source, frame.frame_counter, &frame));
        expect(later_actions.supports_aligned_bank_six_spawn(
            *later_source, frame, &later_sprites));
        const bool child_appends = random_index == 0;
        const bool capacity_blocks = count == 9 && child_appends;
        expect(later_actions.advance_bank_six_body(*later_source,
            later_sprites, later_audio, frame) == BankSixBodyResult::Complete);
        expect(later_source->memory[0x0301] ==
            count + (capacity_blocks ? 0 : 1) + (child_appends ? 0 : -1) &&
            later_source->memory[0x0310 + source_slot * 16] == 0xD6);
        if (child_appends)
            expect(later_source->memory[0x0310 + (count - 1) * 16] == 0xD7);
        if (!capacity_blocks)
            expect(later_source->memory[0x0310 +
                (count - 1 + (child_appends ? 1 : 0)) * 16] == 0xCB);
    }
    for (const std::uint8_t random_index : {std::uint8_t{0}, std::uint8_t{8}}) {
        auto scripted_prefix = std::make_unique<MemoryBus>(*with_tail_seed);
        scripted_prefix->memory[0x0301] = 4;
        scripted_prefix->memory[0x0108] = random_index;
        scripted_prefix->memory[0x0310] = 0xC9;
        scripted_prefix->memory[0x0316] = 1;
        scripted_prefix->memory[0x0317] = 0;
        scripted_prefix->memory[0x0318] = 1;
        scripted_prefix->memory[0x0319] = 0;
        scripted_prefix->memory[0x031A] = 0x80;
        scripted_prefix->memory[0x031B] = 0x80;
        scripted_prefix->memory[0x0320] = 0xD2;
        scripted_prefix->memory[0x0326] = 1;
        scripted_prefix->memory[0x0328] = 1;
        scripted_prefix->memory[0x0329] = 0;
        scripted_prefix->memory[0x032A] = 0x80;
        scripted_prefix->memory[0x032B] = 0x80;
        scripted_prefix->memory[0x0330] = 0xD6;
        scripted_prefix->memory[0x0336] = 1;
        scripted_prefix->memory[0x0338] = 0x0A;
        scripted_prefix->memory[0x0339] = 0;
        scripted_prefix->memory[0x033A] = 0x50;
        scripted_prefix->memory[0x033B] = 0x80;
        scripted_prefix->memory[0x0340] = 0xC9;
        scripted_prefix->memory[0x0346] = 1;
        scripted_prefix->memory[0x0347] = scripted_prefix->memory[0xB5AD];
        scripted_prefix->memory[0x0348] = 1;
        scripted_prefix->memory[0x0349] = 1;
        scripted_prefix->memory[0x034A] = 0x80;
        scripted_prefix->memory[0x034B] = 0x80;
        RoomCodeZeroActionManager prefix_actions;
        SpriteMotionManager prefix_sprites;
        AudioSequenceManager prefix_audio;
        prefix_actions.import_legacy_state(*scripted_prefix);
        prefix_sprites.import_legacy_state(*scripted_prefix);
        prefix_audio.import_legacy_state(*scripted_prefix);
        expect(prefix_actions.supports_native_bank_six_objects(
            *scripted_prefix, frame.frame_counter, &frame));
        expect(prefix_actions.supports_aligned_bank_six_spawn(
            *scripted_prefix, frame, &prefix_sprites));
        expect(prefix_actions.advance_bank_six_body(*scripted_prefix,
            prefix_sprites, prefix_audio, frame) == BankSixBodyResult::Complete);
        const bool child_appends = random_index == 0;
        expect(scripted_prefix->memory[0x0301] == 4 + (child_appends ? 1 : 0) &&
               scripted_prefix->memory[0x0330] == 0xD6);
        if (child_appends)
            expect(scripted_prefix->memory[0x0340] == 0xD7);
    }
    // Two visible $9C55 sources may precede the final retirement. The
    // first child shifts into the retired slot. With two children, $C43D's
    // pointer backup dispatches that first child; its script may cull it.
    bool covered_first_child_survival = false;
    bool covered_first_child_retirement = false;
    for (const std::uint8_t count : {std::uint8_t{3}, std::uint8_t{8},
                                     std::uint8_t{9}})
    for (std::uint8_t random_index = 0; random_index < 32; ++random_index) {
        auto two_sources = std::make_unique<MemoryBus>(*with_tail_seed);
        two_sources->memory[0x0301] = count;
        two_sources->memory[0x0108] = random_index;
        two_sources->memory[0x0317 + count * 16] = 0;
        two_sources->memory[0x0327 + count * 16] = 0;
        const std::uint8_t later_slot = count == 3 ? 1 : 4;
        for (std::uint8_t slot = 0; slot < count; ++slot) {
            const std::uint16_t record = static_cast<std::uint16_t>(
                0x0310 + slot * 16);
            const bool source = slot == 0 || slot == later_slot;
            two_sources->memory[record] = source ? 0xD6 :
                slot + 1 == count ? 0xC9 : 0xF0;
            two_sources->memory[record + 6] = 1;
            two_sources->memory[record + 7] = slot + 1 == count ?
                two_sources->memory[0xB5AD] : 0;
            if (source) {
                two_sources->memory[record + 8] = 0x0A;
                two_sources->memory[record + 9] = 0;
                two_sources->memory[record + 10] = 0x50;
                two_sources->memory[record + 11] = 0x80;
            } else if (slot + 1 == count) {
                two_sources->memory[record + 8] = 1;
                two_sources->memory[record + 9] = 1;
                two_sources->memory[record + 10] = 0x80;
                two_sources->memory[record + 11] = 0x80;
                two_sources->memory[record + 14] = 0;
            }
        }
        RoomCodeZeroActionManager two_actions;
        SpriteMotionManager two_sprites;
        AudioSequenceManager two_audio;
        two_actions.import_legacy_state(*two_sources);
        two_sprites.import_legacy_state(*two_sources);
        two_audio.import_legacy_state(*two_sources);
        unsigned draws = 0;
        std::uint8_t allocation_count = count;
        std::uint8_t children = 0;
        std::uint8_t first_random_x = 0;
        for (unsigned source = 0; source < 2; ++source) {
            const std::uint8_t value = two_sprites.peek_random_value_after(
                *two_sources, ++draws);
            if ((value & 0x0F) >= 0x0C || allocation_count >= 10)
                continue;
            ++children;
            ++allocation_count;
            const std::uint8_t random_x = static_cast<std::uint8_t>(
                two_sprites.peek_random_value_after(*two_sources,
                    ++draws) & 0x3F);
            if (children == 1)
                first_random_x = random_x;
        }
        expect(two_sources->memory[0x9CFD] == 4 &&
               two_sources->memory[0x9CFE] == 8 &&
               two_sources->memory[0x9D01] == 0xFE);
        const bool first_survives = children == 2 &&
            (first_random_x <= 0x10 || first_random_x >= 0x18);
        const std::uint8_t surviving_children = static_cast<std::uint8_t>(
            children == 2 ? 1 + (first_survives ? 1 : 0) : children);
        expect(two_actions.supports_native_bank_six_objects(
            *two_sources, frame.frame_counter, &frame));
        expect(two_actions.supports_aligned_bank_six_spawn(
            *two_sources, frame, &two_sprites));
        const bool capacity_blocks = count - 1 + surviving_children >= 9;
        if (children == 2 && count == 3) {
            covered_first_child_survival |= first_survives;
            covered_first_child_retirement |= !first_survives;
            auto marked_child = std::make_unique<MemoryBus>(*two_sources);
            const std::uint8_t original_child = static_cast<std::uint8_t>(
                count + (first_survives ? 0 : 1));
            marked_child->memory[0x0317 + original_child * 16] =
                marked_child->memory[0xB5AD];
            RoomCodeZeroActionManager marked_actions;
            SpriteMotionManager marked_sprites;
            AudioSequenceManager marked_audio;
            marked_actions.import_legacy_state(*marked_child);
            marked_sprites.import_legacy_state(*marked_child);
            marked_audio.import_legacy_state(*marked_child);
            expect(marked_actions.supports_aligned_bank_six_spawn(
                *marked_child, frame, &marked_sprites));
            expect(marked_actions.advance_bank_six_body(*marked_child,
                marked_sprites, marked_audio, frame) ==
                BankSixBodyResult::Complete);
            expect(marked_child->memory[0x0301] ==
                count - 1 + surviving_children &&
                marked_child->memory[0x0317 + (count - 1) * 16] ==
                    marked_child->memory[0xB5AD]);
        }
        expect(two_actions.advance_bank_six_body(*two_sources,
            two_sprites, two_audio, frame) == BankSixBodyResult::Complete);
        const std::uint8_t expected_count = static_cast<std::uint8_t>(
            count - 1 + surviving_children + (capacity_blocks ? 0 : 1));
        expect(two_sources->memory[0x0301] == expected_count &&
               two_sources->memory[0x0310 + later_slot * 16] == 0xD6);
        if (children == 1)
            expect(two_sources->memory[0x0310 + (count - 1) * 16] == 0xD7);
        if (children == 2) {
            expect(two_sources->memory[0x0310 + (count - 1) * 16] == 0xD7);
            if (first_survives)
                expect(two_sources->memory[0x0310 + count * 16] == 0xD7);
        }
        if (!capacity_blocks)
            expect(two_sources->memory[0x0310 +
                (count - 1 + surviving_children) * 16] == 0xCB);
    }
    expect(covered_first_child_survival && covered_first_child_retirement);
    bool covered_three_children = false;
    for (const std::uint8_t count : {std::uint8_t{4}, std::uint8_t{7}})
    for (std::uint8_t random_index = 0; random_index < 32; ++random_index) {
        auto three_sources = std::make_unique<MemoryBus>(*with_tail_seed);
        three_sources->memory[0x0301] = count;
        three_sources->memory[0x0108] = random_index;
        const std::array<std::uint8_t, 3> source_slots = count == 4 ?
            std::array<std::uint8_t, 3>{0, 1, 2} :
            std::array<std::uint8_t, 3>{0, 3, 5};
        for (std::uint8_t slot = 0; slot < count; ++slot) {
            const std::uint16_t record = static_cast<std::uint16_t>(
                0x0310 + slot * 16);
            const bool source = slot == source_slots[0] ||
                slot == source_slots[1] || slot == source_slots[2];
            three_sources->memory[record] = source ? 0xD6 :
                slot + 1 == count ? 0xC9 : 0xF0;
            three_sources->memory[record + 6] = 1;
            three_sources->memory[record + 7] = slot + 1 == count ?
                three_sources->memory[0xB5AD] : 0;
            if (source) {
                three_sources->memory[record + 8] = 0x0A;
                three_sources->memory[record + 9] = 0;
                three_sources->memory[record + 10] = 0x50;
                three_sources->memory[record + 11] = 0x80;
            } else if (slot + 1 == count) {
                three_sources->memory[record + 8] = 1;
                three_sources->memory[record + 9] = 1;
                three_sources->memory[record + 10] = 0x80;
                three_sources->memory[record + 11] = 0x80;
                three_sources->memory[record + 14] = 0;
            }
        }
        RoomCodeZeroActionManager three_actions;
        SpriteMotionManager three_sprites;
        AudioSequenceManager three_audio;
        three_actions.import_legacy_state(*three_sources);
        three_sprites.import_legacy_state(*three_sources);
        three_audio.import_legacy_state(*three_sources);
        std::array<std::uint8_t, 3> random_x{};
        std::array<bool, 3> removed{};
        unsigned draws = 0;
        std::uint8_t allocated = count;
        std::uint8_t children = 0;
        for (unsigned source = 0; source < 3; ++source) {
            const std::uint8_t value = three_sprites.peek_random_value_after(
                *three_sources, ++draws);
            if ((value & 0x0F) >= 0x0C || allocated >= 10)
                continue;
            ++allocated;
            random_x[children++] = static_cast<std::uint8_t>(
                three_sprites.peek_random_value_after(*three_sources,
                    ++draws) & 0x3F);
        }
        covered_three_children |= children == 3;
        std::uint8_t projected_count = static_cast<std::uint8_t>(
            count - 1 + children);
        std::uint8_t dispatch_cursor = count;
        for (std::uint8_t child = 0;
             child < children && dispatch_cursor < projected_count;
             ++child, ++dispatch_cursor) {
            const bool visible = random_x[child] <= 0x10 ||
                random_x[child] >= 0x18;
            if (!visible) {
                removed[child] = true;
                --projected_count;
            }
        }
        expect(three_actions.supports_native_bank_six_objects(
            *three_sources, frame.frame_counter, &frame));
        expect(three_actions.supports_aligned_bank_six_spawn(
            *three_sources, frame, &three_sprites));
        const bool capacity_blocks = projected_count >= 9;
        if (children == 3 && count == 4) {
            auto marked_last_child = std::make_unique<MemoryBus>(*three_sources);
            marked_last_child->memory[0x0317 + (count + 2) * 16] =
                marked_last_child->memory[0xB5AD];
            RoomCodeZeroActionManager marked_actions;
            SpriteMotionManager marked_sprites;
            AudioSequenceManager marked_audio;
            marked_actions.import_legacy_state(*marked_last_child);
            marked_sprites.import_legacy_state(*marked_last_child);
            marked_audio.import_legacy_state(*marked_last_child);
            expect(marked_actions.supports_aligned_bank_six_spawn(
                *marked_last_child, frame, &marked_sprites));
            expect(marked_actions.advance_bank_six_body(*marked_last_child,
                marked_sprites, marked_audio, frame) ==
                BankSixBodyResult::Complete);
            expect(marked_last_child->memory[0x0301] == projected_count &&
                   marked_last_child->memory[
                       0x0317 + (projected_count - 1) * 16] ==
                       marked_last_child->memory[0xB5AD]);
        }
        expect(three_actions.advance_bank_six_body(*three_sources,
            three_sprites, three_audio, frame) ==
            BankSixBodyResult::Complete);
        expect(three_sources->memory[0x0301] ==
            projected_count + (capacity_blocks ? 0 : 1));
        std::uint8_t survivor_slot = static_cast<std::uint8_t>(count - 1);
        for (std::uint8_t child = 0; child < children; ++child)
            if (!removed[child])
                expect(three_sources->memory[
                    0x0310 + survivor_slot++ * 16] == 0xD7);
        if (!capacity_blocks)
            expect(three_sources->memory[
                0x0310 + projected_count * 16] == 0xCB);
    }
    expect(covered_three_children);
    // Four visible projectile sources can append four children before the
    // final original record retires. The backed-up record pointer and the
    // forward dispatch cursor are distinct: compacted children may be
    // visited and culled, while the last child keeps its stale marker.
    bool covered_four_children = false;
    for (const std::uint8_t count : {std::uint8_t{5}, std::uint8_t{6}})
    for (std::uint8_t random_index = 0; random_index < 32; ++random_index) {
        auto four_sources = std::make_unique<MemoryBus>(*with_tail_seed);
        four_sources->memory[0x0301] = count;
        four_sources->memory[0x0108] = random_index;
        const std::array<std::uint8_t, 4> source_slots = count == 5 ?
            std::array<std::uint8_t, 4>{0, 1, 2, 3} :
            std::array<std::uint8_t, 4>{0, 1, 3, 4};
        for (std::uint8_t slot = 0; slot < count; ++slot) {
            const std::uint16_t record = static_cast<std::uint16_t>(
                0x0310 + slot * 16);
            const bool source = slot == source_slots[0] ||
                slot == source_slots[1] || slot == source_slots[2] ||
                slot == source_slots[3];
            four_sources->memory[record] = source ? 0xD6 :
                slot + 1 == count ? 0xC9 : 0xF0;
            four_sources->memory[record + 6] = 1;
            four_sources->memory[record + 7] = slot + 1 == count ?
                four_sources->memory[0xB5AD] : 0;
            if (source) {
                four_sources->memory[record + 8] = 0x0A;
                four_sources->memory[record + 9] = 0;
                four_sources->memory[record + 10] = 0x50;
                four_sources->memory[record + 11] = 0x80;
            } else if (slot + 1 == count) {
                four_sources->memory[record + 8] = 1;
                four_sources->memory[record + 9] = 1;
                four_sources->memory[record + 10] = 0x80;
                four_sources->memory[record + 11] = 0x80;
                four_sources->memory[record + 14] = 0;
            }
        }
        RoomCodeZeroActionManager four_actions;
        SpriteMotionManager four_sprites;
        AudioSequenceManager four_audio;
        four_actions.import_legacy_state(*four_sources);
        four_sprites.import_legacy_state(*four_sources);
        four_audio.import_legacy_state(*four_sources);
        std::array<std::uint8_t, 4> random_x{};
        std::array<bool, 4> removed{};
        unsigned draws = 0;
        std::uint8_t allocated = count;
        std::uint8_t children = 0;
        for (unsigned source = 0; source < 4; ++source) {
            const std::uint8_t value = four_sprites.peek_random_value_after(
                *four_sources, ++draws);
            if ((value & 0x0F) >= 0x0C || allocated >= 10)
                continue;
            ++allocated;
            random_x[children++] = static_cast<std::uint8_t>(
                four_sprites.peek_random_value_after(*four_sources,
                    ++draws) & 0x3F);
        }
        covered_four_children |= children == 4;
        std::uint8_t projected_count = static_cast<std::uint8_t>(
            count - 1 + children);
        std::uint8_t dispatch_cursor = count;
        for (std::uint8_t child = 0;
             child < children && dispatch_cursor < projected_count;
             ++child, ++dispatch_cursor) {
            if (random_x[child] > 0x10 && random_x[child] < 0x18) {
                removed[child] = true;
                --projected_count;
            }
        }
        expect(four_actions.supports_native_bank_six_objects(
            *four_sources, frame.frame_counter, &frame));
        expect(four_actions.supports_aligned_bank_six_spawn(
            *four_sources, frame, &four_sprites));
        const bool capacity_blocks = projected_count >= 9;
        if (children == 4 && count == 5) {
            auto marked_last = std::make_unique<MemoryBus>(*four_sources);
            marked_last->memory[0x0317 + (count + 3) * 16] =
                marked_last->memory[0xB5AD];
            RoomCodeZeroActionManager marked_actions;
            SpriteMotionManager marked_sprites;
            AudioSequenceManager marked_audio;
            marked_actions.import_legacy_state(*marked_last);
            marked_sprites.import_legacy_state(*marked_last);
            marked_audio.import_legacy_state(*marked_last);
            expect(marked_actions.supports_aligned_bank_six_spawn(
                *marked_last, frame, &marked_sprites));
            expect(marked_actions.advance_bank_six_body(*marked_last,
                marked_sprites, marked_audio, frame) ==
                BankSixBodyResult::Complete);
            expect(marked_last->memory[0x0301] == projected_count &&
                   marked_last->memory[0x0317 +
                       (projected_count - 1) * 16] ==
                       marked_last->memory[0xB5AD]);
        }
        expect(four_actions.advance_bank_six_body(*four_sources,
            four_sprites, four_audio, frame) == BankSixBodyResult::Complete);
        expect(four_sources->memory[0x0301] ==
            projected_count + (capacity_blocks ? 0 : 1));
        std::uint8_t survivor_slot = static_cast<std::uint8_t>(count - 1);
        for (std::uint8_t child = 0; child < children; ++child)
            if (!removed[child])
                expect(four_sources->memory[
                    0x0310 + survivor_slot++ * 16] == 0xD7);
        if (!capacity_blocks)
            expect(four_sources->memory[
                0x0310 + projected_count * 16] == 0xCB);
    }
    expect(covered_four_children);
    // Cover the remaining feasible source counts. The ten-record allocation
    // gate limits actual child appends even when all eight original sources
    // reach $9C55. Child dispatch still uses the post-retirement count.
    bool covered_eight_sources = false;
    for (std::uint8_t count = 6; count <= 9; ++count)
    for (std::uint8_t random_index = 0; random_index < 32; ++random_index) {
        auto many_sources = std::make_unique<MemoryBus>(*with_tail_seed);
        many_sources->memory[0x0301] = count;
        many_sources->memory[0x0108] = random_index;
        for (std::uint8_t slot = 0; slot < count; ++slot) {
            const std::uint16_t record = static_cast<std::uint16_t>(
                0x0310 + slot * 16);
            const bool source = slot + 1 < count;
            many_sources->memory[record] = source ? 0xD6 : 0xC9;
            many_sources->memory[record + 6] = 1;
            many_sources->memory[record + 7] = source ? 0 :
                many_sources->memory[0xB5AD];
            many_sources->memory[record + 8] = source ? 0x0A : 1;
            many_sources->memory[record + 9] = source ? 0 : 1;
            many_sources->memory[record + 10] = source ? 0x50 : 0x80;
            many_sources->memory[record + 11] = 0x80;
            if (!source)
                many_sources->memory[record + 14] = 0;
        }
        for (std::uint8_t slot = count; slot < 10; ++slot)
            many_sources->memory[0x0317 + slot * 16] = 0;
        RoomCodeZeroActionManager actions;
        SpriteMotionManager sprites;
        AudioSequenceManager audio;
        actions.import_legacy_state(*many_sources);
        sprites.import_legacy_state(*many_sources);
        audio.import_legacy_state(*many_sources);
        std::array<std::uint8_t, 8> random_x{};
        std::array<bool, 8> removed{};
        unsigned draws = 0;
        std::uint8_t allocated = count;
        std::uint8_t children = 0;
        for (std::uint8_t source = 0; source + 1 < count; ++source) {
            const std::uint8_t value = sprites.peek_random_value_after(
                *many_sources, ++draws);
            if ((value & 0x0F) >= 0x0C || allocated >= 10)
                continue;
            ++allocated;
            random_x[children++] = static_cast<std::uint8_t>(
                sprites.peek_random_value_after(*many_sources,
                    ++draws) & 0x3F);
        }
        covered_eight_sources |= count == 9;
        std::uint8_t projected_count = static_cast<std::uint8_t>(
            count - 1 + children);
        std::uint8_t dispatch_cursor = count;
        for (std::uint8_t child = 0;
             child < children && dispatch_cursor < projected_count;
             ++child, ++dispatch_cursor) {
            if (random_x[child] > 0x10 && random_x[child] < 0x18) {
                removed[child] = true;
                --projected_count;
            }
        }
        expect(actions.supports_native_bank_six_objects(
            *many_sources, frame.frame_counter, &frame));
        expect(actions.supports_aligned_bank_six_spawn(
            *many_sources, frame, &sprites));
        const bool capacity_blocks = projected_count >= 9;
        if (children != 0 && !capacity_blocks) {
            auto marked_last = std::make_unique<MemoryBus>(*many_sources);
            marked_last->memory[0x0317 +
                (count + children - 1) * 16] =
                marked_last->memory[0xB5AD];
            RoomCodeZeroActionManager marked_actions;
            SpriteMotionManager marked_sprites;
            AudioSequenceManager marked_audio;
            marked_actions.import_legacy_state(*marked_last);
            marked_sprites.import_legacy_state(*marked_last);
            marked_audio.import_legacy_state(*marked_last);
            expect(marked_actions.supports_aligned_bank_six_spawn(
                *marked_last, frame, &marked_sprites));
            expect(marked_actions.advance_bank_six_body(*marked_last,
                marked_sprites, marked_audio, frame) ==
                BankSixBodyResult::Complete);
            expect(marked_last->memory[0x0301] == projected_count &&
                   marked_last->memory[0x0317 +
                       (projected_count - 1) * 16] ==
                       marked_last->memory[0xB5AD]);
        }
        expect(actions.advance_bank_six_body(*many_sources,
            sprites, audio, frame) == BankSixBodyResult::Complete);
        expect(many_sources->memory[0x0301] ==
            projected_count + (capacity_blocks ? 0 : 1));
        std::uint8_t survivor_slot = static_cast<std::uint8_t>(count - 1);
        for (std::uint8_t child = 0; child < children; ++child)
            if (!removed[child])
                expect(many_sources->memory[
                    0x0310 + survivor_slot++ * 16] == 0xD7);
        if (!capacity_blocks)
            expect(many_sources->memory[
                0x0310 + projected_count * 16] == 0xCB);
    }
    expect(covered_eight_sources);
    for (const std::uint8_t random_index : {std::uint8_t{0}, std::uint8_t{8}}) {
        auto duplicate = std::make_unique<MemoryBus>(*with_tail_seed);
        duplicate->memory[0x0301] = 3;
        duplicate->memory[0x0108] = random_index;
        duplicate->memory[0x0317] = 0;
        duplicate->memory[0x0320] = 0xF0;
        duplicate->memory[0x0326] = 1;
        duplicate->memory[0x0327] = duplicate->memory[0xB5AD];
        duplicate->memory[0x0330] = 0xC9;
        duplicate->memory[0x0336] = 1;
        duplicate->memory[0x0338] = 1;
        duplicate->memory[0x0339] = 1;
        duplicate->memory[0x033A] = 0x80;
        duplicate->memory[0x033B] = 0x80;
        RoomCodeZeroActionManager actions_with_duplicate;
        SpriteMotionManager sprites_with_duplicate;
        AudioSequenceManager audio_with_duplicate;
        actions_with_duplicate.import_legacy_state(*duplicate);
        sprites_with_duplicate.import_legacy_state(*duplicate);
        audio_with_duplicate.import_legacy_state(*duplicate);
        expect(actions_with_duplicate.supports_aligned_bank_six_spawn(
            *duplicate, frame, &sprites_with_duplicate));
        expect(actions_with_duplicate.advance_bank_six_body(*duplicate,
            sprites_with_duplicate, audio_with_duplicate, frame) ==
            BankSixBodyResult::Complete);
        const bool child_appends = random_index == 0;
        expect(duplicate->memory[0x0301] == 2 + (child_appends ? 1 : 0) &&
               duplicate->memory[0x0327] == duplicate->memory[0xB5AD]);
        if (child_appends)
            expect(duplicate->memory[0x0330] == 0xD7);
    }
}

void check_shifted_phase_keeps_visible_survivor(const char* path) {
    auto bus = std::make_unique<MemoryBus>();
    load_bank_six(*bus, path);
    load_fixed_bank(*bus, path);
    // $A621's first frame has interval-width two and Y delta -1.
    expect(bus->memory[0xA622] == 0x90 && bus->memory[0xA625] == 0xFF);
    bus->memory[0x0102] = 4;
    bus->memory[0xB5AB] = 4; // Synthetic left-entry coordinate for fine scroll $40.
    bus->memory[0x0301] = 6;
    for (std::uint8_t slot = 0; slot < 6; ++slot) {
        const auto record = static_cast<std::uint16_t>(0x0310 + slot * 16);
        bus->memory[record] = 0xF0;
        bus->memory[record + 6] = 1;
    }
    bus->memory[0x0320] = 0x92; // First retirement shifts later slots.
    bus->memory[0x0340] = 0xE5; // Type $25 moves only at selected phases.
    bus->memory[0x0348] = 1;
    bus->memory[0x0349] = 0;
    bus->memory[0x034A] = 0x80;
    bus->memory[0x034B] = 0xE8;
    BankSixFrameContext frame{};
    frame.active_room = 1;
    frame.fine_scroll = 0x40;
    frame.player_x = 0x78;
    frame.held_buttons = 0x40;
    frame.frame_counter = 1;
    RoomCodeZeroActionManager actions;
    SpriteMotionManager sprites;
    AudioSequenceManager audio;
    actions.import_legacy_state(*bus);
    sprites.import_legacy_state(*bus);
    audio.import_legacy_state(*bus);
    expect(actions.supports_native_bank_six_objects(*bus, 1, &frame));
    expect(actions.supports_aligned_bank_six_spawn(*bus, frame, &sprites));
    expect(actions.advance_bank_six_body(*bus, sprites, audio, frame) ==
        BankSixBodyResult::Complete);
    expect(bus->memory[0x0301] == 6 && bus->memory[0x0330] == 0xE5);
}

} // namespace

int main(int argc, char** argv) {
    expect(argc == 2);
    run_case(argv[1], 0, 0x8F, 1, 2, 0, 0x8F, 1, 0);
    run_case(argv[1], 0xB4, 0x8F, 1, 2, 0xC8, 0x90, 1, 4);
    run_case(argv[1], 0x20, 0xF0, 0, 3, 0x5C, 0x0E, 1, 3);
    run_case(argv[1], 0x20, 0x10, 0, 0x42, 0x3E, 0x15, 0, 3);
    check_record_loop(argv[1]);
    check_object_oam_offsets(argv[1]);
    check_object_dispatch_selection(argv[1]);
    check_object_removal(argv[1]);
    check_object_projection(argv[1]);
    check_object_scripts(argv[1]);
    check_object_direction(argv[1]);
    check_base_object_direction(argv[1]);
    check_type_six_direction_and_projectile(argv[1]);
    check_type_six_handler(argv[1]);
    check_type_seven_and_nine(argv[1]);
    check_type_ten_handler(argv[1]);
    check_type_eleven_handler(argv[1]);
    check_type_twelve_handler(argv[1]);
    check_script_motion(argv[1]);
    check_scripted_handlers(argv[1]);
    check_type_sixteen_handler(argv[1]);
    check_type_fourteen_handler(argv[1]);
    check_type_eighteen_handler(argv[1]);
    check_type_seventeen_helpers(argv[1]);
    check_type_twenty_four_handler(argv[1]);
    check_type_thirty_one_handler(argv[1]);
    check_native_object_dispatch(argv[1]);
    check_type_twenty_three_handler(argv[1]);
    check_type_twenty_two_handler(argv[1]);
    check_type_thirty_seven_handler(argv[1]);
    check_type_twenty_five_handler(argv[1]);
    check_type_twenty_nine_handler(argv[1]);
    check_type_thirty_five_handler(argv[1]);
    check_other_direct_handlers(argv[1]);
    check_cursor_scripted_handlers(argv[1]);
    check_object_renderer(argv[1]);
    check_spawn_cursors(argv[1]);
    check_spawn_selection(argv[1]);
    check_spawn_initializers(argv[1]);
    check_simple_spawn_handlers(argv[1]);
    check_type_thirty_five_spawn(argv[1]);
    check_type_thirty_seven_spawn(argv[1]);
    check_fixed_timer_spawns(argv[1]);
    check_side_flag_spawns(argv[1]);
    check_type_thirty_one_spawn(argv[1]);
    check_type_twenty_five_spawn(argv[1]);
    check_type_twenty_four_spawn(argv[1]);
    check_type_six_spawn(argv[1]);
    check_type_five_clone_spawn(argv[1]);
    check_type_nine_spawn(argv[1]);
    check_type_ten_clone_spawn(argv[1]);
    check_type_twelve_spawn(argv[1]);
    check_type_fourteen_spawn(argv[1]);
    check_type_twenty_two_spawn(argv[1]);
    check_type_seventeen_spawn(argv[1]);
    check_composed_bank_six_body(argv[1]);
    check_final_object_retirement_before_spawn(argv[1]);
    check_final_script_cull_before_spawn(argv[1]);
    check_first_object_compaction_before_spawn(argv[1]);
    check_first_object_compaction_with_inert_tail(argv[1]);
    check_two_object_retirements_before_spawn(argv[1]);
    check_chained_retirements_before_spawn(argv[1]);
    check_shifted_script_retirement_before_spawn(argv[1]);
    check_mixed_shifted_script_chain(argv[1]);
    check_shifted_terminal_type_sixteen(argv[1]);
    check_shifted_spent_resource_retirement(argv[1]);
    check_middle_script_retirement_before_spawn(argv[1]);
    check_middle_type_sixteen_retirement(argv[1]);
    check_two_middle_retirements_before_spawn(argv[1]);
    check_multiple_middle_retirements_before_spawn(argv[1]);
    check_first_retirement_with_visible_tail(argv[1]);
    check_scripted_survivor_before_retirements(argv[1]);
    check_type_twenty_two_projectile_duplicate_gate(argv[1]);
    check_shifted_phase_keeps_visible_survivor(argv[1]);
}
