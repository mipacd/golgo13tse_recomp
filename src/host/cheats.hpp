#pragma once

#include <cstdint>

namespace golgo::host {
enum class CounterCheat { Off, Infinite, NeverZero };
struct CheatSettings {
    CounterCheat health = CounterCheat::Off;
    CounterCheat bullets = CounterCheat::Off;
    bool disable_passive_health_loss = false;
};

struct CounterStore {
    std::uint8_t value;
    bool carry;
};

// Runs at a verified damage/debit store after the original subtraction. The
// original STA and branch still execute. A preserved carry suppresses the
// original borrow/zero fallback when the cheat protects the counter.
inline CounterStore protect_counter_store(CounterCheat mode, std::uint16_t before,
                                           std::uint8_t result, bool carry) {
    if (mode == CounterCheat::Infinite)
        return {static_cast<std::uint8_t>(before == 0 ? 1 : before), true};
    if (mode == CounterCheat::NeverZero && (before >> 8) == 0 && (!carry || result == 0))
        return {1, true};
    return {result, carry};
}

// Credit before an original DEC/debit, preserving its instruction cycles and
// flags. Only verified consumption sites call this; pickups remain untouched.
inline std::uint16_t credit_before_debit(CounterCheat mode, std::uint16_t value) {
    if (mode == CounterCheat::Infinite) return static_cast<std::uint16_t>(value == 0 ? 2 : value + 1);
    if (mode == CounterCheat::NeverZero && value <= 1) return 2;
    return value;
}

// The platform adapter supplies these through the machine's trusted hooks.
void set_runtime_cheats(const CheatSettings& settings);
const CheatSettings& runtime_cheats();
void seed_empty_cheat_counters();
} // namespace golgo::host
