#include "pan_zoom.hpp"
#include "pan_zoom_room_tables.hpp"

#include "audio_sequence.hpp"
#include "maze_preview_bus.hpp"
#include "pan_zoom_script_source.hpp"

namespace golgo13::decomp {
namespace {
std::uint16_t word(BootBus& bus, std::uint16_t address) {
    return static_cast<std::uint16_t>(bus.read(address) | (bus.read(address+1) << 8));
}
void write_word(BootBus& bus, std::uint16_t address, std::uint16_t value) {
    bus.write(address, static_cast<std::uint8_t>(value));
    bus.write(address+1, static_cast<std::uint8_t>(value >> 8));
}

// $C1F1 shifts a raw allocation index four times. ADC #4 then includes
// its outgoing carry (original bit four), before ($00),Y adds to $0310.
struct OamAllocationSelection {
    std::uint8_t raw_index;
    unsigned page_record() const noexcept { return 1 + (raw_index & 0x0F); }
    unsigned flags_offset() const noexcept { return 4 + ((raw_index & 0x10) != 0 ? 1 : 0); }
};

// $AD82 reads the same record layout even when the low-byte pointer wraps
// onto the page header. These are collision operands, not active-list slots.
struct HitCandidate {
    std::uint8_t type, y, x, packed_extent;
};
}

std::uint8_t PanZoomManager::allocate_object_oam(BootBus& bus) {
    // The fifteen physical OAM slots are cleared, including inactive records.
    for (unsigned i = 0; i < 15; ++i) {
        state_.objects[i].oam_offset = 0; bus.write(0x313+16*i, 0);
    }
    state_.source = 0x310; write_word(bus, 0, state_.source);
    auto cursor = bus.read(0xC347+static_cast<std::uint8_t>(state_.render_class << 1));
    state_.destination = static_cast<std::uint16_t>((state_.destination & 0xFF00) | cursor);
    bus.write(2, cursor);
    ++state_.object_list_work; bus.write(0x303, state_.object_list_work);
    if (state_.object_list_work >= state_.object_count) {
        state_.object_list_work = 0; bus.write(0x303, 0);
    }
    auto record = state_.object_list_work;
    state_.destination = static_cast<std::uint16_t>((record << 8) | cursor); bus.write(3, record);
    std::uint8_t visited = 0;
    do {
        const OamAllocationSelection selected{record};
        const auto physical_record = selected.page_record();
        // Depending on shift carry, this may read graphic_index and then
        // overwrite sprite_count_flags rather than writing oam_offset.
        if (page_record_byte(physical_record,selected.flags_offset()) != 0)
            store_page_record_byte(bus,physical_record,selected.flags_offset()-1,cursor);
        ++record; bus.write(3, record);
        if (record >= state_.object_count) { record = 0; bus.write(3, 0); }
        state_.destination = static_cast<std::uint16_t>((record << 8) | cursor);
        if ((page_record_byte(physical_record,0) & 0x80) != 0) {
            // The count is reread after the possible field-four overwrite.
            const unsigned end = cursor + unsigned((page_record_byte(physical_record,4) & 15) << 2);
            cursor = static_cast<std::uint8_t>(end); bus.write(2, cursor);
            state_.destination = static_cast<std::uint16_t>((record << 8) | cursor);
            if (end > 255) {
                store_page_record_byte(bus,physical_record,3,0);
                return visited; // $8D78 exits the whole allocation pass.
            }
        }
        ++visited;
    } while (visited < state_.object_count); // A zero count still takes one pass.
    return visited;
}

std::optional<std::uint8_t> PanZoomManager::project_object_unchecked(BootBus& bus) {
    if (state_.source < 0x300 || state_.source > 0x400 || (state_.source & 15) != 0)
        return std::nullopt;
    const unsigned record = (state_.source - 0x300) / 16;
    state_.records_remaining = page_record_byte(record,9) & 3; bus.write(4, state_.records_remaining);
    const bool borrow = page_record_byte(record,10) < state_.camera.fine;
    state_.packed_coordinate = static_cast<std::uint8_t>(page_record_byte(record,10)-state_.camera.fine);
    bus.write(5, state_.packed_coordinate);
    if (borrow) { --state_.records_remaining; bus.write(4, state_.records_remaining); }
    const auto page = static_cast<std::uint8_t>((state_.records_remaining & 3)-state_.camera.coarse);
    bool visible = false;
    if (page == 0) {
        store_page_record_byte(bus,record,2,state_.packed_coordinate);
        const auto y = static_cast<std::uint8_t>(page_record_byte(record,11)-state_.camera.vertical);
        if (y >= 8 && y < 0x90) {
            store_page_record_byte(bus,record,1,y); visible = true;
        }
    }
    store_page_record_byte(bus,record,0,
        static_cast<std::uint8_t>((page_record_byte(record,0) & 0x7F) | (visible ? 0x80 : 0)));
    // $C3FC runs after the screen/type stores, and exposes its list pointer
    // through $02/$03 before reading either indirect image-pointer byte.
    const auto table = state_.phase < 0x10 ? 0xA800 : state_.phase < 0x20 ? 0xB200 : 0xB580;
    const auto list = word(bus, static_cast<std::uint16_t>(table+2*(page_record_byte(record,0) & 0x3F)));
    // $C3FC writes the list pointer, image high byte, then image low byte.
    store_work_byte(bus,2,static_cast<std::uint8_t>(list));
    store_work_byte(bus,3,static_cast<std::uint8_t>(list >> 8));
    const auto index = static_cast<std::uint8_t>((page_record_byte(record,5) & 0x1F) << 1);
    const detail::PanZoomScriptSource images(list);
    const auto low = images.read(bus,index);
    const auto high = images.read(bus,static_cast<std::uint8_t>(index + 1));
    if (!low || !high) return std::nullopt;
    store_work_byte(bus,3,*high); store_work_byte(bus,2,*low);
    const detail::PanZoomScriptSource image(state_.destination);
    const auto flags = image.read(bus,0);
    if (!flags) return std::nullopt;
    store_page_record_byte(bus,record,4,*flags);
    const unsigned end = static_cast<std::uint8_t>(*flags << 2) + unsigned(page_record_byte(record,3));
    if (end > 255) {
        store_page_record_byte(bus,record,3,0);
        store_page_record_byte(bus,record,4,0);
    }
    return *low;
}

std::optional<std::uint8_t> PanZoomManager::project_object(BootBus& bus) {
    if(bus.execution_contract()==ExecutionContract::ExclusiveUpdate)return project_object_unchecked(bus);
    detail::MazePreviewBus preview_bus(bus); auto preview = *this;
    if (!preview.project_object_unchecked(preview_bus)) return std::nullopt;
    return project_object_unchecked(bus);
}

std::uint8_t PanZoomManager::mark_object_hits(BootBus& bus) {
    auto& box = state_.hit_box;
    box.end_y = static_cast<std::uint8_t>(box.y + ((box.packed_extent & 0xF0) >> 2));
    box.end_x = static_cast<std::uint8_t>(box.x + ((box.packed_extent & 0x0F) << 2));
    bus.write(8, box.end_y); bus.write(9, box.end_x);
    state_.source = 0x310; write_word(bus, 0, state_.source);
    auto remaining = state_.object_count; // LDX precedes the first record.
    do {
        const unsigned record = (state_.source & 0xFF) >> 4;
        const HitCandidate object{page_record_byte(record,0), page_record_byte(record,1),
            page_record_byte(record,2), page_record_byte(record,15)};
        bool hit = false;
        if ((object.type & 0xC0) == 0xC0 && object.packed_extent != 0) {
            state_.destination = static_cast<std::uint16_t>(object.y | (object.x << 8));
            write_word(bus, 2, state_.destination);
            const unsigned bottom = object.y + ((object.packed_extent & 0xF0) >> 2);
            state_.records_remaining = static_cast<std::uint8_t>(bottom);
            bus.write(4, state_.records_remaining);
            if (bottom <= 255) {
                const unsigned right = object.x + ((object.packed_extent & 0x0F) << 2);
                state_.packed_coordinate = static_cast<std::uint8_t>(right);
                bus.write(5, state_.packed_coordinate);
                if (right <= 255 && box.packed_extent != 0) {
                    // Preserve $ADEF-$AE21's comparisons, including wrapping
                    // query endpoints and asymmetric equality at the edges.
                    const bool y_overlap = box.y < bottom
                        ? box.end_y >= object.y : box.end_y < object.y;
                    const bool x_overlap = box.x < right
                        ? box.end_x >= object.x : box.end_x < object.x;
                    hit = y_overlap && x_overlap;
                }
            }
        }
        const auto mask = static_cast<std::uint8_t>(hit ? box.mask : 0);
        state_.literal = static_cast<std::uint16_t>((state_.literal & 0xFF00) | mask);
        bus.write(6, mask);
        store_page_record_byte(bus, record, 4,
            static_cast<std::uint8_t>((page_record_byte(record,4) & 0x1F) | mask));
        // Only the low pointer byte is advanced; the last record wraps to $0300.
        state_.source = static_cast<std::uint16_t>(0x300 | static_cast<std::uint8_t>(state_.source+16));
        bus.write(0, static_cast<std::uint8_t>(state_.source));
        --remaining;
    } while (remaining != 0); // X=0 wraps and visits 256 records.
    return 0; // DEX consumes the original $0301 count.
}

void PanZoomManager::write_sprite_byte(BootBus& bus, std::uint8_t offset, std::uint8_t value) {
    auto& sprite = state_.sprites[offset/4];
    switch (offset & 3) {
    case 0: sprite.y = value; break;
    case 1: sprite.tile = value; break;
    case 2: sprite.attributes = value; break;
    case 3: sprite.x = value; break;
    }
    bus.write(0x200+offset, value);
}

std::optional<std::uint8_t> PanZoomManager::render_shot_frame(BootBus& bus) {
    const auto index = static_cast<std::uint8_t>(state_.shot.stage << 1);
    const auto stream = word(bus, 0xB14A+index);
    const detail::PanZoomScriptSource source(stream);
    state_.source = stream; write_word(bus, 0, stream);
    const auto initial_count = source.read(bus, 0);
    if (!initial_count) return std::nullopt;
    auto sprites_remaining = *initial_count; bus.write(2, sprites_remaining);
    state_.destination = static_cast<std::uint16_t>((state_.destination & 0xFF00) | sprites_remaining);
    const auto duration = source.read(bus, 1);
    if (!duration) return std::nullopt;
    state_.shot.duration = *duration; bus.write(0x492, state_.shot.duration);
    std::uint8_t stream_offset = 2, oam_offset = 0x50;
    do {
        // Read each component after preceding writes. Sprite-buffer sources
        // can be changed by this frame, and $02 can be part of the stream.
        auto operand = source.read(bus, stream_offset);
        if (!operand) return std::nullopt;
        auto value = static_cast<std::uint8_t>(*operand+state_.camera.delta_y);
        write_sprite_byte(bus, oam_offset, value); ++oam_offset; ++stream_offset;
        for (unsigned i = 0; i < 2; ++i) {
            operand = source.read(bus, stream_offset);
            if (!operand) return std::nullopt;
            write_sprite_byte(bus, oam_offset, *operand); ++oam_offset; ++stream_offset;
        }
        operand = source.read(bus, stream_offset);
        if (!operand) return std::nullopt;
        value = static_cast<std::uint8_t>(*operand+state_.camera.delta_x);
        write_sprite_byte(bus, oam_offset, value); ++oam_offset; ++stream_offset;
        --sprites_remaining; bus.write(2, sprites_remaining);
    } while (sprites_remaining != 0); // Zero means 256 sprites, not an empty frame.
    state_.destination &= 0xFF00;
    if (state_.shot.stage == 3) write_sprite_byte(bus, 0x60, 0xF0);
    return oam_offset; // CPU X after $B0DC's final INX.
}

std::optional<std::uint8_t> PanZoomManager::advance_shot_animation_unchecked(
    BootBus& bus, SpriteMotionManager& sprites, AudioSequenceManager& audio,
    std::uint8_t pressed, std::uint8_t incoming_cpu_x) {
    if (state_.shot.state == 0) {
        const auto ammunition = sprites.state().ammo_low | sprites.state().ammo_high;
        if (state_.room == 0x69 ? (state_.special_variant & 0x7F) == 6 : ammunition == 0)
            return incoming_cpu_x;
        if (state_.failure_status != 0 || (pressed & 1) == 0) return incoming_cpu_x;
        const auto command = bus.read(0xB11F+PanZoomRoomTables(state_.room).relative_room());
        audio.queue_command(bus, command, incoming_cpu_x);
        sprites.spend_pan_zoom_round(bus);
        bus.gameplay_event(GameplayEvent::Projectile);
        state_.shot.state = 1; bus.write(0x490, 1);
        state_.camera.delta_y = state_.sprites[14].y; bus.write(0x493, state_.camera.delta_y);
        state_.camera.delta_x = state_.sprites[14].x; bus.write(0x494, state_.camera.delta_x);
        state_.shot.stage = 0; bus.write(0x491, 0);
        return render_shot_frame(bus);
    }
    --state_.shot.duration; bus.write(0x492, state_.shot.duration);
    if (state_.shot.duration != 0) return incoming_cpu_x;
    ++state_.shot.stage; bus.write(0x491, state_.shot.stage);
    if (state_.shot.stage == 4) {
        state_.shot.state = 0; bus.write(0x490, 0);
        for (std::uint8_t offset = 0x50; offset <= 0x60; offset += 4)
            write_sprite_byte(bus, offset, 0xF0);
        return incoming_cpu_x;
    }
    return render_shot_frame(bus);
}

std::optional<std::uint8_t> PanZoomManager::advance_shot_animation(BootBus& bus,
    SpriteMotionManager& sprites, AudioSequenceManager& audio,
    std::uint8_t pressed, std::uint8_t incoming_cpu_x) {
    if(bus.execution_contract()==ExecutionContract::ExclusiveUpdate)
        return advance_shot_animation_unchecked(bus,sprites,audio,pressed,incoming_cpu_x);
    detail::MazePreviewBus preview_bus(bus);
    auto preview = *this; auto preview_sprites = sprites; auto preview_audio = audio;
    if (!preview.advance_shot_animation_unchecked(preview_bus, preview_sprites,
            preview_audio, pressed, incoming_cpu_x)) return std::nullopt;
    return advance_shot_animation_unchecked(bus, sprites, audio, pressed, incoming_cpu_x);
}

} // namespace golgo13::decomp
