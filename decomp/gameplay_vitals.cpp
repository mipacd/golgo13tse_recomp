#include "gameplay_vitals.hpp"

#include "audio_sequence.hpp"
#include "cinematic_manager.hpp"
#include "opening_engine.hpp"
#include "sprite_motion.hpp"

namespace golgo13::decomp {
namespace {
constexpr std::uint16_t health_low = 0x0038;
constexpr std::uint16_t health_high = 0x0039;
constexpr std::uint16_t alert_active = 0x0117;
constexpr std::uint16_t fade_step = 0x013D;
}

void GameplayVitalsManager::import_legacy_state(BootBus& bus) {
    state_.health = static_cast<std::uint16_t>(
        bus.read(health_low) | (bus.read(health_high) << 8));
    state_.alert_active = bus.read(alert_active);
    state_.fade_step = bus.read(fade_step);
}

void GameplayVitalsManager::export_legacy_state(BootBus& bus) const {
    bus.write(health_low, static_cast<std::uint8_t>(state_.health));
    bus.write(health_high, static_cast<std::uint8_t>(state_.health >> 8));
    bus.write(alert_active, state_.alert_active);
    bus.write(fade_step, state_.fade_step);
}

void GameplayVitalsManager::prepare_retry(
    BootBus& bus, SpriteMotionManager& sprites, std::uint8_t pending_room) {
    state_.health = 0x00C8;
    bus.write(health_low, 0xC8);
    bus.write(health_high, 0);
    sprites.halve_ammo_for_retry(bus, pending_room);
}

void GameplayVitalsManager::seed_protected_health(BootBus& bus) {
    const auto rules=bus.gameplay_rules();
    if(state_.health || !rules.protects_health())return;
    state_.health=rules.health==CounterProtection::Infinite ? 200 : 1;
    bus.write(health_low,static_cast<std::uint8_t>(state_.health));bus.write(health_high,0);
}

void GameplayVitalsManager::spend_low_health_for_maze_ammo(BootBus& bus) {
    const auto protected_value=bus.gameplay_rules().health_debit(static_cast<std::uint8_t>(state_.health),1);
    const std::uint8_t low = protected_value ? static_cast<std::uint8_t>(*protected_value) :
        static_cast<std::uint8_t>(state_.health - 1);
    state_.health = static_cast<std::uint16_t>(
        (state_.health & 0xFF00) | low);
    bus.write(health_low, low);
}

void GameplayVitalsManager::restore_maze_health_low(BootBus& bus) {
    state_.health = static_cast<std::uint16_t>((state_.health & 0xFF00) | 0xC8);
    bus.write(health_low, 0xC8);
}

void GameplayVitalsManager::add_maze_health_low(BootBus& bus, std::uint8_t amount) {
    const unsigned sum = static_cast<std::uint8_t>(state_.health) + unsigned(amount);
    const auto low = static_cast<std::uint8_t>(sum >= 0xC8 ? 0xC8 : sum);
    state_.health = static_cast<std::uint16_t>((state_.health & 0xFF00) | low);
    bus.write(health_low, low);
}

void GameplayVitalsManager::add_pan_zoom_health(BootBus& bus, std::uint8_t amount) {
    if (amount == 0) return;
    const unsigned sum = static_cast<std::uint8_t>(state_.health) + unsigned(amount);
    if (sum <= 255) {
        state_.health = static_cast<std::uint16_t>((state_.health & 0xFF00) | sum);
        bus.write(health_low, static_cast<std::uint8_t>(sum));
        if (sum < 0xC9) return;
    }
    state_.health = static_cast<std::uint16_t>((state_.health & 0xFF00) | 0xC8);
    bus.write(health_low, 0xC8);
}

void GameplayVitalsManager::damage_maze_health(BootBus& bus, std::uint8_t amount) {
    if(amount)bus.gameplay_event(GameplayEvent::Damage);
    amount=bus.gameplay_rules().player_damage(amount);
    if(const auto protected_value=bus.gameplay_rules().health_debit(state_.health,amount)) {
        state_.health=*protected_value;
        bus.write(health_low,static_cast<std::uint8_t>(state_.health));
        bus.write(health_high,static_cast<std::uint8_t>(state_.health>>8));return;
    }
    const bool borrow = static_cast<std::uint8_t>(state_.health) < amount;
    state_.health = static_cast<std::uint16_t>(state_.health - amount);
    bus.write(health_low, static_cast<std::uint8_t>(state_.health));
    if (borrow)
        bus.write(health_high, static_cast<std::uint8_t>(state_.health >> 8));
}

bool GameplayVitalsManager::finish_maze_health_check(BootBus& bus) {
    if (state_.health <= 0x00C8)
        return false;
    state_.health = 0;
    bus.write(health_low, 0);
    bus.write(health_high, 0);
    return true;
}

void GameplayVitalsManager::damage_pan_zoom_health(BootBus& bus, std::uint8_t amount) {
    if(amount)bus.gameplay_event(GameplayEvent::Damage);
    amount=bus.gameplay_rules().player_damage(amount);
    const auto old_low = static_cast<std::uint8_t>(state_.health);
    if(const auto protected_value=bus.gameplay_rules().health_debit(old_low,amount)) {
        state_.health=static_cast<std::uint16_t>((state_.health&0xFF00)|*protected_value);
        bus.write(health_low,static_cast<std::uint8_t>(*protected_value));return;
    }
    auto low = static_cast<std::uint8_t>(old_low-amount);
    bus.write(health_low, low);
    if (old_low < amount) { low = 0; bus.write(health_low, 0); }
    state_.health = static_cast<std::uint16_t>((state_.health & 0xFF00) | low);
}

bool GameplayVitalsManager::normalize_pan_zoom_health(BootBus& bus) {
    if ((state_.health >> 8) == 0) return false;
    state_.health = 0x00C8;
    bus.write(health_high, 0); bus.write(health_low, 0xC8);
    return true;
}

void GameplayVitalsManager::clear_pan_zoom_death_fade(BootBus& bus) {
    state_.fade_step = 0; bus.write(fade_step, 0);
}

bool GameplayVitalsManager::advance(
    BootBus& bus, std::uint8_t seconds, std::uint8_t minutes,
    std::uint8_t active_room, AudioSequenceManager& audio,
    OpeningEngineManager& opening) {
    // $E916 tests the low byte, even when the high health byte is nonzero.
    const std::uint8_t low = static_cast<std::uint8_t>(state_.health);
    if (state_.alert_active == 0 && low < 0x32) {
        state_.alert_active = 1;
        bus.write(alert_active, state_.alert_active);
        audio.queue_command(bus, 0x42, 1);
    } else if (state_.alert_active != 0 && low >= 0x32) {
        state_.alert_active = 0;
        bus.write(alert_active, state_.alert_active);
        audio.queue_command(bus, 0x44, 0);
    }

    if (state_.fade_step != 0) {
        // $E8D3 sees the old step. $E88E increments it afterward.
        apply_fixed_bank_palette_fade(bus, state_.fade_step);
        state_.fade_step = static_cast<std::uint8_t>(state_.fade_step + 1);
        bus.write(fade_step, state_.fade_step);
        if (state_.fade_step >= 0x80) {
            state_.fade_step = 0;
            bus.write(fade_step, 0);
            opening.begin_death_handoff(bus, active_room, audio);
            return true;
        }
        return false;
    }

    if (state_.health == 0) {
        state_.fade_step = 1;
        bus.write(fade_step, state_.fade_step);
        return false;
    }
    if ((minutes & 3) == 0 && seconds == 9) {
        // $E8CA decrements only $38. The following CMP #$FF still compares
        // A=$09, so $E8D0's high-byte DEC is unreachable on this path.
        const auto protected_value=bus.gameplay_rules().passive_health_debit(low);
        const std::uint8_t decremented = protected_value ? *protected_value : static_cast<std::uint8_t>(low - 1);
        state_.health = static_cast<std::uint16_t>(
            (state_.health & 0xFF00) | decremented);
        bus.write(health_low, decremented);
    }
    return false;
}

} // namespace golgo13::decomp
