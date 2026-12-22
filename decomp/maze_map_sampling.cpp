#include "maze_room.hpp"
#include "maze_preview_bus.hpp"
#include "cpu_data_source.hpp"
#include "maze_world.hpp"

#include <cassert>

namespace golgo13::decomp {

std::optional<std::uint8_t> MazeRoomManager::sample_map_view_unchecked(BootBus& bus) {
    if(const auto* world=bus.maze_world()) {
        const auto* layout=world->layout(state_.selector);
        if(!layout || layout->identity!=state_.map_address || layout->width!=state_.width || layout->height!=state_.height)
            return std::nullopt;
        // Compatibility facings above two take the original west branch.
        const auto facing=state_.facing<3 ? static_cast<MazeFacing>(state_.facing) : MazeFacing::West;
        const auto sample=world->sample(state_.selector,{state_.grid_x,state_.grid_y,facing});
        if(!sample)return std::nullopt;
        state_.map_view=sample->view;
        const auto& view=state_.map_view;
        state_.object_cursor=static_cast<std::uint16_t>(view.forward_step | unsigned(view.side_step)<<8);
        state_.event_cell_list=layout->identity;
        state_.forward_path_selector=view.near_fields[0];

        // Output projection only. No scratch store below feeds the pure view
        // calculation; preserve order for existing consumers and saved state.
        bus.write(0x8f,static_cast<std::uint8_t>(state_.grid_y*state_.width+state_.grid_x));
        if(state_.facing==1 || state_.facing>=3){bus.write(1,view.side_step);bus.write(0,view.forward_step);}
        else {bus.write(0,view.forward_step);bus.write(1,view.side_step);}
        for(unsigned i=0;i<view.field_selectors.size();++i)bus.write(static_cast<std::uint16_t>(0x8c+i),view.field_selectors[i]);
        for(unsigned i=0;i<sample->offsets.size();++i)bus.write(static_cast<std::uint16_t>(0x8f+i),sample->offsets[i]);
        bus.write(0x60,static_cast<std::uint8_t>(layout->identity));bus.write(0x61,static_cast<std::uint8_t>(layout->identity>>8));
        for(int i=11;i>=0;--i)bus.write(static_cast<std::uint16_t>(0x8f+i),view.cell_bytes[static_cast<unsigned>(i)]);
        for(int depth=3;depth>=0;--depth)for(unsigned group=0;group<3;++group) {
            const unsigned index=group*4+static_cast<unsigned>(depth);
            bus.write(static_cast<std::uint16_t>(0x9b+index),view.near_fields[index]);
        }
        for(int i=7;i>=0;--i)bus.write(static_cast<std::uint16_t>(0xa7+i),view.far_fields[static_cast<unsigned>(i)]);
        return 0xff;
    }
    // $988E wraps the row-major index to a byte before any map access.
    const std::uint8_t base = static_cast<std::uint8_t>(
        state_.grid_y * state_.width + state_.grid_x);
    bus.write(0x008F, base);

    // $98A3 chooses forward/lateral steps and three packed-field selectors.
    // Facing values above three take the ROM's final (west) branch.
    auto& view = state_.map_view;
    const std::uint8_t negative_width = static_cast<std::uint8_t>(-state_.width);
    if (state_.facing == 0) {
        view.forward_step = negative_width;
        view.side_step = 0xFF;
    } else if (state_.facing == 1) {
        view.forward_step = 1;
        view.side_step = negative_width;
    } else if (state_.facing == 2) {
        view.forward_step = state_.width;
        view.side_step = 1;
    } else {
        view.forward_step = 0xFF;
        view.side_step = state_.width;
    }
    const std::uint8_t orientation = state_.facing == 0 ? 3 :
        state_.facing == 1 ? 0 : state_.facing == 2 ? 1 : 2;
    // East/west leaves store the width-derived side step first; north/south
    // store the forward step first. Keep that order for enclosing ROM parity.
    if (state_.facing == 1 || state_.facing >= 3) {
        bus.write(0x0001, view.side_step);
        bus.write(0x0000, view.forward_step);
    } else {
        bus.write(0x0000, view.forward_step);
        bus.write(0x0001, view.side_step);
    }
    state_.object_cursor = static_cast<std::uint16_t>(
        view.forward_step | (view.side_step << 8));
    for (std::uint8_t i = 0; i < view.field_selectors.size(); ++i) {
        view.field_selectors[i] = bus.read(static_cast<std::uint16_t>(
            0x98F0 + orientation + i));
        bus.write(static_cast<std::uint16_t>(0x008C + i),
                  view.field_selectors[i]);
    }

    // $98F6 builds three four-cell lanes: center, one side, other side.
    const std::array<std::uint8_t, 3> starts{
        base, static_cast<std::uint8_t>(base + view.side_step),
        static_cast<std::uint8_t>(base - view.side_step)};
    for (std::uint8_t lane = 0; lane < starts.size(); ++lane) {
        std::uint8_t offset = starts[lane];
        for (std::uint8_t depth = 0; depth < 4; ++depth) {
            const std::uint8_t index = static_cast<std::uint8_t>(4 * lane + depth);
            bus.write(static_cast<std::uint16_t>(0x008F + index), offset);
            offset = static_cast<std::uint8_t>(offset + view.forward_step);
        }
    }

    // $990C copies the map pointer to $60/$61, then replaces offsets with
    // map bytes in descending order. The indirect read adds an unsigned Y
    // offset to the full 16-bit pointer, including page crossing.
    state_.event_cell_list = state_.map_address; // shared $60/$61 scratch
    bus.write(0x0060, static_cast<std::uint8_t>(state_.map_address));
    bus.write(0x0061, static_cast<std::uint8_t>(state_.map_address >> 8));
    for (int i = 11; i >= 0; --i) {
        const std::uint8_t offset = bus.read(static_cast<std::uint16_t>(0x008F + i));
        const auto low=bus.read(0x60), high=bus.read(0x61);
        const auto cell=detail::CpuDataSource(static_cast<std::uint16_t>(low|(high<<8))).read(bus,offset);
        if (!cell) return std::nullopt;
        view.cell_bytes[static_cast<std::size_t>(i)] = *cell;
        bus.write(static_cast<std::uint16_t>(0x008F + i),
                  view.cell_bytes[static_cast<std::size_t>(i)]);
    }

    // $9943 selects zero, two, four or six LSRs. Selectors above two
    // all use the six-shift path; a raw selector is not a shift count.
    const auto field = [](std::uint8_t cell, std::uint8_t selector) {
        const unsigned shifts=selector<3 ? 2*selector : 6;
        return static_cast<std::uint8_t>((cell >> shifts) & 0x03);
    };
    for (int depth = 3; depth >= 0; --depth) {
        const std::uint8_t cell = view.cell_bytes[static_cast<std::size_t>(depth)];
        for (std::uint8_t group = 0; group < 3; ++group) {
            const std::size_t index = static_cast<std::size_t>(4 * group + depth);
            const std::uint8_t selector = view.field_selectors[
                group == 0 ? 1 : group == 1 ? 0 : 2];
            view.near_fields[index] = field(cell, selector);
            bus.write(static_cast<std::uint16_t>(0x009B + index),
                      view.near_fields[index]);
        }
    }
    state_.forward_path_selector = view.near_fields[0]; // shared $9B
    for (int i = 7; i >= 0; --i) {
        view.far_fields[static_cast<std::size_t>(i)] = field(
            view.cell_bytes[static_cast<std::size_t>(i + 4)],
            view.field_selectors[1]);
        bus.write(static_cast<std::uint16_t>(0x00A7 + i),
                  view.far_fields[static_cast<std::size_t>(i)]);
    }
    return 0xFF; // The final far-field DEX loop exits at X=$FF.
}

std::optional<std::uint8_t> MazeRoomManager::try_sample_map_view(BootBus& bus) {
    const bool exclusive=bus.execution_contract()==ExecutionContract::ExclusiveUpdate;
    if(!exclusive) {
        detail::MazePreviewBus memory(bus); auto preview=*this;
        if (!preview.sample_map_view_unchecked(memory) || !memory.valid()) return std::nullopt;
    }
    const auto result=sample_map_view_unchecked(bus);
    assert(result || exclusive);
    if (result) import_legacy_state(bus);
    return result;
}

bool MazeRoomManager::sample_map_view(BootBus& bus) {
    return try_sample_map_view(bus).has_value();
}

} // namespace golgo13::decomp
