#include "scene_controller.hpp"

#include <array>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <vector>

using namespace golgo13::decomp;

namespace {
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

void expect(bool value) {
    if (!value)
        throw std::runtime_error("$E089 transition scan differs from ROM logic");
}

RoomManager room(std::uint8_t pending = 0) {
    RoomManager manager;
    RoomState state;
    state.active_room = 0;
    state.pending_room = pending;
    manager.restore(state);
    return manager;
}

void set_record(MemoryBus& bus, std::uint8_t y_field, std::uint8_t target) {
    bus.memory[0xE192] = 0x00;
    bus.memory[0xE193] = 0x70;
    bus.memory[0x7000] = 1;
    bus.memory[0x7001] = 0;       // X start.
    bus.memory[0x7002] = y_field; // Y start and button-gate flag.
    bus.memory[0x7003] = 0x41;    // Y extent $40, X width 1.
    bus.memory[0x7004] = target;
    bus.memory[0x7005] = 0xAB;
    bus.memory[0x7006] = 0xCD;
}
} // namespace

int main(int argc, char** argv) {
    expect(argc == 2);
    std::ifstream input(argv[1], std::ios::binary);
    const std::vector<std::uint8_t> rom((std::istreambuf_iterator<char>(input)),
                                         std::istreambuf_iterator<char>());
    expect(rom.size() >= 16 + 8 * 16384);
    MemoryBus original;
    for (std::uint32_t i = 0; i < 0x4000; ++i)
        original.memory[0xC000 + i] = rom[16 + 7 * 16384 + i];
    expect(original.memory[0xE089] == 0xA5 && original.memory[0xE08A] == 0x28);
    expect(original.memory[0xE192] == 0x30 && original.memory[0xE193] == 0xE2);
    expect(original.memory[0xE230] == 1);
    expect(original.memory[0xE192 + 2] == 0x37 &&
           original.memory[0xE193 + 2] == 0xE2); // Six-byte room-zero record.
    auto normal = room();
    original.memory[0x0113] = 1;
    original.memory[0x0430] = 1;
    // ROM record Y=$08 becomes $80 via four ASLs; its upper bound is $C0.
    normal.scan_transition_event(original, 7, 4, {0xA0, 0, 0, 0}, 0);
    expect(normal.state().transition_active == 1);
    expect(normal.state().pending_room == 1);
    expect(normal.state().packed_initial_scroll == 0);
    expect(normal.state().spawn_coordinate == 0xA1);
    expect(original.memory[0x0113] == 0 && original.memory[0x0430] == 0);
    expect(original.memory[0x0028] == 1 && original.memory[0x002B] == 0xA1);
    const RoomState accepted = normal.state();
    normal.scan_transition_event(original, 7, 4, {0xF0, 0, 0, 0}, 0);
    expect(normal.state().transition_active == accepted.transition_active);

    MemoryBus missed;
    missed.memory = original.memory;
    auto no_match = room();
    no_match.scan_transition_event(missed, 7, 4, {0xF0, 0, 0, 0}, 0);
    expect(no_match.state().transition_active == 0 && no_match.state().pending_room == 0);

    MemoryBus multiple;
    set_record(multiple, 0, 1);
    multiple.memory[0x7000] = 2;
    multiple.memory[0x7001] = 10; // First region fails the X comparison.
    multiple.memory[0x7007] = 0;
    multiple.memory[0x7008] = 0;
    multiple.memory[0x7009] = 0x41;
    multiple.memory[0x700A] = 3;
    multiple.memory[0x700B] = 0x22;
    multiple.memory[0x700C] = 0xB0;
    auto multiple_room = room();
    multiple_room.scan_transition_event(multiple, 7, 4, {0x20, 0, 0, 0}, 0);
    expect(multiple_room.state().pending_room == 3);
    expect(multiple_room.state().packed_initial_scroll == 0x22);
    expect(multiple_room.state().spawn_coordinate == 0xB0);

    MemoryBus gated;
    set_record(gated, 0x80, 0x55);
    auto gated_room = room();
    gated_room.scan_transition_event(gated, 7, 4, {0x20, 0, 0, 0}, 0);
    expect(gated_room.state().transition_active == 0);
    expect(gated_room.state().pending_room == 0x55); // Preloaded before gate.
    gated_room.scan_transition_event(gated, 7, 4, {0x20, 0, 0, 0}, 0x10);
    expect(gated_room.state().transition_active == 1);
    expect(gated_room.state().pending_room == 0x55);
    expect(gated_room.state().packed_initial_scroll == 0xAB);
    expect(gated_room.state().spawn_coordinate == 0xCD);
    expect(gated_room.state().palette_hold == 1 &&
           gated_room.state().transition_latch == 1);

    MemoryBus latched;
    set_record(latched, 0, 0x55);
    auto latched_room = room();
    RoomState latched_state = latched_room.state();
    latched_state.transition_latch = 1;
    latched_room.restore(latched_state);
    latched_room.scan_transition_event(latched, 7, 4, {0x20, 0, 0, 0}, 0);
    expect(latched_room.state().transition_active == 0);
    expect(latched_room.state().pending_room == 0x55);

    MemoryBus special;
    set_record(special, 0, 0x69);
    auto special_room = room();
    special_room.scan_transition_event(special, 7, 4, {0x20, 0, 0, 0}, 0);
    expect(special_room.state().transition_active == 1);
    expect(special_room.state().palette_hold == 0 &&
           special_room.state().transition_latch == 0);

    MemoryBus phase_three;
    set_record(phase_three, 0, 2);
    auto phase_three_room = room(0x55);
    phase_three_room.scan_transition_event(phase_three, 3, 0, {0x20, 0, 0, 0}, 0);
    expect(phase_three_room.state().pending_room == 2);
    expect(phase_three_room.state().palette_hold == 0);
    expect(phase_three_room.state().transition_latch == 0);

    // Scene snapshots retain the transition fields reused by later phases.
    gated.memory[0x0014] = 7;
    SceneController scene;
    scene.import_legacy_state(gated);
    expect(scene.snapshot().room.transition_active == 1);
    expect(scene.snapshot().room.transition_latch == 1);
    SceneController restored;
    restored.restore(scene.snapshot());
    MemoryBus round_trip;
    restored.export_legacy_state(round_trip);
    expect(round_trip.memory[0x0028] == 1 && round_trip.memory[0x001B] == 1);
    expect(round_trip.memory[0x0035] == 1 && round_trip.memory[0x002B] == 0xCD);
}
