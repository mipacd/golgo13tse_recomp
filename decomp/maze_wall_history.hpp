#pragma once
#include <algorithm>
#include <cstdint>
#include <memory>
#include <optional>
#include <tuple>
#include <vector>

namespace golgo13::decomp {
struct MazeWallPose {
    std::uint16_t floor=0;
    std::uint8_t x=0,y=0,facing=0; // N/E/S/W = 0/1/2/3.
    bool operator==(const MazeWallPose& other) const noexcept {
        return std::tie(floor,x,y,facing)==std::tie(other.floor,other.x,other.y,other.facing);
    }
};
struct MazeWallEdge {
    std::uint16_t floor=0; // Original layout identity; aliases share progress.
    std::uint8_t x=0,y=0,axis=0; // Canonical north (0) or east (1) edge.
    bool operator==(const MazeWallEdge& other) const noexcept {
        return std::tie(floor,x,y,axis)==std::tie(other.floor,other.x,other.y,other.axis);
    }
    bool operator<(const MazeWallEdge& other) const noexcept {
        return std::tie(floor,x,y,axis)<std::tie(other.floor,other.x,other.y,other.axis);
    }
    bool valid() const noexcept {return floor && x<16 && y<=16 && axis<2 && (axis==0 || y<16);}
    static std::optional<MazeWallEdge> from_pose(MazeWallPose pose) noexcept {
        if(!pose.floor || pose.x>=16 || pose.y>=16 || pose.facing>=4)return std::nullopt;
        if(pose.facing==2){++pose.y;pose.facing=0;}
        if(pose.facing==3){if(!pose.x)return std::nullopt;--pose.x;pose.facing=1;}
        return MazeWallEdge{pose.floor,pose.x,pose.y,pose.facing};
    }
};
// Value snapshots share immutable history. Ordinary maze previews/copies never
// allocate or clone a growing vector; only a new physical breach copies it.
// Serialize keys explicitly, never the shared pointer or a raw object image.
class MazeWallHistory {
public:
    static constexpr unsigned maximum_edges=4096;
    const std::vector<MazeWallEdge>& edges() const noexcept {
        static const std::vector<MazeWallEdge> empty;
        return edges_ ? *edges_ : empty;
    }
    bool contains(MazeWallPose pose) const noexcept {
        const auto key=MazeWallEdge::from_pose(pose);
        return key && std::binary_search(edges().begin(),edges().end(),*key);
    }
    bool remember(MazeWallPose pose) {
        const auto key=MazeWallEdge::from_pose(pose);
        if(!key)return false;
        if(contains(pose))return true;
        if(edges().size()==maximum_edges)return false;
        auto next=std::make_shared<std::vector<MazeWallEdge>>(edges());
        next->insert(std::lower_bound(next->begin(),next->end(),*key),*key);
        edges_=std::move(next);return true;
    }
    bool restore(std::vector<MazeWallEdge> keys) {
        if(keys.size()>maximum_edges)return false;
        for(unsigned i=0;i<keys.size();++i)if(!keys[i].valid() || (i && !(keys[i-1]<keys[i])))return false;
        if(keys.empty())edges_.reset();
        else edges_=std::make_shared<const std::vector<MazeWallEdge>>(std::move(keys));
        return true;
    }
private:
    std::shared_ptr<const std::vector<MazeWallEdge>> edges_;
};
} // namespace golgo13::decomp
