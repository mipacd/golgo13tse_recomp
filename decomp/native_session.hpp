#pragma once

#include "scene_controller.hpp"

#include <cstdint>
#include <optional>

namespace golgo13::decomp {

class NativeMachine;
class NativeStartup;
class NativeMemoryBus;

// Host execution context, separate from the game's RAM counters. Only X
// is live input to the semantic interrupt interface. Other CPU registers,
// PPU/APU state, mapper latches and unowned RAM belong to the supplied bus.
struct NativeExecutionState {
    bool initialized = false;
    std::uint8_t cpu_x = 0;
    std::uint64_t completed_interrupts = 0;
    bool faulted = false;
    bool operator==(const NativeExecutionState& other) const noexcept {
        return initialized == other.initialized && cpu_x == other.cpu_x &&
            completed_interrupts == other.completed_interrupts && faulted == other.faulted;
    }
};

struct NativeSessionSnapshot {
    NativeExecutionState execution{};
    SceneSnapshot scene{};
};

enum class NativeStepStatus : std::uint8_t { Advanced, NotStarted, Unsupported };

struct NativeStepResult {
    NativeStepStatus status = NativeStepStatus::NotStarted;
    std::optional<NativeInterruptResult> interrupt;
};

// Standard C++17 orchestration for a native host. No CPU interpreter,
// address callback, renderer, audio device or platform event loop is owned
// here. The host delivers interrupts and implements the BootBus hardware.
class NativeSession {
public:
    const SceneController& scene() const noexcept { return scene_; }
    const NativeExecutionState& execution() const noexcept { return execution_; }
    ResetResult power_on(BootBus& bus);
    bool prepare_act_choice(BootBus& bus,std::uint8_t room);
    bool prepare_maze_entry(BootBus& bus,std::uint8_t selector);
    bool finish_act_choice(BootBus& bus,ActStartRequest request,const MazeWorld* world=nullptr);
    void seed_protected_resources(BootBus& bus) {scene_.seed_protected_resources(bus);}
    void clear_enemy_damage() noexcept {scene_.clear_enemy_damage();}
    void configure_maze_turn_audio(bool enabled) noexcept {scene_.configure_maze_turn_audio(enabled);}
    void configure_remember_maze_walls(bool enabled) noexcept {scene_.configure_remember_maze_walls(enabled);}
    // Import a completed cycle-timed startup through a read-only RAM view.
    // This does not assign CPU cycles to semantic imports or run a frame.
    bool adopt_startup(const NativeMachine& machine, const NativeStartup& startup);
    // The caller has already restored bus memory/hardware and knows actual X.
    // This is an adoption boundary, not an FCEUX file loader or mode guess.
    void adopt_machine_state(BootBus& bus, std::uint8_t incoming_cpu_x,
                              std::uint64_t completed_interrupts = 0);
    NativeStepResult advance_interrupt(BootBus& bus, InputSource* input = nullptr,
                                       PausePeripheralSource* peripheral = nullptr);
    // Exclusive native owner: no outer speculative frame execution. An
    // unsupported/throwing frame faults this session until reset or restore.
    // The partial state must not be presented, saved or executed again.
    NativeStepResult advance_owned_interrupt(BootBus& bus, InputSource* input = nullptr,
                                             PausePeripheralSource* peripheral = nullptr);
    // Bind the immutable incoming context directly when this session owns the
    // native memory adapter. Other bus implementations retain the generic path.
    NativeStepResult advance_owned_interrupt(NativeMemoryBus& bus, InputSource* input = nullptr,
        PausePeripheralSource* peripheral = nullptr);
    NativeSessionSnapshot snapshot() const noexcept;
    // Restore matching bus/hardware state separately. Encode snapshot fields
    // in a versioned format; raw C++ object bytes are not a portable save.
    void restore(const NativeSessionSnapshot& snapshot) noexcept;

private:
    SceneController scene_{};
    NativeExecutionState execution_{};
};

} // namespace golgo13::decomp
