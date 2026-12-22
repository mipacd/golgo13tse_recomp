#include "boot.hpp"

namespace golgo13::decomp {
namespace {

void write_mmc1_register(BootBus& bus, std::uint16_t address, std::uint8_t value) {
    // The original routines write the unmasked shifted accumulator five times.
    // MMC1 consumes bit 0 of each write, least significant bit first.
    for (unsigned bit = 0; bit < 5; ++bit) {
        bus.write(address, value);
        value >>= 1;
    }
}

} // namespace

void write_mmc1_control(BootBus& bus, std::uint8_t value) {
    write_mmc1_register(bus, 0x9FFF, value); // $C554-$C569, shadow $00F8
}

void write_mmc1_prg_bank(BootBus& bus, std::uint8_t value) {
    write_mmc1_register(bus, 0xFFFF, value); // $C596-$C5AB, shadow $00FB
}

void write_mmc1_chr_bank_zero(BootBus& bus, std::uint8_t value) {
    write_mmc1_register(bus, 0xBFFF, value); // $C56A-$C57F, shadow $00F9
}

void write_mmc1_chr_bank_one(BootBus& bus, std::uint8_t value) {
    write_mmc1_register(bus, 0xDFFF, value); // $C580-$C595, shadow $00FA
}

void set_ppu_control(BootBus& bus, std::uint8_t value) {
    bus.write(0x00FF, value); // RAM shadow used by later PPU code
    bus.write(0x2000, value);
}

void set_ppu_mask(BootBus& bus, std::uint8_t value) {
    bus.write(0x00FE, value); // RAM shadow used by later PPU code
    bus.write(0x2001, value);
}

ResetResult reset_entry(BootBus& bus) {
    bus.set_interrupts_enabled(false);
    bus.write(0xFFFD, 0xC0); // MMC1 reset command: bit 7 is set.
    bus.set_interrupts_enabled(false); // The second SEI at $C006.
    bus.write(0x2000, 0x00); // PPU rendering and NMI off during startup.
    bus.write(0x2001, 0x00);
    bus.set_stack_pointer(0xFF);
    bus.wait_for_vblank();
    bus.wait_for_vblank();

    // $C01C-$C032 uses zero-page $00/$01 as a pointer. It clears $0002-$07FF;
    // the final pointer value is $0800. Retain its initialization and each
    // low/high increment store in original order, not just its final value.
    std::uint8_t clear_offset = 2, clear_page = 0;
    bus.write(0x0000,clear_offset);
    bus.write(0x0001,clear_page);
    do {
        bus.write(static_cast<std::uint16_t>((clear_page<<8)|clear_offset),0);
        ++clear_offset;
        bus.write(0x0000,clear_offset);
        if (clear_offset==0) {
            ++clear_page;
            bus.write(0x0001,clear_page);
        }
    } while (clear_page<8);

    bus.write(0x4010, 0x00); // DMC control
    bus.write(0x4011, 0x00); // DMC direct-load level
    bus.write(0x4015, 0x0F); // Enable the four non-DMC APU channels.
    bus.write(0x4017, 0xC0); // Frame-counter setup.

    bus.write(0x0014, 0x30);
    bus.write(0x00F8, 0x1F); // MMC1 control: CHR 4 KiB, PRG 16 KiB fixed-last.
    write_mmc1_control(bus, 0x1F);
    bus.write(0x00FB, 0x05); // Selected PRG bank at startup.
    write_mmc1_prg_bank(bus, 0x05);

    bus.set_interrupts_enabled(true);
    set_ppu_control(bus, 0xB0);
    set_ppu_mask(bus, 0x00);
    bus.write(0x0100, 0x00);
    bus.write(0x0104, 0x00);
    bus.write(0x0038, 0xC8);
    bus.write(0x0039, 0x00);
    bus.write(0x003A, 0x00);
    bus.write(0x003B, 0x00);
    bus.write(0x003C, 0x01);
    bus.write(0x002F, 0x01);
    return {clear_page};
}

InterruptTarget dispatch_interrupt(BootBus& bus) {
    // Both interrupt vectors point to $C081. The handler reapplies the PRG
    // bank stored at $FB, then chooses the fixed or banked continuation.
    write_mmc1_prg_bank(bus, bus.read(0x00FB));
    return bus.read(0x00FB) == 0
        ? InterruptTarget::FixedC0E3
        : InterruptTarget::Banked8010;
}

void poll_controllers(BootBus& bus) {
    const std::uint8_t old_player_one = bus.read(0x010B);
    bus.write(0x4016, 1); // Strobe both controllers.
    bus.write(0x4016, 0);

    for (std::uint16_t port = 0; port != 2; ++port) {
        std::uint8_t buttons = bus.read(static_cast<std::uint16_t>(0x010B + port));
        for (unsigned bit = 0; bit != 8; ++bit) {
            // $C2F9-$C302 merges bits 0 and 1 before ROR. Eight rotations
            // place the first button (A) in bit 0 of the final byte.
            const std::uint8_t sample = bus.read(static_cast<std::uint16_t>(0x4016 + port));
            bus.write(0x0000, sample); // $C2FC: retained serial-read scratch.
            buttons = static_cast<std::uint8_t>((buttons >> 1) | ((sample & 3) != 0 ? 0x80 : 0));
            bus.write(static_cast<std::uint16_t>(0x010B + port), buttons);
        }
    }
    bus.write(0x010D, static_cast<std::uint8_t>(bus.read(0x010B) & ~old_player_one));
}

} // namespace golgo13::decomp
