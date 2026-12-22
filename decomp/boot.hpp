#pragma once

#include <cstdint>
#include <optional>
#include "scene_display.hpp"
#include "gameplay_rules.hpp"
#include "gameplay_events.hpp"
#include "game_viewport.hpp"
#include "audio_events.hpp"

namespace golgo13::decomp {

class MazeEventCatalog;
class MazeWorld;
class MazeTransitionCatalog;
class MazeScenario;
class SceneEffectAssets;
class RoomAssets;
class RoomTileAssets;
class PanoramaAssets;
class ActorSpawnAssets;
class ActorHitboxAssets;

// Checked callers require admission before effects; an exclusive native owner
// stops on partial failure and cannot retry, save or publish that update.
enum class ExecutionContract : std::uint8_t { AtomicAdmission, ExclusiveUpdate };

// Immutable caller context for one semantic interrupt, not a CPU emulator.
struct InterruptCpuContext {std::uint8_t cpu_x=0;};

// Semantic interface for the fixed-bank routines. This is intended for
// analysis and gradual replacement of instruction-level generated code.
// The playable cycle runner still uses NESRecomp's exact bus timing.
struct BootBus {
    virtual ~BootBus() = default;
    virtual ExecutionContract execution_contract() const noexcept {return ExecutionContract::AtomicAdmission;}
    virtual GameplayRules gameplay_rules() const noexcept {return {};}
    virtual ActorViewport actor_viewport(std::uint8_t, std::uint8_t, std::uint16_t) const noexcept {return {};}
    virtual const ActorSpawnAssets* actor_spawn_assets() const noexcept {return nullptr;}
    virtual const ActorHitboxAssets* actor_hitbox_assets() const noexcept {return nullptr;}
    // Optional immutable semantic room data. Compatibility adapters keep the
    // original table reader; native assets own the decoded catalog.
    virtual const MazeEventCatalog* maze_event_catalog() const noexcept {return nullptr;}
    virtual const MazeWorld* maze_world() const noexcept {return nullptr;}
    virtual const MazeTransitionCatalog* maze_transitions() const noexcept {return nullptr;}
    virtual const MazeScenario* maze_scenario() const noexcept {return nullptr;}
    virtual const SceneEffectAssets* scene_effect_assets() const noexcept {return nullptr;}
    // Immutable room data for a particular currently mapped PRG window.
    virtual const RoomAssets* room_assets(std::uint8_t) const noexcept {return nullptr;}
    virtual const RoomTileAssets* room_tile_assets(std::uint8_t) const noexcept {return nullptr;}
    virtual const PanoramaAssets* panorama_assets(std::uint8_t) const noexcept {return nullptr;}
    // Preview buses intentionally retain this no-op. Real forwarding views
    // delegate notifications; native owners publish only completed updates.
    virtual void gameplay_event(GameplayEvent) noexcept {}
    virtual void audio_command(AudioCommandEvent) noexcept {}
    virtual void audio_tick(const AudioSnapshot&) noexcept {}
    virtual std::uint8_t read(std::uint16_t address) = 0;
    virtual void write(std::uint16_t address, std::uint8_t value) = 0;
    // An intentional peripheral read, distinct from an indirect script
    // fetch whose CPU address happens to be $2002.
    virtual std::uint8_t read_ppu_status() { return read(0x2002); }
    // Wait for the next vblank rising edge. Semantic callers use this in
    // place of the ROM's PPUSTATUS clear-then-set polling loops.
    virtual void wait_for_vblank() = 0;
    // Bank-four $805F/$8064 waits for sprite-zero hit to clear, then set.
    // Hardware adapters may override this to advance their PPU scheduler.
    virtual void wait_for_sprite_zero_hit() {
        while ((read(0x2002) & 0x40) != 0) {}
        while ((read(0x2002) & 0x40) == 0) {}
    }
    // Account for an instruction loop when its elapsed CPU time affects a
    // later hardware write. Adapters without cycle tracking may ignore it.
    virtual void elapse_cpu_cycles(std::uint16_t cycles) { (void)cycles; }
    // Optional native presentation event. Reference/cycle adapters retain
    // their hardware writes and delays; speculative buses must not forward
    // this event to a live renderer.
    virtual void present_background_band(BackgroundBand band) { (void)band; }
    virtual void set_interrupts_enabled(bool enabled) = 0;
    virtual void set_stack_pointer(std::uint8_t value) = 0;
    // Optional CPU register observation for semantic routines that inherit
    // X across a translated hardware path. Adapters without CPU state may
    // leave this unknown; a consuming native path then reports unsupported.
    // Complete native interrupt callers provide the actual incoming register.
    // Captures show idle X=$10 outside maze and $40 in maze; these are
    // observations, not defaults (see fceux_cpu_context.md).
    virtual std::optional<std::uint8_t> cpu_x() const { return std::nullopt; }
    // An adapter may advertise a caller-owned context bound for the complete
    // interrupt. Dynamic hardware-register observations must leave this empty.
    virtual std::optional<InterruptCpuContext> interrupt_context() const noexcept {return std::nullopt;}
    // Read-only PPU memory view after the adapter's current CHR/nametable
    // mapping. This must not advance the PPU, its read buffer or its address
    // latch. Return unknown when a stable byte cannot be supplied.
    virtual std::optional<std::uint8_t> peek_ppu_memory(std::uint16_t address) const {
        (void)address;
        return std::nullopt;
    }
    // Side-effect-free view of a physical 16 KiB PRG bank at $8000-$BFFF.
    // Cross-bank semantic preflight requires this; adapters without ROM
    // access cannot admit that native path. Never change the mapper here.
    virtual std::optional<std::uint8_t> read_prg_bank(std::uint8_t bank,
                                                    std::uint16_t address) const {
        (void)bank; (void)address;
        return std::nullopt;
    }
};

// $C554 and $C596: the address selects which MMC1 register receives the bits.
void write_mmc1_control(BootBus& bus, std::uint8_t value);
void write_mmc1_prg_bank(BootBus& bus, std::uint8_t value);
void write_mmc1_chr_bank_zero(BootBus& bus, std::uint8_t value);
void write_mmc1_chr_bank_one(BootBus& bus, std::uint8_t value);

// $C1FD and $C203: preserve the game's zero-page register shadows.
void set_ppu_control(BootBus& bus, std::uint8_t value);
void set_ppu_mask(BootBus& bus, std::uint8_t value);

// $C000-$C080: startup behavior expressed in terms of hardware operations.
// Includes the first idle-loop flag store at $C07C (reference stops at $C07E).
// It does not drive the game loop.
struct ResetResult {
    std::uint8_t cpu_x = 0; // $C02D loads the RAM-clear page; later setup preserves X.
};
ResetResult reset_entry(BootBus& bus);

// $C081-$C08D is shared by NMI and IRQ. The returned address identifies the
// continuation only. SceneController::try_advance_interrupt composes the
// native engine body and its outgoing CPU-X result.
enum class InterruptTarget : std::uint16_t { FixedC0E3 = 0xC0E3, Banked8010 = 0x8010 };
InterruptTarget dispatch_interrupt(BootBus& bus);

// $C2D9-$C308: sample both serial controller ports. The ROM stores the
// current pads at $010B/$010C and newly pressed player-one bits at $010D.
// Preserve each intermediate ROR store and the final raw sample at $0000.
void poll_controllers(BootBus& bus);

} // namespace golgo13::decomp
