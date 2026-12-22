#include "frame_runtime.hpp"
#include "room_tile_assets.hpp"
#include "room_palette.hpp"
#include <algorithm>
#include <fstream>
#include <iostream>
#include <stdexcept>

using namespace golgo13::decomp;
using namespace golgo13::native;
namespace {
void require(bool okay, const char* message) { if (!okay) throw std::runtime_error(message); }
std::vector<std::uint8_t> load(const std::string& path) {
    std::ifstream file(path, std::ios::binary); require(bool(file), "Missing tile asset");
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}
class AssetBus final : public BootBus {
public:
    NativeMemoryBus& source;
    const RoomTileAssets* assets;
    unsigned reads = 0;
    mutable unsigned views = 0;
    std::vector<std::pair<std::uint16_t, std::uint8_t>> writes;
    AssetBus(NativeMemoryBus& bus, const RoomTileAssets* data) : source(bus), assets(data) {}
    const RoomTileAssets* room_tile_assets(std::uint8_t bank) const noexcept override {
        return (source.state().mapper.program & 7) == bank ? assets : nullptr;
    }
    std::uint8_t read(std::uint16_t address) override { reads += address >= 0x8000; return source.read(address); }
    void write(std::uint16_t address, std::uint8_t value) override { writes.emplace_back(address, value); source.write(address, value); }
    std::optional<std::uint8_t> read_prg_bank(std::uint8_t bank, std::uint16_t address) const override {
        ++views; return source.read_prg_bank(bank, address);
    }
    void wait_for_vblank() override { source.wait_for_vblank(); }
    void set_interrupts_enabled(bool enabled) override { source.set_interrupts_enabled(enabled); }
    void set_stack_pointer(std::uint8_t value) override { source.set_stack_pointer(value); }
};
bool same(const NativeMemoryState& a, const NativeMemoryState& b) {
    return a.cpu_ram == b.cpu_ram && a.cartridge_ram == b.cartridge_ram && a.open_bus == b.open_bus &&
        a.mapper.control == b.mapper.control && a.mapper.chr_zero == b.mapper.chr_zero &&
        a.mapper.chr_one == b.mapper.chr_one && a.mapper.program == b.mapper.program &&
        a.mapper.serial_shift == b.mapper.serial_shift;
}
void columns(const std::shared_ptr<const NativeCartridgeImage>& image) {
    FrameDevices a_devices, b_devices;
    NativeMemoryBus a(image, a_devices), b(image, b_devices);
    AssetBus owned(a, &image->room_tiles()), checked(b, nullptr);
    auto initial = a.snapshot(); initial.mapper.control = 0x0C;
    unsigned columns = 0;
    for (unsigned room = 0; room < RoomAssets::room_count; ++room) {
        const auto& definition = *image->rooms().room(room);
        RoomParameterBlock parameters; parameters.bytes = *definition.parameters;
        for (unsigned column = 0; column < definition.record.parameter_words * 16u; ++column) {
            auto seed = initial;
            const auto coarse = static_cast<std::uint8_t>(column / 16), fine = static_cast<std::uint8_t>((column % 16) << 4);
            std::copy(parameters.bytes.begin(), parameters.bytes.end(), seed.cpu_ram.begin() + 0x160);
            for (unsigned i = 0; i < 8; ++i) seed.cpu_ram[0xE0 + i] = static_cast<std::uint8_t>(i * 29);
            seed.cpu_ram[0x15] = 1;
            require(a.restore(seed) && b.restore(seed), "Cannot restore column state");
            owned.writes.clear(); checked.writes.clear(); owned.reads = owned.views = checked.reads = checked.views = 0;
            RoomPaletteManager left, right; left.import_legacy_state(owned); right.import_legacy_state(checked);
            require(left.try_prepare_tile_lookup(owned, coarse, fine, definition.record.option_high) &&
                    right.try_prepare_tile_lookup(checked, coarse, fine, definition.record.option_high), "Column lookup rejected");
            require(owned.writes == checked.writes && same(a.state(), b.state()), "Column lookup changed writes or data latch");
            require(left.try_decode_tile_rows(owned, definition.record.option_low) &&
                    right.try_decode_tile_rows(checked, definition.record.option_low), "Column decode rejected");
            require(owned.writes == checked.writes && same(a.state(), b.state()), "Tile expansion changed writes/mapper/latch");
            const auto pure = image->room_tiles().column(parameters, definition.record.parameter_words,
                definition.record.option_high, definition.record.option_low, column);
            require(pure && pure->left == left.state().row_a && pure->right == left.state().row_b, "Pure column differs from gameplay");
            require(left.try_merge_scroll_band_attributes(owned, fine) && right.try_merge_scroll_band_attributes(checked, fine), "Palette merge rejected");
            left.select_scroll_band_addresses(owned, fine); right.select_scroll_band_addresses(checked, fine);
            require(owned.writes == checked.writes && same(a.state(), b.state()), "Palette bits/scroll bands changed");
            require(owned.reads == 0 && owned.views == 0 && checked.reads + checked.views > 0, "Owned column still reads PRG");
            ++columns;
        }
        require(!image->room_tiles().column(parameters, definition.record.parameter_words,
            definition.record.option_high, definition.record.option_low, definition.record.parameter_words * 16u), "Room end wrapped into unrelated data");
    }
    // Unknown live pointers keep the original checked source contract even
    // when an immutable catalog is available to the containing frame.
    for (std::uint16_t pointer : {0x0000, 0x0060, 0x0160, 0x2000, 0x6000, 0xFFFF}) {
        auto seed = initial;
        seed.cpu_ram[0x20] = pointer; seed.cpu_ram[0x21] = pointer >> 8;
        seed.cpu_ram[0x22] = pointer; seed.cpu_ram[0x23] = pointer >> 8;
        require(a.restore(seed) && b.restore(seed), "Cannot reset live source");
        owned.writes.clear(); checked.writes.clear(); RoomPaletteManager left, right;
        left.import_legacy_state(owned); right.import_legacy_state(checked);
        require(left.try_decode_tile_rows(owned, 0) == right.try_decode_tile_rows(checked, 0), "Live source admission changed");
        require(owned.writes == checked.writes && same(a.state(), b.state()), "Live source effects changed");
    }
    require(!a.room_tile_assets(0) && !a.room_tile_assets(2), "Tile assets escaped native update");
    // Cache an immutable pointer word, but retain interleaved RAM reads/stores
    // when a replacement graphics table points into the row cache itself.
    auto program = image->program_data();
    program[7 * 16384 + 0xD028 - 0xC000] = 0x60;
    program[7 * 16384 + 0xD029 - 0xC000] = 0;
    auto changed = std::make_shared<const NativeCartridgeImage>(program, image->character_data());
    require(changed->room_tiles().tiles(0)->graphics.empty() && !image->room_tiles().tiles(0)->graphics.empty(),
            "Mutable graphics were cached or replaced the original image");
    a.replace_assets(changed); b.replace_assets(changed); owned.assets = &changed->room_tiles();
    auto seed = initial; seed.cpu_ram[0x21] = seed.cpu_ram[0x23] = 0x60;
    for (unsigned i = 0; i < 64; ++i) seed.cpu_ram[0x60 + i] = static_cast<std::uint8_t>(17 * i + 5);
    require(a.restore(seed) && b.restore(seed), "Cannot restore aliased graphics");
    owned.writes.clear(); checked.writes.clear(); RoomPaletteManager left, right;
    require(left.try_decode_tile_rows(owned, 0) && right.try_decode_tile_rows(checked, 0) &&
            owned.writes == checked.writes && same(a.state(), b.state()), "Mutable tile table lost write ordering");
    std::cout << columns << " native columns/pure queries match checked rows, palette merge, writes, mapper/latch with zero PRG reads/views; live source admission retained\n";
}
void data(const std::vector<std::uint8_t>& program) {
    RoomTileAssets assets(program);
    for (unsigned page = 0; page < 256; ++page)
    for (unsigned fine = 0; fine < 256; ++fine)
        require(assets.descriptor(static_cast<std::uint8_t>(page), static_cast<std::uint8_t>(fine)) ==
                program[0x84B5 - 0x8000 + 16 * page + (fine >> 4)], "Descriptor band changed");
    for (unsigned family = 0; family < 256; ++family) {
        require(bool(assets.strips(static_cast<std::uint8_t>(family))) == ((family & 127) < 8), "Layout selector alias changed");
        require(bool(assets.tiles(static_cast<std::uint8_t>(family))) == ((family & 127) < 13), "Graphics selector alias changed");
    }
    RoomParameterBlock parameters;
    require(!assets.column(parameters, 0, 0, 0, 0) && !assets.column(parameters, 17, 0, 0, 0) &&
            !assets.column(parameters, 1, 8, 0, 0) && !assets.column(parameters, 1, 0, 13, 0), "Invalid column accepted");
    require(!RoomTileAssets({}).descriptor(0, 0), "Truncated tile image accepted");
    auto wrapped = program; wrapped[7 * 16384 + 0xCF74 - 0xC000] = 0xFF;
    wrapped[7 * 16384 + 0xCF75 - 0xC000] = 0xFF;
    const RoomTileAssets changed(wrapped);
    require(changed.strips(0)->references.empty() && !changed.column(parameters, 1, 0, 0, 0), "Wrapped source cached as immutable");
    require(!assets.strips(0)->references.empty() && !assets.reference(0x100, 0) && !assets.reference(0xFFFF, 1), "Immutable sharing/source bounds changed");
    std::cout << "65536 descriptor bands, family aliases, room bounds, malformed/replaced images checked\n";
}
}
int main(int argc, char** argv) {
    require(argc == 2, "Expected extracted assets directory");
    auto program = load(std::string(argv[1]) + "/prg.bin");
    auto image = std::make_shared<const NativeCartridgeImage>(program, load(std::string(argv[1]) + "/chr.bin"));
    data(program); columns(image);
}
