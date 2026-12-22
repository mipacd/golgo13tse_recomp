#pragma once
#include "background_column.hpp"
#include <array>
#include <cstdint>

namespace golgo::host {
// All bytes needed to reconstruct a background scanline without consulting
// a running PPU. Patterns contain this row's low/high planes for 256 tiles.
struct SceneryRow {
    BackgroundSource source;
    std::array<std::uint8_t,512> patterns{};
    std::array<std::uint8_t,16> palette{};
    std::uint16_t camera = 0, world_width = 0, vertical = 0;
    std::uint8_t phase = 0, control = 0, mask = 0, program_bank = 0;
    bool sidescroll() const { return program_bank == 0 && phase >= 3 && phase <= 5; }
};
class SceneryFrame {
public:
    std::array<SceneryRow,240> rows{};
    static constexpr int row_bytes = 572, bytes = row_bytes*240;
    void save(std::uint8_t* output) const;
    void load(const std::uint8_t* input);
    static bool validate(const std::uint8_t* input);
};
// One renderer per presentation. Column data is cached across scanlines;
// live pattern/palette snapshots retain raster changes and CHR animation.
class SceneryRenderer {
public:
    explicit SceneryRenderer(const BackgroundReader& reader) : reader_(reader) {}
    void paint(const SceneryRow& row, int native_x, int width,
               std::uint32_t* output, const std::uint32_t* colors, bool* opaque = nullptr);
private:
    const BackgroundReader& reader_;
    BackgroundSource source_;
    bool source_ready_ = false;
    std::array<BackgroundColumn,256> columns_{};
    std::array<std::uint8_t,256> status_{};
};
}
