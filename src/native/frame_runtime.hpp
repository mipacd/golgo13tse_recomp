#pragma once

#include "native_controller_ports.hpp"
#include "native_memory_bus.hpp"
#include "native_ppu_memory.hpp"
#include "native_ppu_registers.hpp"
#include "native_session.hpp"
#include "psg_audio.hpp"
#include "audio_presentation.hpp"
#include "tile_frame.hpp"
#include "health_bar.hpp"
#include "maze_survey.hpp"
#include "overworld_survey.hpp"
#include "generated_maze.hpp"
#include "maze_presentation.hpp"
#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace golgo13::native {
class SideScrollFrame;

// State at a completed native update. Presentation buffers and platform audio
// queues are derived output, never part of game continuation. A disk codec must
// encode these fields explicitly and identify the immutable cartridge assets.
struct FrameDeviceState {
    decomp::NativePpuMemoryState video{};
    decomp::NativePpuRegisterState registers{};
    decomp::NativeControllerPortsState controllers{};
    PsgState sound{};
    std::uint32_t audio_fraction=0;
};

struct FrameCheckpoint {
    decomp::NativeMemoryState memory{};
    decomp::NativeSessionSnapshot session{};
    FrameDeviceState devices{};
    MazeSurvey::Snapshot maze_exploration;
    OverworldSurvey::Snapshot overworld_exploration;
    std::shared_ptr<const GeneratedMaze> generated_maze;
    MazeRunProgress maze_run_progress{};
    std::optional<golgo::host::MazeSelection> maze_run_selection;
    std::shared_ptr<const AudioPresentationState> audio_presentation;
    bool valid_maze_run() const noexcept;
};

// A frame-level display adapter for the translated game. It consumes completed
// tile, palette, scroll and sprite updates without clocking a CPU or PPU.
// Legacy hardware addresses are confined to this migration boundary.
class FrameDevices final : public decomp::NativeBusDevices {
public:
    static constexpr unsigned width=256,height=240;
    void begin_frame();
    void finish_frame(const decomp::NativeMemoryBus& bus);
    void finish_audio();
    // Borrowed optional presentation observer; detach before destroying it.
    // Its state is deliberately outside the canonical game/PSG checkpoint.
    void set_audio_events(decomp::AudioDriverEvents* observer) noexcept {audio_events_=observer;}
    void set_audio_presentation(AudioPresentation* value) noexcept {audio_presentation_=value;audio_events_=value;}
    void audio_command(decomp::AudioCommandEvent event) noexcept override {
        if(audio_events_)audio_events_->command_started(event);
    }
    void audio_tick(const decomp::AudioSnapshot& state) noexcept override {
        if(audio_events_)audio_events_->tick_completed(state);
    }
    void invalidate_presentation() noexcept;
    void configure_audio(unsigned sample_rate);
    // The caller owns the command buffer and keeps it alive while attached.
    // Disabling CPU color composition requires a tile output consumer.
    void set_tile_output(TileFrame* output,bool retain_pixels=true);
    void set_sidescroll_output(SideScrollFrame* output,bool retain_native_pixels=true);
    bool native_pixels_ready() const noexcept {return retain_pixels_ && !native_pixels_skipped_;}
    unsigned native_raster_rows() const noexcept {return native_raster_rows_;}
    FrameDeviceState snapshot() const noexcept;
    // Validates all device fields before mutation. Successful restore discards
    // previous presentation/PCM; the host presents only after the next update.
    bool restore(const FrameDeviceState& state) noexcept;
    // Import completed video storage at a frame boundary. This does not claim
    // to resume an emulator's beam position or synthesize a prior raster split.
    bool restore_video(const decomp::NativePpuMemoryState& memory,
                       const decomp::NativePpuRegisterState& registers) noexcept;
    const std::array<std::uint16_t,width*height>& pixels() const noexcept {return pixels_;}
    const decomp::NativePpuMemory& video_memory() const noexcept {return memory_;}
    const decomp::NativePpuRegisters& video_registers() const noexcept {return registers_;}
    const std::array<std::uint8_t,24>& sound_registers() const noexcept {return sound_.state().registers;}
    const PsgAudio& audio() const noexcept {return sound_;}
    const std::vector<std::int16_t>& pcm() const noexcept {return pcm_;}
    void configure_health_bar(bool enabled) noexcept {health_bar_enabled_=enabled;health_bar_.begin();}
    void configure_screen_fill(bool enabled) noexcept {screen_fill_=enabled;}
    void bind_scenery(const decomp::NativeCartridgeImage* assets,const decomp::SceneController* scene) noexcept {
        scenery_assets_=assets;scenery_scene_=scene;
    }
    const HealthBarOverlay& health_bar() const noexcept {return health_bar_;}
    void finish_health_bar(std::uint16_t health,unsigned route,unsigned phase) {
        health_bar_.complete(health,health_bar_enabled_ && HealthBarOverlay::gameplay(route,phase) && health_bar_.counter_visible());
    }
    void buttons(std::uint8_t value) {controllers_.set_held_buttons(value,0);}

