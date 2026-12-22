#include "frame_runtime.hpp"
#include "panorama_assets.hpp"
#include "room_palette.hpp"
#include <fstream>
#include <iostream>
#include <stdexcept>

using namespace golgo13::decomp;
using namespace golgo13::native;
namespace {
void require(bool okay, const char* message) {if (!okay) throw std::runtime_error(message);}
std::vector<std::uint8_t> load(const std::string& path) {
    std::ifstream file(path, std::ios::binary); require(bool(file), "Missing panorama assets");
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}
class AssetBus final : public BootBus {
public:
    NativeMemoryBus& source;
    const PanoramaAssets* assets;
    unsigned reads = 0;
    mutable unsigned views = 0;
    std::vector<std::pair<std::uint16_t,std::uint8_t>> writes;
    AssetBus(NativeMemoryBus& bus, const PanoramaAssets* data) : source(bus), assets(data) {}
    const PanoramaAssets* panorama_assets(std::uint8_t bank) const noexcept override {
        return (source.state().mapper.program & 7) == bank ? assets : nullptr;
    }
    std::uint8_t read(std::uint16_t address) override {reads += address >= 0x8000; return source.read(address);}
    void write(std::uint16_t address, std::uint8_t value) override {writes.emplace_back(address,value); source.write(address,value);}
    std::optional<std::uint8_t> read_prg_bank(std::uint8_t bank, std::uint16_t address) const override {
        ++views; return source.read_prg_bank(bank,address);
    }
    void wait_for_vblank() override {}
    void set_interrupts_enabled(bool) override {}
    void set_stack_pointer(std::uint8_t) override {}
};
bool same(const NativeMemoryState& a, const NativeMemoryState& b) {
    return a.cpu_ram == b.cpu_ram && a.cartridge_ram == b.cartridge_ram && a.open_bus == b.open_bus &&
        a.mapper.control == b.mapper.control && a.mapper.chr_zero == b.mapper.chr_zero &&
        a.mapper.chr_one == b.mapper.chr_one && a.mapper.program == b.mapper.program &&
        a.mapper.serial_shift == b.mapper.serial_shift;
}
void columns(const std::shared_ptr<const NativeCartridgeImage>& image) {
    FrameDevices ad, bd; NativeMemoryBus a(image,ad), b(image,bd);
    auto initial = a.state(); initial.mapper.program = 2; initial.mapper.control = 0x0C;
    initial.cpu_ram[0xFB] = 2;
    AssetBus owned(a,&image->panoramas()), checked(b,nullptr);
    unsigned count = 0;
    for (unsigned room = 0x50; room <= 0x69; ++room) {
        const auto* entry = image->panoramas().descriptor(static_cast<std::uint8_t>(room));
        require(entry && entry->immutable_stream,"Original panorama missing");
        for (unsigned column = 0; column < 64; ++column) {
            const auto fine = static_cast<std::uint8_t>((column % 16) << 4);
            auto seed = initial; seed.cpu_ram[0x15] = 1;
            for (unsigned i = 0; i < 8; ++i) seed.cpu_ram[0xE0+i] = static_cast<std::uint8_t>(i*29);
            require(a.restore(seed) && b.restore(seed),"Cannot restore panorama");
            owned.writes.clear(); checked.writes.clear(); owned.reads = owned.views = 0;
            RoomPaletteManager left,right; left.import_legacy_state(owned); right.import_legacy_state(checked);
            require(left.prepare_pan_zoom_tile_lookup(owned,entry->background_stream,column/16,fine,entry->palette>>4) &&
                    right.prepare_pan_zoom_tile_lookup(checked,entry->background_stream,column/16,fine,entry->palette>>4),"Lookup rejected");
            require(owned.writes == checked.writes && same(a.state(),b.state()),"Lookup effects differ");
            require(left.decode_pan_zoom_tile_rows(owned,entry->palette&15) &&
                    right.decode_pan_zoom_tile_rows(checked,entry->palette&15),"Expansion rejected");
            require(owned.writes == checked.writes && same(a.state(),b.state()),"Expansion effects differ");
            const auto pure = image->panoramas().column(entry->background_stream,entry->palette>>4,entry->palette&15,column);
            require(pure && pure->left == left.state().row_a && pure->right == left.state().row_b,"Pure column differs");
            const auto wrapped = image->panoramas().column(entry->background_stream,entry->palette>>4,entry->palette&15,column+64);
            require(wrapped && wrapped->left == pure->left && wrapped->right == pure->right,"Four-page wrap differs");
            require(left.try_merge_scroll_band_attributes(owned,fine) && right.try_merge_scroll_band_attributes(checked,fine),"Merge rejected");
            require(owned.writes == checked.writes && same(a.state(),b.state()),"Merge effects differ");
            require(owned.reads == 0 && owned.views == 0,"Owned panorama still reads PRG");
            ++count;
        }
    }
    for (std::uint16_t pointer : {0x0000,0x0060,0x0160,0x2000,0x6000,0xFFFF}) {
        auto seed = initial;
        seed.cpu_ram[0x20] = seed.cpu_ram[0x22] = pointer;
        seed.cpu_ram[0x21] = seed.cpu_ram[0x23] = pointer >> 8;
        require(a.restore(seed) && b.restore(seed),"Cannot restore live source");
        owned.writes.clear(); checked.writes.clear(); RoomPaletteManager left,right;
        left.import_legacy_state(owned); right.import_legacy_state(checked);
        require(left.decode_pan_zoom_tile_rows(owned,0) == right.decode_pan_zoom_tile_rows(checked,0) &&
                owned.writes == checked.writes && same(a.state(),b.state()),"Live source semantics differ");
    }
    require(!a.panorama_assets(2),"Catalog escaped update lease");
    // Replacement assets may deliberately point graphics into mutable RAM.
    // Cache only the pointer; each interleaved read must observe prior writes.
    auto program = image->program_data();
    program[7*16384+0x7DC] = 0x60; program[7*16384+0x7DD] = 0;
    auto changed = std::make_shared<const NativeCartridgeImage>(program,image->character_data());
    a.replace_assets(changed); b.replace_assets(changed); owned.assets = &changed->panoramas();
    auto seed = initial; seed.cpu_ram[0x21] = seed.cpu_ram[0x23] = 0x60;
    for (unsigned i=0;i<64;++i) seed.cpu_ram[0x60+i] = static_cast<std::uint8_t>(i*17+5);
    require(a.restore(seed) && b.restore(seed),"Cannot restore aliased graphics");
    owned.writes.clear(); checked.writes.clear(); RoomPaletteManager left,right;
    require(left.decode_pan_zoom_tile_rows(owned,0) && right.decode_pan_zoom_tile_rows(checked,0) &&
        owned.writes==checked.writes && same(a.state(),b.state()),"Mutable graphics ordering differs");
    std::cout << count << " panorama columns match checked writes/state/rows/palettes with zero PRG reads\n";
}
void bounds(const std::vector<std::uint8_t>& program) {
    const PanoramaAssets assets(program);
    for (unsigned room = 0; room < 256; ++room) {
        const auto index = static_cast<std::uint8_t>(room-0x50)&63;
        const auto* entry = assets.descriptor(room);
        require(bool(entry) == (index < 26),"Descriptor stride alias differs");
        if (entry) require(entry == assets.descriptor(0x50+index),"Descriptor alias identity differs");
    }
    require(assets.strips(128) == assets.strips(0) && assets.tiles(140) == assets.tiles(12),"Family stride alias differs");
    require(!assets.strips(3) && !assets.tiles(13) && !assets.stream_byte(0,0) &&
        !assets.reference(0xFFFF,1) && !assets.reference(0,0),"Invalid source accepted");
    require(!PanoramaAssets({}).descriptor(0x50),"Truncated image accepted");
    auto changed = program;
    changed[2*16384+0x1150] = 0xFF; changed[2*16384+0x1151] = 0xFF;
    changed[7*16384+0x75B] = 0xFF; changed[7*16384+0x75C] = 0xFF;
    changed[7*16384+0x7DC] = 0x60; changed[7*16384+0x7DD] = 0;
    const PanoramaAssets invalid(changed);
    require(!invalid.descriptor(0x50)->immutable_stream && invalid.strips(0)->references.empty() &&
        invalid.tiles(0)->graphics.empty(),"RAM/wrapped source cached");
}
}
int main(int argc,char** argv) {
    require(argc==2,"Expected asset directory");
    const auto program = load(std::string(argv[1])+"/prg.bin");
    auto image = std::make_shared<const NativeCartridgeImage>(program,load(std::string(argv[1])+"/chr.bin"));
    bounds(program); columns(image);
}
