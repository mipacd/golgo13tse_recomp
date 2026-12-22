#include "audio_sequence.hpp"
#include "scene_controller.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <regex>
#include <stdexcept>
#include <string>
#include <vector>

using namespace golgo13::decomp;

namespace {

void expect_at(bool condition, int line) {
    if (!condition)
        throw std::runtime_error("audio command dispatch differs at line " +
                                 std::to_string(line));
}
#define expect(condition) expect_at((condition), __LINE__)

class MappedBus final : public BootBus {
public:
    std::array<std::uint8_t, 65536> memory{};
    std::vector<std::uint8_t> prg_serial_writes;
    std::uint8_t read(std::uint16_t address) override { return memory[address]; }
    void write(std::uint16_t address, std::uint8_t value) override {
        memory[address] = value;
        if (address == 0xFFFF)
            prg_serial_writes.push_back(value);
    }
    void wait_for_vblank() override {}
    void set_interrupts_enabled(bool) override {}
    void set_stack_pointer(std::uint8_t) override {}
};

// A direct $A0C9 entry requires the selected record/voice that the
// original driver would have installed before its JSR.
bool advance_selected_stream(AudioSequenceManager& manager, MappedBus& bus, std::uint8_t voice) {
    const auto address=static_cast<std::uint16_t>(0x700+24*voice);
    bus.memory[0xF0]=static_cast<std::uint8_t>(address);
    bus.memory[0xF1]=static_cast<std::uint8_t>(address>>8);
    bus.memory[0xF4]=voice;
    return manager.advance_voice_stream_boundary(bus,voice);
}

class VoiceCalls final : public AudioCall {
public:
    std::vector<std::uint16_t> addresses;
    void call(BootBus&, std::uint16_t address) override { addresses.push_back(address); }
};

void load_sound_bank(MappedBus& bus, const char* path) {
    std::ifstream rom(path, std::ios::binary);
    expect(static_cast<bool>(rom));
    rom.seekg(16 + 5 * 16384 + 0x2000);
    rom.read(reinterpret_cast<char*>(bus.memory.data() + 0xA000), 8192);
    expect(rom.gcount() == 8192);
}

void load_fixed_bank(MappedBus& bus, const char* path) {
    std::ifstream rom(path, std::ios::binary);
    expect(static_cast<bool>(rom));
    rom.seekg(16 + 7 * 16384);
    rom.read(reinterpret_cast<char*>(bus.memory.data() + 0xC000), 16384);
    expect(rom.gcount() == 16384);
    expect(bus.memory[0xC0E6] == 0xA5 && bus.memory[0xC0E7] == 0xFB &&
           bus.memory[0xC0F2] == 0x20 && bus.memory[0xC0F3] == 0x00 &&
           bus.memory[0xC0F4] == 0xA0);
}

void check_shipped_stream_roots(const char* rom_path) {
    // The graph is extracted from this ROM's command descriptors. Exercise
    // the first timed stream step of every root through the native parser.
    const auto graph_path = std::filesystem::path(rom_path).parent_path() /
        "assets/audio/stream_graph.json";
    std::ifstream graph(graph_path, std::ios::binary);
    expect(static_cast<bool>(graph));
    const std::string json(std::istreambuf_iterator<char>{graph}, {});
    const std::regex root_pattern(R"root("root": "([0-9A-F]{4})")root");
    auto bus = std::make_unique<MappedBus>();
    load_sound_bank(*bus, rom_path);
    unsigned roots = 0;
    for (auto match = std::sregex_iterator(json.begin(), json.end(), root_pattern);
         match != std::sregex_iterator(); ++match) {
        const std::uint16_t root = static_cast<std::uint16_t>(
            std::stoul((*match)[1].str(), nullptr, 16));
        std::fill(bus->memory.begin(), bus->memory.begin() + 0x0800, 0);
        bus->memory[0x0700] = 1;
        bus->memory[0x0701] = 1;
        bus->memory[0x0702] = 1;
        bus->memory[0x0703] = static_cast<std::uint8_t>(root);
        bus->memory[0x0704] = static_cast<std::uint8_t>(root >> 8);
        bus->memory[0x0705] = 0x6C;
        bus->memory[0x0706] = 0xA7;
        bus->memory[0x070B] = 0xC0;
        bus->memory[0x070C] = 0x07;
        bus->memory[0x070E] = 2;
        AudioSequenceManager voice;
        if (!advance_selected_stream(voice, *bus, 0))
            throw std::runtime_error("unhandled shipped sound stream root $" +
                                     (*match)[1].str());
        VoiceCalls callbacks;
        for (unsigned tick = 0; tick < 512 && (bus->memory[0x0700] & 1) != 0;
             ++tick) {
            expect(voice.advance_tick(*bus, callbacks)==AudioTickResult::Complete);
            if (!callbacks.addresses.empty())
                throw std::runtime_error("sound stream callback after root $" +
                                         (*match)[1].str() + " at tick " +
                                         std::to_string(tick));
        }
        ++roots;
    }
    expect(roots == 134);
}

void check_shipped_commands_mixed_voices(const char* rom_path) {
    // A command descriptor can activate several voices at once. Exercise
    // all 69 shipped command IDs through the real queue/descriptor path,
    // including per-channel priority and shared APU-shadow updates.
    auto bus = std::make_unique<MappedBus>();
    load_sound_bank(*bus, rom_path);
    for (std::uint8_t command = 1; command <= 0x45; ++command) {
        std::fill(bus->memory.begin(), bus->memory.begin() + 0x0800, 0);
        AudioSequenceManager audio;
        VoiceCalls callbacks;
        audio.queue_command(*bus, command, 0);
        for (unsigned tick = 0; tick < 4096; ++tick) {
            expect(audio.advance_tick(*bus, callbacks)==AudioTickResult::Complete);
            if (!callbacks.addresses.empty())
                throw std::runtime_error("sound command $" +
                    std::to_string(command) + " reached a callback at tick " +
                    std::to_string(tick));
        }
    }
}

} // namespace

