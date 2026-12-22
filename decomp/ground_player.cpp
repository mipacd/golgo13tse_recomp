#include "sprite_motion.hpp"
#include "audio_sequence.hpp"

namespace golgo13::decomp {

GroundPlayerFrameResult SpriteMotionManager::advance_ground_player(
    BootBus& bus, const GroundPlayerFrame& frame, AudioSequenceManager& audio) {
    // $E939's hold branch skips the complete player update. Otherwise only
    // $EA7A's armed pose > 3 path can consume X left by this entry's caller:
    // jumping establishes X, pose 3 selects 4, and lower poses select 6.
    const bool consumes_entry_x = frame.palette_hold == 0 &&
        state_.scene_step == 0 && state_.scene_end_work_33 == 0 &&
        (frame.pressed_buttons & 1) != 0 && state_.weapon_mode != 0 &&
        (state_.ammo_low | state_.ammo_high) != 0 &&
        (state_.scene_selector & 0x0F) > 3;
    if (consumes_entry_x && !frame.incoming_cpu_x)
        return GroundPlayerFrameResult::MissingCpuX;
    if (frame.palette_hold != 0)
        return GroundPlayerFrameResult::Complete;

    // An absent value is unobserved on all admitted paths: the jump helper
    // replaces X before its use, or the attack branch does not consume it.
    // This entry reports state effects, not an outgoing CPU-register value.
    auto cpu_x = frame.incoming_cpu_x.value_or(0);
    if (state_.scene_step != 0) {
        const auto previous_timer = state_.work_31;
        const auto advanced_timer = static_cast<std::uint8_t>(previous_timer + 1);
        cpu_x = advanced_timer < 0x18 ? previous_timer : frame.chr_bank_one;
        advance_room_code_zero_jump(bus, frame.held_buttons, frame.sampled_tile,
            frame.chr_bank_one);
    } else {
        const auto previous_pose = static_cast<std::uint8_t>(state_.scene_selector & 0x0F);
        if (previous_pose < 3) {
            cpu_x = (frame.pressed_buttons & 2) != 0 ? 3 : frame.chr_bank_one;
            const bool starts_jump = (frame.pressed_buttons & 2) != 0 ||
                frame.sampled_tile < bus.read(static_cast<std::uint16_t>(
                    0xE961 + frame.chr_bank_one));
            if (starts_jump) cpu_x = 3;
        }
        try_begin_room_code_zero_jump(bus, frame.pressed_buttons, frame.sampled_tile,
            frame.chr_bank_one);
    }
    if (state_.scene_end_work_33 != 0)
        advance_room_code_zero_attack_timer(bus);
    else
        try_begin_room_code_zero_attack(bus, frame.pressed_buttons, state_.weapon_mode, cpu_x);
    update_room_code_zero_movement_pose(bus, frame.held_buttons);
    select_room_code_zero_animation(bus, frame.frame_counter, audio);
    compose_room_code_zero_animation(bus);
    return GroundPlayerFrameResult::Complete;
}

void SpriteMotionManager::advance_room_code_zero_player(BootBus& bus,
    std::uint8_t palette_hold, std::uint8_t held_buttons,
    std::uint8_t pressed_buttons, std::uint8_t sampled_tile,
    std::uint8_t chr_bank_one, std::uint8_t frame_counter,
    std::uint8_t inherited_cpu_x, AudioSequenceManager& audio) {
    // Compatibility API with an explicit, known register value. It uses
    // the same typed composition and contains no callback or CPU emulation.
    (void)advance_ground_player(bus, {palette_hold, held_buttons, pressed_buttons,
        sampled_tile, chr_bank_one, frame_counter, inherited_cpu_x}, audio);
}

} // namespace golgo13::decomp
