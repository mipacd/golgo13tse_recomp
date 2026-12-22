#pragma once
#include "frame_runtime.hpp"
#include <memory>
#include <string>
namespace golgo13::native {
struct SdlMazeStats;
struct SdlSideScrollStats;
// buttons is the current physical NES hold; simulation consumes latched input
// and advances autofire through buttons_for_update(), once per game update.
struct HostInput {std::uint8_t buttons=0;bool quit=false,paused=false,map_pressed=false;};
class SdlPresenter {
public:
    explicit SdlPresenter(bool hidden,bool sound=false,const std::string& input_path={},const std::string& content_path={},const std::string& shader_directory={});
    ~SdlPresenter();
    HostInput input();
    void attach_game(FrameRuntime& game);
    void completed_update(const NativeFrameResult& result);
    void game_stopped(const std::string& message);
    void present(const FrameDevices& frame,bool paused=false);
    void save_frame(const std::string& path);
    void wait_for_tick();
    unsigned updates_due(bool active);
    std::uint8_t buttons_for_update();
    bool game_paused() const noexcept;
    bool match_refresh() const noexcept;
    std::uint64_t display_frames() const noexcept;
    std::uint64_t audio_frames_submitted() const noexcept;
    unsigned audio_channel_count() const noexcept;
    bool shaders_supported() const noexcept;
    unsigned shader_passes() const noexcept;
    // Presentation-only transaction. Menu persistence is a separate operation.
    bool apply_shader_chain(const std::vector<std::string>& paths,std::string& error);
    const SdlMazeStats& maze_render_stats() const noexcept;
    const SdlSideScrollStats& sidescroll_render_stats() const noexcept;
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}
