#include "hud_manager.hpp"

#include <array>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

using namespace golgo13::decomp;
namespace {
void require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}
class HudBus final : public BootBus {
public:
    std::array<std::uint8_t, 65536> memory{};
    std::uint8_t read(std::uint16_t address) override { return memory[address]; }
    void write(std::uint16_t address, std::uint8_t value) override { memory[address] = value; }
    void wait_for_vblank() override {}
    void set_interrupts_enabled(bool) override {}
    void set_stack_pointer(std::uint8_t) override {}
};
}
int main(int argc, char** argv) {
    require(argc == 2, "Expected extracted asset directory");
    HudBus bus;
    std::ifstream prg(std::string(argv[1]) + "/prg.bin", std::ios::binary);
    prg.seekg(7 * 16384);
    prg.read(reinterpret_cast<char*>(bus.memory.data() + 0xC000), 16384);
    require(prg.gcount() == 16384, "Missing extracted fixed bank");
    unsigned cases = 0;
    for (unsigned phase : {0u, 6u, 7u, 0x0Fu, 0x10u, 0x2Fu, 0x30u, 0xFFu})
    for (unsigned parity : {0u, 1u})
    for (unsigned count = 0; count < 1000; ++count) {
        HudState state;
        state.primary_count = static_cast<std::uint16_t>(count);
        for (auto& sprite : state.sprites) sprite = {0xA5, 0xA5, 0xA5, 0xA5};
        HudManager hud;
        hud.restore(state);
        bus.memory[0] = 0xA5;
        hud.advance(bus, static_cast<std::uint8_t>(phase),
                    static_cast<std::uint8_t>(parity), static_cast<std::uint16_t>(count));
        const unsigned group = parity * 4;
        const unsigned source = 0xC9B9 + parity * 0x20 +
            ((phase >= 0x10 && phase < 0x30) ? 0x10 : 0);
        const auto decimal = std::to_string(count);
        for (unsigned i = 0; i < 8; ++i) {
            const auto& sprite = hud.state().sprites[i];
            if (phase == 7 || i < group || i >= group + 4) {
                require(sprite.y == 0xA5 && sprite.tile == 0xA5 &&
                        sprite.attributes == 0xA5 && sprite.x == 0xA5,
                        "Inactive HUD sprite changed");
                continue;
            }
            const unsigned digit = i - group;
            const unsigned record = source + digit * 4;
            const auto expected = digit < decimal.size() ?
                0xE4 + 2 * (decimal[decimal.size() - 1 - digit] - '0') : bus.memory[record + 1];
            require(sprite.tile == expected, "HUD digit/leading blank differs from decimal value");
            require(sprite.y == bus.memory[record] && sprite.attributes == bus.memory[record + 2] &&
                    sprite.x == bus.memory[record + 3], "HUD template changed");
        }
        require(phase != 7 || bus.memory[0] == 0xA5, "Hidden HUD changed decimal scratch state");
        ++cases;
    }
    std::cout << cases << " native decimal HUD cases, using extracted assets only\n";
}
