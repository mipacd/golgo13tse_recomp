#include "native_memory_bus.hpp"

#include <stdexcept>
#include <utility>

namespace golgo13::decomp {

NativeCartridgeImage::NativeCartridgeImage(std::vector<std::uint8_t> program,
    std::vector<std::uint8_t> characters)
    : program_(std::move(program)), characters_(std::move(characters)),
      maze_events_(program_), maze_world_(std::make_shared<const MazeWorld>(program_)),
      maze_transitions_(program_), scene_effects_(program_), rooms_(program_), room_tiles_(program_), panoramas_(program_), maze_visuals_(program_), actor_spawns_(program_), actor_hitboxes_(program_) {
    if (program_.size() != 131072 || characters_.size() != 131072)
        throw std::invalid_argument("Golgo 13 requires 128 KiB PRG and 128 KiB CHR assets");
    const auto fingerprint=[](const std::vector<std::uint8_t>& bytes) {
        std::uint64_t value=14695981039346656037ull;
        for(auto byte:bytes){value^=byte;value*=1099511628211ull;}
        return value;
    };
    identity_={fingerprint(program_),fingerprint(characters_)};
}

NativeMemoryBus::NativeMemoryBus(std::shared_ptr<const NativeCartridgeImage> image,
    NativeBusDevices& devices) : image_(std::move(image)), devices_(devices) {
    if (!image_) throw std::invalid_argument("NativeMemoryBus requires cartridge assets");
}
NativeMemoryBus::NativeMemoryBus(const NativeMemoryBus& other) noexcept
    :viewport_aspect_(other.viewport_aspect_),image_(other.image_),scenario_(other.scenario_),devices_(other.devices_),state_(other.state_),rules_(other.rules_),run_challenge_(other.run_challenge_),events_(other.events_) {}

void NativeMemoryBus::replace_assets(std::shared_ptr<const NativeCartridgeImage> image) {
    if(!image)throw std::invalid_argument("NativeMemoryBus requires cartridge assets");
    image_=std::move(image);
}

std::uint8_t NativeMemoryBus::program_bank(std::uint16_t address) const noexcept {
    const auto mode = (state_.mapper.control >> 2) & 3;
    const bool upper = address >= 0xC000;
    if (mode < 2)
        return static_cast<std::uint8_t>((state_.mapper.program & 6) + upper);
    if (mode == 2)
        return upper ? state_.mapper.program & 7 : 0;
    return upper ? 7 : state_.mapper.program & 7;
}

std::optional<std::uint8_t> NativeMemoryBus::read_prg_bank(
    std::uint8_t bank, std::uint16_t address) const {
    if (bank >= 8 || address < 0x8000 || address >= 0xC000) return std::nullopt;
    return image_->program_[16384u * bank + address - 0x8000];
}

std::optional<std::uint8_t> NativeMemoryBus::read_character(std::uint16_t address) const {
    if (address >= 0x2000) return std::nullopt;
    return image_->characters_[4096u * character_bank(address>>12) + (address & 0xFFF)];
}

std::uint8_t NativeMemoryBus::character_bank(unsigned page) const noexcept {
    return (state_.mapper.control&0x10) ? (page ? state_.mapper.chr_one : state_.mapper.chr_zero) :
        static_cast<std::uint8_t>((state_.mapper.chr_zero&0x1E)+page);
}

NativeCharacterPages NativeMemoryBus::character_pages() const noexcept {
    return NativeCharacterPages({{image_->characters_.data()+4096u*character_bank(0),
                                  image_->characters_.data()+4096u*character_bank(1)}},
                                {{character_bank(0),character_bank(1)}});
}

std::optional<std::uint16_t> NativeMemoryBus::nametable_offset(std::uint16_t address) const {
    if (address < 0x2000 || address >= 0x3F00) return std::nullopt;
    constexpr unsigned pages[4][4] = {{0,0,0,0}, {1,1,1,1}, {0,1,0,1}, {0,0,1,1}};
    const auto page = pages[state_.mapper.control & 3][(address >> 10) & 3];
    return static_cast<std::uint16_t>(1024 * page + (address & 0x3FF));
}

std::uint8_t NativeMemoryBus::read(std::uint16_t address) {
    auto value = state_.open_bus;
    if (address < 0x2000) value = state_.cpu_ram[address & 0x7FF];
    else if (address < 0x4000)
        value = devices_.read_io(*this, static_cast<std::uint16_t>(0x2000 | (address & 7)), value);
    else if (address <= 0x4017) value = devices_.read_io(*this, address, value);
    else if (address >= 0x8000)
        value = image_->program_[16384u * program_bank(address) + (address & 0x3FFF)];
    else if (address >= 0x6000 && (state_.mapper.program & 0x10) == 0)
        value = state_.cartridge_ram[address - 0x6000];
    // $4018-$5FFF and disabled cartridge RAM leave the CPU data latch alone.
    state_.open_bus = value;
    return value;
}

std::optional<std::uint8_t> NativeMemoryBus::read_storage(std::uint16_t address) const {
    if (address < 0x2000) return state_.cpu_ram[address & 0x7FF];
    if (address >= 0x8000)
        return image_->program_[16384u * program_bank(address) + (address & 0x3FFF)];
    if (address >= 0x6000 && (state_.mapper.program & 0x10) == 0)
        return state_.cartridge_ram[address - 0x6000];
    return std::nullopt;
}

void NativeMemoryBus::write_storage(std::uint16_t address, std::uint8_t value) {
    if (address < 0x2000) state_.cpu_ram[address & 0x7FF] = value;
    else if (address >= 0x8000) write_mapper(address, value);
    else if (address >= 0x6000 && (state_.mapper.program & 0x10) == 0)
        state_.cartridge_ram[address - 0x6000] = value;
}

void NativeMemoryBus::write_mapper(std::uint16_t address, std::uint8_t value) noexcept {
    auto& mapper = state_.mapper;
    if ((value & 0x80) != 0) {
        mapper.serial_shift = 0x10;
        mapper.control |= 0x0C;
        return;
    }
    const bool complete = (mapper.serial_shift & 1) != 0;
    mapper.serial_shift = static_cast<std::uint8_t>((mapper.serial_shift >> 1) | ((value & 1) << 4));
    if (!complete) return;
    switch ((address >> 13) & 3) {
    case 0: mapper.control = mapper.serial_shift; break;
    case 1: mapper.chr_zero = mapper.serial_shift; break;
    case 2: mapper.chr_one = mapper.serial_shift; break;
    case 3: mapper.program = mapper.serial_shift; break;
    }
    mapper.serial_shift = 0x10;
}

void NativeMemoryBus::write(std::uint16_t address, std::uint8_t value) {
    const auto previous = state_.open_bus;
    state_.open_bus = value;
    if (address < 0x2000) state_.cpu_ram[address & 0x7FF] = value;
    else if (address < 0x4000)
        devices_.write_io(*this, {static_cast<std::uint16_t>(0x2000 | (address & 7)), value, previous});
    else if (address <= 0x4017) devices_.write_io(*this, {address, value, previous});
    else if (address >= 0x8000) write_mapper(address, value);
    else if (address >= 0x6000 && (state_.mapper.program & 0x10) == 0)
        state_.cartridge_ram[address - 0x6000] = value;
}

std::optional<std::uint8_t> NativeMemoryBus::peek_ppu_memory(std::uint16_t address) const {
    return devices_.peek_ppu_memory(*this, address);
}

void NativeMemoryBus::wait_for_vblank() { devices_.wait_for_vblank(*this); }
void NativeMemoryBus::wait_for_sprite_zero_hit() { devices_.wait_for_sprite_zero_hit(*this); }
void NativeMemoryBus::elapse_cpu_cycles(std::uint16_t cycles) { devices_.elapse_cpu_cycles(*this, cycles); }
void NativeMemoryBus::present_background_band(BackgroundBand band) { devices_.present_background_band(*this,band); }
void NativeMemoryBus::set_interrupts_enabled(bool enabled) { state_.interrupts_enabled = enabled; }
void NativeMemoryBus::set_stack_pointer(std::uint8_t value) { state_.stack_pointer = value; }

bool NativeMemoryBus::restore(const NativeMemoryState& state) noexcept {
    const auto& mapper = state.mapper;
    if (mapper.control > 31 || mapper.chr_zero > 31 || mapper.chr_one > 31 ||
        mapper.program > 31 || mapper.serial_shift == 0 || mapper.serial_shift > 31)
        return false;
    state_ = state;
    return true;
}

} // namespace golgo13::decomp
