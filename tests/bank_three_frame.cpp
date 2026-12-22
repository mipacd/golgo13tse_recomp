#include "bank_three_frame.hpp"

#include <array>
#include <cstdint>
#include <fstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using golgo13::decomp::BootBus;
using golgo13::decomp::GameplayCall;
using golgo13::decomp::advance_bank_three_frame;
using golgo13::decomp::initialize_bank_three_capture;
using golgo13::decomp::advance_bank_three_tile_capture;
using golgo13::decomp::advance_bank_three_tile_transform;
using golgo13::decomp::advance_bank_three_encounter_draw;
using golgo13::decomp::advance_bank_three_active_ppu;

void expect_at(bool condition, int line) {
    if (!condition)
        throw std::runtime_error("bank-three interrupt route differs at line " +
                                 std::to_string(line));
}
#define expect(condition) expect_at((condition), __LINE__)

std::array<std::uint8_t,14> script_dispatch_table{};

class RamBus : public BootBus {
public:
    std::array<std::uint8_t, 65536> memory{};
    RamBus() {
        for (unsigned i=0; i<script_dispatch_table.size(); ++i) memory[0x8CFE + i]=script_dispatch_table[i];
        // Bank-five voice pointers remain mapped during the $C0E6 audio tick.
        for (unsigned voice = 0; voice < 8; ++voice) {
            const std::uint16_t pointer = static_cast<std::uint16_t>(0x0700 + voice * 24);
            memory[0xA444 + voice * 2] = static_cast<std::uint8_t>(pointer);
            memory[0xA445 + voice * 2] = static_cast<std::uint8_t>(pointer >> 8);
        }
    }
    std::vector<std::pair<std::uint16_t, std::uint8_t>> writes;
    std::uint8_t controller_bit = 0;
    std::uint8_t read(std::uint16_t address) override {
        return address == 0x4016 ? controller_bit : memory[address];
    }
    void write(std::uint16_t address, std::uint8_t value) override {
        memory[address] = value;
        writes.emplace_back(address, value);
    }
    void wait_for_vblank() override {}
    void set_interrupts_enabled(bool) override {}
    void set_stack_pointer(std::uint8_t) override {}
};

class BufferedPpuBus final : public RamBus {
public:
    std::array<std::uint8_t, 0x4000> vram{};
    std::uint16_t ppu_address = 0;
    std::uint8_t read_buffer = 0;
    bool second_address_byte = false;

    std::uint8_t read(std::uint16_t address) override {
        if (address == 0x2002) {
            second_address_byte = false;
            return RamBus::read(address);
        }
        if (address == 0x2007) {
            const std::uint8_t result = read_buffer;
            read_buffer = vram[ppu_address & 0x3FFF];
            ppu_address = static_cast<std::uint16_t>(
                (ppu_address + ((memory[0x2000] & 4) != 0 ? 32 : 1)) & 0x3FFF);
            return result;
        }
        return RamBus::read(address);
    }
    void write(std::uint16_t address, std::uint8_t value) override {
        RamBus::write(address, value);
        if (address == 0x2006) {
            if (!second_address_byte)
                ppu_address = static_cast<std::uint16_t>((value & 0x3F) << 8);
            else
                ppu_address = static_cast<std::uint16_t>((ppu_address & 0x3F00) | value);
            second_address_byte = !second_address_byte;
        } else if (address == 0x2007) {
            vram[ppu_address & 0x3FFF] = value;
            ppu_address = static_cast<std::uint16_t>(
                (ppu_address + ((memory[0x2000] & 4) != 0 ? 32 : 1)) & 0x3FFF);
        }
    }
};

class Calls final : public GameplayCall {
public:
    std::vector<std::uint16_t> addresses;
    void call(BootBus&, std::uint16_t address) override {
        addresses.push_back(address);
    }
};

