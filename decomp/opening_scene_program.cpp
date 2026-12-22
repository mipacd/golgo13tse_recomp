#include "opening_engine.hpp"

namespace golgo13::decomp {

std::optional<SceneProgramResult> OpeningEngineManager::advance_scene_ram_program(
    BootBus& bus, SceneProgramExecutor& executor) {
    const auto result=executor.execute(bus);
    if (result) import_legacy_state(bus);
    return result;
}

namespace {
namespace ram {
constexpr std::uint16_t prg_bank_shadow=0x00FB;
constexpr std::uint16_t scene_timer=0x0541;
constexpr std::uint16_t mode=0x0600;
constexpr std::uint16_t gameplay_phase=0x0014;
}
}

InputFrame OpeningEngineManager::begin_scene_ram_program(BootBus& bus) {
    const InputFrame saved_input{bus.read(0x010B), bus.read(0x010C), bus.read(0x010D)};
    bus.write(0x010B, 0);
    bus.write(0x010C, 0);
    bus.write(0x010D, 0);
    state_.prg_bank_shadow = 0;
    bus.write(ram::prg_bank_shadow, 0);
    write_mmc1_prg_bank(bus, 0);
    return saved_input;
}

void OpeningEngineManager::finish_scene_ram_program(BootBus& bus, const InputFrame& saved_input) {
    // The gameplay interrupt can change shared RAM and the mapper shadow.
    // Reconcile before restoring bank five and advancing this opening state.
    import_legacy_state(bus);
    state_.prg_bank_shadow = 5;
    bus.write(ram::prg_bank_shadow, 5);
    write_mmc1_prg_bank(bus, 5);
    state_.scene_timer = static_cast<std::uint16_t>(
        (state_.scene_timer & 0xFF00) |
        static_cast<std::uint8_t>(state_.scene_timer - 1));
    bus.write(ram::scene_timer,
              static_cast<std::uint8_t>(state_.scene_timer));
    if ((state_.scene_timer & 0xFF) == 0) {
        state_.scene_timer = static_cast<std::uint16_t>(
            state_.scene_timer - 0x100);
        bus.write(ram::scene_timer + 1,
                  static_cast<std::uint8_t>(state_.scene_timer >> 8));
        if ((state_.scene_timer >> 8) == 0) {
            state_.mode = 0;
            state_.gameplay_phase = 0x40;
            bus.write(ram::mode, state_.mode);
            bus.write(ram::gameplay_phase, state_.gameplay_phase);
        }
    }
    // $8973 enters with X=$E0, hiding the last eight OAM sprite slots.
    for (std::uint16_t offset = 0xE0; offset < 0x100; ++offset) {
        state_.opening_oam[offset] = 0xF0;
        bus.write(static_cast<std::uint16_t>(0x0200 + offset), 0xF0);
    }
    bus.write(0x010D, saved_input.player_one_pressed);
    bus.write(0x010C, saved_input.player_two_held);
    bus.write(0x010B, saved_input.player_one_held);
}

} // namespace golgo13::decomp
