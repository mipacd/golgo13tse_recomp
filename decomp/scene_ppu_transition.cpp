#include "scene_ppu_transition.hpp"
#include "scene_ppu_dispatch.hpp"
#include "encounter_manager.hpp"

namespace golgo13::decomp {

namespace {
void set_transition_byte(BootBus& bus, std::uint16_t address,
                         std::uint8_t& field, std::uint8_t value) {
    field = value;
    bus.write(address, value);
}

void set_ppu_address(BootBus& bus, std::uint8_t high, std::uint8_t low) {
    bus.write(0x2006, high);
    bus.write(0x2006, low);
}

void draw_transition_strip(BootBus& bus, std::uint8_t cursor_base,
                           std::uint8_t offset, std::uint8_t template_index,
                           bool clear) {
    // $827C: one 16-tile strip, wrapping at nametable column 32.
    bus.write(0x0000, offset);
    bus.write(0x0005, clear ? 0xFF : 0); // Caller prepares these before $827C.
    set_ppu_control(bus, static_cast<std::uint8_t>(bus.read(0x00FF) & ~4u));
    const std::uint8_t start = static_cast<std::uint8_t>(cursor_base + offset);
    bus.write(0x0001, start);
    std::uint8_t column = static_cast<std::uint8_t>(start & 0x1F);
    bus.write(0x0002, column);
    bus.write(0x0003, 0x10);
    set_ppu_address(bus, 0x20, start);
    for (std::uint8_t i = 0; i < 16; ++i) {
        const std::uint8_t tile = clear ? 0xFF : bus.read(static_cast<std::uint16_t>(
            0x82DE + static_cast<std::uint8_t>(template_index + i)));
        bus.write(0x2007, tile);
        column = static_cast<std::uint8_t>(column + 1);
        bus.write(0x0002, column);
        if (column == 0x20)
            set_ppu_address(bus, 0x20, static_cast<std::uint8_t>(start & 0xE0));
        bus.write(0x0003, static_cast<std::uint8_t>(0x0F - i));
    }
}
} // namespace

bool EncounterManager::advance_scene_ppu_transition(BootBus& bus) {
    const auto dispatch = ScenePpuDispatch::read(bus, state_.ppu_transition_state);
    if (!dispatch) return false;
    const auto target = static_cast<std::uint16_t>(dispatch->handler);
    bus.write(0, static_cast<std::uint8_t>(target));
    bus.write(1, static_cast<std::uint8_t>(target >> 8));
    using Handler = ScenePpuHandler;
    switch (dispatch->handler) {
    case Handler::BeginCapture:
        initialize_ppu_cursor(bus, bus.read(0x0019));
        set_transition_byte(bus, 0x0422, state_.transition_text_offset, 0);
        set_transition_byte(bus, 0x0421, state_.ppu_transition_state,
                            static_cast<std::uint8_t>(state_.ppu_transition_state + 1));
        [[fallthrough]];
    case Handler::Capture: {
        // $809F-$812A: capture 16 nametable tiles per call, with the
        // PPUDATA dummy read repeated if the row wraps at column 32.
        set_ppu_control(bus, static_cast<std::uint8_t>(bus.read(0x00FF) & ~4u));
        bus.write(0x0000, 0x10);
        std::uint8_t saved = state_.transition_text_offset;
        bus.read(0x2002);
        set_ppu_address(bus, 0x20, state_.ppu_cursor);
        std::uint8_t column = static_cast<std::uint8_t>(state_.ppu_cursor & 0x1F);
        bus.write(0x0002, column);
        bus.read(0x2007);
        for (std::uint8_t tile = 0; tile < 16; ++tile) {
            const std::uint8_t value = bus.read(0x2007);
            write_transition_capture(bus,saved,value);
            saved = static_cast<std::uint8_t>(saved + 1);
            column = static_cast<std::uint8_t>(column + 1);
            bus.write(0x0002, column);
            if (column == 0x20) {
                column = 0;
                bus.write(0x0002, 0);
                set_ppu_address(bus, 0x20,
                    static_cast<std::uint8_t>(state_.ppu_cursor & 0xE0));
                bus.read(0x2007);
            }
            bus.write(0x0000, static_cast<std::uint8_t>(0x0F - tile));
        }
        const std::uint16_t next = static_cast<std::uint16_t>(
            state_.ppu_cursor + 0x20);
        set_transition_byte(bus, 0x0425, state_.ppu_cursor,
                            static_cast<std::uint8_t>(next));
        set_transition_byte(bus, 0x0426, state_.ppu_cursor_high,
            static_cast<std::uint8_t>(state_.ppu_cursor_high + (next >> 8)));
        set_transition_byte(bus, 0x0422, state_.transition_text_offset, saved);
        if (saved != 0x40)
            return true;
        bus.read(0x2002);
        set_ppu_address(bus, 0x23, 0xC8);
        bus.read(0x2007);
        for (std::uint16_t i = 0; i < state_.transition_attributes.size(); ++i) {
            state_.transition_attributes[i] = bus.read(0x2007);
            bus.write(static_cast<std::uint16_t>(0x0480 + i),
                      state_.transition_attributes[i]);
        }
        set_transition_byte(bus, 0x0421, state_.ppu_transition_state,
                            static_cast<std::uint8_t>(state_.ppu_transition_state + 1));
        set_transition_byte(bus, 0x0422, state_.transition_text_offset, 0);
    }
    [[fallthrough]]; // $8128 enters $812B: draw the first strip immediately.
    case Handler::DrawFrame: {
        // $812B-$819B: four template strips, then four $FF attributes.
        const std::uint8_t chunk = state_.transition_text_offset;
        if (chunk < 4) {
            const std::uint8_t template_index = chunk == 0 ? 0 :
                chunk == 3 ? 0x20 : 0x10;
            draw_transition_strip(bus, state_.ppu_cursor_base,
                static_cast<std::uint8_t>(chunk << 5), template_index, false);
            set_transition_byte(bus, 0x0422, state_.transition_text_offset,
                static_cast<std::uint8_t>(chunk + 1));
            return true;
        }
        std::uint8_t attribute = state_.ppu_attribute_index;
        bus.write(0x0000, attribute);
        bus.write(0x0001, 4);
        for (unsigned i = 0; i < 4; ++i) {
            bus.read(0x2002);
            set_ppu_address(bus, 0x23,
                static_cast<std::uint8_t>(0xC8 + attribute));
            bus.write(0x2007, 0xFF);
            attribute = static_cast<std::uint8_t>(attribute + 1);
            bus.write(0x0000, attribute); // INC before the separate AND/store.
            attribute &= 7;
            bus.write(0x0000, attribute);
            bus.write(0x0001, static_cast<std::uint8_t>(3 - i));
        }
        set_transition_byte(bus, 0x0421, state_.ppu_transition_state,
                            static_cast<std::uint8_t>(state_.ppu_transition_state + 1));
        set_transition_byte(bus, 0x0422, state_.transition_text_offset, 0);
    }
    [[fallthrough]]; // $8199's store enters $819C in the same call.
    case Handler::DrawText:
        // $819C-$81E0: a pending text tile advances within its row.
        if (state_.transition_text_ready == 0)
            return true;
        set_transition_byte(bus, 0x041F, state_.transition_text_delay, 0);
        bus.read(0x2002);
        set_ppu_address(bus, 0x20, state_.ppu_cursor);
        bus.write(0x2007, state_.transition_text_tile);
        set_transition_byte(bus, 0x0425, state_.ppu_cursor,
            (state_.ppu_cursor & 0x1F) == 0x1F ?
                static_cast<std::uint8_t>(state_.ppu_cursor & 0xE0) :
                static_cast<std::uint8_t>(state_.ppu_cursor + 1));
        set_transition_byte(bus, 0x0427, state_.transition_text_ready, 0);
        set_transition_byte(bus, 0x0423, state_.transition_text_tile, 0xFF);
        return true;
    case Handler::Wait: {
        const std::uint8_t delay = static_cast<std::uint8_t>(
            state_.transition_text_delay + 1);
        set_transition_byte(bus, 0x041F, state_.transition_text_delay, delay);
        if (delay < 0x0E)
            return true;
        set_transition_byte(bus, 0x041F, state_.transition_text_delay, 0);
        set_transition_byte(bus, 0x0422, state_.transition_text_offset, 0);
        set_transition_byte(bus, 0x0421, state_.ppu_transition_state,
                            static_cast<std::uint8_t>(state_.ppu_transition_state + 1));
        return true;
    }
    case Handler::ClearRowZero:
    case Handler::ClearRowOne:
    case Handler::ClearRowTwo:
    case Handler::ClearRowThree:
        draw_transition_strip(bus, state_.ppu_cursor_base,
            dispatch->handler == Handler::ClearRowZero ? 0 :
                dispatch->handler == Handler::ClearRowOne ? 0x20 :
                dispatch->handler == Handler::ClearRowTwo ? 0x40 : 0x60,
            0, true);
        set_transition_byte(bus, 0x0421, state_.ppu_transition_state,
                            static_cast<std::uint8_t>(state_.ppu_transition_state + 1));
        return true;
    case Handler::RestoreAttributes: {
        // $821C-$825C: restore four attributes, resetting PPUADDR if the
        // eight-byte attribute row wraps during the write.
        set_ppu_control(bus, static_cast<std::uint8_t>(bus.read(0x00FF) & ~4u));
        std::uint8_t attribute = state_.ppu_attribute_index;
        bus.write(0x0000, attribute);
        bus.write(0x0001, 4);
        bus.read(0x2002);
        set_ppu_address(bus, 0x23, static_cast<std::uint8_t>(0xC8 + attribute));
        for (unsigned i = 0; i < 4; ++i) {
            // $8240 adds the first raw byte index to $0480. Only later
            // iterations mask the incremented index to the eight-byte row.
            bus.write(0x2007, read_transition_buffer(bus,static_cast<std::uint16_t>(64 + attribute)));
            bus.write(0x0001, static_cast<std::uint8_t>(3 - i));
            if (i == 3)
                break;
            attribute = static_cast<std::uint8_t>(attribute + 1);
            bus.write(0x0000, attribute);
            attribute &= 7;
            bus.write(0x0000, attribute);
            if (attribute == 0) {
                bus.read(0x2002);
                set_ppu_address(bus, 0x23, 0xC8);
            }
        }
        set_transition_byte(bus, 0x0421, state_.ppu_transition_state,
                            static_cast<std::uint8_t>(state_.ppu_transition_state + 1));
        return true;
    }
    case Handler::RestoreTiles: {
        // $9362-$9410: replay two saved tiles each frame according to the
        // ROM's (run length, destination step, saved-index step) triples.
        if (state_.transition_text_offset == 0) {
            set_transition_byte(bus, 0x0429, state_.restore_saved_index, 0);
            set_transition_byte(bus, 0x0428, state_.restore_tile_offset, 0);
            set_transition_byte(bus, 0x042C, state_.restore_run_remaining,
                                bus.read(0x9411));
            set_transition_byte(bus, 0x042A, state_.restore_tile_step,
                                bus.read(0x9412));
            set_transition_byte(bus, 0x042B, state_.restore_saved_step,
                                bus.read(0x9413));
            set_transition_byte(bus, 0x0422, state_.transition_text_offset, 3);
        }
        bus.write(0x0000, 2);
        for (unsigned draw = 0; draw < 2; ++draw) {
            std::uint8_t cursor = state_.ppu_cursor_base;
            bus.write(0x0002, cursor);
            const std::uint8_t column = static_cast<std::uint8_t>(cursor & 0x1F);
            bus.write(0x0001, column);
            const std::uint8_t offset_in_row = static_cast<std::uint8_t>(
                state_.restore_tile_offset & 0x0F);
            if (static_cast<unsigned>(column) + offset_in_row >= 0x20) {
                cursor = static_cast<std::uint8_t>(cursor - 0x20);
                bus.write(0x0002, cursor);
            }
            bus.read(0x2002);
            set_ppu_address(bus, 0x20,
                static_cast<std::uint8_t>(state_.restore_tile_offset + cursor));
            const std::uint8_t saved = state_.restore_saved_index;
            const std::uint8_t tile = read_transition_buffer(bus,saved);
            bus.write(0x2007, tile);
            set_transition_byte(bus, 0x042C, state_.restore_run_remaining,
                static_cast<std::uint8_t>(state_.restore_run_remaining - 1));
            if (state_.restore_run_remaining == 0) {
                // $93F3/$93FA use INY between the triple's reads. Wrap the
                // byte cursor before adding it to the absolute ROM base.
                auto pattern = state_.transition_text_offset;
                const std::uint8_t length = bus.read(static_cast<std::uint16_t>(0x9411 + pattern));
                if (length == 0xFF) {
                    state_.route = BankThreeRoute::None;
                    bus.write(0x0402, 0);
                    set_transition_byte(bus, 0x0421, state_.ppu_transition_state, 0);
                    return true;
                }
                set_transition_byte(bus, 0x042C, state_.restore_run_remaining, length);
                ++pattern;
                set_transition_byte(bus, 0x042A, state_.restore_tile_step,
                    bus.read(static_cast<std::uint16_t>(0x9411 + pattern)));
                ++pattern;
                set_transition_byte(bus, 0x042B, state_.restore_saved_step,
                    bus.read(static_cast<std::uint16_t>(0x9411 + pattern)));
                set_transition_byte(bus, 0x0422, state_.transition_text_offset,
                    static_cast<std::uint8_t>(state_.transition_text_offset + 3));
            }
            set_transition_byte(bus, 0x0428, state_.restore_tile_offset,
                static_cast<std::uint8_t>(state_.restore_tile_offset +
                                          state_.restore_tile_step));
            set_transition_byte(bus, 0x0429, state_.restore_saved_index,
                static_cast<std::uint8_t>(state_.restore_saved_index +
                                          state_.restore_saved_step));
            bus.write(0x0000, static_cast<std::uint8_t>(1 - draw));
        }
        return true;
    }
    default:
        return false;
    }
}

std::uint16_t scene_ppu_state_target(BootBus& bus) {
    EncounterManager manager;
    manager.import_legacy_state(bus);
    return manager.ppu_state_target(bus);
}

void initialize_scene_ppu_cursor(BootBus& bus) {
    EncounterManager manager;
    manager.import_legacy_state(bus);
    manager.initialize_ppu_cursor(bus, bus.read(0x0019));
}

} // namespace golgo13::decomp
