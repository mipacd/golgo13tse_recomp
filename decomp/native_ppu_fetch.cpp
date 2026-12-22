#include "native_ppu_fetch.hpp"
#include "native_memory_bus.hpp"
#include "native_ppu_memory.hpp"
#include "native_ppu_registers.hpp"

#include <stdexcept>

namespace golgo13::decomp {
namespace {
constexpr std::uint8_t CommitTile = 1, CommitAttribute = 2;
constexpr std::uint8_t CommitLow = 4, CommitHigh = 8;

void require_dot(unsigned dot) {
    if (dot > 340) throw std::invalid_argument("PPU dot exceeds scanline");
}
} // namespace

bool NativePpuVideoBus::restore(const NativePpuVideoBusState& state) noexcept {
    if (state.pins > 0x3FFF) return false;
    state_ = state;
    return true;
}

void NativePpuVideoBus::drive(std::uint16_t address) noexcept {
    state_.pins = address & 0x3FFF;
}

void NativePpuVideoBus::set_signals(bool read_enabled, bool address_enabled) noexcept {
    state_.read_enabled = read_enabled;
    state_.address_enabled = address_enabled;
}

void NativePpuVideoBus::latch_address() noexcept {
    state_.address_latch = static_cast<std::uint8_t>(state_.pins);
}

std::uint8_t NativePpuVideoBus::fetch(const NativeMemoryBus& cartridge,
                                    const NativePpuMemory& memory) {
    auto value = static_cast<std::uint8_t>(state_.pins);
    if ((state_.pins & 0x2000) != 0) {
        // MMC1 connects CIRAM directly: unlike CHR ROM it answers even
        // without /RD. Its address uses latched AD0..7 and current A8..11.
        const auto address = static_cast<std::uint16_t>(
            0x2000 | (state_.pins & 0x0F00) | state_.address_latch);
        value = memory.read(cartridge, address);
    } else if (state_.read_enabled) {
        const auto address = static_cast<std::uint16_t>(
            (state_.pins & 0x1F00) | state_.address_latch);
        value = memory.read(cartridge, address);
    }
    state_.pins = static_cast<std::uint16_t>((state_.pins & 0x3F00) | value);
    return value;
}

void NativePpuVideoBus::store(const NativeMemoryBus& cartridge,
    NativePpuMemory& memory, std::uint8_t value) {
    if (state_.pins >= 0x3F00) {
        // Internal palette writes decode the current pins, not AD's latch.
        memory.write(cartridge, state_.pins, value);
    } else if ((state_.pins & 0x2000) != 0) {
        const auto address = static_cast<std::uint16_t>(
            0x2000 | (state_.pins & 0x0F00) | state_.address_latch);
        memory.write(cartridge, address, value);
    }
    // This cartridge's CHR ROM cannot be written, even with /WR asserted.
}

bool NativePpuFetchPipeline::restore(const NativePpuFetchState& state) noexcept {
    if (state.pattern_address > 0x1FFF || state.pending_commits > 15 ||
        state.attribute > 3 || state.attribute_latch > 3) return false;
    state_ = state;
    return true;
}

void NativePpuFetchPipeline::select_pattern_context(const NativePpuRegisters& registers,
    unsigned dot, NativePpuSpriteFetch sprite) noexcept {
    const auto control = registers.state().control;
    if (dot < 256 || dot > 320) {
        state_.pattern_address = static_cast<std::uint16_t>(
            (state_.pattern_address & 0x0FF8) | ((control & 0x10) << 8) |
            ((registers.state().address >> 12) & 7));
        return;
    }
    const bool flip = (sprite.attributes & 0x80) != 0;
    unsigned row = sprite.row & 7;
    if (flip) row = 7 - row;
    if ((control & 0x20) == 0) {
        state_.pattern_address = static_cast<std::uint16_t>(
            (state_.pattern_address & 0x0FF8) | ((control & 8) << 9) | row);
    } else {
        state_.pattern_address = static_cast<std::uint16_t>(
            (state_.pattern_address & 0x0FE8) | ((sprite.tile & 1) << 12) | row |
            (((sprite.row & 8) ^ (flip ? 8 : 0)) << 1));
    }
}

std::uint16_t NativePpuFetchPipeline::select_pattern_plane(const NativePpuRegisters& registers,
    unsigned dot, NativePpuSpriteFetch sprite, bool high_plane) noexcept {
    select_pattern_context(registers, dot, sprite);
    if (high_plane) state_.pattern_address |= 8;
    else state_.pattern_address &= 0x1FF7;
    return state_.pattern_address;
}

void NativePpuFetchPipeline::fetch_dot(const NativeMemoryBus& cartridge,
    const NativePpuMemory& memory, const NativePpuRegisters& registers,
    NativePpuVideoBus& bus, unsigned dot, bool pre_render, NativePpuSpriteFetch sprite) {
    require_dot(dot);
    const auto address = registers.state().address;
    if (dot == 0 || dot >= 337) {
        if (bus.state().read_enabled) bus.latch_address();
        if (dot == 0) {
            select_pattern_context(registers, dot, sprite);
            state_.pattern_address &= 0x1FF7;
            if (!pre_render) bus.drive(state_.pattern_address);
        } else if (dot == 337 || dot == 339) {
            bus.drive(static_cast<std::uint16_t>(0x2000 | (address & 0x0FFF)));
        } else if (dot == 338) {
            bus.drive(static_cast<std::uint16_t>(0x2000 | (address & 0x0FFF)));
            state_.fetched_byte = bus.fetch(cartridge, memory);
            state_.pending_commits |= CommitTile;
        } else {
            state_.fetched_byte = bus.fetch(cartridge, memory);
        }
    } else {
        const unsigned step = dot >= 257 && dot <= 320 ? 1 : (dot + 7) & 7;
        if (bus.state().address_enabled && bus.state().read_enabled) bus.latch_address();
        switch (step) {
        case 0:
            bus.drive(static_cast<std::uint16_t>(0x2000 | (address & 0x0FFF)));
            break;
        case 1:
            bus.drive(static_cast<std::uint16_t>(
                0x2000 | (address & 0x0F00) | bus.state().address_latch));
            state_.fetched_byte = bus.fetch(cartridge, memory);
            state_.pending_commits |= CommitTile;
            break;
        case 2:
            bus.drive(static_cast<std::uint16_t>(0x23C0 | (address & 0x0C00) |
                ((address >> 4) & 0x38) | ((address >> 2) & 7)));
            break;
        case 3:
            bus.drive(static_cast<std::uint16_t>(
                0x2300 | (address & 0x0C00) | bus.state().address_latch));
            state_.fetched_byte = bus.fetch(cartridge, memory);
            state_.pending_commits |= CommitAttribute;
            break;
        case 4:
        case 6:
            select_pattern_context(registers, dot, sprite);
            if (step == 4) state_.pattern_address &= 0x1FF7;
            else state_.pattern_address |= 8;
            bus.drive(state_.pattern_address);
            break;
        case 5:
        case 7:
            bus.drive(static_cast<std::uint16_t>(
                (state_.pattern_address & 0x1F00) | bus.state().address_latch));
            state_.fetched_byte = bus.fetch(cartridge, memory);
            state_.pending_commits |= step == 5 ? CommitLow : CommitHigh;
            break;
        }
    }
    if (bus.state().address_enabled && !bus.state().read_enabled) bus.latch_address();
}

void NativePpuFetchPipeline::half_dot(NativePpuRegisters& registers,
    const NativePpuVideoBus& bus, unsigned dot, bool render_line, bool rendering,
    NativePpuSpriteFetch sprite) {
    require_dot(dot);
    if (render_line && rendering && ((dot >= 1 && dot <= 257) || (dot >= 321 && dot <= 336))) {
        state_.pattern_low = static_cast<std::uint16_t>(state_.pattern_low << 1);
        state_.pattern_high = static_cast<std::uint16_t>((state_.pattern_high << 1) | 1);
        state_.attribute_low = static_cast<std::uint16_t>(
            (state_.attribute_low << 1) | (state_.attribute_latch & 1));
        state_.attribute_high = static_cast<std::uint16_t>(
            (state_.attribute_high << 1) | ((state_.attribute_latch >> 1) & 1));
    }
    if ((state_.pending_commits & CommitTile) != 0) {
        const auto tile = dot < 256 || dot > 320 ?
            static_cast<std::uint8_t>(bus.state().pins) : sprite.tile;
        state_.pattern_address = static_cast<std::uint16_t>(
            (state_.pattern_address & 0x100F) | (tile << 4));
    }
    if ((state_.pending_commits & CommitAttribute) != 0) {
        auto attribute = state_.fetched_byte;
        const auto address = registers.state().address;
        if ((address & 3) >= 2) attribute >>= 2;
        if (((address >> 5) & 3) >= 2) attribute >>= 4;
        state_.attribute = attribute & 3;
    }
    if ((state_.pending_commits & CommitLow) != 0) state_.low_plane = state_.fetched_byte;
    if ((state_.pending_commits & CommitHigh) != 0) {
        state_.high_plane = state_.fetched_byte;
        state_.pattern_low = static_cast<std::uint16_t>((state_.pattern_low & 0xFF00) | state_.low_plane);
        state_.pattern_high = static_cast<std::uint16_t>((state_.pattern_high & 0xFF00) | state_.high_plane);
        state_.attribute_latch = state_.attribute;
        registers.increment_horizontal();
    }
    state_.pending_commits = 0;
}

NativePpuBackgroundPixel NativePpuFetchPipeline::pixel(unsigned fine_x, unsigned dot,
    bool show_background, bool show_left) const {
    if (fine_x > 7 || dot < 1 || dot > 256)
        throw std::invalid_argument("invalid visible PPU pixel coordinate");
    if (!show_background || (dot <= 8 && !show_left)) return {};
    const auto color = static_cast<std::uint8_t>(
        ((state_.pattern_low >> (15 - fine_x)) & 1) |
        (((state_.pattern_high >> (15 - fine_x)) & 1) << 1));
    if (color == 0) return {};
    const auto palette = static_cast<std::uint8_t>(
        ((state_.attribute_low >> (7 - fine_x)) & 1) |
        (((state_.attribute_high >> (7 - fine_x)) & 1) << 1));
    return {color, palette};
}

} // namespace golgo13::decomp
