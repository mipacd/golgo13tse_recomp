#include "frame_runtime.hpp"
#include "scene_effect_assets.hpp"
#include "scene_effects.hpp"
#include "ppu_stream.hpp"
#include <algorithm>
#include <fstream>
#include <iostream>
#include <stdexcept>

using namespace golgo13::decomp;
using namespace golgo13::native;
namespace {
void require(bool value, const char* message) { if (!value) throw std::runtime_error(message); }
std::vector<std::uint8_t> load(const std::string& path) {
    std::ifstream file(path, std::ios::binary); require(bool(file), "Missing extracted asset");
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}
class AssetBus final : public BootBus {
public:
    NativeMemoryBus& source;
    const SceneEffectAssets* assets;
    unsigned program_reads = 0;
    std::vector<std::pair<std::uint16_t, std::uint8_t>> writes;
    AssetBus(NativeMemoryBus& bus, const SceneEffectAssets* data) : source(bus), assets(data) {}
    const SceneEffectAssets* scene_effect_assets() const noexcept override { return assets; }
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
void owned_effects(std::shared_ptr<const NativeCartridgeImage> image) {
    FrameDevices left_devices, right_devices;
    NativeMemoryBus left(image, left_devices), right(image, right_devices);
    auto initial = left.snapshot(); initial.mapper.control = 0x0C;
    AssetBus owned(left, &image->scene_effects()), legacy(right, nullptr);
    unsigned cases = 0;
    for (unsigned selection : {0u, 1u, 2u, 3u, 128u, 129u, 130u, 131u})
    for (unsigned room = 0; room < 79; ++room)
    for (unsigned scroll = 0; scroll < 16; ++scroll)
    for (std::uint8_t stage : {0, 0x80}) {
        require(left.restore(initial) && right.restore(initial), "Cannot restore lookup state");
        owned.writes.clear(); legacy.writes.clear(); owned.program_reads = legacy.program_reads = 0;
        SceneEffectState state; state.stage = stage; state.effect_id = 0xA5;
        SceneEffectManager a, b; a.restore(state); b.restore(state);
        RoomState pose; pose.event_class = static_cast<std::uint8_t>(selection);
        pose.active_room = static_cast<std::uint8_t>(room); pose.coarse_scroll = static_cast<std::uint8_t>(scroll);
        require(a.lookup_event(owned, pose) == b.lookup_event(legacy, pose), "Owned lookup result changed");
        require(owned.writes == legacy.writes && same(left.state(), right.state()), "Owned lookup changed writes/RAM/mapper/latch");
        require(owned.program_reads == 0 && legacy.program_reads != 0, "Owned lookup still fetches PRG");
        ++cases;
    }
    unsigned drawings = 0;
    for (unsigned family = 0; family < 2; ++family)
    for (unsigned effect = 1; effect <= (family ? 12u : 13u); ++effect) {
        require(left.restore(initial) && right.restore(initial), "Cannot restore drawing state");
        owned.writes.clear(); legacy.writes.clear(); owned.program_reads = legacy.program_reads = 0;
        SceneEffectState state; state.effect_id = static_cast<std::uint8_t>(effect); state.stage = family ? 0 : 0x80;
        SceneEffectManager a, b; a.restore(state); b.restore(state);
        require(a.advance(owned, 0) == SceneEffectResult::Continue && b.advance(legacy, 0) == SceneEffectResult::Continue,
                "Original scene drawing rejected");
        require(owned.writes == legacy.writes && same(left.state(), right.state()), "Owned drawing changed writes/RAM/mapper/latch");
        require(owned.program_reads == 0 && legacy.program_reads > 0, "Owned drawing still reads instruction/packet assets");
        ++drawings;
    }
    require(!left.scene_effect_assets(), "Assets escaped exclusive update lease");
    NativeMemoryBus copied(left); require(!copied.scene_effect_assets(), "Bus copy inherited asset lease");
    auto replacement = image->program_data();
    replacement[7 * 16384 + 0xD893 - 0xC000] = 1;
    auto modified = std::make_shared<const NativeCartridgeImage>(replacement, image->character_data());
    require(modified->scene_effects().events(SceneEffectFamily::Primary, 0)->entries.front().room == 1 &&
            image->scene_effects().events(SceneEffectFamily::Primary, 0)->entries.front().room == 0,
            "Asset replacement reused stale decoded lists");
    left.replace_assets(modified);
    require(!left.scene_effect_assets(), "Asset replacement leaked an execution lease");
    std::cout << cases << " owned event side-effect cases; " << drawings << " complete drawings without PRG reads\n";
}
class PacketBus final : public BootBus {
public:
    std::array<std::uint8_t, 65536> memory{};
    std::vector<std::pair<std::uint16_t, std::uint8_t>> writes;
    unsigned status_reads = 0;
    std::uint8_t read(std::uint16_t address) override {
        if (address == 0x2002) { ++status_reads; return 0x80; }
        return memory[address];
    }
    void write(std::uint16_t address, std::uint8_t value) override { writes.emplace_back(address, value); memory[address] = value; }
    void wait_for_vblank() override {}
    void set_interrupts_enabled(bool) override {}
    void set_stack_pointer(std::uint8_t) override {}
};
void decoder(const std::vector<std::uint8_t>& original) {
    unsigned cases = 0;
    for (unsigned flags : {0u, 0x40u, 0x80u, 0xC0u})
    for (unsigned encoded_count : {0u, 1u, 2u, 63u})
    for (unsigned destination : {0x298Cu, 0x3F00u}) {
        auto program = original;
        auto at = [&](unsigned address) -> std::uint8_t& {
            return program[(address < 0xC000 ? 3 * 16384 + address - 0x8000 : 7 * 16384 + address - 0xC000)];
        };
        at(0x8310) = 0; at(0x8311) = 0x84;
        at(0x8400) = destination >> 8; at(0x8401) = destination & 255; at(0x8402) = flags | encoded_count;
        const unsigned count = encoded_count ? encoded_count : 64, values = flags & 0x40 ? 1 : count;
        for (unsigned i = 0; i < values; ++i) at(0x8403 + i) = static_cast<std::uint8_t>(i + 17);
        at(0x8403 + values) = 0xFF;
        SceneEffectAssets assets(program);
        const auto* drawing = assets.drawing(SceneEffectFamily::Primary, 1);
        require(drawing && drawing->packets.size() == 1, "Packet decode failed");
        require(drawing->packets.front().count == count && drawing->packets.front().vertical == bool(flags & 0x80),
                "Repeat/vertical/zero count decode changed");
        PacketBus a;
        std::copy_n(program.begin() + 3 * 16384, 16384, a.memory.begin() + 0x8000);
        std::copy_n(program.begin() + 7 * 16384, 16384, a.memory.begin() + 0xC000);
        a.memory[8] = 0; a.memory[9] = 0x84; a.memory[0xFF] = 0xB0;
        PacketBus b = a;
        upload_scene_effect_drawing(a, *drawing, 8);
        PpuCommandStreamParser parser; require(parser.upload_unchecked(b, 8), "Packet reference rejected");
        require(a.writes == b.writes && a.memory == b.memory && a.status_reads == b.status_reads,
                "Decoded packet changed device/scratch order");
        ++cases;
    }
    require(!SceneEffectAssets({}).events(SceneEffectFamily::Primary, 0), "Short assets accepted");
    auto broken = original;
    const unsigned pointer = 7 * 16384 + 0xD883 - 0xC000;
    broken[pointer] = 0; broken[pointer + 1] = 1;
    require(!SceneEffectAssets(broken).events(SceneEffectFamily::Primary, 0), "RAM-backed list decoded as immutable");
    broken = original; broken[pointer] = 0; broken[pointer + 1] = 0xE0;
    std::fill_n(broken.begin() + 7 * 16384 + 0x2000, 256, 0);
    require(!SceneEffectAssets(broken).events(SceneEffectFamily::Primary, 0), "Unterminated byte-Y list accepted");
    const SceneEffectAssets catalog(original);
    for (unsigned value = 0; value < 256; ++value) {
        const auto* list = catalog.events(SceneEffectFamily::Primary, static_cast<std::uint8_t>(value));
        require(bool(list) == ((value & 127) < 4), "Raw event selector aliased incorrectly");
        const auto expected = original[7 * 16384 + 0xDAB6 - 0xC000 + value];
        require(catalog.fade_byte(static_cast<std::uint8_t>(value)) == expected, "Fade byte window changed");
    }
    std::cout << cases << " packet variants; malformed assets, selector aliases and full fade window checked\n";
}
struct LeaseDevices final : NativeBusDevices {
    FrameDevices display;
    const SceneEffectAssets* expected = nullptr;
    unsigned observations = 0;
    bool fail = false;
    std::uint8_t read_io(NativeMemoryBus& bus, std::uint16_t address, std::uint8_t open) override {
        return display.read_io(bus, address, open);
    }
    void write_io(NativeMemoryBus& bus, NativeIoWrite write) override {
        if (const auto* assets = bus.scene_effect_assets()) {
            require(assets == expected && bus.interrupt_context(), "Wrong scene asset lease");
            ++observations;
            NativeMemoryBus copy(bus); require(!copy.scene_effect_assets(), "Copied active bus retained lease");
            if (fail) throw std::runtime_error("Injected scene asset failure");
        }
        display.write_io(bus, write);
    }
    std::optional<std::uint8_t> peek_ppu_memory(const NativeMemoryBus& bus, std::uint16_t address) const override {
        return display.peek_ppu_memory(bus, address);
    }
    void wait_for_vblank(NativeMemoryBus& bus) override { display.wait_for_vblank(bus); }
    void wait_for_sprite_zero_hit(NativeMemoryBus& bus) override { display.wait_for_sprite_zero_hit(bus); }
    void elapse_cpu_cycles(NativeMemoryBus& bus, std::uint16_t cycles) override { display.elapse_cpu_cycles(bus, cycles); }
    void present_background_band(NativeMemoryBus& bus, BackgroundBand band) override { display.present_background_band(bus, band); }
};
void lease(const std::shared_ptr<const NativeCartridgeImage>& image) {
    auto devices = std::make_unique<LeaseDevices>(); devices->expected = &image->scene_effects();
    NativeMemoryBus bus(image, *devices); NativeSession session; session.power_on(bus);
    FrameInputSource input(bus, 0);
    require(session.advance_interrupt(bus, &input).status == NativeStepStatus::Advanced && !devices->observations,
            "Checked execution consumed immutable assets");
    require(session.advance_owned_interrupt(bus, &input).status == NativeStepStatus::Advanced &&
            devices->observations && !bus.scene_effect_assets(), "Owned execution did not bind/release assets");
    devices->fail = true; bool threw = false;
    try { session.advance_owned_interrupt(bus, &input); }
    catch (const std::runtime_error& error) { threw = std::string(error.what()) == "Injected scene asset failure"; }
    require(threw && session.execution().faulted && !bus.scene_effect_assets(), "Failed frame leaked asset lease");
    const auto observations = devices->observations;
    require(session.advance_owned_interrupt(bus, &input).status == NativeStepStatus::Unsupported &&
            devices->observations == observations, "Faulted frame retried scene assets");
    std::cout << "Native scene asset lease/copy isolation and exception cleanup passed\n";
}
}
int main(int argc, char** argv) {
    require(argc == 2, "Expected extracted asset directory");
    auto program = load(std::string(argv[1]) + "/prg.bin");
    auto characters = load(std::string(argv[1]) + "/chr.bin");
    auto image = std::make_shared<const NativeCartridgeImage>(program, characters);
    decoder(program); owned_effects(image); lease(image);
}
