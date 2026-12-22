#include "encounter.hpp"

#include <array>
#include <cstdint>
#include <fstream>
#include <stdexcept>

using golgo13::decomp::BootBus;
using golgo13::decomp::EncounterProgramRecord;
using golgo13::decomp::EncounterProgramStep;
using golgo13::decomp::advance_bank_three_program_bytes;
using golgo13::decomp::begin_bank_three_control_41;
using golgo13::decomp::advance_bank_three_control_41;
using golgo13::decomp::leave_bank_three_encounter;
using golgo13::decomp::EncounterRecordAdvance;
using golgo13::decomp::begin_bank_three_next_record;
using golgo13::decomp::advance_bank_three_next_record_wait;
using golgo13::decomp::encounter_program_list_address;
using golgo13::decomp::initialize_bank_three_active_encounter;
using golgo13::decomp::read_encounter_program_record;

void expect(bool condition) {
    if (!condition)
        throw std::runtime_error("bank-three encounter list boundary differs from ROM");
}

class BankThreeBus final : public BootBus {
public:
    std::array<std::uint8_t, 16384> prg{};
    std::array<std::uint8_t, 0x8000> ram{};
    std::uint8_t read(std::uint16_t address) override {
        return address >= 0x8000 && address < 0xC000
                   ? prg[address - 0x8000]
                   : address < ram.size() ? ram[address] : 0;
    }
    void write(std::uint16_t address, std::uint8_t value) override {
        if (address < ram.size())
            ram[address] = value;
    }
    void wait_for_vblank() override {}
    void set_interrupts_enabled(bool) override {}
    void set_stack_pointer(std::uint8_t) override {}
};

