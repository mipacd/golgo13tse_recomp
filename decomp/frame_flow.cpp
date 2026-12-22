#include "frame_flow.hpp"
#include "ppu_stream.hpp"
#include "opening_engine.hpp"

namespace golgo13::decomp {

std::uint16_t dispatch_frame_state(BootBus& bus) {
    OpeningEngineManager opening;
    opening.import_legacy_state(bus);
    return opening.handler_address(bus);
}

void apply_opening_start_shortcut(BootBus& bus) {
    OpeningEngineManager opening;
    opening.import_legacy_state(bus);
    opening.apply_start_shortcut(bus, bus.read(0x010D));
}

void transfer_sprites_to_oam(BootBus& bus) {
    bus.write(0x2003, 0); // OAMADDR = 0
    bus.write(0x4014, 2); // DMA from CPU page $0200-$02FF
}

void restore_ppu_scroll(BootBus& bus) {
    // $FD/$FC are PPU write inputs, separate from RoomState scroll. The
    // pause/title captures differ; saved RADD/TADD/XOFF/VTGL are separate
    // hardware state, not reconstructed by this routine. See fceux_scroll_state.md.
    bus.read_ppu_status();           // Reset the PPU's write toggle.
    bus.write(0x2005, bus.read(0x00FD));
    bus.write(0x2005, bus.read(0x00FC));
    bus.write(0x2000, bus.read(0x00FF));
}

void upload_palette(BootBus& bus) {
    // CPU upload source, not a mirror of current hardware colors: nine of
    // 22 annotated saves differ from PRAM. Maze also uploads its $0526
    // work stream. Preserve both states; see fceux_palette_state.md.
    // $C270 clears PPUCTRL bit 2 so writes to $2007 increment by one.
    set_ppu_control(bus, static_cast<std::uint8_t>(bus.read(0x00FF) & ~0x04u));
    bus.read(0x2002); // Reset the address latch.
    bus.write(0x2006, 0x3F);
    bus.write(0x2006, 0x00);
    for (std::uint16_t i = 0; i < 32; ++i)
        bus.write(0x2007, bus.read(static_cast<std::uint16_t>(0x0140 + i)));

    // $C285 writes $3F00 followed by an extra pair of zero address bytes.
    bus.write(0x2006, 0x3F);
    bus.write(0x2006, 0x00);
    bus.write(0x2006, 0x00);
    bus.write(0x2006, 0x00);
}

void clear_palette(BootBus& bus) {
    // $C24E shares $C270/$C285 with upload_palette, but uses a literal
    // color for all 32 entries and never consults the $0140 palette buffer.
    set_ppu_control(bus, static_cast<std::uint8_t>(bus.read(0x00FF) & ~0x04u));
    bus.read(0x2002);
    bus.write(0x2006, 0x3F);
    bus.write(0x2006, 0x00);
    for (std::uint8_t i = 0; i < 32; ++i)
        bus.write(0x2007, 0x0F);
    bus.write(0x2006, 0x3F);
    bus.write(0x2006, 0x00);
    bus.write(0x2006, 0x00);
    bus.write(0x2006, 0x00);
}

void upload_ppu_command_stream(BootBus& bus, std::uint16_t inline_pointer,
                               std::uint8_t* final_cpu_x) {
    PpuCommandStreamParser parser;
    parser.upload_unchecked(bus, inline_pointer);
    if (final_cpu_x) *final_cpu_x = parser.state().cpu_x;
}

} // namespace golgo13::decomp