int main(int argc, char** argv) {
    expect(argc == 2);
    check_shipped_stream_roots(argv[1]);
    check_shipped_commands_mixed_voices(argv[1]);
    MappedBus bus;
    load_sound_bank(bus, argv[1]);
    AudioSequenceManager audio;
    audio.import_legacy_state(bus);
    audio.queue_command(bus, 1, 0xA7);
    expect(bus.memory[0x0118] == 0xA7 && bus.memory[0x06E0] == 1 &&
           bus.memory[0x06E1] == 1);
    audio.drain_commands(bus);
    expect(bus.memory[0x06E0] == 0 && bus.memory[0x06E1] == 0);
    const AudioSnapshot first = audio.snapshot();
    expect(first.voices[0].active == 1 && first.voices[0].stream_pointer == 0xA827);
    expect(first.voices[1].active == 1 && first.voices[1].stream_pointer == 0xA94D);
    expect(first.voices[3].active == 1 && first.voices[3].stream_pointer == 0xAA71);
    expect(first.voices[0].duration == 1 && first.voices[2].active == 0);
    expect(bus.memory[0x0700] == 1 && bus.memory[0x0703] == 0x27 &&
           bus.memory[0x0704] == 0xA8);

    AudioSequenceManager resumed;
    resumed.restore(first);
    MappedBus copy;
    resumed.export_legacy_state(copy);
    expect(copy.memory[0x06E0] == 0 && copy.memory[0x0118] == 0xA7);
    for (std::uint16_t address = 0x0700; address < 0x07C0; ++address)
        expect(copy.memory[address] == bus.memory[address]);

    SceneController scene;
    scene.import_legacy_state(bus);
    const SceneSnapshot saved_scene = scene.snapshot();
    expect(saved_scene.audio.voices[1].stream_pointer == 0xA94D);
    SceneController restored_scene;
    restored_scene.restore(saved_scene);
    MappedBus scene_copy;
    restored_scene.export_legacy_state(scene_copy);
    expect(scene_copy.memory[0x06E0] == 0);
    for (std::uint16_t address = 0x0700; address < 0x07C0; ++address)
        expect(scene_copy.memory[address] == bus.memory[address]);

    VoiceCalls calls;
    expect(audio.advance_tick(bus, calls)==AudioTickResult::Complete);
    // The initial three voices now reach native notes; voice three arms a
    // thirteen-step repeat before its first note.
    expect(calls.addresses.empty());
    expect(audio.snapshot().voices[0].stream_pointer == 0xA82D);
    expect(audio.snapshot().voices[1].stream_pointer == 0xA953);
    expect(audio.snapshot().voices[3].stream_pointer == 0xAA77);
    expect(audio.snapshot().voices[3].repeat_count == 0x0D &&
           audio.snapshot().voices[3].repeat_address == 0xAA76);
    expect(bus.memory[0x00F5] == 0x0B && bus.memory[0x4015] == 0x0B);
    expect(audio.snapshot().current_voice == 8);

    // $F2 at $AA77 repeats the note at $AA76 and decrements the saved count.
    bus.memory[0x0749] = 1;
    expect(advance_selected_stream(audio, bus, 3));
    expect(audio.snapshot().voices[3].repeat_count == 0x0C &&
           audio.snapshot().voices[3].stream_pointer == 0xAA77);
    expect(bus.memory[0x075B] == 0x0C);

    // A count of one falls through without writing a zero back to $13.
    bus.memory[0x0749] = 1;
    bus.memory[0x075B] = 1;
    bus.memory[0xAA78] = 1;
    expect(advance_selected_stream(audio, bus, 3));
    expect(audio.snapshot().voices[3].repeat_count == 1 &&
           audio.snapshot().voices[3].stream_pointer == 0xAA79);

    // $A1EA's direct timer command ends the stream step without a note-table
    // lookup. Seed a real descriptor, replacing only its first stream byte.
    MappedBus direct;
    load_sound_bank(direct, argv[1]);
    expect(direct.memory[0xA1EA] == 0xA5 && direct.memory[0xA1F2] == 0xA9);
    AudioSequenceManager direct_audio;
    direct_audio.import_legacy_state(direct);
    direct_audio.queue_command(direct, 1, 0);
    direct_audio.drain_commands(direct);
    direct.memory[0x0718] = 0;
    direct.memory[0x0748] = 0;
    direct.memory[0xA827] = 0xC3;
    VoiceCalls direct_calls;
    expect(direct_audio.advance_tick(direct, direct_calls)==AudioTickResult::Complete);
    expect(direct_calls.addresses.empty());
    expect(direct_audio.snapshot().voices[0].stream_pointer == 0xA828);
    expect(direct_audio.snapshot().voices[0].timer_low == 3 &&
           direct_audio.snapshot().voices[0].timer_high == 8);
    expect(direct.memory[0x0711] == 3 && direct.memory[0x0712] == 8);

    // A finite chain longer than the old 64-command guard still reaches
    // the native $A105 note decoder; a self-jump remains with the bridge.
    MappedBus long_stream;
    load_sound_bank(long_stream, argv[1]);
    AudioSequenceManager long_audio;
    long_audio.import_legacy_state(long_stream);
    long_audio.queue_command(long_stream, 1, 0);
    long_audio.drain_commands(long_stream);
    long_stream.memory[0x0718] = 0;
    long_stream.memory[0x0748] = 0;
    for (std::uint16_t i = 0; i < 80; ++i)
        long_stream.memory[0xA827 + i] = 0xE1;
    long_stream.memory[0xA827 + 80] = 0x00;
    VoiceCalls long_calls;
    expect(long_audio.advance_tick(long_stream, long_calls)==AudioTickResult::Complete);
    expect(long_calls.addresses.empty());
    expect(long_audio.snapshot().voices[0].stream_pointer == 0xA878 &&
           long_audio.snapshot().voices[0].attenuation == 1);

    // $F1/$F2 make a finite path longer than 256 commands without ever
    // advancing the eight-bit stream cursor past one page. Preflight must
    // follow both passes and then execute the identical number of steps.
    MappedBus repeated_stream;
    load_sound_bank(repeated_stream, argv[1]);
    AudioSequenceManager repeated_audio;
    repeated_audio.import_legacy_state(repeated_stream);
    repeated_audio.queue_command(repeated_stream, 1, 0);
    repeated_audio.drain_commands(repeated_stream);
    repeated_stream.memory[0x0718] = 0;
    repeated_stream.memory[0x0748] = 0;
    repeated_stream.memory[0xA827] = 0xF1;
    repeated_stream.memory[0xA828] = 2;
    for (std::uint16_t i = 0; i < 150; ++i)
        repeated_stream.memory[0xA829 + i] = 0xE1;
    repeated_stream.memory[0xA8BF] = 0xF2;
    repeated_stream.memory[0xA8C0] = 0;
    VoiceCalls repeated_calls;
    expect(repeated_audio.advance_tick(repeated_stream, repeated_calls)==AudioTickResult::Complete);
    expect(repeated_calls.addresses.empty());
    expect(repeated_audio.snapshot().voices[0].stream_pointer == 0xA8C1 &&
           repeated_audio.snapshot().voices[0].repeat_count == 1 &&
           repeated_audio.snapshot().voices[0].attenuation == 1);

    MappedBus loop_stream;
    load_sound_bank(loop_stream, argv[1]);
    AudioSequenceManager loop_audio;
    loop_audio.import_legacy_state(loop_stream);
    loop_audio.queue_command(loop_stream, 1, 0);
    loop_audio.drain_commands(loop_stream);
    loop_stream.memory[0x0718] = 0;
    loop_stream.memory[0x0748] = 0;
    loop_stream.memory[0xA827] = 0xF0;
    loop_stream.memory[0xA828] = 0x27;
    loop_stream.memory[0xA829] = 0xA8;
    VoiceCalls loop_calls;
    expect(loop_audio.advance_tick(loop_stream,loop_calls)==AudioTickResult::Unsupported);
    expect(loop_calls.addresses.empty());

    // $A24E's $F0 jump changes the stream base before the next note is read.
    MappedBus jump;
    load_sound_bank(jump, argv[1]);
    expect(jump.memory[0xA24E] == 0xA4 && jump.memory[0xA25B] == 0xA0);
    AudioSequenceManager jump_audio;
    jump_audio.import_legacy_state(jump);
    jump_audio.queue_command(jump, 1, 0);
    jump_audio.drain_commands(jump);
    jump.memory[0x0718] = 0;
    jump.memory[0x0748] = 0;
    jump.memory[0xA827] = 0xF0;
    jump.memory[0xA828] = 0x2D;
    jump.memory[0xA829] = 0xA8;
    VoiceCalls jump_calls;
    expect(jump_audio.advance_tick(jump, jump_calls)==AudioTickResult::Complete);
    expect(jump_calls.addresses.empty());
    expect(jump_audio.snapshot().voices[0].stream_pointer == 0xA82F);
    expect(jump.memory[0x0703] == 0x2F && jump.memory[0x0704] == 0xA8);
    expect(jump_audio.snapshot().voices[0].duration_reload ==
           jump.memory[0xA496 + (jump.memory[0xA82D] & 0x1F)]);

    // $A24E can point at fixed PRG ROM as well as the switchable audio
    // bank. The parser's ($02),Y byte reads have the same meaning there.
    MappedBus fixed_jump;
    load_sound_bank(fixed_jump, argv[1]);
    load_fixed_bank(fixed_jump, argv[1]);
    AudioSequenceManager fixed_jump_audio;
    fixed_jump_audio.import_legacy_state(fixed_jump);
    fixed_jump_audio.queue_command(fixed_jump, 1, 0);
    fixed_jump_audio.drain_commands(fixed_jump);
    fixed_jump.memory[0x0718] = 0;
    fixed_jump.memory[0x0748] = 0;
    fixed_jump.memory[0xA827] = 0xF0;
    fixed_jump.memory[0xA828] = 0x00;
    fixed_jump.memory[0xA829] = 0xD0;
    fixed_jump.memory[0xD000] = 3;
    VoiceCalls fixed_jump_calls;
    expect(fixed_jump_audio.advance_tick(fixed_jump, fixed_jump_calls)==AudioTickResult::Complete);
    expect(fixed_jump_calls.addresses.empty());
    expect(fixed_jump_audio.snapshot().voices[0].stream_pointer == 0xD001 &&
           fixed_jump.memory[0x0703] == 1 && fixed_jump.memory[0x0704] == 0xD0);
    fixed_jump.memory[0x0701] = 1;
    fixed_jump.memory[0x0703] = 0x80;
    fixed_jump.memory[0x0704] = 0xFF;
    fixed_jump.memory[0xFF80] = 3;
    expect(advance_selected_stream(fixed_jump_audio, fixed_jump, 0));
    expect(fixed_jump_audio.snapshot().voices[0].stream_pointer == 0xFF81);
    fixed_jump.memory[0x0701] = 1;
    fixed_jump.memory[0x0703] = 0xFF;
    fixed_jump.memory[0x0704] = 0xFF;
    fixed_jump.memory[0xFFFF] = 0xF0;
    // Wrapped operands choose $0100, whose contents depend on CPU stack
    // context. Do not invent a note from the fixture's zero-filled page.
    expect(!advance_selected_stream(fixed_jump_audio, fixed_jump, 0));
    expect(fixed_jump.memory[0x0703] == 0xFF && fixed_jump.memory[0x0704] == 0xFF);

    // MMC1 cartridge RAM is a readable stream target for ($02),Y. A jump
    // there and a later cursor crossing into PRG ROM both stay in the
    // native parser; a pointer into I/O still needs the ROM callback.
    MappedBus cartridge_stream;
    load_sound_bank(cartridge_stream, argv[1]);
    AudioSequenceManager cartridge_audio;
    cartridge_audio.import_legacy_state(cartridge_stream);
    cartridge_audio.queue_command(cartridge_stream, 1, 0);
    cartridge_audio.drain_commands(cartridge_stream);
    cartridge_stream.memory[0x0718] = 0;
    cartridge_stream.memory[0x0748] = 0;
    cartridge_stream.memory[0xA827] = 0xF0;
    cartridge_stream.memory[0xA828] = 0x00;
    cartridge_stream.memory[0xA829] = 0x60;
    cartridge_stream.memory[0x6000] = 3;
    VoiceCalls cartridge_calls;
    expect(cartridge_audio.advance_tick(cartridge_stream, cartridge_calls)==AudioTickResult::Complete);
    expect(cartridge_calls.addresses.empty());
    expect(cartridge_audio.snapshot().voices[0].stream_pointer == 0x6001);
    cartridge_stream.memory[0x0701] = 1;
    cartridge_stream.memory[0x0703] = 0xFF;
    cartridge_stream.memory[0x0704] = 0x7F;
    cartridge_stream.memory[0x7FFF] = 0xF5;
    cartridge_stream.memory[0x8000] = 0x12;
    cartridge_stream.memory[0x8001] = 3;
    expect(advance_selected_stream(cartridge_audio, cartridge_stream, 0));
    expect(cartridge_audio.snapshot().voices[0].sweep == 0x12 &&
           cartridge_audio.snapshot().voices[0].stream_pointer == 0x8002);
    cartridge_stream.memory[0x0701] = 1;
    cartridge_stream.memory[0x0703] = 0x00;
    cartridge_stream.memory[0x0704] = 0x50;
    expect(!advance_selected_stream(cartridge_audio, cartridge_stream, 0));

    // $A1A3 can fetch a stream from ordinary CPU RAM. The parser may read
    // $0500 without touching that byte while it advances this audio step.
    MappedBus cpu_ram_stream;
    load_sound_bank(cpu_ram_stream, argv[1]);
    AudioSequenceManager cpu_ram_audio;
    cpu_ram_audio.import_legacy_state(cpu_ram_stream);
    cpu_ram_audio.queue_command(cpu_ram_stream, 1, 0);
    cpu_ram_audio.drain_commands(cpu_ram_stream);
    cpu_ram_stream.memory[0x0718] = 0;
    cpu_ram_stream.memory[0x0748] = 0;
    cpu_ram_stream.memory[0xA827] = 0xF0;
    cpu_ram_stream.memory[0xA828] = 0x00;
    cpu_ram_stream.memory[0xA829] = 0x05;
    cpu_ram_stream.memory[0x0500] = 3;
    VoiceCalls cpu_ram_calls;
    expect(cpu_ram_audio.advance_tick(cpu_ram_stream, cpu_ram_calls)==AudioTickResult::Complete);
    expect(cpu_ram_calls.addresses.empty());
    expect(cpu_ram_audio.snapshot().voices[0].stream_pointer == 0x0501 &&
           cpu_ram_stream.memory[0x0500] == 3);
    cpu_ram_stream.memory[0x0701] = 1;
    cpu_ram_stream.memory[0x0703] = 0xCE;
    cpu_ram_stream.memory[0x0704] = 0x06;
    cpu_ram_stream.memory[0x06CE] = 0xF5; // Operand is in audio scratch.
    expect(advance_selected_stream(cpu_ram_audio, cpu_ram_stream, 0));
    expect(cpu_ram_audio.snapshot().voices[0].sweep == 0 &&
           cpu_ram_audio.snapshot().voices[0].stream_pointer == 0x06D1);

    // $A1A3 reads ordinary gameplay RAM through the same CPU pointer. A
    // queued command can jump below OAM. Mutable audio scratch is now
    // checked by executing the same parser on isolated RAM first.
    for (const std::uint16_t address :
         {std::uint16_t{0x0010}, std::uint16_t{0x01F0}}) {
        MappedBus low_ram_stream;
        load_sound_bank(low_ram_stream, argv[1]);
        AudioSequenceManager low_ram_audio;
        low_ram_audio.import_legacy_state(low_ram_stream);
        low_ram_audio.queue_command(low_ram_stream, 1, 0);
        low_ram_audio.drain_commands(low_ram_stream);
        low_ram_stream.memory[0x0718] = 0;
        low_ram_stream.memory[0x0748] = 0;
        low_ram_stream.memory[0xA827] = 0xF0;
        low_ram_stream.memory[0xA828] = static_cast<std::uint8_t>(address);
        low_ram_stream.memory[0xA829] = static_cast<std::uint8_t>(address >> 8);
        low_ram_stream.memory[address] = 3;
        VoiceCalls low_ram_calls;
        const auto result=low_ram_audio.advance_tick(low_ram_stream,low_ram_calls);
        if (address == 0x01F0) {
            expect(result==AudioTickResult::Unsupported && low_ram_calls.addresses.empty());
            expect(low_ram_stream.memory[address] == 3);
        } else {
            expect(result==AudioTickResult::Complete);
            expect(low_ram_calls.addresses.empty() &&
                   low_ram_audio.snapshot().voices[0].stream_pointer == address + 1 &&
                   low_ram_stream.memory[address] == 3);
        }
    }
    MappedBus low_ram_boundary;
    load_sound_bank(low_ram_boundary, argv[1]);
    low_ram_boundary.memory[0x0700] = 1;
    low_ram_boundary.memory[0x0701] = 1;
    low_ram_boundary.memory[0x0703] = 0xFF;
    low_ram_boundary.memory[0x0704] = 0x01;
    low_ram_boundary.memory[0x01FF] = 0xF5;
    low_ram_boundary.memory[0x0200] = 0x12;
    low_ram_boundary.memory[0x0201] = 3;
    AudioSequenceManager low_boundary_audio;
    low_boundary_audio.import_legacy_state(low_ram_boundary);
    expect(!advance_selected_stream(low_boundary_audio, low_ram_boundary, 0));
    expect(low_ram_boundary.memory[0x0703] == 0xFF && low_ram_boundary.memory[0x0704] == 1);
    low_ram_boundary.memory[0x0701] = 1;
    low_ram_boundary.memory[0x0703] = 0xEF;
    low_ram_boundary.memory[0x0704] = 0;
    low_ram_boundary.memory[0x00EF] = 0xF5;
    low_ram_boundary.memory[0x00F0] = 0; // Valid voice-zero CPU pointer.
    low_ram_boundary.memory[0x00F1] = 7;
    expect(advance_selected_stream(low_boundary_audio, low_ram_boundary, 0));
    expect(low_boundary_audio.snapshot().voices[0].sweep == 0 &&
           low_boundary_audio.snapshot().voices[0].stream_pointer == 0x00F2);

    // $F3 pushes the address after its operand to $07C0; $F4 restores it
    // on the next stream step. The stack is part of the audio snapshot.
    MappedBus nested;
    load_sound_bank(nested, argv[1]);
    expect(nested.memory[0xA2A8] == 0xA4 && nested.memory[0xA2F4] == 0xA0);
    AudioSequenceManager nested_audio;
    nested_audio.import_legacy_state(nested);
    nested_audio.queue_command(nested, 1, 0);
    nested_audio.drain_commands(nested);
    nested.memory[0x0718] = 0;
    nested.memory[0x0748] = 0;
    nested.memory[0xA827] = 0xF3;
    nested.memory[0xA828] = 0x30;
    nested.memory[0xA829] = 0xA8;
    nested.memory[0xA82A] = 4;
    nested.memory[0xA830] = 3;
    nested.memory[0xA831] = 0xF4;
    VoiceCalls nested_calls;
    expect(nested_audio.advance_tick(nested, nested_calls)==AudioTickResult::Complete);
    expect(nested_calls.addresses.empty());
    expect(nested_audio.snapshot().voices[0].stream_pointer == 0xA831 &&
           nested_audio.snapshot().voices[0].call_stack_pointer == 0x07C2);
    expect(nested.memory[0x07C0] == 0x2A && nested.memory[0x07C1] == 0xA8);
    AudioSequenceManager nested_restored;
    nested_restored.restore(nested_audio.snapshot());
    MappedBus nested_copy;
    nested_restored.export_legacy_state(nested_copy);
    expect(nested_copy.memory[0x07C0] == 0x2A &&
           nested_copy.memory[0x07C1] == 0xA8);
    nested.memory[0x0701] = 1;
    expect(advance_selected_stream(nested_audio, nested, 0));
    expect(nested_audio.snapshot().voices[0].stream_pointer == 0xA82B &&
           nested_audio.snapshot().voices[0].call_stack_pointer == 0x07C0);

    // $A321 loads a raw sweep byte; a high-priority voice stopped by $A32C
    // restores the corresponding primary voice's four APU shadow bytes.
    MappedBus stop;
    load_sound_bank(stop, argv[1]);
    expect(stop.memory[0xA321] == 0xA4 && stop.memory[0xA32C] == 0xA9);
    stop.memory[0x070F] = 0x9F;
    stop.memory[0x0710] = 4;
    stop.memory[0x0711] = 0x56;
    stop.memory[0x0712] = 0x78;
    stop.memory[0x0760] = 1; // Voice four overrides primary voice zero.
    stop.memory[0x0761] = 1;
    stop.memory[0x0763] = 0x27;
    stop.memory[0x0764] = 0xA8;
    stop.memory[0xA827] = 0xF5;
    stop.memory[0xA828] = 0x44;
    stop.memory[0xA829] = 0;
    AudioSequenceManager stop_audio;
    stop_audio.import_legacy_state(stop);
    expect(advance_selected_stream(stop_audio, stop, 4));
    expect(stop_audio.snapshot().voices[4].sweep == 0x44 &&
           stop_audio.snapshot().voices[4].stream_pointer == 0xA82A);
    stop.memory[0x0761] = 1;
    stop.memory[0x0763] = 0x27;
    stop.memory[0x0764] = 0xA8;
    stop.memory[0xA827] = 0xFE;
    expect(advance_selected_stream(stop_audio, stop, 4));
    expect(stop.memory[0x0760] == 0 &&
           stop_audio.snapshot().voice_pointer_scratch == 0x0700);
    expect(stop.memory[0x06D0] == 0xBF && stop.memory[0x06D1] == 4 &&
           stop.memory[0x06D2] == 0x56 && stop.memory[0x06D3] == 0x78);

    // $D8 selects +1 from $A420. A note in column B crosses the invalid
    // C-F range and follows the ROM's +5 branch to effective note $11.
    MappedBus pitch;
    load_sound_bank(pitch, argv[1]);
    expect(pitch.memory[0xA420] == 1 && pitch.memory[0xA422] == 0xFF);
    AudioSequenceManager pitch_audio;
    pitch_audio.import_legacy_state(pitch);
    pitch_audio.queue_command(pitch, 1, 0);
    pitch_audio.drain_commands(pitch);
    pitch.memory[0x0718] = 0;
    pitch.memory[0x0748] = 0;
    pitch.memory[0xA827] = 0xD8;
    pitch.memory[0xA828] = 0x0B;
    VoiceCalls pitch_calls;
    expect(pitch_audio.advance_tick(pitch, pitch_calls)==AudioTickResult::Complete);
    expect(pitch_calls.addresses.empty());
    expect(pitch_audio.snapshot().voices[0].note_pitch_delta == 1 &&
           pitch_audio.snapshot().voices[0].note_pitch_progress == 1);
    const std::uint16_t stepped_timer = static_cast<std::uint16_t>(
        (pitch.memory[0xA426] | (pitch.memory[0xA427] << 8)) >> 1);
    expect(pitch_audio.snapshot().voices[0].timer_low ==
           static_cast<std::uint8_t>(stepped_timer));
    pitch.memory[0x0701] = 1;
    pitch.memory[0xA829] = 0x0B;
    expect(advance_selected_stream(pitch_audio, pitch, 0));
    expect(pitch_audio.snapshot().voices[0].note_pitch_progress == 2 &&
           pitch.memory[0x00F7] == 0);

    MappedBus negative_pitch;
    load_sound_bank(negative_pitch, argv[1]);
    AudioSequenceManager negative_audio;
    negative_audio.import_legacy_state(negative_pitch);
    negative_audio.queue_command(negative_pitch, 1, 0);
    negative_audio.drain_commands(negative_pitch);
    negative_pitch.memory[0x0718] = 0;
    negative_pitch.memory[0x0748] = 0;
    negative_pitch.memory[0xA827] = 0xDA; // $A422 holds -1.
    negative_pitch.memory[0xA828] = 0;
    VoiceCalls negative_calls;
    expect(negative_audio.advance_tick(negative_pitch, negative_calls)==AudioTickResult::Complete);
    expect(negative_calls.addresses.empty());
    expect(negative_audio.snapshot().voices[0].note_pitch_delta == 0xFF);
    expect(negative_audio.snapshot().voices[0].timer_low == 0 &&
           negative_audio.snapshot().voices[0].timer_high == 8);

    audio.queue_command(bus, 0, 0);
    audio.drain_commands(bus);
    expect(audio.snapshot().voices[0].active == 0 &&
           audio.snapshot().voices[1].active == 0 &&
           audio.snapshot().voices[3].active == 0);
    expect(bus.memory[0x0700] == 0 && bus.memory[0x0718] == 0);

    MappedBus timed;
    load_sound_bank(timed, argv[1]);
    expect(timed.memory[0xA0C9] == 0xA5 && timed.memory[0xA0D2] == 0x20);
    timed.memory[0x0700] = 1;
    timed.memory[0x0701] = 3;
    timed.memory[0x070E] = 2;
    timed.memory[0x0748] = 1; // Voice three, also active.
    timed.memory[0x0749] = 0; // SEC/SBC #1 wraps zero to $FF.
    timed.memory[0x0756] = 2;
    AudioSequenceManager timed_audio;
    timed_audio.import_legacy_state(timed);
    VoiceCalls timed_calls;
    expect(timed_audio.advance_tick(timed, timed_calls)==AudioTickResult::Complete);
    expect(timed_calls.addresses.empty());
    expect(timed.memory[0x0701] == 2 && timed.memory[0x070E] == 1);
    expect(timed.memory[0x0749] == 0xFF && timed.memory[0x0756] == 1);
    expect(timed.memory[0x06CF] == 12);
    expect(timed_audio.snapshot().voices[0].duration == 2 &&
           timed_audio.snapshot().voices[3].duration == 0xFF);
    AudioSequenceManager timed_resumed;
    timed_resumed.restore(timed_audio.snapshot());
    MappedBus timed_export;
    timed_resumed.export_legacy_state(timed_export);
    expect(timed_export.memory[0x06CF] == 12 && timed_export.memory[0x0749] == 0xFF);

    MappedBus bridge;
    load_sound_bank(bridge, argv[1]);
    load_fixed_bank(bridge, argv[1]);
    bridge.memory[0x00FB] = 3;
    bridge.memory[0x0105] = 0x99;
    bridge.memory[0x0700] = 1; // One active voice reaches the timed reader.
    bridge.memory[0x0701] = 1;
    bridge.memory[0x0704] = 0x50; // An I/O stream rejects the whole native $A000 tick.
    AudioSequenceManager mapped_audio;
    mapped_audio.import_legacy_state(bridge);
    VoiceCalls bridge_calls;
    expect(mapped_audio.advance_mapped_tick(bridge,3,bridge_calls)==AudioTickResult::Unsupported);
    expect(bridge.memory[0x0105] == 3 && bridge.memory[0x00FB] == 3 &&
           mapped_audio.snapshot().return_prg_bank == 3);
    expect(bridge_calls.addresses.empty());
    expect(bridge.prg_serial_writes == std::vector<std::uint8_t>(
        {5, 2, 1, 0, 0, 3, 1, 0, 0, 0}));
    AudioSequenceManager mapped_restored;
    mapped_restored.restore(mapped_audio.snapshot());
    MappedBus restored_bridge;
    mapped_restored.export_legacy_state(restored_bridge);
    expect(restored_bridge.memory[0x0105] == 3);
}
