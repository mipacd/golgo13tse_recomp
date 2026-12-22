#include "room_manager.hpp"
#include "boot.hpp"
#include "room_assets.hpp"

#include <cassert>

namespace golgo13::decomp {

bool RoomManager::supports_initial_parameters(BootBus& bus, std::uint8_t room) {
    if (const auto* assets = bus.room_assets(0))
        if (const auto* definition = assets->room(room))
            if (definition->parameters) return true;
    // $CBC7 computes the full room*6, including carry into its high byte.
    // The 79 named descriptors are data boundaries, not a CPU index check.
    const auto record=static_cast<std::uint16_t>(0x8009+6*room);
    const auto low=bus.read_prg_bank(0,record);
    const auto high=bus.read_prg_bank(0,static_cast<std::uint16_t>(record+1));
    const auto layout=bus.read_prg_bank(0,static_cast<std::uint16_t>(record+2));
    if (!low || !high || !layout) return false;
    const auto source=static_cast<std::uint16_t>(*low | (*high<<8));
    const unsigned size=2*((*layout&15)+1);
    for (unsigned i=0;i<size;++i) {
        const auto address=static_cast<std::uint16_t>(source+i);
        if (address>=0x2000 && address<0x6000) return false;
        const auto physical=static_cast<std::uint16_t>(address<0x2000 ? address&0x7FF : address);
        // Full initialization makes nested JSRs before this copy. Generic
        // stack-page data needs their CPU stack context. The direct copy
        // entry below instead consumes the caller's current RAM image.
        if (physical>=0x100 && physical<0x200) return false;
    }
    return true;
}

void RoomManager::load_parameters(BootBus& bus, const RoomRecord& record) {
    // ROM-decoded records have 1..16 words. Zero is permitted for an empty
    // explicitly staged record, as in the existing typed staging interface.
    assert(record.parameter_words<=16);
    for (unsigned i=0;i<state_.parameters.bytes.size();++i)
        state_.parameters.bytes[i]=bus.read(static_cast<std::uint16_t>(RoomParameterBlock::ram_address+i));
    bus.write(2,static_cast<std::uint8_t>(record.parameter_address));
    bus.write(3,static_cast<std::uint8_t>(record.parameter_address>>8));
    const auto* assets = bus.room_assets(0);
    const auto* parameters = assets ? assets->parameters(record) : nullptr;
    for (int i=2*record.parameter_words-1;i>=0;--i) {
        // Resolve after the preceding store: overlapping sources do not
        // have memmove semantics when the ROM copies in this direction.
        const auto value=parameters ? (*parameters)[static_cast<unsigned>(i)] :
            bus.read(static_cast<std::uint16_t>(record.parameter_address+i));
        state_.parameters.bytes[static_cast<unsigned>(i)]=value;
        bus.write(static_cast<std::uint16_t>(RoomParameterBlock::ram_address+i),value);
    }
}

} // namespace golgo13::decomp