int main(int argc, char** argv) {
    expect(argc==2);
    std::ifstream rom(argv[1],std::ios::binary); expect(bool(rom));
    rom.seekg(16 + 3*16384 + (0x8CFE - 0x8000));
    rom.read(reinterpret_cast<char*>(script_dispatch_table.data()),script_dispatch_table.size());
    expect(rom.gcount()==static_cast<std::streamsize>(script_dispatch_table.size()));
    for (std::uint8_t stage = 0; stage < 4; ++stage) {
        RamBus frame;
        Calls calls;
        frame.memory[0x00FB] = 3;
        frame.memory[0x00FF] = 0xFF;
        frame.memory[0x00FD] = 0x28;
        frame.memory[0x0402] = 2;
        frame.memory[0x0410] = stage;
        if (stage == 3) {
            frame.memory[0x0411] = 0x0B;
            frame.memory[0x9086] = 0x28;
            frame.memory[0x9087] = 0x64;
            frame.memory[0x9088] = 0x58;
            frame.memory[0x9089] = 0xFF;
            frame.memory[0x908A] = 0xFF;
            frame.memory[0x8F1D] = 0x64;
            frame.memory[0x8F1E] = 0;
        }
        advance_bank_three_frame(frame, calls);
        if (stage == 0) {
            expect(calls.addresses.empty());
            expect(frame.memory[0x0058] == 0 && frame.memory[0x0059] == 0x20);
            expect(frame.memory[0x005A] == 0 && frame.memory[0x005B] == 0x28);
            expect(frame.memory[0x00FF] == 0xFB && frame.memory[0x2000] == 0xFB);
            expect(frame.memory[0x0414] == 6 && frame.memory[0x0413] == 0x1A);
            expect(frame.memory[0x0410] == 1 && frame.memory[0x0411] == 0x10);
            expect(frame.memory[0x040C] == 0 && frame.memory[0x0415] == 0);
        } else if (stage == 1) {
            expect(calls.addresses.empty());
            expect(frame.memory[0x0415] == 1);
        } else if (stage == 2) {
            expect(calls.addresses.empty());
            expect(frame.memory[0x0411] == 1 && frame.memory[0x0410] == 2);
        } else if (stage == 3) {
            expect(calls.addresses.empty());
            expect(frame.memory[0x0411] == 0x0A && frame.memory[0x0410] == 3);
        }
        expect(frame.memory[0x0010] == 1 && frame.memory[0x0011] == 1);
        bool did_dma = false;
        for (auto [address, value] : frame.writes)
            did_dma |= address == 0x4014 && value == 2;
        expect(did_dma == (stage == 3));
    }

    RamBus wrapping_scroll;
    wrapping_scroll.memory[0x00FD] = 0xF8;
    initialize_bank_three_capture(wrapping_scroll);
    expect(wrapping_scroll.memory[0x0414] == 0);
    expect(wrapping_scroll.memory[0x0413] == 0);

    BufferedPpuBus tile_copy;
    tile_copy.memory[0x0058] = 0;
    tile_copy.memory[0x0059] = 0x20;
    tile_copy.memory[0x005A] = 0;
    tile_copy.memory[0x005B] = 0x28;
    tile_copy.memory[0x0413] = 0x1A;
    tile_copy.memory[0x0411] = 0x10;
    tile_copy.memory[0x0410] = 1;
    for (std::uint16_t tile = 0; tile < 64; ++tile)
        tile_copy.vram[0x2000 + tile] = static_cast<std::uint8_t>(tile + 1);
    advance_bank_three_tile_capture(tile_copy);
    expect(tile_copy.memory[0x0415] == 1 && tile_copy.memory[0x0056] == 0x80);
    expect(tile_copy.memory[0x007A] == 1 && tile_copy.memory[0x0060] == 7);
    expect(tile_copy.memory[0x009A] == 33 && tile_copy.memory[0x0080] == 39);
    advance_bank_three_tile_capture(tile_copy);
    expect(tile_copy.vram[0x2800] == 7 && tile_copy.vram[0x281A] == 1);
    expect(tile_copy.vram[0x2820] == 39 && tile_copy.vram[0x283A] == 33);
    expect(tile_copy.memory[0x0415] == 0 && tile_copy.memory[0x0411] == 0x0F);
    expect(tile_copy.memory[0x0058] == 0x40 && tile_copy.memory[0x005A] == 0x40);
    tile_copy.memory[0x0415] = 1;
    tile_copy.memory[0x0411] = 1;
    tile_copy.vram[0x2840] = 0x33;
    advance_bank_three_tile_capture(tile_copy);
    expect(tile_copy.memory[0x0410] == 2 && tile_copy.memory[0x0411] == 0);
    expect(tile_copy.vram[0x2840] == 0x33); // Final tick does not redraw.

    BufferedPpuBus shifted_attributes;
    shifted_attributes.memory[0x0414] = 6; // One-column rotation plus half-cell shift.
    shifted_attributes.memory[0x00FD] = 0x28;
    shifted_attributes.memory[0x00FF] = 0x80;
    shifted_attributes.memory[0x0410] = 2;
    for (std::uint16_t i = 0; i < 64; ++i)
        shifted_attributes.memory[0x0060 + i] = static_cast<std::uint8_t>(i * 3 + 1);
    const auto original_attributes = shifted_attributes.memory;
    advance_bank_three_tile_transform(shifted_attributes);
    for (std::uint16_t row = 0; row < 8; ++row) {
        for (std::uint16_t column = 0; column < 8; ++column) {
            const std::uint16_t rotated = row * 8 + ((column + 1) & 7);
            expect(shifted_attributes.memory[0x00A0 + row * 8 + column] ==
                   original_attributes[0x0060 + rotated]);
            const std::uint8_t left = original_attributes[0x0060 + rotated];
            const std::uint8_t right = original_attributes[
                0x0060 + row * 8 + ((column + 2) & 7)];
            expect(shifted_attributes.memory[0x0060 + row * 8 + column] ==
                   static_cast<std::uint8_t>(((left >> 2) & 0x33) |
                                             ((right << 2) & 0xCC)));
        }
    }
    expect(shifted_attributes.memory[0x0411] == 1 &&
           shifted_attributes.memory[0x0410] == 2);
    advance_bank_three_tile_transform(shifted_attributes);
    for (std::uint16_t i = 0; i < 64; ++i)
        expect(shifted_attributes.vram[0x2BC0 + i] == shifted_attributes.memory[0x0060 + i]);
    for (std::uint16_t i = 0; i < 6; ++i)
        expect(shifted_attributes.memory[0x0050 + i] == shifted_attributes.memory[0x0079 + i]);
    expect(shifted_attributes.memory[0x0414] == 0x28 &&
           shifted_attributes.memory[0x00FD] == 0xF8 &&
           shifted_attributes.memory[0x00FF] == 0x82 &&
           shifted_attributes.memory[0x2000] == 0x82 &&
           shifted_attributes.memory[0x0411] == 0x0B &&
           shifted_attributes.memory[0x0410] == 3);

    BufferedPpuBus aligned_attributes;
    aligned_attributes.memory[0x0414] = 4; // Rotation without bit repacking.
    aligned_attributes.memory[0x00FD] = 0x23;
    for (std::uint16_t i = 0; i < 64; ++i)
        aligned_attributes.memory[0x0060 + i] = static_cast<std::uint8_t>(i);
    advance_bank_three_tile_transform(aligned_attributes);
    expect(aligned_attributes.memory[0x0060] == 0 &&
           aligned_attributes.memory[0x00A0] == 1 &&
           aligned_attributes.memory[0x00A7] == 0);
    advance_bank_three_tile_transform(aligned_attributes);
    for (std::uint16_t i = 0; i < 64; ++i)
        expect(aligned_attributes.vram[0x2BC0 + i] == aligned_attributes.memory[0x00A0 + i]);
    expect(aligned_attributes.memory[0x00FD] == 3 &&
           aligned_attributes.memory[0x0050] == aligned_attributes.memory[0x00B9] &&
           aligned_attributes.memory[0x0410] == 3);

    BufferedPpuBus encounter_draw;
    encounter_draw.memory[0x0410] = 3;
    encounter_draw.memory[0x0411] = 0x0B;
    encounter_draw.memory[0x8F1D] = 0x64;
    encounter_draw.memory[0x8F1E] = 0x00;
    encounter_draw.memory[0x8F3D] = 0x8B;
    encounter_draw.memory[0x8F3E] = 0x90;
    constexpr std::array<std::uint8_t, 14> draw_streams = {
        0x28, 0x64, 0x58, 0xFF, 0xFF,
        0x2B, 0xC9, 0x46, 0xFF, 0x2B, 0xD1, 0x46, 0xFF, 0xFF,
    };
    for (std::uint16_t i = 0; i < draw_streams.size(); ++i)
        encounter_draw.memory[0x9086 + i] = draw_streams[i];
    for (std::uint16_t i = 0; i < 6; ++i)
        encounter_draw.memory[0x0050 + i] = static_cast<std::uint8_t>(i << 4);
    for (int i = 0; i < 10; ++i)
        advance_bank_three_encounter_draw(encounter_draw);
    expect(encounter_draw.memory[0x0411] == 1 && encounter_draw.memory[0x0410] == 3);
    expect(encounter_draw.vram[0x2884] == 0xFF &&
           encounter_draw.vram[0x29A4] == 0xFF &&
           encounter_draw.vram[0x29BB] == 0xFF);
    advance_bank_three_encounter_draw(encounter_draw);
    expect(encounter_draw.memory[0x0411] == 0x81 &&
           encounter_draw.memory[0x0416] == 0x0E &&
           encounter_draw.memory[0x0417] == 0x0E);
    expect(encounter_draw.vram[0x2BD9] == 0x0F &&
           encounter_draw.vram[0x2BDE] == 0x5F &&
           encounter_draw.vram[0x2BC9] == 0xFF &&
           encounter_draw.vram[0x2BD1] == 0xFF);
    expect(encounter_draw.vram[0x2884] == 0xEC &&
           encounter_draw.vram[0x2885] == 0xF0 &&
           encounter_draw.vram[0x28A4] == 0xF2 &&
           encounter_draw.vram[0x28C4] == 0xF2);
    for (int i = 0; i < 14; ++i)
        advance_bank_three_encounter_draw(encounter_draw);
    expect(encounter_draw.memory[0x0410] == 4 &&
           encounter_draw.memory[0x0411] == 0 &&
           encounter_draw.memory[0x0412] == 0 &&
           encounter_draw.memory[0x041C] == 0 &&
           encounter_draw.memory[0x0416] == 0 &&
           encounter_draw.memory[0x0417] == 0);
    bool drew_ed = false, drew_ee = false, drew_ef = false;
    for (auto [address, value] : encounter_draw.writes) {
        drew_ed |= address == 0x2007 && value == 0xED;
        drew_ee |= address == 0x2007 && value == 0xEE;
        drew_ef |= address == 0x2007 && value == 0xEF;
    }
    expect(drew_ed && drew_ee && drew_ef);

    BufferedPpuBus active_ppu;
    active_ppu.memory[0x0072] = 0x35;
    active_ppu.memory[0x0412] = 1;
    active_ppu.memory[0x0419] = 0xA7;
    active_ppu.memory[0x041C] = 1;
    advance_bank_three_active_ppu(active_ppu);
    expect(active_ppu.vram[0x2900] == 0xA7 &&
           active_ppu.memory[0x0072] == 0x36 &&
           active_ppu.memory[0x0412] == 0 &&
           active_ppu.memory[0x0419] == 0xFF &&
           active_ppu.memory[0x041C] == 1);
    active_ppu.memory[0x005C] = 0x00;
    active_ppu.memory[0x005D] = 0x06;
    constexpr std::array<std::uint8_t, 27> active_streams = {
        0x28, 0xCB, 0x4F, 0xFF, 0x28, 0xEB, 0x4F, 0xFF, 0xFF,
        0x29, 0x0B, 0x4F, 0xFF, 0x29, 0x2B, 0x4F, 0xFF, 0xFF,
        0x29, 0x4B, 0x4F, 0xFF, 0x29, 0x6B, 0x4F, 0xFF, 0xFF,
    };
    for (std::uint16_t i = 0; i < active_streams.size(); ++i)
        active_ppu.memory[0x884B + i] = active_streams[i];
    active_ppu.memory[0x8820] = 0x4B;
    active_ppu.memory[0x8821] = 0x88;
    active_ppu.memory[0x8828] = 0x54;
    active_ppu.memory[0x8829] = 0x88;
    active_ppu.memory[0x8830] = 0x5D;
    active_ppu.memory[0x8831] = 0x88;
    for (int step = 1; step <= 3; ++step) {
        advance_bank_three_active_ppu(active_ppu);
        expect(active_ppu.memory[0x062D] == 0xFF);
        expect(active_ppu.memory[0x041C] == (step == 3 ? 0 : step + 1));
    }
    expect(active_ppu.vram[0x28CB] == 0xFF &&
           active_ppu.vram[0x28D9] == 0xFF &&
           active_ppu.vram[0x28EB] == 0xFF &&
           active_ppu.vram[0x292B] == 0xFF &&
           active_ppu.vram[0x2979] == 0xFF &&
           active_ppu.memory[0x0418] == 0);

    RamBus overlay;
    Calls transition;
    overlay.memory[0x00FB] = 3;
    overlay.memory[0x0402] = 1;
    overlay.memory[0x0421] = 3;
    advance_bank_three_frame(overlay, transition);
    expect(transition.addresses.empty());
    for (auto [address, value] : overlay.writes)
        expect(address != 0x4014); // No sprite DMA on this branch.

    RamBus active;
    Calls interaction;
    active.controller_bit = 1; // Pressed bits 0 and 1 exit the restart prompt.
    active.memory[0x00FB] = 3;
    active.memory[0x0402] = 2;
    active.memory[0x005C] = 0x00;
    active.memory[0x005D] = 0x06;
    active.memory[0x0410] = 4;
    active.memory[0x0411] = 1;
    active.memory[0x0418] = 3;
    advance_bank_three_frame(active, interaction);
    expect(interaction.addresses.empty());
    expect(active.memory[0x4014] == 2 && active.memory[0x00FB] == 0);
    bool strobed = false;
    for (auto [address, value] : active.writes)
        strobed |= address == 0x4016 && value == 1;
    expect(strobed);

    // Synthetic scripts use cartridge RAM, not independent storage in the
    // NES CPU-mirror range. RamBus intentionally has no mirroring contract.
    RamBus first_active_frame;
    Calls first_active_calls;
    first_active_frame.memory[0x00FB] = 3;
    first_active_frame.memory[0x0402] = 2;
    first_active_frame.memory[0x0410] = 4;
    first_active_frame.memory[0x0411] = 0;
    first_active_frame.memory[0x0400] = 1;
    first_active_frame.memory[0x005C] = 0;
    first_active_frame.memory[0x005D] = 3;
    first_active_frame.memory[0x95C6] = 0;
    first_active_frame.memory[0x95C7] = 0x96;
    first_active_frame.memory[0x9600] = 0x34;
    first_active_frame.memory[0x9601] = 0x62;
    first_active_frame.memory[0x9602] = 0x80;
    first_active_frame.memory[0x9603] = 2;
    advance_bank_three_frame(first_active_frame, first_active_calls);
    expect(first_active_calls.addresses.empty());
    expect(first_active_frame.memory[0x0411] == 1 &&
           first_active_frame.memory[0x041D] == 1 && // Initialization falls into $88F9.
           first_active_frame.memory[0x006E] == 0x34 &&
           first_active_frame.memory[0x006F] == 0x62 &&
           first_active_frame.memory[0x4014] == 2);
    first_active_frame.memory[0x6234] = 0x82;
    for (int i = 0; i < 2; ++i)
        advance_bank_three_frame(first_active_frame, first_active_calls);
    expect(first_active_frame.memory[0x0412] == 1 &&
           first_active_frame.memory[0x0419] == 0x82 &&
           first_active_frame.memory[0x041B] == 1);
    expect(first_active_calls.addresses.empty());
    first_active_frame.memory[0x6235] = 0x41;
    first_active_frame.memory[0x041D] = 2;
    advance_bank_three_frame(first_active_frame, first_active_calls);
    expect(first_active_frame.memory[0x0000] == 0x41 &&
           first_active_frame.memory[0x041B] == 1 &&
           first_active_frame.memory[0x0418] == 1 &&
           first_active_frame.memory[0x041E] == 1);
    expect(first_active_calls.addresses.empty());
    advance_bank_three_frame(first_active_frame, first_active_calls);
    expect(first_active_frame.memory[0x041E] == 2 &&
           first_active_frame.memory[0x0418] == 1);
    expect(first_active_calls.addresses.empty());

    RamBus next_record_frame;
    Calls next_record_calls;
    next_record_frame.memory[0x00FB] = 3;
    next_record_frame.memory[0x0402] = 2;
    next_record_frame.memory[0x0410] = 4;
    next_record_frame.memory[0x0411] = 1;
    next_record_frame.memory[0x041D] = 2;
    next_record_frame.memory[0x005C] = 0;
    next_record_frame.memory[0x005D] = 3;
    next_record_frame.memory[0x006C] = 0;
    next_record_frame.memory[0x006D] = 0x96;
    next_record_frame.memory[0x006E] = 0;
    next_record_frame.memory[0x006F] = 0x61;
    next_record_frame.memory[0x6100] = 0x43;
    next_record_frame.memory[0x9605] = 0x34;
    next_record_frame.memory[0x9606] = 0x62;
    advance_bank_three_frame(next_record_frame, next_record_calls);
    expect(next_record_calls.addresses.empty());
    expect(next_record_frame.memory[0x006C] == 5 &&
           next_record_frame.memory[0x006D] == 0x96 &&
           next_record_frame.memory[0x006E] == 0x34 &&
           next_record_frame.memory[0x006F] == 0x62 &&
           next_record_frame.memory[0x0418] == 2 &&
           next_record_frame.memory[0x041E] == 1);
    advance_bank_three_frame(next_record_frame, next_record_calls);
    expect(next_record_frame.memory[0x041E] == 2);
    expect(next_record_calls.addresses.empty());

    RamBus end_of_list;
    Calls end_calls;
    end_of_list.memory[0x00FB] = 3;
    end_of_list.memory[0x0402] = 2;
    end_of_list.memory[0x0403] = 0;
    end_of_list.memory[0x0400] = 9;
    end_of_list.memory[0x8CD6] = 0x81; // Encounter nine's ROM exit flag.
    end_of_list.memory[0x0410] = 4;
    end_of_list.memory[0x0411] = 1;
    end_of_list.memory[0x041D] = 2;
    end_of_list.memory[0x0414] = 0x28;
    end_of_list.memory[0x005C] = 0;
    end_of_list.memory[0x005D] = 3;
    end_of_list.memory[0x006C] = 0;
    end_of_list.memory[0x006D] = 0x96;
    end_of_list.memory[0x006E] = 0;
    end_of_list.memory[0x006F] = 0x61;
    end_of_list.memory[0x6100] = 0x43;
    end_of_list.memory[0x9605] = 0xFF;
    end_of_list.memory[0x9606] = 0xFF;
    advance_bank_three_frame(end_of_list, end_calls);
    expect(end_calls.addresses.empty());
    expect(end_of_list.memory[0x0402] == 0 && end_of_list.memory[0x00FB] == 0 &&
           end_of_list.memory[0x0300] == 0xF0);

    RamBus animation_frame;
    Calls animation_calls;
    animation_frame.memory[0x00FB] = 3;
    animation_frame.memory[0x0402] = 2;
    animation_frame.memory[0x0410] = 4;
    animation_frame.memory[0x0411] = 1;
    animation_frame.memory[0x041D] = 2;
    animation_frame.memory[0x005C] = 0;
    animation_frame.memory[0x005D] = 3;
    animation_frame.memory[0x006E] = 0;
    animation_frame.memory[0x006F] = 0x61;
    animation_frame.memory[0x6100] = 0x44;
    animation_frame.memory[0x6101] = 0;
    animation_frame.memory[0x6102] = 0;
    animation_frame.memory[0x8EBD] = 0xC5;
    animation_frame.memory[0x8EBE] = 0x8E;
    animation_frame.memory[0x8EC1] = 0xDF;
    animation_frame.memory[0x8EC2] = 0x8E;
    animation_frame.memory[0x8EC6] = 0xB4;
    animation_frame.memory[0x8EE0] = 0xBC;
    advance_bank_three_frame(animation_frame, animation_calls);
    expect(animation_calls.addresses.empty());
    expect(animation_frame.memory[0x0418] == 5 &&
           animation_frame.memory[0x0301] == 0xB4 &&
           animation_frame.memory[0x0305] == 0xB6 &&
           animation_frame.memory[0x0309] == 0xBC);

    RamBus visual_frame;
    Calls visual_calls;
    visual_frame.memory[0x00FB] = 3;
    visual_frame.memory[0x0402] = 2;
    visual_frame.memory[0x0410] = 4;
    visual_frame.memory[0x0411] = 1;
    visual_frame.memory[0x0418] = 1;
    visual_frame.memory[0x0010] = 1; // The frame clock advances to even.
    visual_frame.memory[0x005C] = 0;
    visual_frame.memory[0x005D] = 3;
    visual_frame.memory[0x0070] = 0;
    visual_frame.memory[0x0071] = 0x63;
    visual_frame.memory[0x6300] = 0xB0;
    visual_frame.memory[0x6304] = 0xFF;
    visual_frame.memory[0x6307] = 0x7F;
    visual_frame.memory[0x6308] = 2;
    visual_frame.memory[0x0408] = 0x7E;
    advance_bank_three_frame(visual_frame, visual_calls);
    expect(visual_calls.addresses.empty());
    expect(visual_frame.memory[0x0408] == 0 && visual_frame.memory[0x0409] == 1 &&
           visual_frame.memory[0x0301] == 0xB4 && visual_frame.memory[0x0305] == 0xB6);

    RamBus exit_frame;
    Calls exit_calls;
    exit_frame.controller_bit = 1;
    exit_frame.memory[0x00FB] = 3;
    exit_frame.memory[0x00FF] = 0x83;
    exit_frame.memory[0x00FD] = 0x45;
    exit_frame.memory[0x0414] = 0x28;
    exit_frame.memory[0x0403] = 0;
    exit_frame.memory[0x0400] = 3;
    exit_frame.memory[0x0402] = 2;
    exit_frame.memory[0x0410] = 4;
    exit_frame.memory[0x0411] = 1;
    exit_frame.memory[0x0418] = 1;
    exit_frame.memory[0x005C] = 0;
    exit_frame.memory[0x005D] = 3;
    advance_bank_three_frame(exit_frame, exit_calls);
    expect(exit_calls.addresses.empty());
    expect(exit_frame.memory[0x00FB] == 0 && exit_frame.memory[0x0402] == 0 &&
           exit_frame.memory[0x00FD] == 0x28 && exit_frame.memory[0x00FF] == 0x81);
    for (std::uint8_t offset = 0; offset < 0x30; ++offset)
        expect(exit_frame.memory[0x0300 + offset] == 0xF0);
}
