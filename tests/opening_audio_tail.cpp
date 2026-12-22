#include "audio_sequence.hpp"
#include "opening_engine.hpp"

#include <array>
#include <cstdint>
#include <fstream>
#include <stdexcept>
#include <vector>

using namespace golgo13::decomp;

namespace {
class MemoryBus final : public BootBus {
public:
    std::array<std::uint8_t, 65536> memory{};
    std::vector<std::uint8_t> bank_writes;
    std::uint8_t read(std::uint16_t address) override { return memory[address]; }
    void write(std::uint16_t address, std::uint8_t value) override {
        memory[address] = value;
        if (address == 0xFFFF)
            bank_writes.push_back(value);
    }
    void wait_for_vblank() override {}
    void set_interrupts_enabled(bool) override {}
    void set_stack_pointer(std::uint8_t) override {}
};

class Calls final : public OpeningCall {
public:
    std::vector<std::uint16_t> addresses;
    void call(BootBus&, std::uint16_t address) override {
        addresses.push_back(address);
    }
};

void expect(bool value) {
    if (!value)
        throw std::runtime_error("$9082 opening audio tail differs from ROM logic");
}
} // namespace

int main(int argc, char** argv) {
    expect(argc == 2);
    MemoryBus bus;
    std::ifstream rom(argv[1], std::ios::binary);
    expect(static_cast<bool>(rom));
    rom.seekg(16 + 5 * 16384);
    rom.read(reinterpret_cast<char*>(bus.memory.data() + 0x8000), 16384);
    expect(rom.gcount() == 16384);
    expect(bus.memory[0x9082] == 0xAD && bus.memory[0x9083] == 0x28 &&
           bus.memory[0x9084] == 0x05);

    bus.memory[0x0528] = 1;
    bus.memory[0x0529] = 2;
    bus.memory[0x00FB] = 3;
    bus.memory[0x0700] = 1;
    bus.memory[0x0701] = 1; // A duration of one reaches the nested stream parser.
    bus.memory[0x0704] = 0x50; // An I/O source returns explicit unsupported audio.
    bus.memory[0x00F4] = 0x6D;
    bus.memory[0x00F5] = 0xA3;
    bus.memory[0x4015] = 0xA5;
    OpeningEngineManager opening;
    opening.import_legacy_state(bus);
    AudioSequenceManager audio;
    Calls calls;
    expect(!opening.advance_audio_tail(bus,audio,calls));
    expect(opening.state().work_low == 0 && opening.state().work_high == 1);
    expect(bus.memory[0x0528] == 0 && bus.memory[0x0529] == 1);
    expect(bus.memory[0x00FB] == 3 && bus.memory[0x0105] == 5);
    expect(bus.bank_writes.size() == 10);
    // Unsupported audio leaves the driver tick untouched. The opening
    // work timer and mapped wrapper still complete their own operations.
    expect(calls.addresses.empty());
    expect(bus.memory[0x06E0] == 0 && bus.memory[0x4015] == 0xA5 &&
           bus.memory[0x00F4] == 0x6D && bus.memory[0x00F5] == 0xA3);

    MemoryBus borrowed;
    borrowed.memory = bus.memory;
    borrowed.memory[0x0528] = 0;
    borrowed.memory[0x0529] = 1;
    OpeningEngineManager borrowed_opening;
    borrowed_opening.import_legacy_state(borrowed);
    AudioSequenceManager borrowed_audio;
    Calls borrowed_calls;
    expect(!borrowed_opening.advance_audio_tail(borrowed,borrowed_audio,borrowed_calls));
    expect(borrowed.memory[0x0528] == 0xFF && borrowed.memory[0x0529] == 1);

    MemoryBus stopped;
    stopped.memory = bus.memory;
    stopped.memory[0x0528] = 0;
    stopped.memory[0x0529] = 0;
    OpeningEngineManager stopped_opening;
    stopped_opening.import_legacy_state(stopped);
    AudioSequenceManager stopped_audio;
    Calls stopped_calls;
    expect(!stopped_opening.advance_audio_tail(stopped,stopped_audio,stopped_calls));
    expect(stopped.memory[0x0528] == 0 && stopped.memory[0x0529] == 0);
    expect(stopped.memory[0x00FB] == 3 && stopped.memory[0x0105] == 5);
}
