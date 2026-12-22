#include "scene_controller.hpp"

#include <array>
#include <cstdint>
#include <fstream>
#include <stdexcept>
#include <string>

using namespace golgo13::decomp;

namespace {

void expect_at(bool value, int line) {
    if (!value)
        throw std::runtime_error("$CDE0 scroll differs at line " +
                                 std::to_string(line));
}
#define expect(value) expect_at((value), __LINE__)

class MemoryBus final : public BootBus {
public:
    std::array<std::uint8_t, 65536> memory{};
    std::uint8_t read(std::uint16_t address) override { return memory[address]; }
    void write(std::uint16_t address, std::uint8_t value) override {
        memory[address] = value;
    }
    void wait_for_vblank() override {}
    void set_interrupts_enabled(bool) override {}
    void set_stack_pointer(std::uint8_t) override {}
};

void check_rom(const char* path) {
    std::ifstream rom(path, std::ios::binary);
    expect(static_cast<bool>(rom));
    rom.seekg(16 + 0x1C * 4096 + 0xDE0);
    std::array<std::uint8_t, 3> entry{};
    rom.read(reinterpret_cast<char*>(entry.data()), entry.size());
    expect(rom.gcount() == 3 && entry[0] == 0xA5 && entry[1] == 0x32);
    rom.seekg(16 + 0x1C * 4096 + 0xE60);
    rom.read(reinterpret_cast<char*>(entry.data()), entry.size());
    expect(rom.gcount() == 3 && entry[0] == 0xA0 && entry[1] == 2);
}

void check_scroll(std::uint8_t side, std::uint8_t player_x,
    std::uint8_t held, std::uint8_t room_code, std::uint8_t coarse,
    std::uint8_t fine, std::uint8_t limit, std::uint8_t expected_side,
    std::uint8_t expected_coarse, std::uint8_t expected_fine,
    std::uint8_t expected_upload) {
    MemoryBus bus;
    bus.memory[0x8123] = static_cast<std::uint8_t>(0xF0 | limit);
    RoomManager room;
    RoomState room_state;
    room_state.coarse_scroll = coarse;
    room_state.fine_scroll = fine;
    room_state.record_address = 0x8121;
    room.restore(room_state);
    SpriteMotionManager sprites;
    SpriteMotionState sprite_state;
    sprite_state.horizontal_side = side;
    sprite_state.room_code = room_code;
    sprite_state.sprites[0].x = player_x;
    sprites.restore(sprite_state);
    RoomPaletteManager palette;

    room.advance_directional_scroll(bus, palette, sprites, held);
    expect(room.state().coarse_scroll == expected_coarse &&
           room.state().fine_scroll == expected_fine);
    expect(sprites.state().horizontal_side == expected_side);
    expect(palette.state().pending_tile_upload == expected_upload);
    expect(bus.memory[0x0032] == expected_side);
    if (expected_coarse != coarse)
        expect(bus.memory[0x0018] == expected_coarse);
    if (expected_fine != fine)
        expect(bus.memory[0x0019] == expected_fine);
    if (expected_upload != 0)
        expect(bus.memory[0x0015] == expected_upload);
}

} // namespace

int main(int argc, char** argv) {
    expect(argc == 2);
    check_rom(argv[1]);
    check_scroll(1, 0x40, 0x40, 0, 3, 8, 9, 1, 3, 8, 0);
    check_scroll(1, 0x90, 0x40, 0, 3, 8, 9, 2, 3, 8, 0);
    check_scroll(1, 0x78, 0x40, 0, 3, 8, 9, 0, 3, 7, 1);
    check_scroll(0, 0x78, 0x40, 0, 0, 0, 9, 1, 0, 0, 0);
    check_scroll(0, 0x78, 0x40, 0, 1, 0, 9, 0, 0, 0xFF, 0);
    check_scroll(0, 0x78, 0x80, 0, 3, 8, 9, 0, 3, 9, 2);
    check_scroll(0, 0x78, 0xC0, 0, 3, 0xFF, 9, 0, 4, 0, 0);
    check_scroll(0, 0x78, 0x80, 3, 3, 0xFE, 9, 0, 4, 0, 0);
    check_scroll(0, 0x78, 0x80, 3, 3, 9, 9, 0, 3, 0x0A, 0);
    check_scroll(0, 0x78, 0x80, 0, 3, 0, 3, 2, 3, 0, 0);
    check_scroll(0, 0x78, 0x80, 0, 3, 0, 4, 0, 3, 1, 0);
    check_scroll(0, 0x78, 0x80, 3, 3, 0, 4, 0, 3, 2, 0);
}
