#include "frame_runtime.hpp"
#include "room_assets.hpp"
#include <fstream>
#include <iostream>
#include <stdexcept>

using namespace golgo13::decomp;
using namespace golgo13::native;
namespace {
void require(bool okay, const char* message) { if (!okay) throw std::runtime_error(message); }
std::vector<std::uint8_t> load(const std::string& path) {
    std::ifstream file(path, std::ios::binary); require(bool(file), "Missing room asset");
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}
class AssetBus final : public BootBus {
public:
    NativeMemoryBus& source;
    const RoomAssets* assets;
    unsigned program_reads = 0;
    std::vector<std::pair<std::uint16_t, std::uint8_t>> writes;
    AssetBus(NativeMemoryBus& bus, const RoomAssets* data) : source(bus), assets(data) {}
    const RoomAssets* room_assets(std::uint8_t bank) const noexcept override {
        return (source.state().mapper.program & 7) == bank ? assets : nullptr;
    }
    std::uint8_t read(std::uint16_t address) override { program_reads += address >= 0x8000; return source.read(address); }
    void write(std::uint16_t address, std::uint8_t value) override { writes.emplace_back(address, value); source.write(address, value); }
    void wait_for_vblank() override { source.wait_for_vblank(); }
    void set_interrupts_enabled(bool enabled) override { source.set_interrupts_enabled(enabled); }
    void set_stack_pointer(std::uint8_t value) override { source.set_stack_pointer(value); }
};
bool same(const NativeMemoryState& a, const NativeMemoryState& b) {
    return a.cpu_ram == b.cpu_ram && a.cartridge_ram == b.cartridge_ram && a.open_bus == b.open_bus &&
        a.stack_pointer == b.stack_pointer && a.interrupts_enabled == b.interrupts_enabled &&
        a.mapper.control == b.mapper.control && a.mapper.chr_zero == b.mapper.chr_zero &&
        a.mapper.chr_one == b.mapper.chr_one && a.mapper.program == b.mapper.program &&
        a.mapper.serial_shift == b.mapper.serial_shift;
}
void effects(const std::shared_ptr<const NativeCartridgeImage>& image) {
    FrameDevices a_devices, b_devices;
    NativeMemoryBus a(image, a_devices), b(image, b_devices);
    AssetBus owned(a, &image->rooms()), checked(b, nullptr);
    auto initial = a.snapshot(); initial.mapper.control = 0x0C;
    for (unsigned i = 0; i < 32; ++i) initial.cpu_ram[0x160 + i] = static_cast<std::uint8_t>(i + 91);
    unsigned rooms = 0, palettes = 0;
    for (unsigned index = 0; index < RoomAssets::room_count; ++index)
    for (std::uint8_t scroll : {0, 1, 0x0F, 0x10, 0x70, 0x7F, 0xF0, 0xFF}) {
        require(a.restore(initial) && b.restore(initial), "Cannot restore initial state");
        owned.writes.clear(); checked.writes.clear(); owned.program_reads = checked.program_reads = 0;
        RoomState state; state.pending_room = static_cast<std::uint8_t>(index); state.packed_initial_scroll = scroll;
        RoomManager left, right; left.restore(state); right.restore(state);
        left.initialize(owned); right.initialize(checked);
        require(owned.writes == checked.writes && same(a.state(), b.state()), "Room initialization changed writes/RAM/mapper/latch");
        require(left.state().parameters.bytes == right.state().parameters.bytes, "Parameter retention changed");
        require(owned.program_reads == 0 && checked.program_reads > 0, "Room initialization still reads PRG");
        ++rooms;
    }
    for (unsigned room = 0; room < 256; ++room)
    for (std::uint8_t bank : {0, 1, 2, 3, 4, 5, 6, 7}) {
        auto state = initial; state.mapper.program = bank; state.cpu_ram[0xFB] = bank;
        require(a.restore(state) && b.restore(state), "Cannot restore palette state");
        owned.writes.clear(); checked.writes.clear(); owned.program_reads = checked.program_reads = 0;
        RoomState room_state; room_state.active_room = static_cast<std::uint8_t>(room);
        RoomManager left, right; left.restore(room_state); right.restore(room_state);
        left.load_palette(owned); right.load_palette(checked);
        require(owned.writes == checked.writes && same(a.state(), b.state()), "Palette changed writes/RAM/mapper/latch");
        require(owned.program_reads == 0 && checked.program_reads > 0, "Palette still reads PRG");
        ++palettes;
    }
    // A valid descriptor can deliberately select overlapping RAM. That data
    // remains live, and must not be converted into a buffered/memmove copy.
    auto program = image->program_data(); program[9] = 0x61; program[10] = 1;
    program[11] = (program[11] & 0xF0) | 15;
    auto changed = std::make_shared<const NativeCartridgeImage>(program, image->character_data());
    require(!changed->rooms().room(0)->parameters && image->rooms().room(0)->parameters,
            "RAM parameters cached or original image changed");
    a.replace_assets(changed); b.replace_assets(changed); owned.assets = &changed->rooms();
    require(a.restore(initial) && b.restore(initial), "Cannot restore RAM-alias state");
    RoomRecord record = changed->rooms().room(0)->record;
    RoomManager left, right; left.load_parameters(owned, record); right.load_parameters(checked, record);
    require(same(a.state(), b.state()) && left.state().parameters.bytes == right.state().parameters.bytes,
            "RAM-alias descending copy changed");
    require(!a.room_assets(0), "Room catalog escaped exclusive ownership");
    std::cout << rooms << " native room initializations and " << palettes
              << " palettes: identical writes/RAM/mapper/latch and zero PRG reads; live RAM alias preserved\n";
}
void inventory(const std::vector<std::uint8_t>& program) {
    RoomAssets catalog(program);
    for (unsigned index = 0; index < RoomAssets::room_count; ++index) {
        const auto* definition = catalog.room(index);
        require(definition && definition->parameters, "Identified room has no immutable data");
        require(catalog.at_record_address(static_cast<std::uint16_t>(0x8009 + 6 * index)) == definition,
                "Record address lost identity");
        require(catalog.parameters(definition->record) && definition->record.parameter_words >= 1 &&
                definition->record.parameter_words <= 16, "Invalid parameter layout");
    }
    require(!catalog.room(79) && !catalog.at_record_address(0x800A) && !catalog.at_record_address(0x81E3),
            "Raw descriptor bytes invented identified rooms");
    for (unsigned value = 0; value < 256; ++value) {
        const auto* palette = catalog.palette(static_cast<std::uint8_t>(value));
        require(palette == catalog.palette(static_cast<std::uint8_t>(value ^ 128)), "Palette byte-index alias changed");
    }
    require(!RoomAssets({}).room(0) && !RoomAssets({}).initial_sprites(), "Truncated image accepted");
    auto wrapped = program; wrapped[9] = 0xFF; wrapped[10] = 0xFF;
    require(!RoomAssets(wrapped).room(0)->parameters, "Wrapped RAM source decoded as immutable");
    auto crossed = program; crossed[9] = 0xFF; crossed[10] = 0xBF; crossed[11] &= 0xF0;
    const RoomAssets crossing(crossed); const auto& bytes = *crossing.room(0)->parameters;
    require(bytes[0] == crossed[0x3FFF] && bytes[1] == crossed[7 * 16384], "Parameter bank crossing changed");
}
struct LeaseDevices final : NativeBusDevices {
    FrameDevices display; const RoomAssets* expected = nullptr;
    const RoomTileAssets* expected_tiles = nullptr; unsigned observations = 0;
    const PanoramaAssets* expected_panoramas = nullptr;
    std::uint8_t read_io(NativeMemoryBus& bus, std::uint16_t address, std::uint8_t open) override {
        const auto* zero = bus.room_assets(0); const auto* two = bus.room_assets(2);
        require(!(zero && two), "Room data exposed under two physical banks");
        if (zero || two) {
            require((zero ? zero : two) == expected && bus.interrupt_context(), "Wrong room asset lease");
            require(bus.room_tile_assets(zero ? 0 : 2) == expected_tiles, "Room tile data lost its mapped-bank lease");
            require(bus.panorama_assets(zero ? 0 : 2) == expected_panoramas &&
                !bus.panorama_assets(zero ? 2 : 0), "Panorama data lost its mapped-bank lease");
            NativeMemoryBus copy(bus); require(!copy.room_assets(0) && !copy.room_assets(2) &&
                !copy.room_tile_assets(0) && !copy.room_tile_assets(2) &&
                !copy.panorama_assets(0) && !copy.panorama_assets(2), "Copied bus retained room lease");
            ++observations;
        }
        return display.read_io(bus, address, open);
    }
    void write_io(NativeMemoryBus& bus, NativeIoWrite write) override { display.write_io(bus, write); }
    std::optional<std::uint8_t> peek_ppu_memory(const NativeMemoryBus& bus, std::uint16_t address) const override {
        return display.peek_ppu_memory(bus, address);
    }
    void wait_for_vblank(NativeMemoryBus& bus) override { display.wait_for_vblank(bus); }
    void wait_for_sprite_zero_hit(NativeMemoryBus& bus) override { display.wait_for_sprite_zero_hit(bus); }
    void elapse_cpu_cycles(NativeMemoryBus& bus, std::uint16_t cycles) override { display.elapse_cpu_cycles(bus, cycles); }
};
void lease(const std::shared_ptr<const NativeCartridgeImage>& image) {
    auto devices = std::make_unique<LeaseDevices>(); devices->expected = &image->rooms();
    devices->expected_tiles = &image->room_tiles();
    devices->expected_panoramas = &image->panoramas();
    NativeMemoryBus bus(image, *devices); NativeSession session; session.power_on(bus);
    require(session.prepare_act_choice(bus, 0), "Cannot prepare act entry");
    FrameInputSource input(bus, 0);
    require(session.advance_interrupt(bus, &input).status == NativeStepStatus::Advanced && !devices->observations,
            "Checked entry consumed owned room data");
    require(session.finish_act_choice(bus, {0, 0, 0, 0x77}), "Cannot finish act choice");
    require(session.advance_owned_interrupt(bus, &input).status == NativeStepStatus::Advanced && devices->observations &&
            !bus.room_assets(0) && !bus.room_assets(2), "Native initialization did not bind/release room assets");
}
}
int main(int argc, char** argv) {
    require(argc == 2, "Expected extracted asset directory");
    const auto program = load(std::string(argv[1]) + "/prg.bin");
    auto image = std::make_shared<const NativeCartridgeImage>(program, load(std::string(argv[1]) + "/chr.bin"));
    inventory(program); effects(image); lease(image);
}
