#include "ppu_stream.hpp"

#include <array>
#include <optional>

namespace golgo13::decomp {
namespace {
constexpr std::uint16_t io_first = 0x2000;
constexpr std::uint16_t io_end = 0x6000;
// Every packet consumes all of its 4..67 consecutive source bytes. The
// allowed address arc is $6000..$FFFF,$0000..$1FFF: $C000 bytes total.
// It cannot be traversed twice without reading I/O. This bound therefore
// covers every terminating allowed stream, rather than imposing a budget.
constexpr unsigned maximum_packets = (0x10000u - (io_end - io_first)) / 4u;
class PpuStreamPreview final : public BootBus {
public:
    GameplayRules gameplay_rules() const noexcept override {return source_.gameplay_rules();}
    ActorViewport actor_viewport(std::uint8_t room,std::uint8_t phase,std::uint16_t camera) const noexcept override {return source_.actor_viewport(room,phase,camera);}
    const ActorSpawnAssets* actor_spawn_assets() const noexcept override {return source_.actor_spawn_assets();}
    const ActorHitboxAssets* actor_hitbox_assets() const noexcept override {return source_.actor_hitbox_assets();}
    explicit PpuStreamPreview(BootBus& source) : source_(source) {}
    std::uint8_t read(std::uint16_t address) override {
        if (address < 0x2000) {
            address &= 0x7FF;
            if (touched_[address]) return values_[address];
        }
        if (address == 0x2002) return 0;
        return source_.read(address);
    }
    void write(std::uint16_t address, std::uint8_t value) override {
        if (address < 0x2000) {
            address &= 0x7FF;
            values_[address] = value; touched_[address] = true;
        }
        // The parser's only other writes are PPU register writes.
    }
    void wait_for_vblank() override {}
    void set_interrupts_enabled(bool) override {}
    void set_stack_pointer(std::uint8_t) override {}
private:
    BootBus& source_;
    std::array<std::uint8_t, 2048> values_{};
    std::array<bool, 2048> touched_{};
};

std::optional<std::uint8_t> source_byte(BootBus& bus, std::uint16_t address,
                                       PpuStreamSourcePolicy policy) {
    // Reading a stream must not sample a hardware register. Cartridge RAM
    // and both PRG windows are ordinary source data. Keep the raw cursor,
    // but resolve internal-RAM mirrors before reading the compatibility bus.
    if (address >= io_first && address < io_end) return std::nullopt;
    const auto physical = static_cast<std::uint16_t>(address & 0x7FF);
    if (policy == PpuStreamSourcePolicy::RejectStackRam && address < 0x2000 &&
        physical >= 0x100 && physical < 0x200) return std::nullopt;
    return bus.read(address < 0x2000 ? address & 0x7FF : address);
}
}

bool PpuCommandStreamParser::can_upload(BootBus& bus, std::uint16_t inline_pointer,
                                       PpuStreamSourcePolicy policy) const {
    PpuStreamPreview memory(bus);
    auto preview = *this;
    return preview.upload_unchecked(memory, inline_pointer, policy);
}

bool PpuCommandStreamParser::try_upload(BootBus& bus, std::uint16_t inline_pointer,
                                       PpuStreamSourcePolicy policy) {
    if (!can_upload(bus, inline_pointer, policy)) return false;
    return upload_unchecked(bus, inline_pointer, policy);
}

bool PpuCommandStreamParser::upload_unchecked(BootBus& bus, std::uint16_t inline_pointer,
                                             PpuStreamSourcePolicy policy) {
    state_.inline_return = static_cast<std::uint16_t>(inline_pointer - 1);
    state_.packets = 0;
    bus.write(5, static_cast<std::uint8_t>(state_.inline_return));
    bus.write(6, static_cast<std::uint8_t>(state_.inline_return >> 8));
    // $C17D/$C17F precede the high-byte fetch at $C182. In particular, an
    // inline word straddling $FFFF/$0000 observes the newly stored low byte.
    const auto low = source_byte(bus, inline_pointer, policy);
    if (!low) return false;
    bus.write(0, *low);
    const auto high = source_byte(bus, static_cast<std::uint16_t>(inline_pointer + 1), policy);
    if (!high) return false;
    bus.write(1, *high);
    state_.cursor = static_cast<std::uint16_t>(*low | (*high << 8));
    state_.cpu_x = bus.read(0x2002);
    state_.ppu_control = bus.read(0xFF);
    for (unsigned packet = 0; packet <= maximum_packets; ++packet) {
        const auto address_high = source_byte(bus, state_.cursor, policy);
        if (!address_high) return false;
        if ((*address_high & 0x80) != 0) return true;
        if (packet == maximum_packets) return false;
        bus.write(0x2006, *address_high);
        const auto address_low = source_byte(bus, static_cast<std::uint16_t>(state_.cursor + 1), policy);
        if (!address_low) return false;
        bus.write(0x2006, *address_low);
        const auto control = source_byte(bus, static_cast<std::uint16_t>(state_.cursor + 2), policy);
        if (!control) return false;
        state_.ppu_control = static_cast<std::uint8_t>(
            (bus.read(0xFF) & 0xFB) | ((*control & 0x80) != 0 ? 4 : 0));
        bus.write(0x2000, state_.ppu_control);
        bus.write(0xFF, state_.ppu_control);
        const bool repeat = (*control & 0x40) != 0;
        const unsigned encoded_count = *control & 0x3F;
        // $C12D preserves zero from the second ASL across the repeat-bit
        // ORA. SEC/ROR/LSR therefore maps zero to 64 in either packet form.
        const unsigned count = encoded_count != 0 ? encoded_count : 64;
        for (unsigned i = 0; i < count; ++i) {
            const auto value = source_byte(bus, static_cast<std::uint16_t>(
                state_.cursor + 3 + (repeat ? 0 : i)), policy);
            if (!value) return false;
            bus.write(0x2007, *value);
        }
        if (*address_high == 0x3F) {
            bus.write(0x2006, 0x3F);
            for (unsigned i = 0; i < 3; ++i) bus.write(0x2006, 0);
        }
        state_.cursor = static_cast<std::uint16_t>(state_.cursor + 3 + (repeat ? 1 : count));
        bus.write(0, static_cast<std::uint8_t>(state_.cursor));
        bus.write(1, static_cast<std::uint8_t>(state_.cursor >> 8));
        ++state_.packets;
        state_.cpu_x = bus.read(0x2002);
    }
    return false; // The address-space invariant bounds even unterminated input.
}

} // namespace golgo13::decomp


