#include "room_palette.hpp"
#include "encounter_manager.hpp"

#include <array>
#include <cstdint>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>

using namespace golgo13::decomp;

namespace {

void expect_at(bool ok, int line) {
    if (!ok) throw std::runtime_error("room palette differs at line " +
                                      std::to_string(line));
}
#define expect(...) expect_at((__VA_ARGS__), __LINE__)

class MemoryBus final : public BootBus {
public:
    std::array<std::uint8_t, 65536> memory{};
    MemoryBus() {
        // Original bank-three $82C8 words, needed by actual-target dispatch.
        constexpr std::array<std::uint16_t,11> ppu_targets{{
            0x8094,0x809F,0x812B,0x819C,0x81E1,0x81FC,0x8201,0x8206,0x820B,0x821C,0x825D}};
        for (unsigned i=0;i<ppu_targets.size();++i) {
            memory[0x82C8+2*i]=static_cast<std::uint8_t>(ppu_targets[i]);
            memory[0x82C9+2*i]=static_cast<std::uint8_t>(ppu_targets[i]>>8);
        }
    }
    std::vector<std::uint8_t> ppu_data;
    std::vector<std::uint8_t> ppu_address;
    std::vector<std::uint8_t> ppu_mask;
    std::vector<std::uint8_t> prg_serial_writes;
    bool trace_ppu_reads = false;
    unsigned ppu_data_reads = 0;
    unsigned ppu_status_reads = 0;
    std::uint8_t read(std::uint16_t address) override {
        if (trace_ppu_reads && address == 0x2007)
            return static_cast<std::uint8_t>(++ppu_data_reads);
        if (trace_ppu_reads && address == 0x2002)
            ++ppu_status_reads;
        return memory[address];
    }
    void write(std::uint16_t address, std::uint8_t value) override {
        memory[address] = value;
        if (address == 0x2007) ppu_data.push_back(value);
        if (address == 0x2006) ppu_address.push_back(value);
        if (address == 0x2001) ppu_mask.push_back(value);
        if (address == 0xFFFF) prg_serial_writes.push_back(value);
    }
    void wait_for_vblank() override {}
    void set_interrupts_enabled(bool) override {}
    void set_stack_pointer(std::uint8_t) override {}
};

void check_rom(const char* path) {
    std::ifstream rom(path, std::ios::binary);
    expect(static_cast<bool>(rom));
    rom.seekg(16 + 0x1C * 4096 + 0xCE9);
    std::array<std::uint8_t, 3> bytes{};
    rom.read(reinterpret_cast<char*>(bytes.data()), bytes.size());
    expect(rom.gcount() == 3 && bytes[0] == 0xA5 && bytes[1] == 0x35);
    rom.seekg(16 + 0x1C * 4096 + 0xD74);
    rom.read(reinterpret_cast<char*>(bytes.data()), bytes.size());
    expect(rom.gcount() == 3 && bytes[0] == 0xA9 && bytes[1] == 0);
    rom.seekg(16 + 0x1C * 4096 + 0xD54);
    rom.read(reinterpret_cast<char*>(bytes.data()), bytes.size());
    expect(rom.gcount() == 3 && bytes ==
           std::array<std::uint8_t, 3>({0x20, 0xE0, 0xCD}));
    rom.seekg(16 + 0x1C * 4096 + 0xD57);
    rom.read(reinterpret_cast<char*>(bytes.data()), bytes.size());
    expect(rom.gcount() == 3 && bytes ==
           std::array<std::uint8_t, 3>({0x20, 0xAB, 0xD0}));
}

void check_scroll_band_addresses(const char* path) {
    std::ifstream rom(path, std::ios::binary);
    expect(static_cast<bool>(rom));
    rom.seekg(16 + 0x1C * 4096 + 0xE7E);
    std::array<std::uint8_t, 28> instructions{};
    rom.read(reinterpret_cast<char*>(instructions.data()), instructions.size());
    expect(rom.gcount() == static_cast<std::streamsize>(instructions.size()));
    expect(instructions[0] == 0xA5 && instructions[1] == 0x19 &&
           instructions[2] == 0x29 && instructions[3] == 0xF0 &&
           instructions[4] == 0x4A && instructions[5] == 0x4A &&
           instructions[6] == 0xAA && instructions[7] == 0xBD &&
           instructions[8] == 0x9A && instructions[9] == 0xCE &&
           instructions[27] == 0x60);
    std::array<std::uint8_t, 64> table{};
    rom.read(reinterpret_cast<char*>(table.data()), table.size());
    expect(rom.gcount() == static_cast<std::streamsize>(table.size()));

    MemoryBus bus;
    for (unsigned i = 0; i < table.size(); ++i)
        bus.memory[0xCE9A + i] = table[i];
    RoomPaletteManager palette;
    for (unsigned band = 0; band < 16; ++band) {
        const unsigned record = band * 4;
        expect(table[record] == band * 2 && table[record + 1] == 0x20 &&
               table[record + 2] == 0xC0 + band / 2 &&
               table[record + 3] == 0x23);
        for (unsigned subpixel : {0u, 8u, 15u}) {
            palette.select_scroll_band_addresses(bus,
                static_cast<std::uint8_t>(band * 16 + subpixel));
            expect(palette.state().row_address_low == table[record] &&
                   palette.state().row_address_high == table[record + 1] &&
                   palette.state().attribute_address_low == table[record + 2] &&
                   palette.state().attribute_address_high == table[record + 3]);
            expect(bus.memory[0x001C] == table[record] &&
                   bus.memory[0x001D] == table[record + 1] &&
                   bus.memory[0x001E] == table[record + 2] &&
                   bus.memory[0x001F] == table[record + 3]);
        }
    }
}

void check_attribute_capture(const char* path) {
    std::ifstream rom(path, std::ios::binary);
    expect(static_cast<bool>(rom));
    rom.seekg(16 + 0x1C * 4096 + 0xEDA);
    std::array<std::uint8_t, 57> instructions{};
    rom.read(reinterpret_cast<char*>(instructions.data()), instructions.size());
    expect(rom.gcount() == static_cast<std::streamsize>(instructions.size()));
    expect(instructions[0] == 0xA5 && instructions[1] == 0xFF &&
           instructions[2] == 0x29 && instructions[3] == 0xFB &&
           instructions[4] == 0x20 && instructions[5] == 0xFD &&
           instructions[6] == 0xC1 && instructions[56] == 0x60);

    MemoryBus bus;
    bus.trace_ppu_reads = true;
    bus.memory[0x00FF] = 0xB4;
    RoomPaletteManager palette;
    RoomPaletteState state;
    state.attribute_address_high = 0x23;
    state.attribute_address_low = 0xC3;
    palette.restore(state);
    palette.capture_scroll_band_attributes(bus);
    expect(bus.memory[0x00FF] == 0xB0 && bus.memory[0x2000] == 0xB0);
    expect(bus.ppu_address == std::vector<std::uint8_t>({0x23, 0xC3}));
    expect(bus.ppu_status_reads == 1 && bus.ppu_data_reads == 65);
    for (unsigned row = 0; row < 8; ++row) {
        const std::uint8_t captured = static_cast<std::uint8_t>(2 + row * 8);
        expect(palette.state().attributes[row] == captured &&
               bus.memory[0x00E0 + row] == captured);
    }
}

void check_tile_lookup(const char* path) {
    std::ifstream rom(path, std::ios::binary);
    expect(static_cast<bool>(rom));
    rom.seekg(16 + 0x1C * 4096 + 0xF13);
    std::array<std::uint8_t, 7> entry{};
    rom.read(reinterpret_cast<char*>(entry.data()), entry.size());
    expect(rom.gcount() == static_cast<std::streamsize>(entry.size()));
    expect(entry == std::array<std::uint8_t, 7>({
        0xA5, 0x18, 0x0A, 0xAA, 0xA5, 0x15, 0xC9}));
    rom.seekg(16 + 0x1C * 4096 + 0xF74);
    std::array<std::uint8_t, 16> families{};
    rom.read(reinterpret_cast<char*>(families.data()), families.size());
    expect(rom.gcount() == static_cast<std::streamsize>(families.size()));
    expect(families[4] == 0xF5 && families[5] == 0xA0 &&
           families[0] == 0x55 && families[1] == 0x91);

    MemoryBus bus;
    for (unsigned i = 0; i < families.size(); ++i)
        bus.memory[0xCF74 + i] = families[i];
    bus.memory[0x0111] = 2;
    bus.memory[0x0166] = 0x12;
    bus.memory[0x0167] = 0xAF;
    bus.memory[0x85D8] = 0xE7; // First descriptor at $85D5 + band 3.
    bus.memory[0x8FA8] = 0x1F; // Second at $8FA5 + band 3.
    RoomPaletteManager palette;
    RoomPaletteState state;
    state.pending_tile_upload = 1;
    palette.restore(state);
    palette.prepare_tile_lookup(bus, 3, 0x38, 2);
    expect(palette.state().tile_lookup.packed_row_offsets ==
           std::array<std::uint8_t, 2>({0x12, 0xAF}));
    expect(palette.state().tile_lookup.descriptor_table_addresses ==
           std::array<std::uint16_t, 2>({0x85D5, 0x8FA5}));
    expect(palette.state().tile_lookup.row_descriptors ==
           std::array<std::uint8_t, 2>({0xE7, 0x1F}));
    expect(palette.state().tile_lookup.tile_lookup_addresses ==
           std::array<std::uint16_t, 2>({0xA82D, 0xA1ED}));
    expect(bus.memory[0x0000] == 0x12 && bus.memory[0x0001] == 0xAF &&
           bus.memory[0x0002] == 0xD5 && bus.memory[0x0003] == 0x85 &&
           bus.memory[0x0004] == 0xA5 && bus.memory[0x0005] == 0x8F &&
           bus.memory[0x0006] == 0xE7 && bus.memory[0x0007] == 0x1F &&
           bus.memory[0x0020] == 0x2D && bus.memory[0x0021] == 0xA8 &&
           bus.memory[0x0022] == 0xED && bus.memory[0x0023] == 0xA1);

    MemoryBus restored_bus;
    palette.export_legacy_state(restored_bus);
    RoomPaletteManager restored;
    restored.import_legacy_state(restored_bus);
    expect(restored.state().tile_lookup.tile_lookup_addresses ==
           palette.state().tile_lookup.tile_lookup_addresses);

    // Marker two chooses the next pair, and $7F coarse scroll wraps the
    // eight-bit X index from $FE + 2 back to zero.
    bus.memory[0x0160] = 0x00;
    bus.memory[0x0161] = 0x01;
    bus.memory[0x84B5] = 0x00;
    bus.memory[0x84C5] = 0x20;
    bus.memory[0x0111] = 0;
    state.pending_tile_upload = 2;
    palette.restore(state);
    palette.prepare_tile_lookup(bus, 0x7F, 0, 0);
    expect(palette.state().tile_lookup.descriptor_table_addresses ==
           std::array<std::uint16_t, 2>({0x84B5, 0x84C5}));
    expect(palette.state().tile_lookup.tile_lookup_addresses ==
           std::array<std::uint16_t, 2>({0x9155, 0x9255}));
}

void check_tile_row_decode(const char* path) {
    std::ifstream rom(path, std::ios::binary);
    expect(static_cast<bool>(rom));
    rom.seekg(16 + 0x1C * 4096 + 0xFC2);
    std::array<std::uint8_t, 8> entry{};
    rom.read(reinterpret_cast<char*>(entry.data()), entry.size());
    expect(rom.gcount() == static_cast<std::streamsize>(entry.size()));
    expect(entry == std::array<std::uint8_t, 8>({
        0xA0, 0x00, 0xB1, 0x20, 0x29, 0x3F, 0x0A, 0x0A}));
    rom.seekg(16 + 0x1D * 4096 + 0x000);
    std::array<std::uint8_t, 3> bank_boundary{};
    rom.read(reinterpret_cast<char*>(bank_boundary.data()), bank_boundary.size());
    expect(rom.gcount() == static_cast<std::streamsize>(bank_boundary.size()));
    expect(bank_boundary == std::array<std::uint8_t, 3>({0x48, 0xB9, 0x00}));
    rom.seekg(16 + 0x1D * 4096 + 0x028);
    std::array<std::uint8_t, 2> table_pointer{};
    rom.read(reinterpret_cast<char*>(table_pointer.data()), table_pointer.size());
    expect(rom.gcount() == static_cast<std::streamsize>(table_pointer.size()));
    expect(table_pointer == std::array<std::uint8_t, 2>({0xA0, 0xAD}));

    MemoryBus bus;
    bus.memory[0x00FB] = 3;
    bus.memory[0x0112] = 0;
    bus.memory[0xD028] = 0xA0;
    bus.memory[0xD029] = 0xAD;
    RoomPaletteManager palette;
    RoomPaletteState state;
    state.tile_lookup.tile_lookup_addresses = {0x9100, 0x9200};
    palette.restore(state);
    for (unsigned tile = 0; tile < 15; ++tile) {
        const std::uint16_t source = static_cast<std::uint16_t>(
            (tile < 7 ? 0x9100 : 0x9200) + (tile < 7 ? tile : tile - 7));
        bus.memory[source] = static_cast<std::uint8_t>(0xC0 | tile);
        const std::uint16_t data = static_cast<std::uint16_t>(0xADA0 + tile * 4);
        bus.memory[data] = static_cast<std::uint8_t>(0x10 + tile);
        bus.memory[data + 1] = static_cast<std::uint8_t>(0x30 + tile);
        bus.memory[data + 2] = static_cast<std::uint8_t>(0x50 + tile);
        bus.memory[data + 3] = static_cast<std::uint8_t>(0x70 + tile);
    }
    palette.decode_tile_rows(bus, 0);
    expect(bus.memory[0x00FB] == 3 && bus.memory[0x00F6] == 0xA0 &&
           bus.memory[0x00F7] == 0xAD);
    expect(bus.prg_serial_writes.size() == 10 &&
           bus.prg_serial_writes[0] == 2 && bus.prg_serial_writes[5] == 3);
    for (unsigned tile = 0; tile < 15; ++tile) {
        expect(bus.memory[tile] == tile * 4);
        const unsigned row = tile * 2;
        expect(palette.state().row_a[row] == 0x10 + tile &&
               palette.state().row_a[row + 1] == 0x50 + tile &&
               palette.state().row_b[row] == 0x30 + tile &&
               palette.state().row_b[row + 1] == 0x70 + tile);
        expect(bus.memory[0x0060 + row] == 0x10 + tile &&
               bus.memory[0x0061 + row] == 0x50 + tile &&
               bus.memory[0x0080 + row] == 0x30 + tile &&
               bus.memory[0x0081 + row] == 0x70 + tile);
    }
}

void check_attribute_merge(const char* path) {
    std::ifstream rom(path, std::ios::binary);
    expect(static_cast<bool>(rom));
    rom.seekg(16 + 0x1D * 4096 + 0x042);
    std::array<std::uint8_t, 8> entry{};
    rom.read(reinterpret_cast<char*>(entry.data()), entry.size());
    expect(rom.gcount() == static_cast<std::streamsize>(entry.size()));
    expect(entry == std::array<std::uint8_t, 8>({
        0xA0, 0x00, 0xA2, 0x00, 0xB1, 0x20, 0x29, 0xC0}));
    rom.seekg(16 + 0x1D * 4096 + 0x089);
    std::array<std::uint8_t, 4> shifted_branch{};
    rom.read(reinterpret_cast<char*>(shifted_branch.data()), shifted_branch.size());
    expect(rom.gcount() == static_cast<std::streamsize>(shifted_branch.size()));
    expect(shifted_branch == std::array<std::uint8_t, 4>({
        0x16, 0x00, 0x16, 0x00}));
    rom.seekg(16 + 0x1D * 4096 + 0x09D);
    std::array<std::uint8_t, 4> unshifted_branch{};
    rom.read(reinterpret_cast<char*>(unshifted_branch.data()), unshifted_branch.size());
    expect(rom.gcount() == static_cast<std::streamsize>(unshifted_branch.size()));
    expect(unshifted_branch == std::array<std::uint8_t, 4>({
        0xB5, 0xE0, 0x29, 0xCC}));

    constexpr std::array<std::uint8_t, 8> patches = {
        0x10, 0x32, 0x10, 0x32, 0x10, 0x32, 0x10, 0x02};
    for (const std::uint8_t fine_scroll : {std::uint8_t{0}, std::uint8_t{0x10}}) {
        MemoryBus bus;
        RoomPaletteManager palette;
        RoomPaletteState state;
        state.tile_lookup.tile_lookup_addresses = {0x9100, 0x9200};
        state.attributes.fill(0xA5);
        for (unsigned tile = 0; tile < 15; ++tile) {
            const std::uint16_t source = static_cast<std::uint16_t>(
                (tile < 7 ? 0x9100 : 0x9200) + (tile < 7 ? tile : tile - 7));
            bus.memory[source] = static_cast<std::uint8_t>(
                0x2A | ((tile & 3) << 6));
        }
        palette.restore(state);
        palette.merge_scroll_band_attributes(bus, fine_scroll);
        for (unsigned attribute = 0; attribute < 8; ++attribute) {
            const std::uint8_t scratch = static_cast<std::uint8_t>(
                fine_scroll == 0 ? patches[attribute] : patches[attribute] << 2);
            const std::uint8_t expected = static_cast<std::uint8_t>(
                (fine_scroll == 0 ? 0x84 : 0x21) | scratch);
            expect(bus.memory[attribute] == scratch);
            expect(palette.state().attributes[attribute] == expected &&
                   bus.memory[0x00E0 + attribute] == expected);
        }
    }
}

void check_cached_upload() {
    MemoryBus bus;
    bus.memory[0x00FF] = 0xB0;
    bus.memory[0x00FE] = 0x18;
    bus.memory[0x0015] = 1;
    bus.memory[0x001C] = 0x42;
    bus.memory[0x001D] = 0x20;
    bus.memory[0x001E] = 0xC0;
    bus.memory[0x001F] = 0x23;
    for (unsigned i = 0; i < 30; ++i) {
        bus.memory[0x0060 + i] = static_cast<std::uint8_t>(0x20 + i);
        bus.memory[0x0080 + i] = static_cast<std::uint8_t>(0x60 + i);
    }
    for (unsigned i = 0; i < 8; ++i)
        bus.memory[0x00E0 + i] = static_cast<std::uint8_t>(0xA0 + i);
    RoomPaletteManager palette;
    EncounterManager transition;
    palette.import_legacy_state(bus);
    expect(palette.advance_base(bus, transition, 0, 0x28, 0x30, 0, 0, 0) == RoomPaletteBaseResult::Complete);
    expect(bus.memory[0x0015] == 0 && palette.state().pending_tile_upload == 0);
    expect(bus.ppu_data.size() == 68 && bus.ppu_address.size() == 20);
    for (unsigned i = 0; i < 30; ++i) {
        expect(bus.ppu_data[i] == 0x20 + i);
        expect(bus.ppu_data[30 + i] == 0x60 + i);
    }
    for (unsigned i = 0; i < 8; ++i) {
        expect(bus.ppu_data[60 + i] == 0xA0 + i);
        expect(bus.ppu_address[4 + i * 2] == 0x23);
        expect(bus.ppu_address[5 + i * 2] == 0xC0 + i * 8);
    }
    expect(bus.ppu_address[0] == 0x20 && bus.ppu_address[1] == 0x42);
    expect(bus.ppu_address[2] == 0x20 && bus.ppu_address[3] == 0x43);
    expect(palette.state().attribute_address_low == 0 && bus.memory[0x001E] == 0);
    expect(bus.memory[0x00FF] == 0xB0 && bus.memory[0x00FE] == 0x18);
    expect(bus.ppu_mask.front() == 0 && bus.ppu_mask.back() == 0x18);
    expect(bus.memory[0x00FD] == 0x28 && bus.memory[0x00FC] == 0x30);
    MemoryBus restored;
    palette.export_legacy_state(restored);
    expect(restored.memory[0x001E] == 0 && restored.memory[0x0060] == 0x20 &&
           restored.memory[0x009D] == 0x7D && restored.memory[0x00E7] == 0xA7);
}

void check_palette_paths() {
    MemoryBus bus;
    bus.memory[0x00FF] = 0xB0;
    bus.memory[0x00FE] = 0x18;
    for (unsigned i = 0; i < 32; ++i)
        bus.memory[0x0140 + i] = static_cast<std::uint8_t>(i);
    RoomPaletteManager palette;
    EncounterManager transition;
    palette.import_legacy_state(bus);
    expect(palette.advance_base(bus, transition, 1, 0x28, 0x30, 0x80, 1, 1) == RoomPaletteBaseResult::Complete);
    expect(bus.ppu_data.size() == 32 && bus.memory[0x00FD] == 0);
    expect(bus.ppu_mask.empty());

    bus.ppu_data.clear();
    expect(palette.advance_base(bus, transition, 0, 0x28, 0x30, 0, 0, 0) == RoomPaletteBaseResult::Complete);
    expect(bus.ppu_data.size() == 32 && bus.ppu_mask.size() == 2);
    expect(bus.ppu_mask[0] == 0 && bus.ppu_mask[1] == 0x18);
    expect(bus.memory[0x00FD] == 0x28 && bus.memory[0x00FC] == 0x30);

    bus.ppu_data.clear();
    expect(palette.advance_base(bus, transition, 0, 0x28, 0x30, 0x80, 1, 0) == RoomPaletteBaseResult::Scroll);
    expect(bus.ppu_data.size() == 32 && bus.memory[0x0015] == 0);
    bus.ppu_data.clear();
    bus.memory[0x0421] = 4;
    bus.memory[0x0019] = 0x20;
    bus.memory[0x001A] = 0x30;
    transition.import_legacy_state(bus);
    expect(palette.advance_base(bus, transition, 0, 0x28, 0x30, 0, 0, 0) == RoomPaletteBaseResult::Complete);
    expect(transition.state().transition_text_delay == 1 &&
           transition.state().ppu_transition_state == 4);
    expect(bus.prg_serial_writes.size() == 10 && bus.memory[0x00FB] == 0);
    expect(bus.prg_serial_writes[0] == 3 && bus.prg_serial_writes[5] == 0);
    expect(bus.memory[0x00FD] == 0x20 && bus.memory[0x00FC] == 0x30);
    expect(bus.ppu_data.empty());
    expect(!palette.state().cpu_x_known);

    MemoryBus preserved_x_bus = bus;
    RoomPaletteManager preserved_x_palette = palette;
    EncounterManager preserved_x_transition = transition;
    expect(preserved_x_palette.advance_base(preserved_x_bus,
        preserved_x_transition, 0, 0x28, 0x30, 0, 0, 0, 0x5A) == RoomPaletteBaseResult::Complete);
    expect(preserved_x_palette.state().cpu_x_known &&
           preserved_x_palette.state().cpu_x_after == 0x5A);
    expect(preserved_x_transition.state().transition_text_delay == 2);

    bus.memory[0x010B] = 0x80;
    bus.memory[0x0013] = 1;
    expect(palette.advance_base(bus, transition, 0, 0x28, 0x30, 0x80, 0, 1) == RoomPaletteBaseResult::Scroll);
    expect(bus.memory[0x0015] == 0 && transition.state().transition_text_delay == 2);
}

} // namespace

int main(int argc, char** argv) {
    expect(argc == 2);
    check_rom(argv[1]);
    check_scroll_band_addresses(argv[1]);
    check_attribute_capture(argv[1]);
    check_tile_lookup(argv[1]);
    check_tile_row_decode(argv[1]);
    check_attribute_merge(argv[1]);
    check_cached_upload();
    check_palette_paths();
}