int main(int argc, char** argv) {
    expect(argc == 2);
    BankThreeBus bus;
    std::ifstream rom(argv[1], std::ios::binary);
    expect(static_cast<bool>(rom));
    rom.seekg(16 + 3 * 16384);
    rom.read(reinterpret_cast<char*>(bus.prg.data()), bus.prg.size());
    expect(rom.gcount() == static_cast<std::streamsize>(bus.prg.size()));

    expect(encounter_program_list_address(bus, 0) == 0x9626);
    expect(encounter_program_list_address(bus, 48) == 0x9A23);
    for (unsigned id=0; id<256; ++id) {
        const auto offset=static_cast<std::uint8_t>(id << 1);
        const auto expected=static_cast<std::uint16_t>(bus.prg[0x15C4+offset] | (bus.prg[0x15C5+offset] << 8));
        expect(encounter_program_list_address(bus,static_cast<std::uint8_t>(id))==expected);
    }
    unsigned total_records = 0;
    for (std::uint8_t id = 0; id < 49; ++id) {
        std::uint16_t cursor = encounter_program_list_address(bus, id);
        const std::uint16_t next = id == 48
                                       ? 0x9A2A
                                       : encounter_program_list_address(bus, id + 1);
        EncounterProgramRecord record{};
        while (read_encounter_program_record(bus, cursor, record)) {
            expect(record.program_address >= 0x8000 && record.program_address < 0xC000);
            expect(cursor <= next - 2);
            ++total_records;
        }
        expect(cursor == next - 2);
        expect(bus.read(cursor) == 0xFF && bus.read(cursor + 1) == 0xFF);
    }
    expect(total_records == 186);

    bus.ram[0x005C] = 0x00;
    bus.ram[0x005D] = 0x03;
    bus.ram[0x00FD] = 0x28;
    bus.ram[0x0400] = 1; // First nonempty encounter list: $9628.
    bus.ram[0x0408] = 9;
    bus.ram[0x041B] = 5;
    initialize_bank_three_active_encounter(bus);
    expect(bus.ram[0x006A] == 0x28 && bus.ram[0x006B] == 0x96);
    expect(bus.ram[0x006C] == 0x28 && bus.ram[0x006D] == 0x96);
    expect(bus.ram[0x006E] == 0x7E && bus.ram[0x006F] == 0xB4);
    expect(bus.ram[0x0070] == 0x2A && bus.ram[0x0071] == 0x9A);
    expect(bus.ram[0x0300] == 0x38 && bus.ram[0x0304] == 0x38 &&
           bus.ram[0x0308] == 0x48 && bus.ram[0x032C] == 0x5E);
    expect(bus.ram[0x032D] == 0xFF && bus.ram[0x032E] == 0 &&
           bus.ram[0x032F] == 0x98); // $C0 - $28 scroll.
    expect(bus.ram[0x030C] == 0x38 && bus.ram[0x030D] == 0x90 &&
           bus.ram[0x030E] == 0x02 && bus.ram[0x030F] == 8);
    expect(bus.ram[0x0328] == 0x48 && bus.ram[0x0329] == 0x9E &&
           bus.ram[0x032A] == 0x02 && bus.ram[0x032B] == 0x20);
    expect(bus.ram[0x0301] == 0xB0 && bus.ram[0x0302] == 0x00 &&
           bus.ram[0x0303] == 0x0D && bus.ram[0x0305] == 0xB2 &&
           bus.ram[0x0306] == 0x00 && bus.ram[0x0307] == 0x1C &&
           bus.ram[0x0309] == 0xBC && bus.ram[0x030A] == 1 &&
           bus.ram[0x030B] == 0x15);
    expect(bus.ram[0x0408] == 0 && bus.ram[0x041B] == 0 &&
           bus.ram[0x0072] == 0 && bus.ram[0x0418] == 0 &&
           bus.ram[0x041C] == 0 && bus.ram[0x041E] == 0 &&
           bus.ram[0x0411] == 1 && bus.ram[0x0419] == 0xFF);

    expect(advance_bank_three_program_bytes(bus) == EncounterProgramStep::Waiting);
    expect(advance_bank_three_program_bytes(bus) == EncounterProgramStep::Waiting);
    expect(advance_bank_three_program_bytes(bus) == EncounterProgramStep::TileQueued);
    expect(bus.ram[0x0419] == 0x81 && bus.ram[0x0412] == 1 &&
           bus.ram[0x041B] == 1 && bus.ram[0x041D] == 0);
    for (std::uint8_t i = 1; i < 15; ++i) {
        expect(advance_bank_three_program_bytes(bus) == EncounterProgramStep::Waiting);
        expect(advance_bank_three_program_bytes(bus) == EncounterProgramStep::Waiting);
        expect(advance_bank_three_program_bytes(bus) == EncounterProgramStep::TileQueued);
        expect(bus.ram[0x0419] == bus.read(static_cast<std::uint16_t>(0xB47E + i)));
    }
    expect(bus.ram[0x041B] == 15 && bus.ram[0x0072] == 0);
    expect(advance_bank_three_program_bytes(bus) == EncounterProgramStep::Waiting);
    expect(advance_bank_three_program_bytes(bus) == EncounterProgramStep::Waiting);
    expect(advance_bank_three_program_bytes(bus) == EncounterProgramStep::TileQueued);
    expect(bus.ram[0x0419] == 0x80 && bus.ram[0x041B] == 17 &&
           bus.ram[0x0072] == 0x20); // $40 and the next tile share one call.

    bus.ram[0x006E] = 0x00;
    bus.ram[0x006F] = 0x06;
    bus.ram[0x0600] = 0x2E;
    bus.ram[0x0601] = 0x41;
    bus.ram[0x041B] = 0;
    bus.ram[0x041D] = 2;
    bus.ram[0x0412] = 0;
    expect(advance_bank_three_program_bytes(bus) == EncounterProgramStep::ControlCommand);
    expect(bus.ram[0x0419] == 0xAE && bus.ram[0x0000] == 0x41 &&
           bus.ram[0x041B] == 1 && bus.ram[0x0412] == 0);

    bus.ram[0x010B] = 0;
    begin_bank_three_control_41(bus);
    expect(bus.ram[0x0418] == 1 && bus.ram[0x041E] == 1 &&
           bus.ram[0x032D] == 0xFF && bus.ram[0x032F] == 0x98);
    bus.ram[0x041E] = 0x14;
    advance_bank_three_control_41(bus);
    expect(bus.ram[0x041E] == 0 && bus.ram[0x032D] == 0xFD);
    bus.ram[0x041E] = 0x14;
    advance_bank_three_control_41(bus);
    expect(bus.ram[0x032D] == 0xFF);
    bus.ram[0x010B] = 1;
    advance_bank_three_control_41(bus);
    expect(bus.ram[0x041B] == 2 && bus.ram[0x041C] == 1 &&
           bus.ram[0x0072] == 0);
    bus.ram[0x010B] = 0;
    bus.ram[0x0418] = 3;
    bus.ram[0x041E] = 0x14;
    advance_bank_three_control_41(bus);
    expect(bus.ram[0x032D] == 0x5E && bus.ram[0x032F] == 0x80);

    bus.ram[0x0400] = 1;
    initialize_bank_three_active_encounter(bus);
    expect(begin_bank_three_next_record(bus, false) == EncounterRecordAdvance::EndOfList);
    expect(bus.ram[0x006C] == 0x2D && bus.ram[0x006D] == 0x96 &&
           bus.ram[0x006E] == 0xFF && bus.ram[0x006F] == 0xFF);

    bus.ram[0x0400] = 2;
    bus.ram[0x010B] = 0;
    initialize_bank_three_active_encounter(bus);
    expect(begin_bank_three_next_record(bus, false) == EncounterRecordAdvance::Waiting);
    expect(bus.ram[0x006C] == 0x34 && bus.ram[0x006D] == 0x96 &&
           bus.ram[0x006E] == 0xF5 && bus.ram[0x006F] == 0x9A &&
           bus.ram[0x0418] == 2 && bus.ram[0x041E] == 1);
    bus.ram[0x010B] = 1;
    advance_bank_three_next_record_wait(bus);
    expect(bus.ram[0x041C] == 1 && bus.ram[0x041B] == 0 &&
           bus.ram[0x0070] == 0x4E && bus.ram[0x0071] == 0x9A &&
           bus.ram[0x030D] == 0x00 && bus.ram[0x030E] == 0x03);
    bus.ram[0x010B] = 0;
    bus.ram[0x041C] = 0;
    const std::uint8_t parameter_tile = bus.read(0x9AF6);
    expect(begin_bank_three_next_record(bus, true) == EncounterRecordAdvance::Waiting);
    expect(bus.ram[0x041B] == 1 && bus.ram[0x0301] == parameter_tile &&
           bus.ram[0x0305] == static_cast<std::uint8_t>(parameter_tile + 2) &&
           bus.ram[0x006C] == 0x39 && bus.ram[0x006D] == 0x96 &&
           bus.ram[0x006E] == 0x41 && bus.ram[0x006F] == 0x9D);

    bus.ram[0x00FF] = 0xFF;
    bus.ram[0x00FD] = 0x45;
    bus.ram[0x00FC] = 0x34;
    bus.ram[0x0414] = 0x28;
    bus.ram[0x0403] = 0;
    bus.ram[0x00FB] = 3;
    bus.ram[0x0402] = 2;
    bus.ram[0x010D] = 0xFF;
    leave_bank_three_encounter(bus);
    for (std::uint8_t offset = 0; offset < 0x30; ++offset)
        expect(bus.ram[0x0300 + offset] == 0xF0);
    expect(bus.ram[0x00FF] == 0xFD && bus.ram[0x2000] == 0xFD &&
           bus.ram[0x00FD] == 0x28 && bus.ram[0x2005] == 0x34 &&
           bus.ram[0x010D] == 0 && bus.ram[0x0402] == 0 &&
           bus.ram[0x00FB] == 0);
}
