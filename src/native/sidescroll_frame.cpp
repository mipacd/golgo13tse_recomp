#include "sidescroll_frame.hpp"
#include "scenery_edges.hpp"
#include <algorithm>
#include <stdexcept>
#include <utility>

namespace golgo13::native {
using namespace decomp;
using namespace golgo::host;
SideScrollView SideScrollView::capture(AspectRatio aspect, const SceneController& scene,
                                      const RoomAssets& assets, unsigned scroll_x) {
    SideScrollView result;
    const auto phase = static_cast<unsigned>(scene.phase());
    const auto bank = scene.opening().state().prg_bank_shadow;
    const auto& encounter = scene.encounters().state();
    result.dialogue = bank == 3 && encounter.return_prg_bank == 0 &&
        (encounter.route == BankThreeRoute::Encounter || encounter.route == BankThreeRoute::NametableTransition);
    const auto& room = scene.rooms().state();
    const auto* definition = assets.room(room.active_room);
    result.sidescroll = phase >= 3 && phase <= 5 && (bank == 0 || bank == 6 || result.dialogue) &&
        definition && definition->record.parameter_words != 0;
    if (result.sidescroll) {
        result.room = room.active_room;
        const int delta = result.dialogue ? 0 : int(((scroll_x & 255) - room.fine_scroll + 128) & 255) - 128;
        // Retain the room's 16-bit wrap, including transition camera values.
        result.camera = (int(room.coarse_scroll) * 256 + room.fine_scroll + delta) & 65535;
        result.world_width = scenery_view_width(phase, result.room, definition->record.parameter_words * 256);
    }
    result.layout = screen_layout(aspect, result.sidescroll, result.camera, result.world_width, phase == 4);
    result.world_left = result.camera - result.layout.native_x;
    return result;
}

SideScrollFrame::SideScrollFrame(AspectRatio aspect) : aspect_(AspectRatio::Native) {
    if (!set_aspect(aspect)) throw std::invalid_argument("Invalid native aspect ratio");
}
bool SideScrollFrame::set_aspect(AspectRatio aspect) noexcept {
    if (static_cast<unsigned>(aspect) > 2) return false;
    if (aspect_ != aspect) { aspect_ = aspect; invalidate(); }
    return true;
}
void SideScrollFrame::invalidate() noexcept { ready_ = false; bands_.clear(); }
void SideScrollFrame::begin() { ready_ = false; bands_.clear();sprites_.begin(); }
void SideScrollFrame::append(const SceneController& scene, const RoomAssets& rooms,
    const RoomTileAssets& tiles, const NativeVideoReadView& video, const NativePpuRegisterState& state,
    const std::array<std::uint16_t,32>& colors, unsigned first, unsigned end,
    unsigned source_first, BackgroundSource source, const SceneryEdges* edges) {
    if (first >= end || end > 240 || first != (bands_.empty() ? 0 : bands_.back().end_row))
        throw std::invalid_argument("Noncontiguous side-scroll display band");
    sprite_begin_=static_cast<unsigned>(bands_.size());
    const auto address = source == BackgroundSource::VideoAddress ? state.address : state.temporary_address;
    const unsigned scroll_x = ((address >> 10) & 1) * 256 + (address & 31) * 8 + state.fine_x;
    const auto view = SideScrollView::capture(aspect_, scene, rooms, scroll_x);
    SideScrollBand band; band.first_row = first; band.end_row = end; band.view = view; band.colors = colors;
    if (!view.layout.extended) {
        bands_.push_back(std::move(band)); return;
    }
    const auto& room = scene.rooms().state();
    const auto* definition = rooms.room(view.room);
    const unsigned first_column = unsigned(view.world_left) / 16;
    const unsigned last_column = unsigned(view.world_left + view.layout.width - 1) / 16;
    // A 560-pixel canvas intersects at most 36 sixteen-pixel columns.
    std::array<RoomTileAssets::Column, 36> columns;
    if (last_column - first_column >= columns.size()) throw std::logic_error("Oversized native scenery view");
    for (unsigned i = first_column; i <= last_column; ++i) {
        const auto column = tiles.column(room.parameters, definition->record.parameter_words,
            room.palette_option_high, room.palette_option_low, i);
        if (!column) { bands_.push_back(std::move(band)); return; }
        columns[i - first_column] = *column;
    }
    // Bank three rotates/copies its native nametable for text, but retains
    // the room and CHR shadows. Reconstruct the outside world from those
    // saved owners, independently of temporary text/font mapping and history.
    const unsigned scroll_y = view.dialogue ? room.vertical_scroll :
        ((address >> 11) & 1) * 240 + ((address >> 5) & 31) * 8 + ((address >> 12) & 7);
    const unsigned row_origin = view.dialogue ? 0 : source_first;
    const unsigned room_bank = ((state.control & 16) ? room.chr_bank_one : room.chr_bank_zero) & 31;
    const bool mask_left = !(state.mask & 2) && !(edges && edges->reveal(0));
    const unsigned mask_begin = static_cast<unsigned>(view.layout.native_x);
    const unsigned mask_end = mask_begin + 8;
    if (state.mask & 8) {
        for (unsigned y = first; y < end;) {
            const unsigned local_y = (y - row_origin + scroll_y) % 240;
            const unsigned sy = local_y & 7, height = std::min(8 - sy, end - y);
            for (unsigned x = 0; x < unsigned(view.layout.width);) {
                // The original left-eight-pixel mask belongs to the native
                // pane, which may sit inside the expanded world. Keep the
                // outside scenery; Fill Screen reveals only the masked pane.
                if (mask_left && x >= mask_begin && x < mask_end) {
                    x = std::min(mask_end, unsigned(view.layout.width));
                    continue;
                }
                const unsigned world_x = view.world_left + x;
                const auto& column = columns[world_x / 16 - first_column];
                const unsigned tile = (world_x & 8) ? column.right[local_y / 8] : column.left[local_y / 8];
                const unsigned sx = world_x & 7;
                unsigned width = std::min(8 - sx, unsigned(view.layout.width) - x);
                if (mask_left && x < mask_begin) width = std::min(width, mask_begin - x);
                TileQuad quad;
                quad.tile = view.dialogue ? room_bank * 256 + tile :
                    video.tile_id(((state.control & 16) ? 4096 : 0) + tile * 16);
                quad.x = x; quad.y = y; quad.source_x = sx; quad.source_y = sy;
                quad.width = width; quad.height = height; quad.palette = column.references[local_y / 16].palette();
                band.background.push_back(quad); x += width;
            }
            y += height;
        }
    }
    band.background_valid = true; bands_.push_back(std::move(band));
}
void SideScrollFrame::append_sprites(const NativeCartridgeImage& assets,const NativeVideoReadView& video,
    const NativePpuRegisterState& state,const std::array<std::uint8_t,256>& oam,
    const std::array<std::uint16_t,32>& colors,unsigned first,unsigned end,unsigned source_first,
    BackgroundSource source,const SceneryEdges* edges){
    auto& frame=sprites_.native_frame();frame.append(video,state,oam,colors,first,end,source_first,source,edges);frame.complete();
    const auto& native=frame.bands().back();
    const bool reveal_left = edges && edges->reveal(0);
    for(unsigned i=sprite_begin_;i<bands_.size();++i)sprites_.append(bands_[i],native,assets,video,state,oam,reveal_left);
}
void SideScrollFrame::complete() {
    ready_ = !bands_.empty() && bands_.front().first_row == 0 && bands_.back().end_row == 240;
}
bool SideScrollFrame::extended_ready() const noexcept {
    return ready_ && !bands_.empty() && std::all_of(bands_.begin(),bands_.end(),[&](const auto& band){
        return band.background_valid && band.view.layout.extended && band.view.layout.width==bands_.front().view.layout.width;
    });
}
} // namespace golgo13::native
