#include "gameplay.hpp"
#include "room_record.hpp"

#include <array>
#include <cstdint>
#include <stdexcept>
#include <vector>

using golgo13::decomp::BootBus;
using golgo13::decomp::RoomDispatchCode;
using golgo13::decomp::initialize_gameplay_scene;

class MemoryBus final : public BootBus {
public:
    std::array<std::uint8_t, 65536> memory{};
    std::vector<std::uint8_t> chr_zero_writes;
    std::vector<std::uint8_t> chr_one_writes;
    std::uint8_t read(std::uint16_t address) override { return memory[address]; }
    void write(std::uint16_t address, std::uint8_t value) override {
        memory[address] = value;
        if (address == 0xBFFF) chr_zero_writes.push_back(value);
        if (address == 0xDFFF) chr_one_writes.push_back(value);
    }
    void wait_for_vblank() override {}
    void set_interrupts_enabled(bool) override {}
    void set_stack_pointer(std::uint8_t) override {}
};

void expect(bool condition) {
    if (!condition)
        throw std::runtime_error("gameplay scene state differs from ROM-derived expectation");
}

int main() {
    MemoryBus bus;
    bus.memory[0x0029] = 0x12; // First room in the second $CCD3 class.
    bus.memory[0x002A] = 0x20; // Low nibble zero exercises scroll borrow.
    bus.memory[0x00FF] = 0xB3;
    bus.memory[0x00FE] = 0x1F;
    constexpr std::uint16_t record = 0x8009 + 6 * 0x12;
    bus.memory[record] = 0x00;
    bus.memory[record + 1] = 0x85;
    bus.memory[record + 2] = 0x02; // Six parameter bytes.
    bus.memory[record + 3] = 0xAB;
    bus.memory[record + 4] = 0xA5;
    bus.memory[record + 5] = 0x9E;
    for (std::uint16_t i = 0; i < 6; ++i)
        bus.memory[0x8500 + i] = static_cast<std::uint8_t>(0x40 + i);
    bus.memory[0x0166] = 0xAA;
    for (std::uint16_t i = 0; i < 0x38; ++i)
        bus.memory[0xCC9B + i] = static_cast<std::uint8_t>(i);
    bus.memory[0x0310] = 0x55;
    bus.memory[0x03FF] = 0x55;

    const auto decoded = golgo13::decomp::read_room_record(bus, record);
    expect(decoded.parameter_address == 0x8500 && decoded.parameter_words == 3);
    expect(decoded.dispatch_code == RoomDispatchCode::Code0 && decoded.option_high == 0x0A &&
           decoded.option_low == 0x0B);
    expect(decoded.chr_bank_zero == 5 && decoded.chr_bank_one == 0x1E);

    initialize_gameplay_scene(bus);
    expect(bus.memory[0x000F] == 0x10 && bus.memory[0x0017] == 0x12);
    expect(bus.memory[0x0016] == 1 && bus.memory[0x0036] == 1);
    expect(bus.memory[0x002C] == static_cast<std::uint8_t>(record) &&
           bus.memory[0x002D] == static_cast<std::uint8_t>(record >> 8));
    expect(bus.memory[0x0018] == 0 && bus.memory[0x0019] == 0xF8);
    expect(bus.memory[0x00FF] == 0xB0 && bus.memory[0x00FE] == 0x07);
    expect(bus.memory[0x0140] == 0x0F && bus.memory[0x015F] == 0x0F);
    expect(bus.memory[0x0200] == 0 && bus.memory[0x0237] == 0x37 &&
           bus.memory[0x0238] == 0xF0);
    expect(bus.memory[0x0111] == 0x0A && bus.memory[0x0112] == 0x0B);
    expect(bus.memory[0x00F9] == 5 && bus.memory[0x00FA] == 0x1E);
    expect(bus.chr_zero_writes == std::vector<std::uint8_t>({5, 2, 1, 0, 0}));
    expect(bus.chr_one_writes == std::vector<std::uint8_t>({0x1E, 0x0F, 7, 3, 1}));
    for (std::uint16_t i = 0; i < 6; ++i)
        expect(bus.memory[0x0160 + i] == static_cast<std::uint8_t>(0x40 + i));
    expect(bus.memory[0x0166] == 0xAA);
    expect(bus.memory[0x0301] == 0 && bus.memory[0x0310] == 0 &&
           bus.memory[0x03FF] == 0);
}
