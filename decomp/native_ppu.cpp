#include "native_ppu.hpp"

#include <stdexcept>

namespace golgo13::decomp {
namespace {
constexpr std::uint64_t IoDecayDots = 1786830;
void require_register(NativePpuRegister reg) {
    if (static_cast<unsigned>(reg) > 7) throw std::invalid_argument("unknown native PPU register");
}
} // namespace

void NativePpu::power_on(std::uint8_t alignment) {
    if (alignment > 3) throw std::invalid_argument("invalid NTSC PPU alignment");
    clock_ = {}; clock_.alignment = alignment;
    registers_ = {}; bus_ = {}; fetch_ = {}; sprites_ = {}; data_ = {}; frame_ = {};
    NativePpuMemoryState video;
    for (unsigned i = 0; i < video.nametables.size(); ++i)
        video.nametables[i] = ((i & 2) == 0) != ((i & 31) >= 16) ? 0xF0 : 0x0F;
    video.palette = {0,0,0x28,0,0,8,0,0,0,1,1,0x20,0,8,0,2,
                     0,0,0,0,0,2,0x21,0,0,0,0,0,0,0x10,0,0};
    memory_.restore(video);
    NativePpuSpriteState sprite; sprite.secondary_oam.fill(0xFF); sprites_.restore(sprite);
}

NativePpuSnapshot NativePpu::snapshot() const noexcept {
    return {clock_, registers_.snapshot(), memory_.snapshot(), bus_.snapshot(), fetch_.snapshot(),
            sprites_.snapshot(), data_.snapshot(), frame_};
}

void NativePpu::prime_power_on_cycle(const NativeMemoryBus& cartridge) {
    if (clock_.master_ticks != 0 || clock_.cpu_tick != 0)
        throw std::logic_error("power-on cycle already started");
    // run_master_ticks performs exactly the required blank half-dot at
    // alignment two. Other alignments have no first-dot transition.
    if (clock_.alignment == 2) run_master_ticks(cartridge, 1);
    else {
        if (cpu_services_) cpu_services_->clock_cpu_devices();
        clock_.cpu_tick = 1;
        clock_.master_ticks = 1;
    }
}

bool NativePpu::restore(const NativePpuSnapshot& s) noexcept {
    const auto& c = s.clock;
    if (c.dot > 340 || c.scanline > 261 || c.alignment > 3 || c.cpu_tick > 11 || static_cast<unsigned>(c.dot_path) > 2 ||
        c.emphasis > 7 || c.rendering_dots > 5 || c.mask_delay > 3 || c.mask_oam_delay > 3 ||
        c.mask_color_delay > 2 || c.scroll_delay > 2 || c.address_delay > 5 ||
        c.address_copy.old_address > 0x7FFF || c.address_copy.new_address > 0x7FFF) return false;
    for (auto color : c.color_pipeline) if (color > 63) return false;
    for (auto color : s.frame.indices) if (color > 511) return false;
    for (auto opaque : s.frame.background_opaque) if (opaque > 1) return false;
    for (const auto& line : s.frame.lines) if (line.address > 0x7FFF || line.fine_x > 7) return false;
    NativePpuRegisters regs; NativePpuMemory mem; NativePpuVideoBus bus;
    NativePpuFetchPipeline fetch; NativePpuSpritePipeline sprites; NativePpuDataPort data;
    if (!regs.restore(s.registers) || !mem.restore(s.memory) || !bus.restore(s.bus) ||
        !fetch.restore(s.fetch) || !sprites.restore(s.sprites) || !data.restore(s.data_port)) return false;
    clock_ = c; registers_ = regs; memory_ = mem; bus_ = bus; fetch_ = fetch;
    sprites_ = sprites; data_ = data; frame_ = s.frame;
    return true;
}

void NativePpu::next_io_deadline() noexcept {
    clock_.io_next_deadline = std::numeric_limits<std::uint64_t>::max();
    for (const auto deadline : clock_.io_deadlines)
        if (deadline > clock_.io_decay_clock && deadline < clock_.io_next_deadline)
            clock_.io_next_deadline = deadline;
}

void NativePpu::refresh_io(std::uint8_t bits) noexcept {
    for (unsigned i = 0; i < 8; ++i)
        if ((bits & (1u << i)) != 0) clock_.io_deadlines[i] = clock_.io_decay_clock + IoDecayDots;
    next_io_deadline();
}

void NativePpu::decay_io() noexcept {
    if (registers_.state().io_latch == 0 || ++clock_.io_decay_clock != clock_.io_next_deadline) return;
    for (unsigned i = 0; i < 8; ++i)
        if (clock_.io_deadlines[i] == clock_.io_decay_clock)
            registers_.decay_io_bits(static_cast<std::uint8_t>(1u << i));
    next_io_deadline();
}

void NativePpu::update_mask_byte() noexcept {
    registers_.set_mask_byte(static_cast<std::uint8_t>(clock_.grayscale |
        (clock_.show_left_background << 1) | (clock_.show_left_sprites << 2) |
        (clock_.show_background << 3) | (clock_.show_sprites << 4) | (clock_.emphasis << 5)));
}

void NativePpu::apply_scroll_byte(std::uint8_t value) noexcept {
    const auto temporary = registers_.state().temporary_address;
    if (!registers_.state().second_write) {
        registers_.set_fine_x(value & 7);
        registers_.set_temporary_address(static_cast<std::uint16_t>((temporary & 0x7FE0) | (value >> 3)));
    } else registers_.set_temporary_address(static_cast<std::uint16_t>((temporary & 0x0C1F) |
        ((value & 0xF8) << 2) | ((value & 7) << 12)));
}

void NativePpu::increment_vertical() noexcept {
    if (clock_.address_copy.landed)
        registers_.set_video_address(clock_.address_copy.old_address & clock_.address_copy.new_address);
    else registers_.increment_vertical();
}

void NativePpu::advance_position() {
    if (++clock_.dot > 340) { clock_.dot = 0; if (++clock_.scanline > 261) clock_.scanline = 0; }
    if (clock_.scanline == 241) {
        if (clock_.dot == 0) clock_.vblank_pending = true;
        else if (clock_.dot == 1) ++clock_.completed_frames;
    } else if (clock_.scanline == 260 && clock_.dot == 340) clock_.odd_frame = !clock_.odd_frame;
    else if (clock_.scanline == 261 && clock_.dot == 1) {
        registers_.set_vblank(false); registers_.set_sprite_zero_hit(false); registers_.set_sprite_overflow(false);
        sprites_.arm_sprite_zero_hit(); clock_.late_sprite_zero = false;
    }
    clock_.vset_first = !clock_.vset;
    if (clock_.vset && !clock_.vset_second) registers_.set_vblank(true);
    if (clock_.status_read_pending) { clock_.status_read_pending = false; registers_.set_vblank(false); }
    clock_.late_overflow = (registers_.state().status & 0x20) != 0;
}

void NativePpu::status_half_dot() noexcept {
    clock_.vset = clock_.vblank_pending; clock_.vblank_pending = false;
    clock_.vset_second = !clock_.vset_first;
    clock_.late_sprite_zero = (registers_.state().status & 0x40) != 0;
    if (clock_.hit_pending_second) { clock_.hit_pending_second = false; registers_.set_sprite_zero_hit(true); }
    if (clock_.hit_pending_first) { clock_.hit_pending_first = false; clock_.hit_pending_second = true; }
}

void NativePpu::compute_pixel(const NativeMemoryBus& cartridge) {
    const auto background = fetch_.pixel(registers_.state().fine_x, clock_.dot,
        clock_.show_background, clock_.show_left_background);
    frame_.background_opaque[clock_.scanline * 256 + clock_.dot - 1] = background.opaque();
    const auto pixel = sprites_.compose_pixel(background, clock_.dot, clock_.show_background,
        clock_.show_sprites, clock_.show_left_sprites, clock_.skipped_dot);
    if (pixel.request_sprite_zero_hit) clock_.hit_pending_first = true;
    unsigned address = 0;
    if (rendering()) address = pixel.palette_address();
    else if ((registers_.state().address & 0x3F1F) >= 0x3F00) {
        address = registers_.state().address & 31;
        if ((address & 3) == 0) address &= 15;
    }
    if (clock_.palette_disabled || clock_.palette_address_left) {
        clock_.palette_disabled = false; clock_.palette_address_left = false;
        corrupt_palette(pixel.color);
    }
    clock_.color_pipeline[0] = memory_.read(cartridge, static_cast<std::uint16_t>(0x3F00 | address));
}

void NativePpu::dot(const NativeMemoryBus& cartridge) {
    if (clock_.scroll_delay != 0 && --clock_.scroll_delay == 0) {
        apply_scroll_byte(clock_.scroll_value);
        registers_.set_second_write(!registers_.state().second_write);
    }
    // End-of-dot scroll work occurs before advancing the beam.
    if (render_line() && rendering() && clock_.rendering_dots >= 1) {
        if (clock_.dot == 256) increment_vertical();
        else if (clock_.dot == 257) registers_.reload_horizontal();
        if (clock_.dot >= 280 && clock_.dot <= 304 && clock_.scanline == 261) registers_.reload_vertical();
    }
    advance_position();
    if (clock_.odd_frame && rendering() && clock_.scanline == 0) {
        if (clock_.dot == 0) { clock_.dot = 1; clock_.skipped_dot = true; }
        else if (clock_.dot == 2) clock_.skipped_dot = false;
    }
    if (clock_.dot == 1 && clock_.scanline < 240) {
        frame_.lines[clock_.scanline] = {registers_.state().address, registers_.state().fine_x,
            static_cast<std::uint8_t>(registers_.state().control & 0x38), registers_.state().mask};
    }
    if (clock_.alignment != 1) {
        clock_.evaluate_background = clock_.show_background; clock_.evaluate_sprites = clock_.show_sprites;
    }
    data_.clock_dot(registers_, bus_, clock_.dot, !rendering() || (clock_.scanline >= 240 && clock_.scanline < 261));
    sprites_.begin_dot();
    clock_.address_copy.landed = false;
    if (clock_.address_delay != 0 && --clock_.address_delay == 0) {
        const auto old = registers_.state().address;
        clock_.address_copy.landed = true;
        registers_.set_video_address(registers_.state().temporary_address); bus_.drive(registers_.state().address);
        if ((old & 0x3FFF) >= 0x3F00 && bus_.state().pins < 0x3F00 && clock_.scanline < 240 &&
            clock_.dot <= 256 && (old & 15) != 0) clock_.palette_address_left = true;
    }
    sprites_.evaluate_dot(cartridge, memory_, registers_, fetch_, bus_, {clock_.dot, clock_.scanline,
        evaluating(), clock_.instant_background || clock_.instant_sprites, rendering(), clock_.skipped_dot});
    if (clock_.alignment == 1) {
        clock_.evaluate_background = clock_.show_background; clock_.evaluate_sprites = clock_.show_sprites;
    }
    if (!rendering()) { clock_.rendering_dots = 0; bus_.drive(registers_.state().address); }
    else if (clock_.rendering_dots < 5) ++clock_.rendering_dots;
    if (clock_.mask_delay != 0 && --clock_.mask_delay == 0) {
        clock_.show_left_background = (clock_.mask_value & 2) != 0;
        clock_.show_left_sprites = (clock_.mask_value & 4) != 0;
        clock_.show_background = clock_.instant_background = (clock_.mask_value & 8) != 0;
        clock_.show_sprites = clock_.instant_sprites = (clock_.mask_value & 16) != 0;
    }
    if (clock_.mask_oam_delay != 0 && --clock_.mask_oam_delay == 0 && clock_.mask_was_rendering &&
        (clock_.mask_value & 0x18) == 0 && render_line() && !sprites_.state().corruption_pending)
        sprites_.note_rendering_disabled(false);
    if (clock_.mask_color_delay != 0 && --clock_.mask_color_delay == 0) {
        clock_.grayscale = (clock_.mask_value & 1) != 0; clock_.emphasis = clock_.mask_value >> 5;
    }
    update_mask_byte();
    for (unsigned i = 3; i != 0; --i) clock_.color_pipeline[i] = clock_.color_pipeline[i - 1];
    if (render_line() || (clock_.scanline == 240 && clock_.dot == 0)) {
        if (evaluating() && (clock_.dot <= 256 || clock_.dot >= 321))
            fetch_.fetch_dot(cartridge, memory_, registers_, bus_, clock_.dot, clock_.scanline == 261, sprites_.fetch_context());
        if (clock_.dot >= 1 && clock_.dot <= 256) {
            if (clock_.scanline < 240) compute_pixel(cartridge);
            sprites_.shift_output(rendering(), clock_.skipped_dot);
        }
        if (clock_.scanline < 240 && clock_.dot > 3 && clock_.dot <= 259) {
            auto color = clock_.color_pipeline[3]; if (clock_.grayscale) color &= 0x30;
            frame_.indices[clock_.scanline * 256 + clock_.dot - 4] = static_cast<std::uint16_t>(color | (clock_.emphasis << 6));
        }
    }
    data_.clock_dot_end(cartridge, memory_, registers_, bus_); decay_io();
}

void NativePpu::half_dot(const NativeMemoryBus& cartridge) {
    fetch_.half_dot(registers_, bus_, clock_.dot, render_line(), rendering(), sprites_.fetch_context());
    sprites_.half_dot(evaluating(), rendering()); status_half_dot();
    data_.clock_half_dot(cartridge, memory_, registers_, bus_, clock_.address_copy);
}

bool NativePpu::blank_eligible() const noexcept {
    const auto& s = sprites_.state();
    return !(rendering() || evaluating() || clock_.instant_background || clock_.instant_sprites ||
        clock_.skipped_dot || clock_.mask_delay || clock_.mask_oam_delay || clock_.mask_color_delay ||
        clock_.scroll_delay || clock_.address_delay || s.corruption_disabled || s.corruption_disabled_now ||
        clock_.palette_disabled || clock_.palette_address_left || fetch_.state().pending_commits) && data_.is_settled();
}

void NativePpu::run_master_ticks(const NativeMemoryBus& cartridge, std::uint32_t count) {
    while (count-- != 0) {
        if (clock_.cpu_tick == 4) {
            const bool level = nmi_asserted();
            if (level && !clock_.sampled_nmi) clock_.pending_nmi = true;
            clock_.sampled_nmi = level;
        }
        if (clock_.cpu_tick == 7 && cpu_services_) cpu_services_->sample_irq();
        const unsigned phase = (clock_.alignment + clock_.cpu_tick) & 3;
        if (phase == 0 || phase == 2) {
            if (clock_.dot_path == NativePpuDotPath::Unknown)
                clock_.dot_path = blank_eligible() ? NativePpuDotPath::Blank : NativePpuDotPath::General;
            if (phase == 0) dot(cartridge);
            else if (clock_.dot_path == NativePpuDotPath::Blank) {
                // The blank fast path leaves the settled data-chain cache
                // untouched; only OAM resets, status and bus strobes clock.
                sprites_.half_dot(false, false); status_half_dot();
                bus_.set_signals(bus_.state().read_enabled, false); bus_.set_write_enabled(false);
            } else half_dot(cartridge);
            if (clock_.dot_path == NativePpuDotPath::General && !rendering()) clock_.dot_path = NativePpuDotPath::Unknown;
        }
        if (clock_.cpu_tick == 0 && cpu_services_) cpu_services_->clock_cpu_devices();
        clock_.cpu_tick = (clock_.cpu_tick + 1) % 12; ++clock_.master_ticks;
    }
}

std::uint8_t NativePpu::read_register(const NativeMemoryBus& cartridge, NativePpuRegister reg) {
    require_register(reg);
    clock_.dot_path = NativePpuDotPath::Unknown;
    if (reg == NativePpuRegister::Status) {
        const auto vblank = static_cast<std::uint8_t>(registers_.state().status & 0x80);
        clock_.status_read_pending = true; run_master_ticks(cartridge, 7);
        const auto value = static_cast<std::uint8_t>(vblank | (clock_.late_sprite_zero ? 0x40 : 0) |
            (clock_.late_overflow ? 0x20 : 0) | (registers_.state().io_latch & 31));
        registers_.set_second_write(false); registers_.drive_io_latch(value); refresh_io(0xE0);
        clock_.dot_path = NativePpuDotPath::Unknown; return value;
    }
    if (reg == NativePpuRegister::OamData) {
        run_master_ticks(cartridge, 7);
        const auto value = rendering() && clock_.scanline < 240 ? sprites_.oam_read_latch() :
            memory_.read_oam(registers_.state().oam_address);
        registers_.drive_io_latch(value); refresh_io(0xFF); clock_.dot_path = NativePpuDotPath::Unknown; return value;
    }
    if (reg == NativePpuRegister::Data) {
        const auto value = data_.sample_read(cartridge, memory_, registers_, bus_, clock_.grayscale).value;
        refresh_io(0xFF); run_master_ticks(cartridge, 7); data_.request_read(); clock_.dot_path = NativePpuDotPath::Unknown; return value;
    }
    return registers_.state().io_latch;
}

void NativePpu::write_register(const NativeMemoryBus& cartridge, NativePpuRegister reg,
    std::uint8_t value, std::uint8_t previous_cpu_data) {
    require_register(reg); clock_.dot_path = NativePpuDotPath::Unknown;
    registers_.drive_io_latch(value); refresh_io(0xFF);
    switch (reg) {
    case NativePpuRegister::Control:
        registers_.set_temporary_address(static_cast<std::uint16_t>((registers_.state().temporary_address & 0x73FF) |
            ((previous_cpu_data & 3) << 10)));
        run_master_ticks(cartridge, 2); registers_.set_control_byte(value);
        registers_.set_temporary_address(static_cast<std::uint16_t>((registers_.state().temporary_address & 0x73FF) | ((value & 3) << 10)));
        break;
    case NativePpuRegister::Mask: {
        static constexpr std::uint8_t mask_delay[4] = {2,2,3,2}, oam_delay[4] = {2,3,3,2};
        const bool was = rendering(), now = (value & 0x18) != 0;
        clock_.mask_delay = mask_delay[clock_.alignment]; clock_.mask_oam_delay = oam_delay[clock_.alignment];
        clock_.mask_was_rendering = was; clock_.instant_background = clock_.show_background; clock_.instant_sprites = clock_.show_sprites;
        const bool sensitive_line = clock_.scanline < 241 || clock_.scanline == 261;
        if (was && !now && sensitive_line) {
            sprites_.note_rendering_disabled(true);
            if ((clock_.dot & 7) < 2 && clock_.dot <= 250 && (registers_.state().address & 0x3FFF) >= 0x3C00)
                clock_.palette_disabled = true;
        } else if (!was && now && sensitive_line && sprites_.state().corruption_pending &&
            (clock_.alignment == 1 || clock_.alignment == 2)) sprites_.note_corruption_suppressed_on_restart();
        if (clock_.alignment == 0 || clock_.alignment == 3) {
            clock_.grayscale = (previous_cpu_data & 1) != 0;
            clock_.emphasis = static_cast<std::uint8_t>((clock_.emphasis & 3) | ((previous_cpu_data & 0x80) != 0 ? 4 : 0));
        }
        clock_.mask_color_delay = 2; clock_.emphasis = static_cast<std::uint8_t>((clock_.emphasis & 4) | ((value >> 5) & 3));
        clock_.mask_value = value; update_mask_byte(); break;
    }
    case NativePpuRegister::OamAddress: registers_.set_oam_address(value); break;
    case NativePpuRegister::OamData: {
        const auto access = clock_.scanline < 240 ? NativePpuAccess::visible(sprites_.oam_read_latch()) :
            clock_.scanline == 261 ? NativePpuAccess::prerender() : NativePpuAccess::blanking();
        registers_.write_settled(cartridge, memory_, reg, value, access); break;
    }
    case NativePpuRegister::Scroll:
        clock_.scroll_delay = clock_.alignment == 2 ? 2 : 1; clock_.scroll_value = value;
        apply_scroll_byte(previous_cpu_data); break;
    case NativePpuRegister::Address:
        if (!registers_.state().second_write) registers_.set_temporary_address(static_cast<std::uint16_t>(
            (registers_.state().temporary_address & 0xFF) | ((value & 0x3F) << 8)));
        else {
            registers_.set_temporary_address(static_cast<std::uint16_t>((registers_.state().temporary_address & 0x7F00) | value));
            clock_.address_copy.new_address = registers_.state().temporary_address;
            clock_.address_copy.old_address = registers_.state().address; clock_.address_delay = clock_.alignment == 2 ? 5 : 4;
        }
        registers_.set_second_write(!registers_.state().second_write); break;
    case NativePpuRegister::Data:
        data_.begin_write(registers_, value); run_master_ticks(cartridge, 7); data_.request_write(); break;
    case NativePpuRegister::Status: break;
    }
    clock_.dot_path = NativePpuDotPath::Unknown;
}

} // namespace golgo13::decomp
