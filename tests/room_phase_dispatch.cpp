#include "gameplay.hpp"
#include "scene_controller.hpp"

#include <array>
#include <cstdint>
#include <fstream>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

using namespace golgo13::decomp;

namespace {

void expect_at(bool condition, int line) {
    if (!condition)
        throw std::runtime_error("room phase dispatch differs at line " +
                                 std::to_string(line));
}
#define expect(condition) expect_at((condition), __LINE__)

class TraceBus final : public BootBus {
public:
    std::array<std::uint8_t, 65536> memory{};
    TraceBus() {
        // Original bank-three $82C8 words, needed by actual-target dispatch.
        constexpr std::array<std::uint16_t,11> ppu_targets{{
            0x8094,0x809F,0x812B,0x819C,0x81E1,0x81FC,0x8201,0x8206,0x820B,0x821C,0x825D}};
        for (unsigned i=0;i<ppu_targets.size();++i) {
            memory[0x82C8+2*i]=static_cast<std::uint8_t>(ppu_targets[i]);
            memory[0x82C9+2*i]=static_cast<std::uint8_t>(ppu_targets[i]>>8);
        }

        // The translated audio tick reads this bank-five voice-pointer table.
        for (unsigned voice = 0; voice < 8; ++voice) {
            const std::uint16_t pointer = static_cast<std::uint16_t>(0x0700 + voice * 24);
            memory[0xA444 + voice * 2] = static_cast<std::uint8_t>(pointer);
            memory[0xA445 + voice * 2] = static_cast<std::uint8_t>(pointer >> 8);
        }
    }
    unsigned sprite_dmas = 0;
    std::optional<std::uint8_t> observed_cpu_x;
    std::vector<std::uint8_t> prg_serial_writes;
    std::uint8_t read(std::uint16_t address) override { return memory[address]; }
    void write(std::uint16_t address, std::uint8_t value) override {
        memory[address] = value;
        if (address == 0x4014) ++sprite_dmas;
        if (address == 0xFFFF) prg_serial_writes.push_back(value);
    }
    void wait_for_vblank() override {}
    void set_interrupts_enabled(bool) override {}
    void set_stack_pointer(std::uint8_t) override {}
    std::optional<std::uint8_t> cpu_x() const override {
        return observed_cpu_x;
    }
};

class TraceCalls final : public GameplayCall {
public:
    std::vector<std::uint16_t> addresses;
    void call(BootBus& bus, std::uint16_t address) override {
        addresses.push_back(address);
        (void)bus;
    }
};

class DirectionalCalls final : public GameplayCall {
public:
    std::vector<std::uint16_t> addresses;
    void call(BootBus&, std::uint16_t address) override {
        addresses.push_back(address);
    }
};

class MappedInput final : public InputSource {
public:
    unsigned samples = 0;
    InputFrame sample() override {
        ++samples;
        return {0x11, 0x22, 0x01};
    }
};

TraceBus prepared(std::uint8_t phase) {
    TraceBus bus;
    bus.memory[0x0014] = phase;
    bus.memory[0x0038] = 1;
    bus.memory[0x0035] = 1;
    bus.memory[0x0019] = 0x28;
    bus.memory[0x00FF] = 0x30;
    bus.memory[0x0404] = 0xFF;
    return bus;
}

void check_unsupported_bank_six(std::uint8_t phase, std::uint8_t dispatch,
                    const std::vector<std::uint16_t>& expected) {
    TraceBus bus = prepared(phase);
    TraceCalls calls;
    auto controller_storage = std::make_unique<SceneController>();
    SceneController& controller = *controller_storage;
    controller.import_legacy_state(bus);
    expect(controller.advance_room_phase(bus, calls) == RoomPhaseResult::Unsupported);
    expect(calls.addresses == expected);
    expect(bus.sprite_dmas == 1 && bus.memory[0x0300] == dispatch);
    expect(bus.memory[0x00FB] == 6 && bus.prg_serial_writes.size() == 5);
    expect(controller.snapshot().encounter.room_dispatch_output == dispatch);
    expect(controller.snapshot().encounter.prg_bank_shadow == 6);
    if (phase >= 3 && phase <= 5) {
        expect(bus.memory[0x0119] == 0x80);
        expect(controller.room_code_zero_action().state().player_hitboxes[0].contact_bit
               == 0x80);
    }
}

void check_fixed_tail(std::uint8_t phase, const std::vector<std::uint16_t>& expected) {
    TraceBus bus = prepared(phase);
    TraceCalls calls;
    MappedInput input;
    auto controller_storage = std::make_unique<SceneController>();
    SceneController& controller = *controller_storage;
    controller.import_legacy_state(bus);
    expect(controller.advance_room_phase(bus, calls, &input) == RoomPhaseResult::FixedTail);
    expect(calls.addresses == expected && bus.sprite_dmas == 1);
    // $CB7A clears gameplay input while the palette/scene hold is active.
    expect(input.samples == 1 && bus.memory[0x010B] == 0);
    expect(bus.memory[0x010C] == 0x22 && bus.memory[0x010D] == 0);
    expect(bus.memory[0x00FF] == 0xB0 && bus.memory[0x2000] == 0xB0);
}

void check_native_room_code_zero_player(const char* rom_path) {
    TraceBus bus = prepared(3);
    bus.memory[0x0035] = 0;
    bus.memory[0x0036] = 0;
    bus.memory[0x010D] = 0x02; // New B press starts $EA02's jump.
    bus.memory[0x0238] = 0x40;
    bus.memory[0x023B] = 0x70;
    std::ifstream rom(rom_path, std::ios::binary);
    expect(static_cast<bool>(rom));
    rom.seekg(16 + 0x1E * 4096);
    rom.read(reinterpret_cast<char*>(bus.memory.data() + 0xE000), 4096);
    expect(rom.gcount() == 4096);

    auto controller_storage = std::make_unique<SceneController>();
    SceneController& controller = *controller_storage;
    controller.import_legacy_state(bus);
    TraceCalls calls;
    expect(controller.advance_room_phase(bus, calls) ==
           RoomPhaseResult::Unsupported);
    expect(calls.addresses.empty());
    expect(bus.memory[0x0030] == 1 && bus.memory[0x0036] == 3 &&
           bus.memory[0x0037] == 4);
    expect(bus.memory[0x0238] == controller.sprites().state().sprites[0].y);

    // $FA05 can leave pose seven with the attack flag clear. In that case
    // $EA61 consumes X inherited from $CCE9: $20 after palette upload,
    // or $08 after the cached tile/attribute upload.
    for (std::uint8_t expected_x : {0x20, 0x08}) {
        TraceBus attack = prepared(3);
        attack.memory[0x0035] = 0;
        attack.memory[0x0036] = 7;
        attack.memory[0x003C] = 1;
        attack.memory[0x003A] = 1;
        attack.memory[0x010D] = 1;
        attack.memory[0x0238] = 0x40;
        attack.memory[0x023B] = 0x70;
        if (expected_x == 8)
            attack.memory[0x0015] = 1;
        rom.clear();
        rom.seekg(16 + 0x1E * 4096);
        rom.read(reinterpret_cast<char*>(attack.memory.data() + 0xE000), 4096);
        expect(rom.gcount() == 4096);
        auto attack_scene_storage = std::make_unique<SceneController>();
        SceneController& attack_scene = *attack_scene_storage;
        attack_scene.import_legacy_state(attack);
        TraceCalls attack_calls;
        expect(attack_scene.advance_room_phase(attack, attack_calls) ==
               RoomPhaseResult::Unsupported);
        expect(attack_calls.addresses.empty());
        expect(attack.memory[0x0036] == expected_x &&
               attack.memory[0x0033] == 1);
        expect(attack_scene.room_palette().state().cpu_x_known &&
               attack_scene.room_palette().state().cpu_x_after == expected_x);
    }
}

void check_player_without_inherited_x(const char* rom_path) {
    // $E939 overwrites inherited X in the jump helper. An already active
    // attack timer also bypasses $EA61, which can consume inherited X.
    for (const bool jump_active : {false, true}) {
        auto bus = std::make_unique<TraceBus>(prepared(3));
        bus->memory[0x0035] = 0;
        bus->memory[0x0421] = 4;
        bus->memory[0x0036] = 7;
        bus->memory[0x003C] = 1;
        bus->memory[0x003A] = 1;
        bus->memory[0x010D] = 1;
        bus->memory[0x0238] = 0x40;
        bus->memory[0x023B] = 0x70;
        bus->memory[jump_active ? 0x0030 : 0x0033] = 1;
        std::ifstream rom(rom_path, std::ios::binary);
        rom.seekg(16 + 0x1E * 4096);
        rom.read(reinterpret_cast<char*>(bus->memory.data() + 0xE000), 4096);
        expect(rom.gcount() == 4096);
        TraceCalls calls;
        auto scene = std::make_unique<SceneController>();
        scene->import_legacy_state(*bus);
        expect(scene->advance_room_phase(*bus, calls) ==
               RoomPhaseResult::Unsupported);
        expect(calls.addresses.empty());
        if (jump_active)
            expect(bus->memory[0x0033] == 1);
        else
            // Pose seven also increments this timer in $EB2F's default
            // animation branch after $EA2D advances the attack timer.
            expect(bus->memory[0x0034] == 2);
    }
}

} // namespace

