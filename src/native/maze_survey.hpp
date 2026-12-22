#pragma once
#include "maze_map.hpp"
#include "maze_room.hpp"
#include "native_memory_bus.hpp"
#include <array>
#include <memory>
#include <optional>

namespace golgo13::native {
// Shared immutable world geometry. Descriptor aliases retain their identity
// across acts; the survey neither parses ROM tables nor copies geometry.
class MazeLayoutCatalog {
public:
    explicit MazeLayoutCatalog(const decomp::NativeCartridgeImage& image);
    explicit MazeLayoutCatalog(std::shared_ptr<const decomp::MazeWorld> world);
    golgo::host::MazeMapObservation sample(bool maze_active,
        const decomp::MazeRoomState& state) const noexcept;
    bool accepts(const golgo::host::MazeMap& map) const noexcept;
private:
    std::shared_ptr<const decomp::MazeWorld> world_;
};

// Native exploration owner. Hosts supply the semantic route and named maze
// state; there is no emulator global, CPU RAM lookup or video readback here.
// A value copy shares immutable progress. An observed change creates a new
// value, preventing later exploration from leaking into an older checkpoint.
// Repeated stable frames do not allocate or copy the floor collection.
class MazeSurvey {
public:
    using Snapshot=std::shared_ptr<const golgo::host::MazeMap>;
    explicit MazeSurvey(std::shared_ptr<const MazeLayoutCatalog> layouts);
    bool observe(bool maze_active,const decomp::MazeRoomState& state);
    const golgo::host::MazeMap& map() const noexcept {return *map_;}
    void reset();
    std::vector<std::uint8_t> serialize() const {return map_->serialize();}
    // Transactional, bounded portable map format; layouts must match this game.
    // Display policy and whether an overlay is open are host preferences.
    bool restore(const std::uint8_t* bytes,std::size_t size);
    Snapshot snapshot() const noexcept {return map_->floors().empty() ? Snapshot{} : map_;}
    bool restore_snapshot(Snapshot state);
    bool matches_context(bool maze_active,const decomp::MazeRoomState& state) const noexcept;
    static constexpr std::size_t maximum_bytes=11+18*(4+256*8);
private:
    std::shared_ptr<const MazeLayoutCatalog> layouts_;
    std::shared_ptr<const golgo::host::MazeMap> map_;
    std::optional<golgo::host::MazeMapObservation> previous_;
};
} // namespace golgo13::native
