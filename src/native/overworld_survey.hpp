#pragma once
#include "overworld_map.hpp"
#include "native_memory_bus.hpp"
#include "scene_controller.hpp"
#include <array>
#include <memory>

namespace golgo13::native {
// Immutable decoded room geometry and directional exit metadata. PRG table
// addresses stay at this asset boundary; observers use semantic scene owners.
class OverworldLayoutCatalog {
public:
    explicit OverworldLayoutCatalog(const decomp::NativeCartridgeImage& image);
    golgo::host::MapObservation sample(const decomp::SceneController& scene) const noexcept;
    golgo::host::MapObservation sample(const decomp::SceneSnapshot& scene) const noexcept;
    golgo::host::MapDirection connection_direction(const golgo::host::MapRoom& from,
        const golgo::host::MapRoom& to,unsigned from_cell,unsigned to_cell) const noexcept;
    bool accepts(const golgo::host::OverworldMap& map) const noexcept;
private:
    struct Exit {std::uint8_t x=0,y=0,extent=0,target=0;};
    struct Layout {
        std::uint8_t identity=0,phase=0,cells=0,options=0;
        bool parameters_valid=false;
        std::array<std::uint8_t,32> parameters{};
        std::vector<Exit> exits;
    };
    std::array<Layout,79> rooms_{};
    golgo::host::MapObservation sample_owned(std::uint8_t bank,decomp::GameplayPhase phase,
        const decomp::RoomState& room,const decomp::EncounterState& encounter,const decomp::SpriteMotionState& sprites) const noexcept;
    golgo::host::MapDirection event_direction(unsigned from,unsigned to,unsigned cell) const noexcept;
};

// Live pose updates mutate only the survey's own value; ordinary movement
// doesn't allocate copies of the room graph. Explicit snapshots copy the small
// graph once and cache an immutable value until the next changed observation.
// Thus paused refreshes and retained checkpoints never inherit later discovery.
class OverworldSurvey {
public:
    using Snapshot=std::shared_ptr<const golgo::host::OverworldMap>;
    explicit OverworldSurvey(std::shared_ptr<const OverworldLayoutCatalog> layouts);
    void observe(const decomp::SceneController& scene);
    const golgo::host::OverworldMap& map() const noexcept {return map_;}
    Snapshot snapshot() const;
    bool restore_snapshot(Snapshot state);
    bool matches_context(const decomp::SceneController& scene) const noexcept;
    bool matches_context(const decomp::SceneSnapshot& scene) const noexcept;
    void reset();
    static constexpr std::size_t maximum_bytes=12+158*10+512*5;
private:
    std::shared_ptr<const OverworldLayoutCatalog> layouts_;
    golgo::host::OverworldMap map_;
    mutable Snapshot cached_;
    std::optional<golgo::host::MapObservation> previous_;
    bool matches(const golgo::host::MapObservation& sample) const noexcept;
};
}