    std::uint8_t read_io(decomp::NativeMemoryBus&,std::uint16_t,std::uint8_t) override;
    void write_io(decomp::NativeMemoryBus&,decomp::NativeIoWrite) override;
    std::optional<std::uint8_t> peek_ppu_memory(const decomp::NativeMemoryBus&,std::uint16_t) const override;
    void wait_for_vblank(decomp::NativeMemoryBus&) override;
    void wait_for_sprite_zero_hit(decomp::NativeMemoryBus&) override;
    void elapse_cpu_cycles(decomp::NativeMemoryBus&,std::uint16_t) override;
    void present_background_band(decomp::NativeMemoryBus&,decomp::BackgroundBand) override;

private:
    decomp::NativePpuMemory memory_;
    decomp::NativePpuRegisters registers_;
    decomp::NativeControllerPorts controllers_;
    std::array<std::uint16_t,width*height> pixels_{};
    std::array<std::uint8_t,width*height> background_{};
    PsgAudio sound_;
    decomp::AudioDriverEvents* audio_events_=nullptr;
    AudioPresentation* audio_presentation_=nullptr;
    std::vector<std::int16_t> pcm_;
    std::uint32_t audio_fraction_=0;
    unsigned rendered_rows_=0;
    TileFrame* tile_output_=nullptr;
    SideScrollFrame* sidescroll_output_=nullptr;
    bool retain_pixels_=true;
    bool retain_sidescroll_pixels_=true,native_pixels_skipped_=false;
    unsigned native_raster_rows_=0;
    void rebuild_native_pixels();
    bool health_bar_enabled_=false;
    HealthBarOverlay health_bar_;
    // Explicit scene events replace the game's raster polling waits. A status
    // read consumes VBlank; it does not advance any instruction or dot clocks.
    void draw_rows(const decomp::NativeMemoryBus&,unsigned end,unsigned source_first_row=0,
                   decomp::BackgroundSource source=decomp::BackgroundSource::Scroll);
    void draw_sprites(const decomp::NativeMemoryBus&,unsigned begin,unsigned end,const SceneryEdges* edges=nullptr);
    bool screen_fill_=false;
    const decomp::NativeCartridgeImage* scenery_assets_=nullptr;
    const decomp::SceneController* scenery_scene_=nullptr;
};

struct NativeFrameResult {
    decomp::NativeStepStatus status=decomp::NativeStepStatus::NotStarted;
    std::uint64_t frame=0;
    std::uint8_t route=0,phase=0,room=0;
    bool stage_completed=false;
    decomp::GameplayEvents events{};
};

enum class NativeFrameWork : std::uint8_t { Logic, Display, Audio, Complete };
// Optional host instrumentation. The runtime owns no wall clock or platform
// timer; an observer can measure work without entering serialized game state.
struct NativeFrameObserver {
    virtual ~NativeFrameObserver()=default;
    virtual void stage(NativeFrameWork work)=0;
};

// Port-one buttons are frozen for a complete native update. Retain the
// translated poll's compatibility scratch writes while game modules migrate
// to typed input; previews never touch the serial port or sample hardware.
class FrameInputSource final : public decomp::InputSource {
public:
    FrameInputSource(decomp::NativeMemoryBus& bus,std::uint8_t buttons)
        : bus_(bus),buttons_(buttons) {}
    decomp::InputFrame sample() override;
    std::optional<decomp::InputFrame> preview(std::uint8_t previously_held) const override;
private:
    decomp::NativeMemoryBus& bus_;
    const std::uint8_t buttons_;
};

