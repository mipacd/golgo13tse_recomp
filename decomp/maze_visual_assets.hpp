#pragma once
#include <array>
#include <cstdint>
#include <vector>
#include "maze_upload_stub.hpp"

namespace golgo13::decomp {
// Presentation meanings decoded once from the original fall-stage tables.
// Compatibility handler addresses never escape this immutable asset owner.
enum class MazeFallPicture : std::uint8_t {
    None, Closed, Opening, Open, Descending, BelowFloor, Landing, Landed
};
class MazeVisualAssets {
public:
    explicit MazeVisualAssets(const std::vector<std::uint8_t>& program);
    std::uint8_t bright_color(std::uint8_t palette) const noexcept {return colors_[palette];}
    MazeFallPicture fall_picture(std::uint8_t object_type,std::uint8_t stage) const noexcept;
    bool valid() const noexcept {return valid_;}
    const MazePpuUploadStub& upload_stub() const noexcept {return upload_stub_;}
private:
    std::array<std::uint8_t,256> colors_{};
    std::array<std::array<MazeFallPicture,16>,2> falls_{};
    bool valid_=false;
    MazePpuUploadStub upload_stub_;
};
}
