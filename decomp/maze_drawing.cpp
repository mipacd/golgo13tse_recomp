#include "maze_room.hpp"
#include "maze_preview_bus.hpp"
#include "frame_flow.hpp"
#include "ppu_stream.hpp"

namespace golgo13::decomp {
namespace {
struct DrawingReadbackPlan {
    unsigned tile_count;
    bool upload_has_known_terminator;
    std::uint16_t source_address;
    unsigned source_increment;

    static DrawingReadbackPlan decode(const std::array<std::uint8_t,68>& command) noexcept {
        const auto control = command[2];
        const unsigned count = (control & 0x3F) == 0 ? 64 : control & 0x3F;
        // Literal packets consume every sampled tile. A one-tile repeat
        // consumes that same single byte, then reaches the appended $FF.
        // Longer repeats can reinterpret unknown PPU data as new headers.
        return {count, (control & 0x40) == 0 || count == 1,
            static_cast<std::uint16_t>(((command[0] & 0x23) << 8) | command[1]),
            (control & 0x80) != 0 ? 32u : 1u};
    }

    bool can_upload(BootBus& bus, PpuStreamSourcePolicy source_policy) const {
        if (upload_has_known_terminator) return true;
        // If the adapter supplies stable mapped PPU bytes, validate the
        // actual future work stream, including its live RAM/scratch aliases.
        // Otherwise retain the proof for every possible tile assignment.
        detail::MazePreviewBus sampled(bus);
        bool known = true;
        for (unsigned index = 0; index < tile_count; ++index) {
            const auto tile = bus.peek_ppu_memory(static_cast<std::uint16_t>(
                (source_address + index*source_increment) & 0x3FFF));
            if (!tile) { known = false; break; }
            sampled.write(static_cast<std::uint16_t>(0x054D + index), *tile);
        }
        if (known) {
            sampled.write(static_cast<std::uint16_t>(0x054D + tile_count), 0xFF);
            return PpuCommandStreamParser{}.can_upload(sampled, 0x9077,
                source_policy);
        }
        // The fixed $9077 word selects $054A. Only the sampled payload is
        // unknown; $8FCD appends a known $FF. No production PPU read is due.
        constexpr unsigned stream = 0x054A, tiles = stream + 3;
        // Complete interrupts cannot supply stack bytes: their first
        // unavailable source after $054A is $0900. Standalone callers may
        // supply those bytes and retain the original I/O boundary instead.
        const unsigned source_end = source_policy == PpuStreamSourcePolicy::RejectStackRam ? 0x0900 : 0x2000;
        const auto ppu_control = bus.read(0xFF);
        struct Byte {
            std::uint8_t value;
            bool unknown;
        };
        const auto source = [&](unsigned address, unsigned cursor, unsigned increment) -> Byte {
            address &= 0x7FF;
            if (address >= tiles && address < tiles + tile_count) return {0, true};
            if (address == tiles + tile_count) return {0xFF, false};
            // $C100 mutates these bytes before a mirror can revisit them.
            if (address == 0) return {static_cast<std::uint8_t>(cursor), false};
            if (address == 1) return {static_cast<std::uint8_t>(cursor >> 8), false};
            if (address == 5) return {0x76, false}; // $C170's return word: $9076
            if (address == 6) return {0x90, false};
            if (address == 0xFF)
                return {static_cast<std::uint8_t>((ppu_control & 0xFB) | increment), false};
            return {bus.read(static_cast<std::uint16_t>(address)), false};
        };
        // Cursor strictly increases until the unavailable span. Each byte stores the
        // reachable PPUCTRL-bit-two states (bit zero: clear, bit one: set).
        // Unknown-byte choices are deliberately independent, including RAM
        // mirrors: this is a conservative proof for every tile assignment.
        std::array<std::uint8_t, 0x2000> reachable{};
        reachable[stream] = (ppu_control & 4) != 0 ? 2 : 1;
        unsigned furthest = stream;
        for (unsigned cursor = stream; cursor <= furthest; ++cursor) {
            for (unsigned increment : {0u, 4u}) {
                if ((reachable[cursor] & (increment == 0 ? 1 : 2)) == 0) continue;
                const auto high = source(cursor, cursor, increment);
                // Any negative high byte terminates, not just $FF. Unknown
                // highs also have continuing choices, which must all pass.
                if (!high.unknown && (high.value & 0x80) != 0) continue;
                if (cursor + 3 >= source_end) return false;
                const auto control = source(cursor + 2, cursor, increment);
                const unsigned choices = control.unknown ? 256 : 1;
                for (unsigned choice = 0; choice < choices; ++choice) {
                    const auto value = control.unknown ? choice : control.value;
                    const unsigned count = (value & 0x3F) == 0 ? 64 : value & 0x3F;
                    const unsigned consumed = (value & 0x40) != 0 ? 1 : count;
                    const unsigned next = cursor + 3 + consumed;
                    // Equality also fails: the next header is unavailable.
                    if (next >= source_end) return false;
                    reachable[next] |= (value & 0x80) != 0 ? 2 : 1;
                    if (next > furthest) furthest = next;
                }
            }
        }
        return true;
    }
};
std::uint16_t stream_word(BootBus& bus, std::uint16_t address) {
    return static_cast<std::uint16_t>(bus.read(address) |
        (bus.read(static_cast<std::uint16_t>(address + 1)) << 8));
}

}

bool MazeRoomManager::upload_view_stream(BootBus& bus, std::uint16_t inline_pointer,
                                        std::uint8_t* outgoing_cpu_x, PpuStreamSourcePolicy source_policy) {
    const auto call = static_cast<std::uint16_t>(inline_pointer - 3);
    if (bus.read(call) != 0x20 || bus.read(static_cast<std::uint16_t>(call + 1)) != 0 ||
        bus.read(static_cast<std::uint16_t>(call + 2)) != 0xC1) {
        import_legacy_state(bus);
        return false;
    }
    PpuCommandStreamParser stream;
    if (!stream.upload_unchecked(bus, inline_pointer, source_policy)) {
        import_legacy_state(bus);
        return false;
    }
    if (outgoing_cpu_x) *outgoing_cpu_x = stream.state().cpu_x;
    return true;
}

bool MazeRoomManager::upload_object_resource(BootBus& bus, std::uint16_t inline_pointer) {
    if (!upload_view_stream(bus, inline_pointer)) return false;
    state_.object_cursor = stream_word(bus, 0);
    state_.object_update_word = stream_word(bus, 2); // Mapped audio also uses $02/$03.
    state_.ppu_inline_return_address = stream_word(bus, 5);
    if (state_.object_remove_source_written)
        state_.object_remove_source = stream_word(bus, 4);
    for (const unsigned offset : {0u,1u,2u,3u,4u,5u,6u,8u,9u,10u})
        state_.view_bank_program[offset] = bus.read(static_cast<std::uint16_t>(offset));
    // Object dispatch has already overwritten the call program's $02/$03.
    state_.view_bank_program_written = false;
    return true;
}

void MazeRoomManager::read_drawing_tiles(BootBus& bus) {
    // $8FCD-$9005: direct PPUCTRL write, masked source page, dummy read,
    // 1-64 literal tiles, then a stream terminator in the RAM work buffer.
    const auto control = state_.ppu_work_stream[2];
    bus.write(0x2000, (control & 0x80) != 0 ? 4 : 0);
    const unsigned count = DrawingReadbackPlan::decode(state_.ppu_work_stream).tile_count;
    bus.read(0x2002);
    bus.write(0x2006, static_cast<std::uint8_t>(state_.ppu_work_stream[0] & 0x23));
    bus.write(0x2006, state_.ppu_work_stream[1]);
    bus.read(0x2007); // Discard the previous PPU read-buffer contents.
    for (unsigned i = 0; i < count; ++i) {
        const auto tile = bus.read(0x2007);
        state_.ppu_work_stream[3 + i] = tile;
        bus.write(static_cast<std::uint16_t>(0x054D + i), tile);
    }
    state_.ppu_work_stream[3 + count] = 0xFF;
    bus.write(static_cast<std::uint16_t>(0x054D + count), 0xFF);
}

bool MazeRoomManager::advance_drawing_request_unchecked(BootBus& bus, PpuStreamSourcePolicy source_policy) {
    // $9049 clears the queued request before resolving its word. ASL
    // wraps the index, so high-bit aliases select the same handler words.
    const auto index = static_cast<std::uint8_t>(state_.stage << 1);
    state_.stage = 0;
    bus.write(0x0502, 0);
    state_.drawing_cpu_x = index;
    state_.indirect_handler = stream_word(bus, static_cast<std::uint16_t>(0x9060 + index));
    bus.write(0x006D, static_cast<std::uint8_t>(state_.indirect_handler));
    bus.write(0x006E, static_cast<std::uint8_t>(state_.indirect_handler >> 8));
    const auto upload = [&](std::uint16_t inline_pointer) {
        if (!upload_view_stream(bus, inline_pointer, &state_.drawing_cpu_x, source_policy)) return false;
        state_.object_cursor = stream_word(bus, 0);
        state_.ppu_inline_return_address = stream_word(bus, 5);
        return true;
    };
    switch (state_.indirect_handler) {
    case 0x9070:
        return true;
    case 0x9074:
        return upload(0x9077);
    case 0x9071:
        // Admission depends on source consumption, not the future PPU value.
        if (stream_word(bus, 0x9077) != 0x054A ||
            !DrawingReadbackPlan::decode(state_.ppu_work_stream).can_upload(bus, source_policy))
            return false;
        read_drawing_tiles(bus);
        return upload(0x9077);
    case 0x907A:
        do {
            if (!upload(0x907D))
                return false;
            const std::uint8_t step = (state_.ppu_work_stream[2] & 0x80) != 0 ? 1 : 0x20;
            state_.drawing_cpu_x = step;
            const unsigned low = unsigned(state_.ppu_work_stream[1]) + step;
            state_.ppu_work_stream[1] = static_cast<std::uint8_t>(low);
            state_.ppu_work_stream[0] = static_cast<std::uint8_t>(
                state_.ppu_work_stream[0] + (low >> 8));
            bus.write(0x054B, state_.ppu_work_stream[1]);
            bus.write(0x054A, state_.ppu_work_stream[0]);
            state_.ppu_work_stream[5] = static_cast<std::uint8_t>(state_.ppu_work_stream[5] - 1);
            bus.write(0x054F, state_.ppu_work_stream[5]);
        } while (state_.ppu_work_stream[5] != 0);
        return true;
    case 0x0520:
        if (state_.ppu_upload_stub.call_opcode != 0x20 ||
            state_.ppu_upload_stub.uploader != 0xC100 ||
            state_.ppu_upload_stub.return_opcode != 0x60)
            return false;
        return upload(0x0523);
    case 0x90AA:
        return upload(0x90AD);
    case 0x90B7:
        set_ppu_mask(bus, static_cast<std::uint8_t>(bus.read(0x00FE) | 0x18));
        return true;
    case 0x90B0:
        bus.write(0x00FE, static_cast<std::uint8_t>(bus.read(0x00FE) | 8));
        return true;
    default:
        return false;
    }
}

bool MazeRoomManager::advance_drawing_request(BootBus& bus, PpuStreamSourcePolicy source_policy) {
    if(bus.execution_contract()==ExecutionContract::ExclusiveUpdate)
        return advance_drawing_request_unchecked(bus,source_policy);
    detail::MazePreviewBus preview_bus(bus);
    auto preview = *this;
    if (!preview.advance_drawing_request_unchecked(preview_bus, source_policy))
        return false;
    return advance_drawing_request_unchecked(bus, source_policy);
}

} // namespace golgo13::decomp
