#include "maze_room.hpp"

#include <cassert>

namespace golgo13::decomp {
namespace {
using RecordBytes = std::array<std::uint8_t, 16>;

RecordBytes encode_header(const MazeRoomState& state) {
    const auto& header = state.page_hit;
    return {state.object_page_header, state.active_object_count,
        state.object_update_record, header.oam_offset, header.sprite_count,
        header.graphic_index, header.byte_06, header.byte_07,
        state.object_page_stage, state.object_page_action_flags,
        state.object_page_movement_flags, header.timer, header.work_0c,
        header.recoil_step, header.remaining_hits, header.packed_extent};
}

void decode_header(MazeRoomState& state, const RecordBytes& bytes) {
    const auto record = MazeObjectRecord::decode(bytes);
    state.object_page_header = record.type;
    state.active_object_count = record.y;
    state.object_update_record = record.x;
    state.object_page_stage = record.stage;
    state.object_page_action_flags = record.action_flags;
    state.object_page_movement_flags = record.movement_block_flags;
    state.page_hit = {record.oam_offset, record.sprite_count, record.graphic_index,
        record.timer, record.work_0d, record.work_0e, record.byte_06, record.byte_07,
        record.work_0c, record.packed_extent};
}

// A temporary projection of the complete $C43D data region. The first
// sixteen blocks are owned header/objects. Fourteen following blocks are
// shared scene RAM, imported only when read and never retained in snapshots.
// No field meanings are assigned to scene bytes by their compaction position.
class CompactionRegion {
public:
    CompactionRegion(MazeRoomState& state, BootBus& bus) : state_(state), bus_(bus) {}

    RecordBytes read(unsigned block) {
        assert(block < 30);
        if (block == 0) return encode_header(state_);
        if (block < 16) return state_.objects[block - 1].encode();
        RecordBytes bytes{};
        for (unsigned i = 0; i < bytes.size(); ++i)
            bytes[i] = bus_.read(static_cast<std::uint16_t>(0x0300 + 16 * block + i));
        return bytes;
    }

    void write(unsigned block, const RecordBytes& bytes, bool reverse = false) {
        assert(block < 30);
        for (unsigned step = 0; step < bytes.size(); ++step) {
            const auto i = reverse ? 15 - step : step;
            bus_.write(static_cast<std::uint16_t>(0x0300 + 16 * block + i), bytes[i]);
        }
        if (block == 0) decode_header(state_, bytes);
        else if (block < 16) state_.objects[block - 1] = MazeObjectRecord::decode(bytes);
        // Other scene owners reconcile these shared writes at their enclosing
        // scene boundary. Keeping a second persistent copy would lose aliases.
    }

private:
    MazeRoomState& state_;
    BootBus& bus_;
};
}

void MazeRoomManager::compact_object_record(BootBus& bus, std::uint8_t destination) {
    // $C43D constructs two page-three pointers. Addition wraps only the
    // source low byte; subsequent indexed reads/writes can cross into $04xx.
    auto source = static_cast<std::uint8_t>(destination + 16);
    state_.object_update_word = static_cast<std::uint16_t>(0x0300 | destination);
    state_.object_update_word_written = true;
    bus.write(2, destination);
    bus.write(4, source);
    bus.write(3, 3);
    bus.write(5, 3);
    state_.ppu_inline_return_address = static_cast<std::uint16_t>(
        (state_.ppu_inline_return_address & 0xFF00) | 3);

    const auto length = static_cast<std::uint8_t>(
        static_cast<std::uint8_t>(state_.active_object_count << 4) - destination);
    CompactionRegion region(state_, bus);
    if (length == 0) {
        source = destination;
        bus.write(4, source);
    } else {
        // Length and pointers are record aligned. Reading each record just
        // before its forward copy preserves overlap and header-count aliases.
        for (unsigned offset = 0; offset < length; offset += 16) {
            const auto from=(source+offset)/16,to=(destination+offset)/16;
            const auto damage=from>0 && from<16 ? state_.objects[from-1].enemy_damage : EnemyDamageState{};
            const auto bytes = region.read((source + offset) / 16);
            region.write((destination + offset) / 16, bytes);
            if(to>0 && to<16)state_.objects[to-1].enemy_damage=damage;
        }
    }
    const auto tail = length == 0 ? unsigned(source) : unsigned(source) + length - 16;
    region.write(tail / 16, {}, true);
    // The header copy/clear may already have changed count. DEC consumes
    // that live value, not a count captured before compaction.
    --state_.active_object_count;
    bus.write(0x0301, state_.active_object_count);
    state_.object_cursor = static_cast<std::uint16_t>(
        (state_.object_cursor & 0xFF00) | static_cast<std::uint8_t>(destination - 16));
    bus.write(0, static_cast<std::uint8_t>(state_.object_cursor));
    state_.object_remove_source = static_cast<std::uint16_t>(0x0300 | source);
    state_.object_remove_source_written = true;
}

bool MazeRoomManager::compact_current_view_object(BootBus& bus) {
    const auto offset = static_cast<std::uint8_t>(state_.object_cursor);
    if ((offset & 15) != 0) return false;
    compact_object_record(bus, offset);
    return true;
}

bool MazeRoomManager::reorient_view_objects(BootBus& bus) {
    // $8B2D tests raw zero before four shifts. Nonzero multiples of sixteen
    // enter $8B43 at the header once, then descend through fifteen records.
    if (state_.active_object_count == 0) return true;
    state_.object_cursor = static_cast<std::uint16_t>(
        0x0300 | static_cast<std::uint8_t>(state_.active_object_count << 4));
    bus.write(0, static_cast<std::uint8_t>(state_.object_cursor));
    bus.write(1, 3);
    do {
        const auto offset = static_cast<std::uint8_t>(state_.object_cursor);
        const auto record = offset == 0 ? MazeObjectRecord::decode(encode_header(state_)) :
            state_.objects[offset / 16 - 1];
        const auto type = static_cast<std::uint8_t>(record.type & 0x3F);
        const auto index = static_cast<std::uint8_t>(4 * type + state_.movement_kind);
        const auto replacement = type < 0x18 ?
            bus.read(static_cast<std::uint16_t>(0x8B69 + index)) : 0;
        if (replacement == 0) {
            compact_object_record(bus, offset);
        } else {
            if (offset == 0) {
                state_.object_page_header = replacement;
                state_.object_page_stage = 0;
            } else {
                auto& object = state_.objects[offset / 16 - 1];
                object.type = replacement;
                object.stage = 0;
            }
            bus.write(static_cast<std::uint16_t>(0x0300 + offset), replacement);
            bus.write(static_cast<std::uint16_t>(0x0308 + offset), 0);
            state_.object_cursor = static_cast<std::uint16_t>(
                0x0300 | static_cast<std::uint8_t>(offset - 16));
            bus.write(0, static_cast<std::uint8_t>(state_.object_cursor));
        }
    } while (static_cast<std::uint8_t>(state_.object_cursor) != 0);
    return true;
}

} // namespace golgo13::decomp
