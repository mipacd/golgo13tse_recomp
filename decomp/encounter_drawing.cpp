#include "encounter_drawing.hpp"
#include "encounter_manager.hpp"
#include "ppu_stream.hpp"

namespace golgo13::decomp {
namespace {
void set_increment(BootBus& bus, bool vertical) {
    const auto control = static_cast<std::uint8_t>((bus.read(0xFF) & 0xFB) | (vertical ? 4 : 0));
    bus.write(0xFF,control); bus.write(0x2000,control);
}
void set_address(BootBus& bus, std::uint16_t address) {
    bus.read(0x2002);
    bus.write(0x2006,static_cast<std::uint8_t>(address >> 8));
    bus.write(0x2006,static_cast<std::uint8_t>(address));
}
void write_low(BootBus& bus, std::uint16_t low_address, std::uint16_t& cursor,
               std::uint8_t low) {
    cursor = static_cast<std::uint16_t>((cursor & 0xFF00) | low);
    bus.write(low_address,low);
}
void write_cursor(BootBus& bus, std::uint16_t low_address, std::uint16_t& cursor,
                  std::uint16_t value) {
    cursor = value;
    bus.write(low_address,static_cast<std::uint8_t>(cursor));
    bus.write(low_address+1,static_cast<std::uint8_t>(cursor >> 8));
}
}

void EncounterDrawingState::import_legacy_state(BootBus& bus) {
    leading_cursor = static_cast<std::uint16_t>(bus.read(0x60) | (bus.read(0x61) << 8));
    trailing_cursor = static_cast<std::uint16_t>(bus.read(0x62) | (bus.read(0x63) << 8));
    for (unsigned i=0; i<strip_packet.size(); ++i) strip_packet[i]=bus.read(static_cast<std::uint16_t>(0x64+i));
    for (unsigned i=0; i<border_attributes.size(); ++i) border_attributes[i]=bus.read(static_cast<std::uint16_t>(0x50+i));
}

void EncounterDrawingState::export_legacy_state(BootBus& bus) const {
    bus.write(0x60,static_cast<std::uint8_t>(leading_cursor));
    bus.write(0x61,static_cast<std::uint8_t>(leading_cursor >> 8));
    bus.write(0x62,static_cast<std::uint8_t>(trailing_cursor));
    bus.write(0x63,static_cast<std::uint8_t>(trailing_cursor >> 8));
    for (unsigned i=0; i<strip_packet.size(); ++i) bus.write(static_cast<std::uint16_t>(0x64+i),strip_packet[i]);
    for (unsigned i=0; i<border_attributes.size(); ++i) bus.write(static_cast<std::uint16_t>(0x50+i),border_attributes[i]);
}

bool EncounterManager::advance_encounter_draw(BootBus& bus) {
    auto& draw = state_.drawing;
    draw.retained = true;
    const auto countdown = state_.stage_countdown;
    if ((countdown & 0x7F) != 1) {
        if ((countdown & 0x7F) == 0x0B) {
            write_cursor(bus,0x60,draw.leading_cursor,0x9086);
            for (unsigned i=0; i<draw.strip_packet.size(); ++i) {
                draw.strip_packet[i] = bus.read(static_cast<std::uint16_t>(0x9086+i));
                bus.write(static_cast<std::uint16_t>(0x64+i),draw.strip_packet[i]);
            }
        }
        const unsigned sum = unsigned(draw.strip_packet[1])+0x20;
        draw.strip_packet[1] = static_cast<std::uint8_t>(sum); bus.write(0x65,draw.strip_packet[1]);
        draw.strip_packet[0] = static_cast<std::uint8_t>(draw.strip_packet[0]+(sum >> 8));
        bus.write(0x64,draw.strip_packet[0]);
        PpuCommandStreamParser stream;
        if (!stream.upload_unchecked(bus,0x8F1D)) return false;
        --state_.stage_countdown; bus.write(0x0411,state_.stage_countdown);
        return true;
    }
    if ((countdown & 0x80) == 0) {
        state_.stage_countdown |= 0x80; bus.write(0x0411,state_.stage_countdown);
        bus.write(0,0xD9); bus.write(1,0x2B);
        set_increment(bus,false); set_address(bus,0x2BD9);
        for (auto attribute : draw.border_attributes) bus.write(0x2007,static_cast<std::uint8_t>(attribute | 0x0F));
        PpuCommandStreamParser stream;
        if (!stream.upload_unchecked(bus,0x8F3D)) return false;
        write_cursor(bus,0x60,draw.leading_cursor,0x2884);
        write_cursor(bus,0x62,draw.trailing_cursor,0x28A4);
        state_.draw_count_a = state_.draw_count_b = 0x0F;
        bus.write(0x0416,state_.draw_count_a); bus.write(0x0417,state_.draw_count_b);
        draw.leading_tile() = 0xF0; bus.write(0x64,draw.leading_tile());
        draw.trailing_tile() = 0xF2; bus.write(0x65,draw.trailing_tile());
        bus.read(0x2002);
        bus.write(0x2006,static_cast<std::uint8_t>(draw.leading_cursor >> 8));
        const auto low = static_cast<std::uint8_t>(draw.leading_cursor);
        write_low(bus,0x60,draw.leading_cursor,static_cast<std::uint8_t>(low+1));
        bus.write(0x2006,low); bus.write(0x2007,0xEC);
    }

    set_increment(bus,state_.draw_count_a < 5); set_address(bus,draw.leading_cursor);
    bus.write(0x2007,draw.leading_tile()); bus.write(0x2007,draw.leading_tile());
    --state_.draw_count_a; bus.write(0x0416,state_.draw_count_a);
    if (state_.draw_count_a >= 5) {
        write_low(bus,0x60,draw.leading_cursor,static_cast<std::uint8_t>(draw.leading_cursor+1));
        write_low(bus,0x60,draw.leading_cursor,static_cast<std::uint8_t>(draw.leading_cursor+1));
    } else if (state_.draw_count_a == 4) {
        bus.write(0x2007,0xED); draw.leading_tile() = 0xF3; bus.write(0x64,draw.leading_tile());
        // The original ADC writes only the low byte, including at raw wraps.
        write_low(bus,0x60,draw.leading_cursor,static_cast<std::uint8_t>(draw.leading_cursor+0x22));
    } else write_cursor(bus,0x60,draw.leading_cursor,static_cast<std::uint16_t>(draw.leading_cursor+0x40));

    set_increment(bus,state_.draw_count_b >= 0x0C); set_address(bus,draw.trailing_cursor);
    bus.write(0x2007,draw.trailing_tile()); bus.write(0x2007,draw.trailing_tile());
    --state_.draw_count_b; bus.write(0x0417,state_.draw_count_b);
    if (state_.draw_count_b == 0) {
        bus.write(0x2007,0xEF);
        state_.queued_tile = 0; bus.write(0x0412,0);
        state_.clearing_step = 0; bus.write(0x041C,0);
        state_.stage_countdown = 0; bus.write(0x0411,0);
        state_.frame_stage = 4; bus.write(0x0410,4);
    } else if (state_.draw_count_b >= 0x0C)
        write_cursor(bus,0x62,draw.trailing_cursor,static_cast<std::uint16_t>(draw.trailing_cursor+0x40));
    else {
        if (state_.draw_count_b == 0x0B) {
            bus.write(0x2007,0xEE); draw.trailing_tile() = 0xF1; bus.write(0x65,draw.trailing_tile());
            write_cursor(bus,0x62,draw.trailing_cursor,static_cast<std::uint16_t>(draw.trailing_cursor+0x3F));
        }
        write_low(bus,0x62,draw.trailing_cursor,static_cast<std::uint8_t>(draw.trailing_cursor+1));
        write_low(bus,0x62,draw.trailing_cursor,static_cast<std::uint8_t>(draw.trailing_cursor+1));
    }
    return true;
}

} // namespace golgo13::decomp
