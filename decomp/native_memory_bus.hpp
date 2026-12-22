#pragma once

#include "boot.hpp"
#include "native_video_view.hpp"
#include "maze_event_catalog.hpp"
#include "maze_world.hpp"
#include "maze_transition.hpp"
#include "maze_scenario.hpp"
#include "scene_effect_assets.hpp"
#include "room_assets.hpp"
#include "room_tile_assets.hpp"
#include "panorama_assets.hpp"
#include "maze_visual_assets.hpp"
#include "actor_spawn_assets.hpp"
#include "actor_hitbox_assets.hpp"

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace golgo13::decomp {

// Extracted, headerless assets for this cartridge: eight 16 KiB PRG banks
// and thirty-two 4 KiB CHR banks. Construction rejects other layouts.
class NativeCartridgeImage {
public:
    NativeCartridgeImage(std::vector<std::uint8_t> program,
                         std::vector<std::uint8_t> characters);
    // Immutable extracted graphics, for platform texture-atlas construction.
    const std::vector<std::uint8_t>& character_data() const noexcept {return characters_;}
    const std::vector<std::uint8_t>& program_data() const noexcept {return program_;}
    // Separate FNV-1a fingerprints identify accidental asset mismatches in
    // native save files. They are not cryptographic authentication.
    const std::array<std::uint64_t,2>& identity() const noexcept {return identity_;}
    const MazeEventCatalog& maze_events() const noexcept {return maze_events_;}
    const MazeWorld& maze_world() const noexcept {return *maze_world_;}
    std::shared_ptr<const MazeWorld> maze_world_data() const noexcept {return maze_world_;}
    const MazeTransitionCatalog& maze_transitions() const noexcept {return maze_transitions_;}
    const SceneEffectAssets& scene_effects() const noexcept {return scene_effects_;}
    const RoomAssets& rooms() const noexcept {return rooms_;}
    const RoomTileAssets& room_tiles() const noexcept {return room_tiles_;}
    const PanoramaAssets& panoramas() const noexcept {return panoramas_;}
    const MazeVisualAssets& maze_visuals() const noexcept {return maze_visuals_;}
    const ActorSpawnAssets& actor_spawns() const noexcept {return actor_spawns_;}
    const ActorHitboxAssets& actor_hitboxes() const noexcept {return actor_hitboxes_;}
private:
    friend class NativeMemoryBus;
    const std::vector<std::uint8_t> program_;
    const std::vector<std::uint8_t> characters_;
    std::array<std::uint64_t,2> identity_{};
    const MazeEventCatalog maze_events_;
    const std::shared_ptr<const MazeWorld> maze_world_;
    const MazeTransitionCatalog maze_transitions_;
    const SceneEffectAssets scene_effects_;
    const RoomAssets rooms_;
    const RoomTileAssets room_tiles_;
    const PanoramaAssets panoramas_;
    const MazeVisualAssets maze_visuals_;
    const ActorSpawnAssets actor_spawns_;
    const ActorHitboxAssets actor_hitboxes_;
};

struct NativeMapperState {
    std::uint8_t control = 0x0C;
    std::uint8_t chr_zero = 0;
    std::uint8_t chr_one = 0;
    std::uint8_t program = 0;
    // Sentinel encoding: bit zero signals that the next bit commits a word.
    std::uint8_t serial_shift = 0x10;
};

struct NativeMemoryState {
    std::array<std::uint8_t, 2048> cpu_ram{};
    std::array<std::uint8_t, 8192> cartridge_ram{};
    NativeMapperState mapper{};
    std::uint8_t open_bus = 0;
    std::uint8_t stack_pointer = 0;
    bool interrupts_enabled = false;
};

class NativeMemoryBus;

struct NativeIoWrite {
    std::uint16_t address = 0;
    std::uint8_t value = 0;
    std::uint8_t previous_cpu_data = 0;
};

// The host supplies real PPU/APU/controller/DMA behavior and scheduling.
// Bus access is provided for DMA and cartridge-backed PPU reads. There are
// no successful no-op defaults for required hardware operations. Optional
// presentation events are separate from hardware emulation.
class NativeBusDevices {
public:
    virtual ~NativeBusDevices() = default;
    virtual std::uint8_t read_io(NativeMemoryBus& bus, std::uint16_t address,
                                std::uint8_t open_bus) = 0;
    virtual void write_io(NativeMemoryBus& bus, NativeIoWrite write) = 0;
    virtual std::optional<std::uint8_t> peek_ppu_memory(
        const NativeMemoryBus& bus, std::uint16_t address) const = 0;
    virtual void wait_for_vblank(NativeMemoryBus& bus) = 0;
    virtual void wait_for_sprite_zero_hit(NativeMemoryBus& bus) = 0;
    virtual void elapse_cpu_cycles(NativeMemoryBus& bus, std::uint16_t cycles) = 0;
    // Optional scene presentation, distinct from required hardware I/O.
    virtual void present_background_band(NativeMemoryBus&, BackgroundBand) {}
    virtual void audio_command(AudioCommandEvent) noexcept {}
    virtual void audio_tick(const AudioSnapshot&) noexcept {}
};

// Native semantic memory path. Owns RAM and MMC1 state, with immutable ROM
// and injected devices. Mapper writes are semantic stores, without 6502
// instruction timing or duplicate RMW bus cycles. No CPU interpreter is used.
class NativeMemoryBus final : public BootBus {
public:
    NativeMemoryBus(std::shared_ptr<const NativeCartridgeImage> image,
                    NativeBusDevices& devices);
    // Data/policy copies never inherit an active execution lease.
    NativeMemoryBus(const NativeMemoryBus& other) noexcept;
    std::optional<std::uint8_t> cpu_x() const noexcept override {
        return interrupt_context_ ? std::optional<std::uint8_t>(interrupt_context_->cpu_x) : std::nullopt;
    }
    std::optional<InterruptCpuContext> interrupt_context() const noexcept override {return interrupt_context_;}
    ExecutionContract execution_contract() const noexcept override {
        return interrupt_context_ ? ExecutionContract::ExclusiveUpdate : ExecutionContract::AtomicAdmission;
    }
    std::uint8_t read(std::uint16_t address) override;
    void write(std::uint16_t address, std::uint8_t value) override;
    std::optional<std::uint8_t> read_prg_bank(std::uint8_t bank,
                                            std::uint16_t address) const override;
    // Device-side cartridge reads, independent of CPU shadows $F8-$FB.
    std::optional<std::uint8_t> read_character(std::uint16_t address) const;
    NativeCharacterPages character_pages() const noexcept;
    std::optional<std::uint16_t> nametable_offset(std::uint16_t address) const;
    std::optional<std::uint8_t> peek_ppu_memory(std::uint16_t address) const override;
    void wait_for_vblank() override;
    void wait_for_sprite_zero_hit() override;
    void elapse_cpu_cycles(std::uint16_t cycles) override;
    void present_background_band(BackgroundBand band) override;
    void audio_command(AudioCommandEvent event) noexcept override {devices_.audio_command(event);}
    void audio_tick(const AudioSnapshot& state) noexcept override {devices_.audio_tick(state);}
    void set_interrupts_enabled(bool enabled) override;
    void set_stack_pointer(std::uint8_t value) override;

    const NativeMemoryState& state() const noexcept { return state_; }
    NativeMemoryState snapshot() const noexcept { return state_; }
    const std::array<std::uint64_t,2>& asset_identity() const noexcept {return image_->identity();}
    // Call between semantic updates; discard borrowed video views first.
    void replace_assets(std::shared_ptr<const NativeCartridgeImage> image);
    GameplayRules gameplay_rules() const noexcept override {
        auto rules=rules_;if(run_challenge_ || (scenario_ && scenario_->challenge()))rules.challenge=true;return rules;
    }
    void set_maze_run_challenge(bool enabled) noexcept {run_challenge_=enabled;}
    GameplayRules configured_gameplay_rules() const noexcept {return rules_;}
    bool configure_viewport(ViewportAspect aspect) noexcept {
        if(static_cast<unsigned>(aspect)>2)return false;
        viewport_aspect_=aspect;return true;
    }
    ViewportAspect viewport_aspect() const noexcept {return viewport_aspect_;}
    const ActorSpawnAssets* actor_spawn_assets() const noexcept override {
        return interrupt_context_ && program_bank(0x8000)==6 ? &image_->actor_spawns_ : nullptr;
    }
    const ActorHitboxAssets* actor_hitbox_assets() const noexcept override {return &image_->actor_hitboxes_;}
    ActorViewport actor_viewport(std::uint8_t room,std::uint8_t phase,std::uint16_t camera) const noexcept override {
        if(viewport_aspect_==ViewportAspect::Native)return {{},camera};
        const auto* definition=image_->rooms_.room(room);
        const bool scrolling=phase>=3 && phase<=5 && definition;
        const int extent=scrolling ? room_scenery_width(phase,room,definition->record.parameter_words*256) : 0;
        return {game_viewport(viewport_aspect_,scrolling,camera,extent,phase==4),camera,extent};
    }
    const MazeEventCatalog* maze_event_catalog() const noexcept override {
        // Only the exclusive native update uses immutable table ownership.
        // Checked compatibility entries still support live RAM-backed lists,
        // scratch aliases and arbitrary byte selectors through their reader.
        return interrupt_context_ && program_bank(0x8000)==4 ? &image_->maze_events_ : nullptr;
    }
    const MazeWorld* maze_world() const noexcept override {
        return interrupt_context_ && program_bank(0x8000)==4 ? (scenario_ ? &scenario_->world() : image_->maze_world_.get()) : nullptr;
    }
    const MazeTransitionCatalog* maze_transitions() const noexcept override {
        return interrupt_context_ && program_bank(0x8000)==4 ? &image_->maze_transitions_ : nullptr;
    }
    const MazeScenario* maze_scenario() const noexcept override {
        return interrupt_context_ && program_bank(0x8000)==4 ? scenario_.get() : nullptr;
    }
    const SceneEffectAssets* scene_effect_assets() const noexcept override {
        return interrupt_context_ && program_bank(0xC000)==7 ? &image_->scene_effects_ : nullptr;
    }
    const RoomAssets* room_assets(std::uint8_t bank) const noexcept override {
        return interrupt_context_ && program_bank(0xC000)==7 && program_bank(0x8000)==bank ? &image_->rooms_ : nullptr;
    }
    const RoomTileAssets* room_tile_assets(std::uint8_t bank) const noexcept override {
        return interrupt_context_ && program_bank(0xC000)==7 && program_bank(0x8000)==bank ? &image_->room_tiles_ : nullptr;
    }
    const PanoramaAssets* panorama_assets(std::uint8_t bank) const noexcept override {
        return interrupt_context_ && program_bank(0xC000)==7 && program_bank(0x8000)==bank ? &image_->panoramas_ : nullptr;
    }
    void set_maze_scenario(std::shared_ptr<const MazeScenario> scenario) {scenario_=std::move(scenario);}
    void gameplay_event(GameplayEvent event) noexcept override {events_.add(event);}
    void clear_gameplay_events() noexcept {events_={};}
    const GameplayEvents& gameplay_events() const noexcept {return events_;}
    bool configure_gameplay_rules(GameplayRules rules) noexcept {
        if(!rules.valid())return false;
        rules_=rules;return true;
    }
    // Validate before replacing owned state; no device reads/writes occur.
    // Save/restore matching session and device state separately, with fields
    // encoded explicitly in a versioned format, never as raw object bytes.
    bool restore(const NativeMemoryState& state) noexcept;

private:
    friend class NativeMachine;
    ViewportAspect viewport_aspect_=ViewportAspect::Native;
    friend class NativeFixedBankRoutines;
    // Physical storage only: no I/O handlers or CPU latch effects. The
    // cycle-level machine owns those effects, including DMA bus conflicts.
    std::optional<std::uint8_t> read_storage(std::uint16_t address) const;
    void write_storage(std::uint16_t address, std::uint8_t value);
    std::shared_ptr<const NativeCartridgeImage> image_;
    std::shared_ptr<const MazeScenario> scenario_;
    NativeBusDevices& devices_;
    NativeMemoryState state_{};
    GameplayRules rules_{};
    bool run_challenge_=false;
    GameplayEvents events_{};
    std::optional<InterruptCpuContext> interrupt_context_;
    friend class NativeSession;
    class InterruptScope {
    public:
        InterruptScope(NativeMemoryBus& bus,std::uint8_t cpu_x) noexcept :bus_(bus) {bus_.interrupt_context_=InterruptCpuContext{cpu_x};}
        ~InterruptScope(){bus_.interrupt_context_.reset();}
        InterruptScope(const InterruptScope&)=delete;
        InterruptScope& operator=(const InterruptScope&)=delete;
    private:
        NativeMemoryBus& bus_;
    };
    std::uint8_t program_bank(std::uint16_t address) const noexcept;
    std::uint8_t character_bank(unsigned page) const noexcept;
    void write_mapper(std::uint16_t address, std::uint8_t value) noexcept;
};

} // namespace golgo13::decomp
