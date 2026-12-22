#include "native_ppu_sprites.hpp"
#include "native_ppu_memory.hpp"
#include "native_ppu_registers.hpp"

#include <stdexcept>

namespace golgo13::decomp {
namespace {
std::uint8_t reverse_bits(std::uint8_t bits) noexcept {
    bits = static_cast<std::uint8_t>(((bits & 0xF0) >> 4) | ((bits & 0x0F) << 4));
    bits = static_cast<std::uint8_t>(((bits & 0xCC) >> 2) | ((bits & 0x33) << 2));
    return static_cast<std::uint8_t>(((bits & 0xAA) >> 1) | ((bits & 0x55) << 1));
}
} // namespace

bool NativePpuSpritePipeline::restore(const NativePpuSpriteState& state) noexcept {
    if (state.secondary_address >= 32 || state.reset_countdown > 3 ||
        state.evaluation_byte > 3 || state.corruption_row > 32) return false;
    state_ = state;
    return true;
}

void NativePpuSpritePipeline::begin_dot() noexcept {
    state_.cpu_read_latch = state_.buffer;
    if (state_.reset_countdown != 0) --state_.reset_countdown;
}

void NativePpuSpritePipeline::half_dot(bool evaluation_enabled, bool rendering) noexcept {
    if (state_.reset_countdown != 0 && --state_.reset_countdown == 0) {
        state_.secondary_address = 0;
        state_.secondary_full = false;
    }
    if (evaluation_enabled || rendering) state_.buffer = state_.buffer_input;
}

void NativePpuSpritePipeline::increment_secondary() noexcept {
    if (!state_.secondary_full && ++state_.secondary_address == 32) {
        state_.secondary_full = true;
        state_.secondary_address = 0;
    }
}

void NativePpuSpritePipeline::note_rendering_disabled(bool immediate) noexcept {
    if (immediate) state_.corruption_disabled_now = true;
    else state_.corruption_disabled = true;
}

void NativePpuSpritePipeline::record_corruption(bool with_index) noexcept {
    state_.corruption_disabled = false;
    state_.corruption_disabled_now = false;
    state_.corruption_pending = true;
    if (with_index) state_.corruption_row = state_.secondary_address;
}

void NativePpuSpritePipeline::corrupt_oam(NativePpuMemory& memory) noexcept {
    if (state_.corruption_row == 32) state_.corruption_row = 0;
    for (unsigned i = 0; i < 8; ++i)
        memory.write_oam(static_cast<std::uint8_t>(state_.corruption_row * 8 + i),
                         memory.read_oam(static_cast<std::uint8_t>(i)));
    state_.secondary_oam[state_.corruption_row] = state_.secondary_oam[0];
}

void NativePpuSpritePipeline::clear_secondary(NativePpuSpriteTiming timing) noexcept {
    const bool prerender = timing.scanline == 261;
    if ((timing.dot & 1) != 0) {
        if (!timing.evaluation_enabled) return;
        state_.buffer_input = prerender ? state_.secondary_oam[state_.secondary_address] : 0xFF;
        if (timing.dot == 1) {
            state_.secondary_address = 0;
            state_.evaluation_byte = 0;
            state_.evaluation_wrapped = false;
        }
        if (state_.corruption_disabled || state_.corruption_disabled_now) record_corruption(true);
    } else if (timing.dot == 0) {
        if (timing.evaluation_enabled) increment_secondary();
    } else if (timing.evaluation_enabled) {
        if (!prerender) state_.secondary_oam[state_.secondary_address] = state_.buffer;
        if (state_.corruption_disabled) record_corruption(true);
        increment_secondary();
        if (state_.corruption_disabled_now && timing.dot == 64) record_corruption(false);
    } else if (state_.corruption_disabled || state_.corruption_disabled_now) {
        record_corruption(true);
    }
}

void NativePpuSpritePipeline::evaluate_objects(NativePpuMemory& memory,
    NativePpuRegisters& registers, NativePpuSpriteTiming timing) noexcept {
    const bool prerender = timing.scanline == 261;
    const unsigned height = (registers.state().control & 0x20) != 0 ? 16 : 8;
    if (timing.dot == 65 && timing.evaluation_enabled) {
        state_.ninth_sprite = false;
        state_.odd_disable = false;
        state_.evaluation_wrapped = false;
    }
    if (!timing.instant_rendering && !state_.corruption_disabled_now) return;
    auto address = registers.state().oam_address;
    if ((timing.dot & 1) != 0) {
        state_.buffer_input = memory.read_oam(address);
        if (state_.corruption_disabled_now) {
            state_.corruption_disabled = false;
            if (!prerender) registers.set_oam_address(static_cast<std::uint8_t>(address + 1));
            state_.odd_disable = true;
        }
        return;
    }
    const bool step = !state_.odd_disable && !prerender;
    if (!state_.evaluation_wrapped) {
        const auto before = address;
        if (!state_.secondary_full && !prerender)
            state_.secondary_oam[state_.secondary_address] = state_.buffer;
        const auto secondary_value = state_.secondary_oam[state_.secondary_address];
        if (state_.evaluation_byte == 0) {
            state_.row = static_cast<std::uint16_t>((timing.scanline & 0xFF) - state_.buffer);
            if (!state_.ninth_sprite && !prerender && state_.row < height) {
                if (!state_.secondary_full) {
                    if (!state_.odd_disable) { ++address; increment_secondary(); }
                    if (timing.dot == 66) state_.next_has_sprite_zero = true;
                } else {
                    state_.ninth_sprite = true;
                    ++address;
                    registers.set_sprite_overflow(true);
                }
                ++state_.evaluation_byte;
            } else {
                if (timing.dot == 66) state_.next_has_sprite_zero = false;
                if (step) {
                    // Hardware overflow scans diagonally through record
                    // bytes after secondary OAM is full.
                    if (state_.secondary_full && !state_.ninth_sprite)
                        address = static_cast<std::uint8_t>(address + ((address & 3) == 3 ? 1 : 5));
                    else address = static_cast<std::uint8_t>((address + 4) & 0xFC);
                }
            }
        } else {
            if (state_.evaluation_byte == 3) {
                const int row = static_cast<int>(timing.scanline) - state_.buffer;
                if (row >= 0 && row < static_cast<int>(height)) {
                    if (step) address = static_cast<std::uint8_t>(address + (state_.secondary_full ? 4 : 1));
                } else if (!state_.secondary_full) {
                    if (step) address = static_cast<std::uint8_t>((address + 1) & 0xFC);
                } else address = static_cast<std::uint8_t>((address + 1) & 0xFC);
            } else if (step) ++address;
            state_.evaluation_byte = (state_.evaluation_byte + 1) & 3;
            if (!state_.secondary_full && !prerender) increment_secondary();
        }
        state_.odd_disable = false;
        if (address < before && address < 4) state_.evaluation_wrapped = true;
        state_.buffer_input = secondary_value;
    } else {
        if (step) address = static_cast<std::uint8_t>((address + 4) & 0xFC);
        state_.buffer_input = state_.secondary_oam[state_.secondary_address];
    }
    if (state_.corruption_disabled_now) {
        state_.corruption_disabled = false;
        state_.corruption_pending = true;
        if ((state_.secondary_address & 3) != 0 && !state_.evaluation_wrapped && !prerender) {
            state_.secondary_address = static_cast<std::uint8_t>((state_.secondary_address & 0xFC) + 4);
            if (state_.secondary_address == 32) {
                state_.secondary_full = true;
                state_.secondary_address = 0;
            }
        }
        state_.corruption_row = timing.dot == 256 ? (state_.odd_disable ? 0 : 1) : state_.secondary_address;
    }
    state_.corruption_disabled_now = false;
    registers.set_oam_address(address);
}

void NativePpuSpritePipeline::load_units(const NativeMemoryBus& cartridge,
    const NativePpuMemory& memory, NativePpuRegisters& registers,
    NativePpuFetchPipeline& fetch, NativePpuVideoBus& bus, NativePpuSpriteTiming timing) {
    const unsigned height = (registers.state().control & 0x20) != 0 ? 16 : 8;
    state_.current_has_sprite_zero = state_.next_has_sprite_zero;
    if (timing.evaluation_enabled) registers.set_oam_address(0);
    if (state_.corruption_disabled) record_corruption(true);
    if (bus.state().read_enabled) bus.latch_address();
    const unsigned slot = ((timing.dot - 1) & 0x38) >> 3;
    state_.buffer_input = timing.evaluation_enabled ? state_.secondary_oam[state_.secondary_address] :
        memory.read_oam(registers.state().oam_address);
    if (timing.evaluation_enabled) {
        const unsigned step = (timing.dot - 1) & 7;
        switch (step) {
        case 0:
        case 2:
            if (step == 2) state_.loading_tile = state_.buffer;
            bus.drive(static_cast<std::uint16_t>(0x2000 | (registers.state().address & 0x0FFF)));
            increment_secondary();
            break;
        case 1:
            state_.row = static_cast<std::uint16_t>((timing.scanline & 0xFF) - state_.buffer);
            fetch.fetch_dot(cartridge, memory, registers, bus, timing.dot, timing.scanline == 261, fetch_context());
            increment_secondary();
            break;
        case 3:
            state_.units[slot].attributes = state_.buffer;
            state_.loading_attributes = state_.buffer;
            fetch.fetch_dot(cartridge, memory, registers, bus, timing.dot, timing.scanline == 261, fetch_context());
            break;
        default: {
            if (step == 4) state_.units[slot].x = state_.buffer;
            const bool high = step >= 6;
            const auto pattern = fetch.select_pattern_plane(registers, timing.dot, fetch_context(), high);
            if ((step & 1) == 0) bus.drive(pattern);
            else {
                bus.drive(static_cast<std::uint16_t>((pattern & 0x1F00) | bus.state().address_latch));
                auto bits = bus.fetch(cartridge, memory);
                if ((state_.units[slot].attributes & 0x40) != 0) bits = reverse_bits(bits);
                if (state_.row >= height) bits = 0;
                if (high) { state_.units[slot].high_plane = bits; increment_secondary(); }
                else state_.units[slot].low_plane = bits;
            }
            break;
        }
        }
    }
    if (bus.state().address_enabled && !bus.state().read_enabled) bus.latch_address();
}

void NativePpuSpritePipeline::evaluate_dot(const NativeMemoryBus& cartridge,
    NativePpuMemory& memory, NativePpuRegisters& registers, NativePpuFetchPipeline& fetch,
    NativePpuVideoBus& bus, NativePpuSpriteTiming timing) {
    if (timing.dot > 340 || timing.scanline > 261)
        throw std::invalid_argument("invalid NTSC sprite evaluation coordinate");
    if (timing.scanline >= 240 && timing.scanline != 261) return;
    if (timing.instant_rendering && state_.corruption_pending) {
        state_.corruption_pending = false;
        if (!state_.corruption_reenabled) corrupt_oam(memory);
        state_.corruption_reenabled = false;
    }
    if (timing.dot <= 64) clear_secondary(timing);
    else if (timing.dot <= 256) evaluate_objects(memory, registers, timing);
    else if (timing.dot <= 320) load_units(cartridge, memory, registers, fetch, bus, timing);
    else {
        if (state_.corruption_disabled || state_.corruption_disabled_now) record_corruption(true);
        state_.buffer_input = timing.rendering ? state_.secondary_oam[state_.secondary_address] :
            memory.read_oam(registers.state().oam_address);
        if (timing.dot == 339 && !timing.rendering)
            for (auto& unit : state_.units) unit.x = 0;
    }
    if (timing.evaluation_enabled && (timing.dot == 63 || timing.dot == 255 || timing.dot == 339))
        state_.reset_countdown = 3;
}

void NativePpuSpritePipeline::shift_output(bool rendering, bool skipped_dot) noexcept {
    for (auto& unit : state_.units) {
        if (unit.x != 0 && !skipped_dot) --unit.x;
        else if (rendering) {
            unit.low_plane = static_cast<std::uint8_t>(unit.low_plane << 1);
            unit.high_plane = static_cast<std::uint8_t>(unit.high_plane << 1);
        }
    }
}

NativePpuComposedPixel NativePpuSpritePipeline::compose_pixel(NativePpuBackgroundPixel background,
    unsigned dot, bool show_background, bool show_sprites, bool show_left_sprites, bool skipped_dot) {
    if (dot < 1 || dot > 256 || background.color > 3 || background.palette > 3)
        throw std::invalid_argument("invalid sprite composition input");
    if (!show_background) background = {};
    if (background.color == 0) background.palette = 0;
    NativePpuComposedPixel result{background.color, background.palette, 8, false};
    if (!show_sprites || (dot <= 8 && !show_left_sprites)) return result;
    for (unsigned i = 0; i < state_.units.size(); ++i) {
        const auto& unit = state_.units[i];
        if (unit.x != 0 && !skipped_dot) continue;
        const auto color = static_cast<std::uint8_t>((unit.low_plane >> 7) | ((unit.high_plane >> 7) << 1));
        if (color == 0) continue;
        result.sprite_slot = static_cast<std::uint8_t>(i);
        if (i == 0 && state_.can_sprite_zero_hit && state_.current_has_sprite_zero &&
            show_background && background.color != 0 && dot < 256) {
            result.request_sprite_zero_hit = true;
            state_.can_sprite_zero_hit = false;
        }
        if (background.color == 0 || (unit.attributes & 0x20) == 0) {
            result.color = color;
            result.palette = (unit.attributes & 3) | 4;
        }
        break;
    }
    return result;
}

} // namespace golgo13::decomp
