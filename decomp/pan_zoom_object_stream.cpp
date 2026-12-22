#include "pan_zoom.hpp"
#include "pan_zoom_room_tables.hpp"

#include "cpu_data_source.hpp"
#include "maze_preview_bus.hpp"

namespace golgo13::decomp {

void PanZoomManager::advance_destination(BootBus& bus) {
    // INC $02 never carries into the destination's high byte.
    store_work_byte(bus, 2, static_cast<std::uint8_t>(state_.destination + 1));
}

void PanZoomManager::write_destination(BootBus& bus, std::uint8_t value) {
    const unsigned offset = state_.destination - 0x300;
    store_page_record_byte(bus, offset / 16, offset & 15, value);
}

std::optional<std::uint8_t> PanZoomManager::initialize_objects_unchecked(
    BootBus& bus, SpriteMotionManager& sprites) {
    state_.objects = {};
    for (unsigned i = 0; i < 240; ++i) bus.write(0x310 + i, 0);
    state_.object_list_work = 0; bus.write(0x303, 0);
    state_.exit_stage = 0; bus.write(0x495, 0);
    const auto index = PanZoomRoomTables(state_.room).object_list_offset();
    store_work_byte(bus, 0, bus.read(0x8B16 + index));
    store_work_byte(bus, 1, bus.read(0x8B17 + index));
    store_work_byte(bus, 2, 0x10); store_work_byte(bus, 3, 3);
    return decode_object_list_unchecked(bus, sprites, index);
}

std::optional<std::uint8_t> PanZoomManager::initialize_objects(
    BootBus& bus, SpriteMotionManager& sprites) {
    if(bus.execution_contract()==ExecutionContract::ExclusiveUpdate)return initialize_objects_unchecked(bus,sprites);
    detail::MazePreviewBus memory(bus);
    auto preview = *this; auto preview_sprites = sprites;
    if (!preview.initialize_objects_unchecked(memory, preview_sprites)) return std::nullopt;
    return initialize_objects_unchecked(bus, sprites);
}

std::optional<std::uint8_t> PanZoomManager::decode_object_stream(BootBus& bus,
    SpriteMotionManager& sprites, std::uint8_t incoming_cpu_x) {
    if(bus.execution_contract()==ExecutionContract::ExclusiveUpdate)return decode_object_list_unchecked(bus,sprites,incoming_cpu_x);
    detail::MazePreviewBus memory(bus);
    auto preview = *this; auto preview_sprites = sprites;
    if (!preview.decode_object_list_unchecked(memory, preview_sprites, incoming_cpu_x))
        return std::nullopt;
    return decode_object_list_unchecked(bus, sprites, incoming_cpu_x);
}

std::optional<std::uint8_t> PanZoomManager::decode_object_list_unchecked(BootBus& bus,
    SpriteMotionManager& sprites, std::uint8_t incoming_cpu_x) {
    const detail::CpuDataSource source(state_.source);
    const auto count = source.read(bus, 0);
    if (!count) return std::nullopt;
    state_.object_count = *count; bus.write(0x301, *count);
    if (*count == 0) return incoming_cpu_x;
    // Both original callers supply page three. Its entire byte domain is
    // owned by the typed header and fifteen physical object records.
    if ((state_.destination & 0xFF00) != 0x300) return std::nullopt;
    store_work_byte(bus, 4, *count);
    store_work_byte(bus, 2, static_cast<std::uint8_t>(state_.destination - 1));
    std::uint8_t cursor = 0;
    const auto copy_next = [&]() {
        ++cursor;
        advance_destination(bus); // $8AB1 precedes the indirect source read.
        const auto value = source.read(bus, cursor);
        if (!value) return false;
        write_destination(bus, *value);
        return true;
    };
    const auto coordinate = [&]() {
        const auto packed = source.read(bus, cursor);
        if (!packed) return false;
        store_work_byte(bus, 5, *packed);
        write_destination(bus, *packed >> 4);
        advance_destination(bus);
        write_destination(bus, static_cast<std::uint8_t>(*packed << 4));
        return true;
    };
    const auto copy_template = [&](std::uint8_t index) {
        advance_destination(bus);
        write_destination(bus, bus.read(static_cast<std::uint16_t>(state_.literal + index)));
    };
    do {
        ++cursor;
        const auto type = source.read(bus, cursor);
        if (!type) return std::nullopt;
        if (*type == 0x44 || *type == 0x45) {
            // $8ACB rereads the type after publishing the template pointer
            // and advancing $02. The stream can alias either scratch word.
            store_work_byte(bus, 6, *type == 0x44 ? 0x0E : 0x12);
            store_work_byte(bus, 7, 0x8B);
            advance_destination(bus);
            const auto current_type = source.read(bus, cursor);
            if (!current_type) return std::nullopt;
            write_destination(bus, *current_type);
            // $8AD8 stores only the low-byte ADC result, including at $FF.
            store_work_byte(bus, 2, static_cast<std::uint8_t>(state_.destination + 3));
            copy_template(0); copy_template(1);
            advance_destination(bus);
            ++cursor;
            const auto hits_remaining = source.read(bus, cursor);
            if (!hits_remaining) return std::nullopt;
            write_destination(bus, *hits_remaining);
            copy_template(2); copy_template(3);
            ++cursor; advance_destination(bus);
            if (!coordinate()) return std::nullopt;
            for (unsigned i = 0; i < 3; ++i) advance_destination(bus);
        } else {
            --cursor;
            if (!copy_next()) return std::nullopt;
            for (unsigned i = 0; i < 3; ++i) advance_destination(bus);
            for (unsigned i = 0; i < 5; ++i)
                if (!copy_next()) return std::nullopt;
            ++cursor; advance_destination(bus);
            if (!coordinate()) return std::nullopt;
            for (unsigned i = 0; i < 3; ++i)
                if (!copy_next()) return std::nullopt;
        }
        advance_destination(bus); advance_destination(bus);
        store_work_byte(bus, 4, static_cast<std::uint8_t>(state_.records_remaining - 1));
    } while (state_.records_remaining != 0);

    if (state_.room != 0x69 || state_.special_variant >= 3) return 0;
    const unsigned slot = (sprites.next_random_value(bus) & 1) == 0 ? 4 : 3;
    store_object_byte(bus, slot, 8, static_cast<std::uint8_t>(sprites.next_random_value(bus) | 0xC0));
    for (unsigned i = 1; i <= 2; ++i)
        store_object_byte(bus, i, 10, object_record_view(i).world_x_offset() | 4);
    state_.special_work_ac = 0; bus.write(0x4AC, 0);
    state_.special_work_ab = 3; bus.write(0x4AB, 3);
    return sprites.state().random_index;
}

} // namespace golgo13::decomp