class FrameRuntime {
public:
    explicit FrameRuntime(std::shared_ptr<const decomp::NativeCartridgeImage> assets);
    FrameRuntime(const FrameRuntime&)=delete;
    FrameRuntime& operator=(const FrameRuntime&)=delete;
    FrameRuntime(FrameRuntime&&)=delete;
    FrameRuntime& operator=(FrameRuntime&&)=delete;
    void reset();
    bool start_act(unsigned index,std::string& error);
    // Engine-only original setup. start_maze_run also owns standalone rules,
    // timing, completion and persistence for stock/generated selections.
    bool start_maze_room(unsigned selector,std::string& error);
    bool start_maze_run(golgo::host::MazeSelection selection,std::string& error);
    const golgo::host::MazeSelection* maze_run_selection() const noexcept {return maze_run_selection_ ? &*maze_run_selection_ : nullptr;}
    bool maze_run_finished() const noexcept {return maze_run_selection_ && maze_run_progress_.finished;}
    // Generated run entry, also used by start_maze_run's selection dispatch.
    bool start_generated_maze(golgo::host::MazeSelection selection,std::string& error);
    const GeneratedMaze* generated_maze() const noexcept {return generated_.get();}
    const MazeRunProgress& maze_run_progress() const noexcept {return maze_run_progress_;}
    bool prepare_decensor(const std::vector<std::uint8_t>& patch,std::string& error);
    bool set_decensor(bool enabled,std::string& error);
    bool decensor_available() const noexcept {return bool(decensor_assets_);}
    bool decensor_enabled() const noexcept {return assets_!=original_assets_;}
    const decomp::NativeCartridgeImage& active_assets() const noexcept {return *assets_;}
    bool configure_gameplay_rules(decomp::GameplayRules rules) noexcept {
        if(updating_ || !rules.valid())return false;
        if(maze_run_selection_)rules.challenge=bus_.configured_gameplay_rules().challenge;
        if(rules.difficulty!=bus_.gameplay_rules().difficulty)session_.clear_enemy_damage();
        return bus_.configure_gameplay_rules(rules);
    }
    decomp::GameplayRules gameplay_rules() const noexcept {return bus_.gameplay_rules();}
    void configure_audio(unsigned sample_rate);
    static bool fm_audio_available() noexcept;
    bool configure_audio_rendering(golgo::host::AudioRendering,std::string& error);
    golgo::host::AudioRendering audio_rendering() const noexcept {
        return audio_presentation_ ? audio_presentation_->mode() : golgo::host::AudioRendering::Nes;
    }
    bool configure_maze_turn_audio(bool enabled) noexcept {
        if(updating_)return false;
        maze_turn_audio_=enabled;session_.configure_maze_turn_audio(enabled);return true;
    }
    bool maze_turn_audio() const noexcept {return maze_turn_audio_;}
    bool configure_health_bar(bool enabled) noexcept {
        if(updating_)return false;
        health_bar_=enabled;devices_.configure_health_bar(enabled);return true;
    }
    bool health_bar_enabled() const noexcept {return health_bar_;}
    bool configure_screen_fill(bool enabled) noexcept {
        if(updating_)return false;
        screen_fill_=enabled;devices_.configure_screen_fill(enabled);return true;
    }
    bool screen_fill_enabled() const noexcept {return screen_fill_;}
    // Gameplay geometry policy, changed only between updates. Hardware hosts
    // pair it with the same aspect on their SideScrollFrame consumer.
    bool configure_actor_viewport(decomp::ViewportAspect aspect) noexcept {
        return !updating_ && bus_.configure_viewport(aspect);
    }
    decomp::ViewportAspect actor_viewport_aspect() const noexcept {return bus_.viewport_aspect();}
    bool configure_remember_maze_walls(bool enabled) noexcept {
        if(updating_)return false;
        remember_maze_walls_=enabled;session_.configure_remember_maze_walls(enabled);return true;
    }
    bool remember_maze_walls() const noexcept {return remember_maze_walls_;}
    golgo::host::MazeSceneInput maze_scene(const TileFrame& frame) const noexcept;
    void set_tile_output(TileFrame* output,bool retain_pixels=true);
    // Optional scene-layer capture for the native widescreen migration. The
    // caller owns this buffer; it is derived output, excluded from game saves.
    void set_sidescroll_output(SideScrollFrame* output,bool retain_native_pixels=true);
    NativeFrameResult update(std::uint8_t buttons,NativeFrameObserver* observer=nullptr);
    // Trusted in-process value snapshots, not a file format. Faulted/unfinished
    // updates cannot be saved. The caller supplies matching immutable assets;
    // Use import_save for the versioned file/asset/structural validation path.
    std::optional<FrameCheckpoint> checkpoint() const;
    bool restore(const FrameCheckpoint& checkpoint);
    bool export_save(std::vector<std::uint8_t>& bytes,std::string& error) const;
    bool import_save(const std::vector<std::uint8_t>& bytes,std::string& error);
    bool can_continue() const noexcept {return checkpoint_ready_ && !updating_ && session_.execution().initialized && !session_.execution().faulted;}
    const FrameDevices& display() const noexcept {return devices_;}
    const decomp::NativeSession& session() const noexcept {return session_;}
    const decomp::NativeMemoryState& memory() const noexcept {return bus_.state();}
    const golgo::host::MazeMap& maze_map() const noexcept {return survey_.map();}
    MazeSurvey::Snapshot maze_map_state() const noexcept {return survey_.snapshot();}
    const golgo::host::OverworldMap& overworld_map() const noexcept {return overworld_.map();}
    OverworldSurvey::Snapshot overworld_map_state() const {return overworld_.snapshot();}
private:
    std::shared_ptr<const decomp::NativeCartridgeImage> assets_;
    std::shared_ptr<const decomp::NativeCartridgeImage> original_assets_,decensor_assets_;
    std::shared_ptr<const GeneratedMaze> generated_;
    MazeRunProgress maze_run_progress_{};
    std::optional<golgo::host::MazeSelection> maze_run_selection_;
    FrameDevices devices_;
    std::unique_ptr<AudioPresentation> audio_presentation_;
    decomp::NativeMemoryBus bus_;
    decomp::NativeSession session_;
    MazeSurvey survey_;
    OverworldSurvey overworld_;
    TileFrame* tile_output_=nullptr;
    SideScrollFrame* sidescroll_output_=nullptr;
    bool retain_pixels_=true;
    bool updating_=false;
    bool retain_sidescroll_pixels_=true;
    bool checkpoint_ready_=false;
    bool maze_turn_audio_=false;
    bool health_bar_=false;
    bool screen_fill_=false;
    bool remember_maze_walls_=true;
};

} // namespace golgo13::native
