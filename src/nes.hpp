#pragma once
#include <array>
#include <cstdint>
#include <vector>

class Nes {
public:
    explicit Nes(std::vector<uint8_t> program, std::vector<uint8_t> characters);
    void reset();
    void frame();
    void set_buttons(uint8_t buttons) { buttons_ = buttons; }
    const std::array<uint32_t, 256 * 240>& pixels() const { return pixels_; }
    std::vector<int16_t> audio_frame();
    uint16_t program_counter() const { return pc_; }
    uint64_t instructions() const { return instructions_; }
    uint8_t program_bank() const { return prg_bank_ & 15; }
    uint8_t ppu_status() const { return status_; }
private:
    uint8_t read(uint16_t address);
    void write(uint16_t address, uint8_t value);
    uint8_t ppu_read(uint16_t address) const;
    void ppu_write(uint16_t address, uint8_t value);
    uint8_t program_read(uint16_t address) const;
    uint8_t fetch();
    uint16_t word();
    uint16_t indirect(uint16_t address);
    void push(uint8_t value);
    uint8_t pop();
    void flag(uint8_t bit, bool value);
    void zn(uint8_t value);
    void adc(uint8_t value);
    void compare(uint8_t left, uint8_t right);
    void interrupt(uint16_t vector, bool brk);
    int step();
    void run_cycles(int count);
    void render();
    int sprite_zero_hit() const;
    uint16_t mirror(uint16_t address) const;
    std::vector<uint8_t> prg_, chr_;
    std::array<uint8_t, 2048> ram_{};
    std::array<uint8_t, 8192> save_ram_{};
    std::array<uint8_t, 4096> nametables_{};
    std::array<uint8_t, 32> palette_{};
    std::array<uint8_t, 256> oam_{};
    std::array<uint8_t, 32> apu_{};
    std::array<uint32_t, 256 * 240> pixels_{};
    uint16_t pc_ = 0;
    uint8_t a_ = 0, x_ = 0, y_ = 0, sp_ = 0xfd, p_ = 0x24;
    uint8_t control_ = 0, mask_ = 0, status_ = 0, oam_addr_ = 0;
    uint16_t v_ = 0, t_ = 0;
    uint8_t fine_x_ = 0, read_buffer_ = 0;
    bool write_toggle_ = false, nmi_pending_ = false;
    uint8_t shift_ = 0x10, mmc_control_ = 0x0c, chr0_ = 0, chr1_ = 0, prg_bank_ = 0;
    uint8_t buttons_ = 0, latched_ = 0;
    bool strobe_ = false;
    int cpu_stall_ = 0;
    uint64_t instructions_ = 0;
    double audio_phase_[3]{};
    double noise_phase_ = 0;
    uint16_t noise_shift_ = 1;
};
