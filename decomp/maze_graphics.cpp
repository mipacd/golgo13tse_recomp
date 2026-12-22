#include "maze_room.hpp"
#include "maze_preview_bus.hpp"
#include "cpu_data_source.hpp"

#include <cassert>

namespace golgo13::decomp {
namespace {
std::uint16_t graphic_pointer(BootBus& bus, std::uint16_t address) {
    const auto low=bus.read(address);
    return static_cast<std::uint16_t>(low | (bus.read(address+1)<<8));
}

std::optional<std::uint8_t> graphic_byte(
    BootBus& bus, std::uint16_t pointer_address, std::uint8_t index) {
    // Resolve the pointer at each original indirect read. Publishing the
    // preceding byte may have changed the RAM supplying this byte.
    return detail::CpuDataSource(graphic_pointer(bus,pointer_address)).read(bus,index);
}
}

bool MazeRoomManager::select_target_graphic(
    BootBus& bus, HitTarget object, std::uint8_t graphic, std::uint8_t& cpu_x) {
    object.graphic_index=graphic;
    bus.write(object.address+5,graphic);
    cpu_x=static_cast<std::uint8_t>(graphic<<1);
    const auto table=static_cast<std::uint16_t>(0xB580+2*(object.type&0x3F));
    const detail::CpuDataSource types(table);

    // $60-$63 have named event-list owners on other maze paths. Here they
    // are the graphic-list and image pointers; retain both partial stores.
    const auto list_low=types.read(bus,0);
    if (!list_low) return false;
    state_.event_cell_list=static_cast<std::uint16_t>((state_.event_cell_list&0xFF00)|*list_low);
    bus.write(0x60,*list_low);
    const auto list_high=types.read(bus,1);
    if (!list_high) return false;
    state_.event_cell_list=static_cast<std::uint16_t>(*list_low|(*list_high<<8));
    bus.write(0x61,*list_high);

    const auto image_low=graphic_byte(bus,0x60,cpu_x);
    if (!image_low) return false;
    state_.event_facing_list=static_cast<std::uint16_t>((state_.event_facing_list&0xFF00)|*image_low);
    bus.write(0x62,*image_low);
    const auto image_high=graphic_byte(bus,0x60,static_cast<std::uint8_t>(cpu_x+1));
    if (!image_high) return false;
    state_.event_facing_list=static_cast<std::uint16_t>(*image_low|(*image_high<<8));
    bus.write(0x63,*image_high);

    const auto count=graphic_byte(bus,0x62,0);
    if (!count) return false;
    object.sprite_count=*count;
    bus.write(object.address+4,*count);
    // Both ASLs wrap before CLC/ADC. In particular, a count of 64 adds
    // zero bytes here; it is not a 256-byte capacity rejection.
    const auto bytes=static_cast<std::uint8_t>(*count<<2);
    if (unsigned(bytes)+object.oam_offset>=256) {
        object.oam_offset=0;
        bus.write(object.address+3,0);
        cpu_x=0x10;
    }
    return true;
}

std::optional<std::uint8_t> MazeRoomManager::try_select_current_graphic(
    BootBus& bus, std::uint8_t graphic) {
    if(bus.execution_contract()==ExecutionContract::ExclusiveUpdate) {
        const auto target=current_hit_target();if(!target)return std::nullopt;
        std::uint8_t cpu_x=0;
        if(!select_target_graphic(bus,*target,graphic,cpu_x))return std::nullopt;
        import_legacy_state(bus);return cpu_x;
    }
    detail::MazePreviewBus memory(bus);
    auto preview=*this;
    const auto target=preview.current_hit_target();
    if (!target) return std::nullopt;
    std::uint8_t cpu_x=0;
    if (!preview.select_target_graphic(memory,*target,graphic,cpu_x) || !memory.valid())
        return std::nullopt;
    const auto committed_target=current_hit_target();
    if (!committed_target) return std::nullopt;
    const bool complete=select_target_graphic(bus,*committed_target,graphic,cpu_x);
    assert(complete);
    if (!complete) return std::nullopt;
    import_legacy_state(bus);
    return cpu_x;
}

} // namespace golgo13::decomp