// Keep large semantic controllers off the process stack. This fixture holds
// many independent scenes at once, including their retained snapshot data.
int main(int argc, char** argv) {
    expect(argc == 2);
    std::array<std::uint8_t, 4096> fixed_d{};
    std::ifstream rom(argv[1], std::ios::binary);
    expect(static_cast<bool>(rom));
    rom.seekg(16 + 0x1D * 4096);
    rom.read(reinterpret_cast<char*>(fixed_d.data()), fixed_d.size());
    expect(rom.gcount() == 4096);
    expect(fixed_d[0xBD5] == 0xA5 && fixed_d[0xBF4] == 0xAA);
    expect(fixed_d[0xC2E] == 1 && fixed_d[0xC2F] == 0);

    check_unsupported_bank_six(3, 0, {});
    check_native_room_code_zero_player(argv[1]);
    check_player_without_inherited_x(argv[1]);
    check_unsupported_bank_six(4, 1, {});
    check_unsupported_bank_six(5, 4, {});

    // A mapped bank-six idle frame has no object handler and $801F cannot
    // spawn at fine-scroll nibble eight. It now runs through $CB2C natively.
    auto idle_bank_six = std::make_unique<TraceBus>();
    idle_bank_six->memory[0x0014] = 3;
    idle_bank_six->memory[0x0038] = 1;
    idle_bank_six->memory[0x0035] = 1;
    idle_bank_six->memory[0x0019] = 0x28;
    idle_bank_six->memory[0x00FF] = 0x30;
    idle_bank_six->memory[0x0404] = 0xFF;
    rom.seekg(16 + 6 * 16384);
    rom.read(reinterpret_cast<char*>(idle_bank_six->memory.data() + 0x8000), 16384);
    expect(rom.gcount() == 16384);
    rom.seekg(16 + 7 * 16384);
    rom.read(reinterpret_cast<char*>(idle_bank_six->memory.data() + 0xC000), 16384);
    expect(rom.gcount() == 16384);
    expect(idle_bank_six->memory[0x8010] == 0x20 &&
           idle_bank_six->memory[0x8013] == 0x20);
    idle_bank_six->memory[0x0600] = 0x60;
    TraceCalls idle_calls;
    auto idle_controller_storage = std::make_unique<SceneController>();
    SceneController& idle_controller = *idle_controller_storage;
    idle_controller.import_legacy_state(*idle_bank_six);
    expect(idle_controller.advance_room_phase(*idle_bank_six, idle_calls) ==
           RoomPhaseResult::FixedTail);
    expect(idle_calls.addresses.empty() && idle_bank_six->memory[0x00FB] == 0 &&
           idle_bank_six->memory[0x0260] == 0xF0);

    auto cursor_bank_six = std::make_unique<TraceBus>();
    cursor_bank_six->memory[0x0014] = 3;
    cursor_bank_six->memory[0x0038] = 1;
    cursor_bank_six->memory[0x0035] = 1;
    cursor_bank_six->memory[0x0019] = 0x21;
    cursor_bank_six->memory[0x00FF] = 0x30;
    cursor_bank_six->memory[0x0404] = 0xFF;
    cursor_bank_six->memory[0x0600] = 0x60;
    cursor_bank_six->memory[0x0301] = 1;
    cursor_bank_six->memory[0x0310] = 0x72; // Inactive masked type $32.
    cursor_bank_six->memory[0x0316] = 1;    // Cannot retire in $82F5.
    rom.seekg(16 + 6 * 16384);
    rom.read(reinterpret_cast<char*>(cursor_bank_six->memory.data() + 0x8000), 16384);
    expect(rom.gcount() == 16384);
    rom.seekg(16 + 7 * 16384);
    rom.read(reinterpret_cast<char*>(cursor_bank_six->memory.data() + 0xC000), 16384);
    expect(rom.gcount() == 16384);
    TraceCalls cursor_calls;
    auto cursor_controller_storage = std::make_unique<SceneController>();
    SceneController& cursor_controller = *cursor_controller_storage;
    cursor_controller.import_legacy_state(*cursor_bank_six);
    expect(cursor_controller.advance_room_phase(*cursor_bank_six, cursor_calls) ==
           RoomPhaseResult::FixedTail);
    expect(cursor_calls.addresses.empty() && cursor_bank_six->memory[0x0301] == 1 &&
           cursor_bank_six->memory[0x0103] == 4);

    // A crowded list of inactive masked types still reaches the translated
    // $8010 body and $CB2C tail without an outer ROM callback.
    auto crowded_bank_six = std::make_unique<TraceBus>();
    crowded_bank_six->memory[0x0014] = 3;
    crowded_bank_six->memory[0x0019] = 0x28;
    crowded_bank_six->memory[0x0038] = 1;
    crowded_bank_six->memory[0x0035] = 1;
    crowded_bank_six->memory[0x0404] = 0xFF;
    crowded_bank_six->memory[0x0600] = 0x60;
    crowded_bank_six->memory[0x0301] = 10;
    for (unsigned slot = 0; slot < 10; ++slot) {
        const std::uint16_t record = static_cast<std::uint16_t>(0x0310 + slot * 16);
        crowded_bank_six->memory[record] = 0xF0;
        crowded_bank_six->memory[record + 6] = 1;
    }
    rom.seekg(16 + 6 * 16384);
    rom.read(reinterpret_cast<char*>(crowded_bank_six->memory.data() + 0x8000), 16384);
    expect(rom.gcount() == 16384);
    rom.seekg(16 + 7 * 16384);
    rom.read(reinterpret_cast<char*>(crowded_bank_six->memory.data() + 0xC000), 16384);
    expect(rom.gcount() == 16384);
    TraceCalls crowded_calls;
    auto crowded_controller_storage = std::make_unique<SceneController>();
    SceneController& crowded_controller = *crowded_controller_storage;
    crowded_controller.import_legacy_state(*crowded_bank_six);
    expect(crowded_controller.advance_room_phase(*crowded_bank_six, crowded_calls) ==
           RoomPhaseResult::FixedTail);
    expect(crowded_calls.addresses.empty() && crowded_bank_six->memory[0x0301] == 10 &&
           crowded_bank_six->memory[0x00FB] == 0);

    auto spawn_bank_six = std::make_unique<TraceBus>();
    spawn_bank_six->memory[0x0014] = 3;
    spawn_bank_six->memory[0x0017] = 1;
    spawn_bank_six->memory[0x0019] = 0x40;
    spawn_bank_six->memory[0x0038] = 1;
    spawn_bank_six->memory[0x0035] = 1;
    spawn_bank_six->memory[0x0102] = 4; // Room-one type-$0B entry.
    spawn_bank_six->memory[0x010B] = 0x40;
    spawn_bank_six->memory[0x023B] = 0x78;
    spawn_bank_six->memory[0x00FF] = 0x30;
    spawn_bank_six->memory[0x0404] = 0xFF;
    spawn_bank_six->memory[0x0600] = 0x60;
    rom.seekg(16 + 6 * 16384);
    rom.read(reinterpret_cast<char*>(spawn_bank_six->memory.data() + 0x8000), 16384);
    expect(rom.gcount() == 16384);
    rom.seekg(16 + 7 * 16384);
    rom.read(reinterpret_cast<char*>(spawn_bank_six->memory.data() + 0xC000), 16384);
    expect(rom.gcount() == 16384);
    // Keep these synthetic fine-$40 scenarios at an actual packed coordinate
    // of four. Original-ROM coordinate conversion is checked in bank_six_rom.
    spawn_bank_six->memory[0xB5AB] = 4;
    auto spent_spawn_bank_six = std::make_unique<TraceBus>(*spawn_bank_six);
    auto type24_spawn_bank_six = std::make_unique<TraceBus>(*spawn_bank_six);
    spent_spawn_bank_six->memory[0x0301] = 1;
    spent_spawn_bank_six->memory[0x0310] = 0xC0;
    spent_spawn_bank_six->memory[0x0316] = 0;
    spent_spawn_bank_six->memory[0x0317] = 0x80;
    spent_spawn_bank_six->memory[0x0319] = 0;
    spent_spawn_bank_six->memory[0x031A] = 0x40;
    spent_spawn_bank_six->memory[0x031B] = 0x40;
    TraceCalls spawn_calls;
    auto spawn_controller_storage = std::make_unique<SceneController>();
    SceneController& spawn_controller = *spawn_controller_storage;
    spawn_controller.import_legacy_state(*spawn_bank_six);
    expect(spawn_controller.advance_room_phase(*spawn_bank_six, spawn_calls) ==
           RoomPhaseResult::FixedTail);
    expect(spawn_calls.addresses.empty() && spawn_bank_six->memory[0x0301] == 1 &&
           spawn_bank_six->memory[0x0310] == 0xCB);

    // A spent record changes to type sixteen before the aligned spawn.
    // The complete scene route now executes both updates without $8010.
    TraceCalls spent_spawn_calls;
    auto spent_spawn_controller_storage = std::make_unique<SceneController>();
    SceneController& spent_spawn_controller = *spent_spawn_controller_storage;
    spent_spawn_controller.import_legacy_state(*spent_spawn_bank_six);
    expect(spent_spawn_controller.advance_room_phase(*spent_spawn_bank_six,
           spent_spawn_calls) == RoomPhaseResult::FixedTail);
    expect(spent_spawn_calls.addresses.empty() &&
           spent_spawn_bank_six->memory[0x0301] == 2 &&
           spent_spawn_bank_six->memory[0x0310] == 0xD0 &&
           spent_spawn_bank_six->memory[0x0320] == 0xCB);

    type24_spawn_bank_six->memory[0x0301] = 1;
    type24_spawn_bank_six->memory[0x0310] = 0xD8;
    type24_spawn_bank_six->memory[0x0316] = 1;
    type24_spawn_bank_six->memory[0x0318] = 1;
    type24_spawn_bank_six->memory[0x0319] = 0;
    type24_spawn_bank_six->memory[0x031A] = 0x42;
    type24_spawn_bank_six->memory[0x031B] = 0x42;
    auto type24_turn_spawn = std::make_unique<TraceBus>(*type24_spawn_bank_six);
    auto type24_reverse_spawn = std::make_unique<TraceBus>(*type24_spawn_bank_six);
    auto later_type24_reverse_spawn =
        std::make_unique<TraceBus>(*type24_spawn_bank_six);
    TraceCalls type24_spawn_calls;
    auto type24_spawn_controller_storage = std::make_unique<SceneController>();
    SceneController& type24_spawn_controller = *type24_spawn_controller_storage;
    type24_spawn_controller.import_legacy_state(*type24_spawn_bank_six);
    expect(type24_spawn_controller.advance_room_phase(*type24_spawn_bank_six,
           type24_spawn_calls) == RoomPhaseResult::FixedTail);
    expect(type24_spawn_calls.addresses.empty() &&
           type24_spawn_bank_six->memory[0x0301] == 2 &&
           type24_spawn_bank_six->memory[0x031A] == 0x40 &&
           type24_spawn_bank_six->memory[0x031B] == 0x45 &&
           type24_spawn_bank_six->memory[0x0320] == 0xCB);

    // $9D81 may turn a forward object at Y=$90 while preserving the
    // original marker and the room-one aligned spawn opportunity.
    type24_turn_spawn->memory[0x031B] = 0x8D;
    TraceCalls type24_turn_calls;
    auto type24_turn_controller_storage = std::make_unique<SceneController>();
    SceneController& type24_turn_controller = *type24_turn_controller_storage;
    type24_turn_controller.import_legacy_state(*type24_turn_spawn);
    expect(type24_turn_controller.advance_room_phase(*type24_turn_spawn,
           type24_turn_calls) == RoomPhaseResult::FixedTail);
    expect(type24_turn_calls.addresses.empty() &&
           type24_turn_spawn->memory[0x0301] == 2 &&
           type24_turn_spawn->memory[0x0310] == 0xD8 &&
           type24_turn_spawn->memory[0x031B] == 0x90 &&
           type24_turn_spawn->memory[0x0320] == 0xCB);

    // Reverse $9D77 moves Y by one; $93 has no conversion branch.
    type24_reverse_spawn->memory[0x0319] = 0x80;
    type24_reverse_spawn->memory[0x031B] = 0x92;
    TraceCalls type24_reverse_calls;
    auto type24_reverse_controller_storage = std::make_unique<SceneController>();
    SceneController& type24_reverse_controller = *type24_reverse_controller_storage;
    type24_reverse_controller.import_legacy_state(*type24_reverse_spawn);
    expect(type24_reverse_controller.advance_room_phase(*type24_reverse_spawn,
           type24_reverse_calls) == RoomPhaseResult::FixedTail);
    expect(type24_reverse_calls.addresses.empty() &&
           type24_reverse_spawn->memory[0x0301] == 2 &&
           type24_reverse_spawn->memory[0x0310] == 0xD8 &&
           type24_reverse_spawn->memory[0x031B] == 0x93 &&
           type24_reverse_spawn->memory[0x0320] == 0xCB);

    // A preceding active $9C1E projection leaves the reverse type-24
    // record in place. Its post-script Y=$43 cannot reach $86CB, so the
    // complete room phase stays native; object helpers now publish CPU X.
    later_type24_reverse_spawn->memory[0x0301] = 2;
    later_type24_reverse_spawn->memory[0x0310] = 0x52;
    later_type24_reverse_spawn->memory[0x0320] = 0xD8;
    later_type24_reverse_spawn->memory[0x0326] = 1;
    later_type24_reverse_spawn->memory[0x0328] = 1;
    later_type24_reverse_spawn->memory[0x0329] = 0x80;
    later_type24_reverse_spawn->memory[0x032A] = 0x42;
    later_type24_reverse_spawn->memory[0x032B] = 0x42;
    auto offscreen_later_type24_spawn =
        std::make_unique<TraceBus>(*later_type24_reverse_spawn);
    auto random_later_type24_spawn =
        std::make_unique<TraceBus>(*later_type24_reverse_spawn);
    auto unconditional_later_type24_spawn =
        std::make_unique<TraceBus>(*later_type24_reverse_spawn);
    TraceCalls later_type24_reverse_calls;
    auto later_type24_reverse_controller = std::make_unique<SceneController>();
    later_type24_reverse_controller->import_legacy_state(
        *later_type24_reverse_spawn);
    expect(later_type24_reverse_controller->advance_room_phase(
        *later_type24_reverse_spawn, later_type24_reverse_calls) ==
        RoomPhaseResult::FixedTail);
    expect(later_type24_reverse_calls.addresses.empty() &&
           later_type24_reverse_spawn->memory[0x0301] == 3 &&
           later_type24_reverse_spawn->memory[0x0320] == 0xD8 &&
           later_type24_reverse_spawn->memory[0x032B] == 0x43 &&
           later_type24_reverse_spawn->memory[0x0330] == 0xCB);

    // Mid-tile frames skip the aligned-spawn scan. The reverse object's
    // AI returns at Y=$43, then projection clears its active bit because
    // its coarse X differs from the current scroll band.
    offscreen_later_type24_spawn->memory[0x0019] = 0x41;
    offscreen_later_type24_spawn->memory[0x0329] = 0x81;
    TraceCalls offscreen_later_type24_calls;
    auto offscreen_later_type24_controller = std::make_unique<SceneController>();
    offscreen_later_type24_controller->import_legacy_state(
        *offscreen_later_type24_spawn);
    expect(offscreen_later_type24_controller->advance_room_phase(
        *offscreen_later_type24_spawn, offscreen_later_type24_calls) ==
        RoomPhaseResult::FixedTail);
    expect(offscreen_later_type24_calls.addresses.empty() &&
           offscreen_later_type24_spawn->memory[0x0301] == 1 &&
           offscreen_later_type24_spawn->memory[0x0320] == 0 &&
           offscreen_later_type24_spawn->memory[0x0330] == 0);

    // At reverse Y=$90 the random helper sets X before the optional
    // conversion sound. A mid-tile frame avoids a marker-sensitive spawn.
    random_later_type24_spawn->memory[0x0019] = 0x41;
    random_later_type24_spawn->memory[0x032B] = 0x8F;
    random_later_type24_spawn->memory[0xC2BA] = 0;
    TraceCalls random_later_type24_calls;
    auto random_later_type24_controller = std::make_unique<SceneController>();
    random_later_type24_controller->import_legacy_state(
        *random_later_type24_spawn);
    expect(random_later_type24_controller->advance_room_phase(
        *random_later_type24_spawn, random_later_type24_calls) ==
        RoomPhaseResult::FixedTail);
    expect(random_later_type24_calls.addresses.empty() &&
           random_later_type24_spawn->memory[0x0301] == 2 &&
           random_later_type24_spawn->memory[0x0320] == 0xD0 &&
           random_later_type24_spawn->memory[0x0108] == 1 &&
           random_later_type24_spawn->memory[0x0118] == 1 &&
           random_later_type24_spawn->memory[0x06E1] == 0x10);

    // At Y=$C0 there is no random call. The previous active $9C1E
    // projection leaves X equal to its sprite-template pointer low byte.
    unconditional_later_type24_spawn->memory[0x0019] = 0x41;
    unconditional_later_type24_spawn->memory[0x0038] = 0x50;
    unconditional_later_type24_spawn->memory[0x032B] = 0xBF;
    const std::uint16_t type18_table = static_cast<std::uint16_t>(
        unconditional_later_type24_spawn->memory[0xA824] |
        (unconditional_later_type24_spawn->memory[0xA825] << 8));
    const std::uint8_t inherited_projection_x =
        unconditional_later_type24_spawn->memory[type18_table];
    TraceCalls unconditional_later_type24_calls;
    auto unconditional_later_type24_controller =
        std::make_unique<SceneController>();
    unconditional_later_type24_controller->import_legacy_state(
        *unconditional_later_type24_spawn);
    expect(unconditional_later_type24_controller->advance_room_phase(
        *unconditional_later_type24_spawn,
        unconditional_later_type24_calls) == RoomPhaseResult::FixedTail);
    expect(unconditional_later_type24_calls.addresses.empty() &&
           unconditional_later_type24_spawn->memory[0x0301] == 2 &&
           unconditional_later_type24_spawn->memory[0x0320] == 0xD0 &&
           unconditional_later_type24_spawn->memory[0x0108] == 0 &&
           unconditional_later_type24_spawn->memory[0x0118] ==
               inherited_projection_x &&
            unconditional_later_type24_spawn->memory[0x06E1] == 0x10);

    // The type-six post-projection gate leaves its script cursor in X.
    // A following reverse type-24 conversion now stays native, including
    // the scene controller and fixed return, without a register forecast.
    auto projectile_prefix = std::make_unique<TraceBus>(*later_type24_reverse_spawn);
    projectile_prefix->memory[0x0019] = 7;
    projectile_prefix->memory[0x0038] = 0x50;
    projectile_prefix->memory[0x06E0] = 0;
    projectile_prefix->memory[0x0301] = 2;
    projectile_prefix->memory[0x0310] = 0xC6;
    projectile_prefix->memory[0x0316] = 1;
    projectile_prefix->memory[0x0318] = 1;
    projectile_prefix->memory[0x0319] = 0;
    projectile_prefix->memory[0x031A] = 0x80;
    projectile_prefix->memory[0x031B] = 0x80;
    projectile_prefix->memory[0x031E] = 0;
    projectile_prefix->memory[0x0320] = 0xD8;
    projectile_prefix->memory[0x0326] = 1;
    projectile_prefix->memory[0x0328] = 1;
    projectile_prefix->memory[0x0329] = 0x80;
    projectile_prefix->memory[0x032A] = 0x80;
    projectile_prefix->memory[0x032B] = 0xC0;
    TraceCalls prefix_calls;
    auto prefix_controller = std::make_unique<SceneController>();
    prefix_controller->import_legacy_state(*projectile_prefix);
    expect(prefix_controller->advance_room_phase(*projectile_prefix,prefix_calls)==RoomPhaseResult::FixedTail);
    expect(prefix_calls.addresses.empty());
    expect(projectile_prefix->memory[0x0320]==0xD0);
    expect(projectile_prefix->memory[0x0118]==0 && projectile_prefix->memory[0x06E1]==0x10);

    auto projected_bank_six = std::make_unique<TraceBus>();
    projected_bank_six->memory[0x0014] = 3;
    projected_bank_six->memory[0x0019] = 0x28;
    projected_bank_six->memory[0x0038] = 1;
    projected_bank_six->memory[0x0035] = 1;
    projected_bank_six->memory[0x0301] = 1;
    projected_bank_six->memory[0x0310] = 0x52;
    projected_bank_six->memory[0x0316] = 1;
    projected_bank_six->memory[0x031A] = 0x45;
    projected_bank_six->memory[0x031B] = 0x50;
    projected_bank_six->memory[0x00FF] = 0x30;
    projected_bank_six->memory[0x0404] = 0xFF;
    projected_bank_six->memory[0x0600] = 0x60;
    rom.seekg(16 + 6 * 16384);
    rom.read(reinterpret_cast<char*>(projected_bank_six->memory.data() + 0x8000), 16384);
    expect(rom.gcount() == 16384);
    rom.seekg(16 + 7 * 16384);
    rom.read(reinterpret_cast<char*>(projected_bank_six->memory.data() + 0xC000), 16384);
    expect(rom.gcount() == 16384);
    TraceCalls projected_calls;
    auto projected_controller_storage = std::make_unique<SceneController>();
    SceneController& projected_controller = *projected_controller_storage;
    projected_controller.import_legacy_state(*projected_bank_six);
    expect(projected_controller.advance_room_phase(*projected_bank_six,
           projected_calls) == RoomPhaseResult::FixedTail);
    expect(projected_calls.addresses.empty() &&
           projected_bank_six->memory[0x0310] == 0xD2 &&
           projected_bank_six->memory[0x0301] == 1);

    auto transformed_bank_six = std::make_unique<TraceBus>();
    transformed_bank_six->memory[0x0014] = 3;
    transformed_bank_six->memory[0x0019] = 0x28;
    transformed_bank_six->memory[0x0038] = 1;
    transformed_bank_six->memory[0x0035] = 1;
    transformed_bank_six->memory[0x0301] = 1;
    transformed_bank_six->memory[0x0310] = 0xD8;
    transformed_bank_six->memory[0x0316] = 1;
    transformed_bank_six->memory[0x0319] = 0x80;
    transformed_bank_six->memory[0x031B] = 0xC0;
    transformed_bank_six->memory[0x00FF] = 0x30;
    transformed_bank_six->memory[0x0404] = 0xFF;
    transformed_bank_six->memory[0x0600] = 0x60;
    rom.seekg(16 + 6 * 16384);
    rom.read(reinterpret_cast<char*>(transformed_bank_six->memory.data() + 0x8000), 16384);
    expect(rom.gcount() == 16384);
    rom.seekg(16 + 7 * 16384);
    rom.read(reinterpret_cast<char*>(transformed_bank_six->memory.data() + 0xC000), 16384);
    expect(rom.gcount() == 16384);
    TraceCalls transformed_calls;
    auto transformed_controller_storage = std::make_unique<SceneController>();
    SceneController& transformed_controller = *transformed_controller_storage;
    transformed_controller.import_legacy_state(*transformed_bank_six);
    expect(transformed_controller.advance_room_phase(*transformed_bank_six,
           transformed_calls) == RoomPhaseResult::FixedTail);
    expect(transformed_calls.addresses.empty() &&
           transformed_bank_six->memory[0x06E1] == 0x10 &&
           transformed_bank_six->memory[0x0118] == 1);

    auto scripted_bank_six = std::make_unique<TraceBus>();
    scripted_bank_six->memory[0x0014] = 3;
    scripted_bank_six->memory[0x0019] = 0x28;
    scripted_bank_six->memory[0x0038] = 1;
    scripted_bank_six->memory[0x0035] = 1;
    scripted_bank_six->memory[0x0301] = 1;
    scripted_bank_six->memory[0x0310] = 0xC0;
    scripted_bank_six->memory[0x0316] = 1;
    scripted_bank_six->memory[0x0318] = 1;
    scripted_bank_six->memory[0x00FF] = 0x30;
    scripted_bank_six->memory[0x0404] = 0xFF;
    scripted_bank_six->memory[0x0600] = 0x60;
    rom.seekg(16 + 6 * 16384);
    rom.read(reinterpret_cast<char*>(scripted_bank_six->memory.data() + 0x8000), 16384);
    expect(rom.gcount() == 16384);
    rom.seekg(16 + 7 * 16384);
    rom.read(reinterpret_cast<char*>(scripted_bank_six->memory.data() + 0xC000), 16384);
    expect(rom.gcount() == 16384);
    TraceCalls scripted_calls;
    auto scripted_native_storage = std::make_unique<SceneController>();
    SceneController& scripted_native = *scripted_native_storage;
    scripted_native.import_legacy_state(*scripted_bank_six);
    expect(scripted_native.advance_room_phase(*scripted_bank_six,
           scripted_calls) == RoomPhaseResult::FixedTail);
    expect(scripted_calls.addresses.empty() && scripted_bank_six->memory[0x0302] >= 1);

    // ROM $9C55 returns before projectile creation on odd clock frames.
    // The already translated type-$16 handler can therefore complete the
    // whole native bank-six path without the $8010 callback on those frames.
    auto odd_projectile = std::make_unique<TraceBus>();
    odd_projectile->memory[0x0014] = 3;
    odd_projectile->memory[0x0019] = 0x28;
    odd_projectile->memory[0x0038] = 1;
    odd_projectile->memory[0x0035] = 1;
    odd_projectile->memory[0x00FF] = 0x30;
    odd_projectile->memory[0x0404] = 0xFF;
    odd_projectile->memory[0x0010] = 1;
    odd_projectile->memory[0x0301] = 1;
    odd_projectile->memory[0x0310] = 0xD6;
    odd_projectile->memory[0x0316] = 1;
    odd_projectile->memory[0x0318] = 1;
    odd_projectile->memory[0x0600] = 0x60;
    rom.seekg(16 + 6 * 16384);
    rom.read(reinterpret_cast<char*>(odd_projectile->memory.data() + 0x8000), 16384);
    expect(rom.gcount() == 16384);
    rom.seekg(16 + 7 * 16384);
    rom.read(reinterpret_cast<char*>(odd_projectile->memory.data() + 0xC000), 16384);
    expect(rom.gcount() == 16384);
    TraceCalls odd_calls;
    auto odd_controller_storage = std::make_unique<SceneController>();
    SceneController& odd_controller = *odd_controller_storage;
    odd_controller.import_legacy_state(*odd_projectile);
    expect(odd_controller.advance_room_phase(*odd_projectile, odd_calls) ==
           RoomPhaseResult::FixedTail);
    expect(odd_calls.addresses.empty());

    auto even_projectile = std::make_unique<TraceBus>();
    even_projectile->memory[0x0014] = 3;
    even_projectile->memory[0x0019] = 0x28;
    even_projectile->memory[0x0038] = 1;
    even_projectile->memory[0x0035] = 1;
    even_projectile->memory[0x00FF] = 0x30;
    even_projectile->memory[0x0404] = 0xFF;
    even_projectile->memory[0x0301] = 1;
    even_projectile->memory[0x0310] = 0xD6;
    even_projectile->memory[0x0316] = 1;
    even_projectile->memory[0x0318] = 1;
    even_projectile->memory[0x0600] = 0x60;
    rom.seekg(16 + 6 * 16384);
    rom.read(reinterpret_cast<char*>(even_projectile->memory.data() + 0x8000), 16384);
    expect(rom.gcount() == 16384);
    rom.seekg(16 + 7 * 16384);
    rom.read(reinterpret_cast<char*>(even_projectile->memory.data() + 0xC000), 16384);
    expect(rom.gcount() == 16384);
    TraceCalls even_calls;
    auto even_controller_storage = std::make_unique<SceneController>();
    SceneController& even_controller = *even_controller_storage;
    even_controller.import_legacy_state(*even_projectile);
    expect(even_controller.advance_room_phase(*even_projectile, even_calls) ==
           RoomPhaseResult::FixedTail);
    expect(even_calls.addresses.empty());

    for (std::uint8_t first_type : {
            std::uint8_t{0xC6}, std::uint8_t{0xCA}, std::uint8_t{0xCB},
            std::uint8_t{0xCC}, std::uint8_t{0xCE}, std::uint8_t{0xD1},
            std::uint8_t{0xD9}, std::uint8_t{0xDD}, std::uint8_t{0xDF},
            std::uint8_t{0xE3}}) {
        auto spawn_capable = std::make_unique<TraceBus>();
        spawn_capable->memory[0x0014] = 3;
        if (first_type == 0xDF)
            spawn_capable->memory[0x0010] = 0x0D;
        spawn_capable->memory[0x0019] = 0x28;
        spawn_capable->memory[0x0038] = 1;
        spawn_capable->memory[0x0035] = 1;
        spawn_capable->memory[0x0301] = 1;
        spawn_capable->memory[0x0310] = first_type;
        spawn_capable->memory[0x0316] = 1;
        spawn_capable->memory[0x0318] = 1;
        if (first_type == 0xCC) {
            // Existing inert record follows the clone-capable handler.
            spawn_capable->memory[0x0301] = 2;
            spawn_capable->memory[0x0320] = 0xFF;
            spawn_capable->memory[0x0326] = 1;
        }
        spawn_capable->memory[0x00FF] = 0x30;
        spawn_capable->memory[0x0404] = 0xFF;
        spawn_capable->memory[0x0600] = 0x60;
        rom.seekg(16 + 6 * 16384);
        rom.read(reinterpret_cast<char*>(spawn_capable->memory.data() + 0x8000), 16384);
        expect(rom.gcount() == 16384);
        rom.seekg(16 + 7 * 16384);
        rom.read(reinterpret_cast<char*>(spawn_capable->memory.data() + 0xC000), 16384);
        expect(rom.gcount() == 16384);
        TraceCalls spawn_capable_calls;
        auto spawn_capable_controller_storage = std::make_unique<SceneController>();
        SceneController& spawn_capable_controller = *spawn_capable_controller_storage;
        spawn_capable_controller.import_legacy_state(*spawn_capable);
        expect(spawn_capable_controller.advance_room_phase(*spawn_capable,
               spawn_capable_calls) == RoomPhaseResult::FixedTail);
        expect(spawn_capable_calls.addresses.empty());
    }

    auto paired_bank_six = std::make_unique<TraceBus>();
    paired_bank_six->memory[0x0014] = 3;
    paired_bank_six->memory[0x0019] = 0x28;
    paired_bank_six->memory[0x0038] = 1;
    paired_bank_six->memory[0x0035] = 1;
    paired_bank_six->memory[0x0301] = 2;
    paired_bank_six->memory[0x0310] = 0xC0; // $890F scripted handler.
    paired_bank_six->memory[0x0316] = 1;
    paired_bank_six->memory[0x0318] = 1;
    paired_bank_six->memory[0x0320] = 0x52; // $9C1E projection handler.
    paired_bank_six->memory[0x0326] = 1;
    paired_bank_six->memory[0x032A] = 0x45;
    paired_bank_six->memory[0x032B] = 0x50;
    paired_bank_six->memory[0x00FF] = 0x30;
    paired_bank_six->memory[0x0404] = 0xFF;
    paired_bank_six->memory[0x0600] = 0x60;
    rom.seekg(16 + 6 * 16384);
    rom.read(reinterpret_cast<char*>(paired_bank_six->memory.data() + 0x8000), 16384);
    expect(rom.gcount() == 16384);
    rom.seekg(16 + 7 * 16384);
    rom.read(reinterpret_cast<char*>(paired_bank_six->memory.data() + 0xC000), 16384);
    expect(rom.gcount() == 16384);
    auto later_type24_bank_six = std::make_unique<TraceBus>(*paired_bank_six);
    TraceCalls paired_calls;
    auto paired_controller_storage = std::make_unique<SceneController>();
    SceneController& paired_controller = *paired_controller_storage;
    paired_controller.import_legacy_state(*paired_bank_six);
    expect(paired_controller.advance_room_phase(*paired_bank_six,
           paired_calls) == RoomPhaseResult::FixedTail);
    expect(paired_calls.addresses.empty() && paired_bank_six->memory[0x00FB] == 0);

    later_type24_bank_six->memory[0x0310] = 0x52;
    later_type24_bank_six->memory[0x031A] = 0x40;
    later_type24_bank_six->memory[0x031B] = 0x45;
    later_type24_bank_six->memory[0x0320] = 0xD8;
    later_type24_bank_six->memory[0x0328] = 1;
    later_type24_bank_six->memory[0x0329] = 0;
    later_type24_bank_six->memory[0x032A] = 0x42;
    later_type24_bank_six->memory[0x032B] = 0x42;
    TraceCalls later_type24_calls;
    auto later_type24_controller_storage = std::make_unique<SceneController>();
    SceneController& later_type24_controller = *later_type24_controller_storage;
    later_type24_controller.import_legacy_state(*later_type24_bank_six);
    expect(later_type24_controller.advance_room_phase(*later_type24_bank_six,
           later_type24_calls) == RoomPhaseResult::FixedTail);
    expect(later_type24_calls.addresses.empty() &&
           later_type24_bank_six->memory[0x0301] == 2 &&
           later_type24_bank_six->memory[0x0320] == 0xD8);

    TraceBus ppu_palette = prepared(3);
    ppu_palette.memory[0x0035] = 0;
    ppu_palette.memory[0x0421] = 4;
    ppu_palette.memory[0x0036] = 7;
    ppu_palette.memory[0x003C] = 1;
    ppu_palette.memory[0x003A] = 1;
    ppu_palette.memory[0x010D] = 1;
    TraceCalls ppu_palette_calls;
    auto ppu_palette_controller_storage = std::make_unique<SceneController>();
    SceneController& ppu_palette_controller = *ppu_palette_controller_storage;
    ppu_palette_controller.import_legacy_state(ppu_palette);
    expect(ppu_palette_controller.advance_room_phase(ppu_palette,
           ppu_palette_calls) == RoomPhaseResult::Unsupported);
    // This isolated phase body lacks a real incoming X. It stops before
    // the player/actor stages; complete interrupt entries supply context
    // and preflight the whole frame before production effects.
    expect(ppu_palette_calls.addresses.empty());
    expect(ppu_palette.memory[0x0036] == 7 && ppu_palette.memory[0x0033] == 0);

    TraceBus ppu_with_x = prepared(3);
    ppu_with_x.memory[0x0035] = 0;
    ppu_with_x.memory[0x0421] = 4;
    ppu_with_x.memory[0x0036] = 7;
    ppu_with_x.memory[0x003C] = 1;
    ppu_with_x.memory[0x003A] = 1;
    ppu_with_x.memory[0x010D] = 1;
    ppu_with_x.memory[0x0238] = 0x40;
    ppu_with_x.memory[0x023B] = 0x70;
    ppu_with_x.observed_cpu_x = 8;
    std::ifstream ppu_rom(argv[1], std::ios::binary);
    ppu_rom.seekg(16 + 0x1E * 4096);
    ppu_rom.read(reinterpret_cast<char*>(ppu_with_x.memory.data() + 0xE000),
                 4096);
    expect(ppu_rom.gcount() == 4096);
    TraceCalls ppu_with_x_calls;
    auto ppu_with_x_controller_storage = std::make_unique<SceneController>();
    SceneController& ppu_with_x_controller = *ppu_with_x_controller_storage;
    ppu_with_x_controller.import_legacy_state(ppu_with_x);
    expect(ppu_with_x_controller.advance_room_phase(ppu_with_x,
           ppu_with_x_calls) == RoomPhaseResult::Unsupported);
    expect(ppu_with_x_calls.addresses.empty());
    expect(ppu_with_x.memory[0x0036] == 8 &&
           ppu_with_x_controller.room_palette().state().cpu_x_known &&
           ppu_with_x_controller.room_palette().state().cpu_x_after == 8);

    TraceBus directional = prepared(3);
    directional.memory[0x0035] = 0;
    directional.memory[0x0013] = 1;
    directional.memory[0x0032] = 0;
    directional.memory[0x0019] = 8;
    directional.memory[0x010B] = 0x40;
    directional.memory[0x023B] = 0x20;
    // $CE7E must use the fixed-bank table after $CDE0 decrements $19 to 7.
    std::ifstream scroll_table(argv[1], std::ios::binary);
    expect(static_cast<bool>(scroll_table));
    scroll_table.seekg(16 + 0x1C * 4096 + 0xE9A);
    scroll_table.read(reinterpret_cast<char*>(&directional.memory[0xCE9A]), 64);
    expect(scroll_table.gcount() == 64);
    scroll_table.seekg(16 + 0x1E * 4096);
    scroll_table.read(reinterpret_cast<char*>(&directional.memory[0xE000]), 4096);
    expect(scroll_table.gcount() == 4096);
    DirectionalCalls directional_calls;
    auto directional_controller_storage = std::make_unique<SceneController>();
    SceneController& directional_controller = *directional_controller_storage;
    directional_controller.import_legacy_state(directional);
    expect(directional_controller.advance_room_phase(directional,
           directional_calls) == RoomPhaseResult::Unsupported);
    expect(directional_calls.addresses.empty());
    expect(directional.memory[0x0019] == 7 && directional.memory[0x0015] == 1);
    expect(directional.memory[0x001C] == 0 && directional.memory[0x001D] == 0x20 &&
           directional.memory[0x001E] == 0xC0 && directional.memory[0x001F] == 0x23);
    expect(directional_controller.room_palette().state().row_address_high == 0x20 &&
           directional_controller.room_palette().state().attribute_address_low == 0xC0);
    expect(directional.memory[0x023B] == 0x20 &&
           directional_controller.sprites().state().sprites[0].x == 0x20);

    check_fixed_tail(6, {});
    check_fixed_tail(7, {});

    TraceBus ordinary_handoff = prepared(7);
    ordinary_handoff.memory[0x0028] = 1;
    ordinary_handoff.memory[0x0029] = 0x21;
    TraceCalls ordinary_calls;
    auto ordinary_controller_storage = std::make_unique<SceneController>();
    SceneController& ordinary_controller = *ordinary_controller_storage;
    ordinary_controller.import_legacy_state(ordinary_handoff);
    ordinary_controller.advance_room_phase(ordinary_handoff, ordinary_calls);
    expect(ordinary_calls.addresses.empty());
    expect(ordinary_controller.phase() == GameplayPhase::Setup);
    expect(ordinary_controller.rooms().state().active_room == 0x21);
    expect(ordinary_handoff.memory[0x0014] == 0 &&
           ordinary_handoff.memory[0x0017] == 0x21 &&
           ordinary_handoff.memory[0x0028] == 1);

    TraceBus special_handoff = prepared(7);
    special_handoff.memory[0x0028] = 1;
    special_handoff.memory[0x0029] = 0x50;
    special_handoff.memory[0xDC2E] = fixed_d[0xC2E];
    TraceCalls special_calls;
    auto special_controller_storage = std::make_unique<SceneController>();
    SceneController& special_controller = *special_controller_storage;
    special_controller.import_legacy_state(special_handoff);
    special_controller.advance_room_phase(special_handoff, special_calls);
    for (std::uint16_t address : special_calls.addresses)
        expect(address != 0xDE15 && address != 0xDBD5);
    expect(special_handoff.memory[0x0035] == 2);

    TraceBus formation_complete = prepared(7);
    formation_complete.memory[0x0028] = 1;
    formation_complete.memory[0x0029] = 0x50;
    formation_complete.memory[0x0035] = 0x4F;
    formation_complete.memory[0xDC2E] = fixed_d[0xC2E];
    TraceCalls formation_complete_calls;
    auto formation_complete_controller_storage = std::make_unique<SceneController>();
    SceneController& formation_complete_controller = *formation_complete_controller_storage;
    formation_complete_controller.import_legacy_state(formation_complete);
    formation_complete_controller.advance_room_phase(formation_complete,
                                                     formation_complete_calls);
    for (std::uint16_t address : formation_complete_calls.addresses)
        expect(address != 0xDE15 && address != 0xDBD5);
    expect(formation_complete.memory[0x0017] == 0x50 &&
           formation_complete.memory[0x0014] == 0x10 &&
           formation_complete.memory[0x0035] == 0 &&
           formation_complete.memory[0x00FB] == 2);

    TraceBus special_zero = prepared(7);
    special_zero.memory[0x0028] = 1;
    special_zero.memory[0x0029] = 0x51;
    special_zero.memory[0xDC2F] = fixed_d[0xC2F];
    for (std::uint16_t address = 0xDCC4; address < 0xDCDF; ++address)
        special_zero.memory[address] = fixed_d[address - 0xD000];
    TraceCalls special_zero_calls;
    auto special_zero_controller_storage = std::make_unique<SceneController>();
    SceneController& special_zero_controller = *special_zero_controller_storage;
    special_zero_controller.import_legacy_state(special_zero);
    special_zero_controller.advance_room_phase(special_zero, special_zero_calls);
    for (std::uint16_t address : special_zero_calls.addresses)
        expect(address != 0xDC48 && address != 0xDBD5);
    expect(special_zero.memory[0x0035] == 2);

    TraceBus special_complete = prepared(7);
    special_complete.memory[0x0028] = 1;
    special_complete.memory[0x0029] = 0x51;
    special_complete.memory[0x0035] = 0x3F;
    special_complete.memory[0xDC2F] = fixed_d[0xC2F];
    TraceCalls special_complete_calls;
    auto special_complete_controller_storage = std::make_unique<SceneController>();
    SceneController& special_complete_controller = *special_complete_controller_storage;
    special_complete_controller.import_legacy_state(special_complete);
    special_complete_controller.advance_room_phase(special_complete,
                                                    special_complete_calls);
    for (std::uint16_t address : special_complete_calls.addresses)
        expect(address != 0xDC48 && address != 0xDBD5);
    expect(special_complete.memory[0x0017] == 0x51 &&
           special_complete.memory[0x0014] == 0x10 &&
           special_complete.memory[0x0035] == 0 &&
           special_complete.memory[0x00FB] == 2);

    TraceBus special_final = prepared(7);
    special_final.memory[0x0028] = 1;
    special_final.memory[0x0029] = 0x77;
    TraceCalls special_final_calls;
    auto special_final_controller_storage = std::make_unique<SceneController>();
    SceneController& special_final_controller = *special_final_controller_storage;
    special_final_controller.import_legacy_state(special_final);
    special_final_controller.advance_room_phase(special_final, special_final_calls);
    for (std::uint16_t address : special_final_calls.addresses)
        expect(address != 0xDED0 && address != 0xDBD5);
    expect(special_final.memory[0x0035] == 2);

    TraceBus exit_complete = prepared(7);
    exit_complete.memory[0x0028] = 1;
    exit_complete.memory[0x0029] = 0x77;
    exit_complete.memory[0x0035] = 0x7F;
    exit_complete.memory[0x001B] = 1;
    exit_complete.memory[0x0139] = 0xF1;
    TraceCalls exit_complete_calls;
    auto exit_controller_storage = std::make_unique<SceneController>();
    SceneController& exit_controller = *exit_controller_storage;
    exit_controller.import_legacy_state(exit_complete);
    exit_controller.advance_room_phase(exit_complete, exit_complete_calls);
    for (std::uint16_t address : exit_complete_calls.addresses)
        expect(address != 0xDED0 && address != 0xDBD5);
    expect(exit_complete.memory[0x0014] == 0 &&
           exit_complete.memory[0x001B] == 0 &&
           exit_complete.memory[0x0035] == 0 &&
           exit_complete.memory[0x0139] == 0 &&
           exit_complete.memory[0x0029] == 0x1F);
    expect(exit_controller.phase() == GameplayPhase::Setup);
    expect(exit_controller.rooms().state().pending_room == 0x1F);

    TraceBus bank_two_handoff = prepared(7);
    bank_two_handoff.memory[0x0028] = 1;
    bank_two_handoff.memory[0x0029] = 0x69;
    bank_two_handoff.memory[0x0035] = 0x33;
    TraceCalls bank_two_calls;
    auto bank_two_controller_storage = std::make_unique<SceneController>();
    SceneController& bank_two_controller = *bank_two_controller_storage;
    bank_two_controller.import_legacy_state(bank_two_handoff);
    bank_two_controller.advance_room_phase(bank_two_handoff, bank_two_calls);
    expect(bank_two_calls.addresses.empty());
    expect(bank_two_controller.phase() == GameplayPhase::SpecialRoomHandoff);
    expect(bank_two_controller.rooms().state().active_room == 0x69);
    expect(bank_two_handoff.memory[0x0017] == 0x69 &&
           bank_two_handoff.memory[0x0014] == 0x10 &&
           bank_two_handoff.memory[0x0035] == 0 &&
           bank_two_handoff.memory[0x00FB] == 2);

    TraceBus bank_four_handoff = prepared(7);
    bank_four_handoff.memory[0x0028] = 1;
    bank_four_handoff.memory[0x0029] = 0x78;
    bank_four_handoff.memory[0x002A] = 7;
    bank_four_handoff.memory[0x0502] = 0x55;
    TraceCalls bank_four_calls;
    auto bank_four_controller_storage = std::make_unique<SceneController>();
    SceneController& bank_four_controller = *bank_four_controller_storage;
    bank_four_controller.import_legacy_state(bank_four_handoff);
    bank_four_controller.advance_room_phase(bank_four_handoff, bank_four_calls);
    expect(bank_four_calls.addresses.empty());
    expect(bank_four_handoff.memory[0x0500] == 7 &&
           bank_four_handoff.memory[0x0501] == 0 &&
           bank_four_handoff.memory[0x0502] == 0 &&
           bank_four_handoff.memory[0x00FB] == 4);
    expect(bank_four_controller.snapshot().opening.bank_four_scene == 0);
    auto bank_four_restored_storage = std::make_unique<SceneController>();
    SceneController& bank_four_restored = *bank_four_restored_storage;
    bank_four_restored.restore(bank_four_controller.snapshot());
    TraceBus bank_four_copy;
    bank_four_restored.export_legacy_state(bank_four_copy);
    expect(bank_four_copy.memory[0x0500] == 7 &&
           bank_four_copy.memory[0x0501] == 0 &&
           bank_four_copy.memory[0x0502] == 0 &&
           bank_four_copy.memory[0x00FB] == 4);

    TraceBus bank_five_handoff = prepared(7);
    bank_five_handoff.memory[0x0028] = 1;
    bank_five_handoff.memory[0x0029] = 0x90;
    bank_five_handoff.memory[0x0501] = 0x55;
    bank_five_handoff.memory[0x0502] = 0x66;
    TraceCalls bank_five_calls;
    auto bank_five_controller_storage = std::make_unique<SceneController>();
    SceneController& bank_five_controller = *bank_five_controller_storage;
    bank_five_controller.import_legacy_state(bank_five_handoff);
    bank_five_controller.advance_room_phase(bank_five_handoff, bank_five_calls);
    expect(bank_five_calls.addresses.empty());
    expect(bank_five_handoff.memory[0x0500] == 1 &&
           bank_five_handoff.memory[0x0501] == 0x55 &&
           bank_five_handoff.memory[0x0502] == 0x66 &&
           bank_five_handoff.memory[0x00FB] == 5);

    TraceBus selected = prepared(7);
    selected.memory[0x0030] = 1;
    selected.memory[0x0017] = 0;
    selected.memory[0x0100] = 0;
    selected.memory[0xF6EC] = 0x0C;
    selected.memory[0xF6ED] = 0xF7;
    selected.memory[0xF70C] = 0;
    selected.memory[0xF70D] = 1;
    selected.memory[0xF77D] = 0;
    for (unsigned i = 0; i < 32; ++i)
        selected.memory[0xD533 + i] = static_cast<std::uint8_t>(0x40 + i);
    TraceCalls selected_calls;
    auto selected_controller_storage = std::make_unique<SceneController>();
    SceneController& selected_controller = *selected_controller_storage;
    selected_controller.import_legacy_state(selected);
    expect(selected_controller.advance_room_phase(selected, selected_calls) ==
           RoomPhaseResult::FixedTail);
    expect(selected_calls.addresses.empty());
    expect(selected.memory[0x0030] == 2 && selected.memory[0x0036] == 3);
    expect(selected.memory[0x02C0] == 0x40 && selected.memory[0x02DF] == 0x5F);
    expect(selected_controller.snapshot().encounter.scene_visual_sprites[0].y == 0x40);

    TraceBus visual = prepared(7);
    visual.memory[0x0030] = 2;
    visual.memory[0x0010] = 2;
    visual.memory[0x02C1] = 0x02;
    visual.memory[0x02C3] = 0x90;
    TraceCalls visual_calls;
    auto visual_controller_storage = std::make_unique<SceneController>();
    SceneController& visual_controller = *visual_controller_storage;
    visual_controller.import_legacy_state(visual);
    expect(visual_controller.advance_room_phase(visual, visual_calls) ==
           RoomPhaseResult::FixedTail);
    expect(visual_calls.addresses.empty());
    expect(visual.memory[0x02C3] == 0x8F && visual.memory[0x02C1] == 0x12);

    TraceBus encounter_scene = prepared(7);
    encounter_scene.memory[0x0030] = 3;
    encounter_scene.memory[0x0036] = 3;
    encounter_scene.memory[0xF77E] = 0x2A;
    TraceCalls encounter_calls;
    auto encounter_controller_storage = std::make_unique<SceneController>();
    SceneController& encounter_controller = *encounter_controller_storage;
    encounter_controller.import_legacy_state(encounter_scene);
    expect(encounter_controller.advance_room_phase(encounter_scene, encounter_calls) ==
           RoomPhaseResult::FixedTail);
    expect(encounter_scene.memory[0x0030] == 4);
    expect(encounter_scene.memory[0x0400] == 0x2A);
    expect(encounter_scene.memory[0x0402] == 2);
    for (std::uint16_t address : encounter_calls.addresses)
        expect(address != 0xD32D);

    TraceBus completed_scene = prepared(7);
    completed_scene.memory[0x0030] = 8;
    completed_scene.memory[0x0036] = 0x09;
    completed_scene.memory[0xF783] = 0xC0;
    TraceCalls completion_calls;
    auto completion_controller_storage = std::make_unique<SceneController>();
    SceneController& completion_controller = *completion_controller_storage;
    completion_controller.import_legacy_state(completed_scene);
    expect(completion_controller.advance_room_phase(completed_scene, completion_calls) ==
           RoomPhaseResult::FixedTail);
    expect(completion_calls.addresses.empty());
    expect(completed_scene.memory[0x0029] == 9 && completed_scene.memory[0x0028] == 1);
    expect(completed_scene.memory[0x0100] == 1);
    expect(completed_scene.memory[0x0238] == 0xA1 && completed_scene.memory[0x023B] == 0x10);

    TraceBus cinematic = prepared(6);
    cinematic.memory[0x0029] = 0x30;
    TraceCalls cinematic_calls;
    auto cinematic_controller_storage = std::make_unique<SceneController>();
    SceneController& cinematic_controller = *cinematic_controller_storage;
    cinematic_controller.import_legacy_state(cinematic);
    cinematic_controller.advance_room_phase(cinematic, cinematic_calls);
    const SceneSnapshot cinematic_state = cinematic_controller.snapshot();
    expect(cinematic_state.cinematic.sequence_frame == 0x31);
    expect(cinematic_state.cinematic.screen_position == 0x0B);
    auto cinematic_restored_storage = std::make_unique<SceneController>();
    SceneController& cinematic_restored = *cinematic_restored_storage;
    cinematic_restored.restore(cinematic_state);
    auto cinematic_copy = std::make_unique<TraceBus>();
    cinematic_restored.export_legacy_state(*cinematic_copy);
    expect(cinematic_copy->memory[0x0029] == 0x31 &&
           cinematic_copy->memory[0x0038] == 0x0B);

    TraceBus ppu = prepared(7);
    ppu.memory[0x0421] = 4;
    TraceCalls calls;
    auto controller_storage = std::make_unique<SceneController>();
    SceneController& controller = *controller_storage;
    controller.import_legacy_state(ppu);
    expect(controller.advance_room_phase(ppu, calls) == RoomPhaseResult::FixedTail);
    expect(calls.addresses.empty());
    expect(controller.encounters().state().transition_text_delay == 1);
    expect(ppu.prg_serial_writes.size() == 20 && ppu.memory[0x00FB] == 0);

    TraceBus transition = prepared(7);
    transition.memory[0x0030] = 4; // Skip the phase-seven palette branch.
    transition.memory[0x0019] = 0x20;
    transition.memory[0xDB81] = 0x00; transition.memory[0xDB82] = 0xD1;
    transition.memory[0xD100] = 0; transition.memory[0xD101] = 0x20;
    transition.memory[0xD102] = 0; transition.memory[0xD103] = 2;
    TraceCalls event_calls;
    auto transition_controller_storage = std::make_unique<SceneController>();
    SceneController& transition_controller = *transition_controller_storage;
    transition_controller.import_legacy_state(transition);
    transition_controller.advance_room_phase(transition, event_calls);
    expect(event_calls.addresses.empty());
    expect(transition.memory[0x0030] == 8 && transition.memory[0x0031] == 0);
    const SceneSnapshot state = transition_controller.snapshot();
    expect(state.encounter.route == BankThreeRoute::NametableTransition);
    expect(state.encounter.ppu_transition_state == 0);
    expect(state.encounter.prg_bank_shadow == 3 && state.encounter.first_scroll_shadow == 0x20);
    expect(transition.memory[0x0402] == 1 && transition.memory[0x00FD] == 0x20);
    auto restored_storage = std::make_unique<SceneController>();
    SceneController& restored = *restored_storage;
    restored.restore(state);
    auto copy = std::make_unique<TraceBus>();
    restored.export_legacy_state(*copy);
    expect(copy->memory[0x0402] == 1 && copy->memory[0x00FB] == 3);
    expect(copy->memory[0x0404] == 2 && copy->memory[0x0421] == 0);

    TraceBus scripted = prepared(7);
    scripted.memory[0x0036] = 2;
    scripted.memory[0xF77D] = 0x2A;
    auto scripted_controller_storage = std::make_unique<SceneController>();
    SceneController& scripted_controller = *scripted_controller_storage;
    scripted_controller.import_legacy_state(scripted);
    scripted_controller.begin_phase_seven_encounter(scripted);
    const SceneSnapshot script_state = scripted_controller.snapshot();
    expect(script_state.encounter.encounter_id == 0x2A);
    expect(script_state.encounter.route == BankThreeRoute::Encounter);
    expect(script_state.encounter.object_address == 0x028C);
    expect(script_state.encounter.frame_stage == 0 && script_state.encounter.scene_step == 1);
    expect(scripted.memory[0x0400] == 0x2A && scripted.memory[0x00FB] == 3);
    expect(scripted.prg_serial_writes.size() == 5);

    TraceCalls bank_three_calls;
    // This fixture supplies synthetic RAM only, not the complete mapped ROM.
    scripted_controller.advance_bank_three_frame_unchecked(scripted, bank_three_calls);
    const SceneSnapshot entered = scripted_controller.snapshot();
    expect(entered.encounter.frame_stage == 1);
    expect(entered.encounter.stage_countdown == 0x10);
    expect(bank_three_calls.addresses.empty());
    auto resumed_storage = std::make_unique<SceneController>();
    SceneController& resumed = *resumed_storage;
    resumed.restore(entered);
    auto resumed_ram = std::make_unique<TraceBus>();
    resumed.export_legacy_state(*resumed_ram);
    expect(resumed_ram->memory[0x0410] == 1 && resumed_ram->memory[0x0411] == 0x10);
    expect(resumed_ram->memory[0x0400] == 0x2A && resumed_ram->memory[0x0402] == 2);

    TraceBus cursor = prepared(7);
    cursor.memory[0x0421] = 3;
    cursor.memory[0x82CE] = 0x9C;
    cursor.memory[0x82CF] = 0x81;
    EncounterManager nametable;
    nametable.import_legacy_state(cursor);
    expect(nametable.ppu_state_target(cursor) == 0x819C);
    nametable.initialize_ppu_cursor(cursor, 0xE8);
    expect(cursor.memory[0x0425] == nametable.state().ppu_cursor);
    expect(cursor.memory[0x042D] == nametable.state().ppu_cursor_base);
    expect(cursor.memory[0x042E] == nametable.state().ppu_attribute_index);

    // Every entry/stage byte now owned by EncounterManager survives the
    // typed snapshot and legacy RAM bridge, including mid-script substates.
    TraceBus mid_script = prepared(3);
    constexpr std::uint16_t entry_bytes[] = {
        0x0030, 0x0036, 0x0056, 0x0057, 0x0058, 0x0059, 0x005C, 0x005D,
        0x006A, 0x006B, 0x006C, 0x006D, 0x006E, 0x006F,
        0x0070, 0x0071, 0x00FB, 0x00FD, 0x0015,
        0x0113, 0x0300, 0x0301, 0x0400, 0x0402, 0x0403, 0x0404,
        0x0408, 0x0409, 0x040A, 0x040B, 0x040C,
        0x0410, 0x0411, 0x0412, 0x0413, 0x0414, 0x0415, 0x0416,
        0x0417, 0x0418, 0x0419, 0x041B, 0x041C, 0x041D, 0x041E, 0x041F,
        0x0421, 0x0422, 0x0423, 0x0425, 0x0426, 0x0427, 0x042D, 0x042E
    };
    for (std::size_t i = 0; i < sizeof(entry_bytes) / sizeof(entry_bytes[0]); ++i)
        mid_script.memory[entry_bytes[i]] = static_cast<std::uint8_t>(i + 1);
    auto mid_controller_storage = std::make_unique<SceneController>();
    SceneController& mid_controller = *mid_controller_storage;
    mid_controller.import_legacy_state(mid_script);
    auto mid_restored_storage = std::make_unique<SceneController>();
    SceneController& mid_restored = *mid_restored_storage;
    mid_restored.restore(mid_controller.snapshot());
    auto mid_copy = std::make_unique<TraceBus>();
    mid_restored.export_legacy_state(*mid_copy);
    for (std::uint16_t address : entry_bytes)
        expect(mid_copy->memory[address] == mid_script.memory[address]);
}
