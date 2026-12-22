#include "room_record.hpp"

#include "boot.hpp"

namespace golgo13::decomp {

RoomRecord read_room_record(BootBus& bus, std::uint16_t address) {
    RoomRecord record;
    const std::uint8_t layout = bus.read(static_cast<std::uint16_t>(address + 2));
    const std::uint8_t options = bus.read(static_cast<std::uint16_t>(address + 3));
    record.parameter_address = static_cast<std::uint16_t>(
        bus.read(address) | (bus.read(static_cast<std::uint16_t>(address + 1)) << 8));
    record.dispatch_code = room_dispatch_code(static_cast<std::uint8_t>(layout >> 4));
    record.parameter_words = static_cast<std::uint8_t>((layout & 0x0F) + 1);
    record.option_high = static_cast<std::uint8_t>(options >> 4);
    record.option_low = static_cast<std::uint8_t>(options & 0x0F);
    record.chr_bank_zero = static_cast<std::uint8_t>(
        bus.read(static_cast<std::uint16_t>(address + 4)) & 0x1F);
    record.chr_bank_one = static_cast<std::uint8_t>(
        bus.read(static_cast<std::uint16_t>(address + 5)) & 0x1F);
    return record;
}

} // namespace golgo13::decomp
