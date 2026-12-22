#include "pan_zoom.hpp"

#include "audio_sequence.hpp"

namespace golgo13::decomp {

std::optional<std::uint8_t> PanZoomManager::advance_returning_actor(BootBus& bus,
    std::uint16_t target, unsigned slot, AudioSequenceManager& audio, SpriteMotionManager& sprites,
    const RoomManager& rooms, std::uint8_t frame, std::uint8_t cpu_x, bool preflight) {
    const auto object = object_record_view(slot);
    const bool type_six = target == 0x97B7;
    const auto select_script = [&]() {
        const unsigned address = (type_six ? 0x990A : 0x9B81) + 2*(object.action_state() & 0x1F);
        store_work_byte(bus, 2, bus.read(address));
        store_work_byte(bus, 3, bus.read(address + 1));
    };
    const auto random_byte = [&](bool& carry) {
        const auto value = sprites.next_random_value(bus, carry);
        cpu_x = sprites.state().random_index;
        return value;
    };
    const auto reset_stage = [&]() { store_object_byte(bus, slot, 14, 0); };
    bool load_frame = false;
    if (type_six) {
        select_script();
        if ((object.action_state() & 0x1F) == 0x10) {
            // $9824: a timer reaching zero still defers admission one frame.
            if (object.work_0c_0d(1) != 0) {
                store_object_byte(bus, slot, 13, static_cast<std::uint8_t>(object.work_0c_0d(1) - 1));
                return project_object(bus);
            }
            const auto home = object.work_0c_0d(0);
            store_work_byte(bus, 4, home);
            if ((home & 15) != state_.camera.coarse || (home & 0xF0) < state_.camera.fine)
                return project_object(bus);
            store_work_byte(bus, 4, home & 0xF0);
            // CMP at $9842 leaves carry set; AND/LDA preserve it for ADC.
            const auto window_end = static_cast<std::uint8_t>((state_.camera.fine & 0xF0) + 0x21);
            if (window_end < (home & 0xF0)) return project_object(bus);
            std::uint8_t offset;
            bool carry = false;
            if ((object.action_state() & 0x80) != 0)
                offset = static_cast<std::uint8_t>((frame & 0x1F) + 0x21);
            else offset = static_cast<std::uint8_t>((random_byte(carry) & 0x1F) + 0xB0);
            store_work_byte(bus, 4, offset);
            const unsigned x = unsigned(state_.camera.fine) + offset;
            store_object_byte(bus, slot, 10, static_cast<std::uint8_t>(x));
            store_object_byte(bus, slot, 9, (state_.camera.coarse + (x >> 8)) & 3);
            const auto random = random_byte(carry);
            const auto y_offset = static_cast<std::uint8_t>((random & 0x1F) + 0x10 + carry);
            store_object_byte(bus, slot, 11, static_cast<std::uint8_t>(state_.camera.vertical + y_offset));
            store_object_byte(bus, slot, 7, (object.action_state() & 0x80) != 0 ? 0x88 : 0);
            reset_stage(); select_script(); load_frame = true;
        } else if (object.animation_wait() == 0) {
            const auto finished = next_object_script_stage(bus, slot);
            if (!finished) return std::nullopt;
            if (*finished) {
                // $98A3: low-three-bit action progression, preserving sign
                // and selecting the alternate script group with bit three.
                auto action = static_cast<std::uint8_t>(object.action_state() & 7);
                bool carry = false;
                if (action == 0) {
                    action = random_byte(carry) & 3;
                    if (action == 0) action = 1;
                } else if (action < 4) action = 4;
                else {
                    action = random_byte(carry) & 3;
                    if (action == 3) action = frame & 1;
                    action = static_cast<std::uint8_t>(action + 5);
                }
                store_work_byte(bus, 4, action);
                store_object_byte(bus, slot, 7, static_cast<std::uint8_t>(
                    ((object.action_state() & 0x80) != 0 ? 0x88 : 0) | action));
                reset_stage(); select_script();
            }
            load_frame = true;
        }
    } else {
        // $99E0: only nonnegative actions use byte $0D as an initial delay.
        if ((object.action_state() & 0x80) == 0 && object.work_0c_0d(1) != 0) {
            store_object_byte(bus, slot, 13, static_cast<std::uint8_t>(object.work_0c_0d(1) - 1));
            return project_object(bus);
        }
        bool change_action = object.action_state() == 0x10 || object.action_state() == 0x90;
        if (!change_action) {
            select_script();
            if (object.animation_wait() == 0) {
                const auto finished = next_object_script_stage(bus, slot);
                if (!finished) return std::nullopt;
                change_action = *finished; load_frame = true;
            }
        }
        if (change_action) {
            const auto raw_action = object.action_state();
            if ((raw_action & 0x80) == 0) {
                // $9A3B: finishing actions two/three or ten/eleven enters
                // the delayed state without changing scratch $04.
                const auto pair = raw_action & 0x7E;
                if (pair == 2 || pair == 0x0A) {
                    store_object_byte(bus, slot, 7, 0x10);
                    store_object_byte(bus, slot, 13, 0x50);
                } else {
                    std::uint8_t action;
                    bool carry = false;
                    if (raw_action == 0x10) {
                        const auto delta = static_cast<std::uint8_t>((frame & 0x30) - 0x10);
                        store_work_byte(bus, 4, delta);
                        store_object_byte(bus, slot, 10, static_cast<std::uint8_t>(object.work_0c_0d(0) + delta));
                        action = frame & 1;
                    } else if ((random_byte(carry) & 3) == 0)
                        action = static_cast<std::uint8_t>((random_byte(carry) & 1) + 2);
                    else if ((raw_action & 7) == 5) action = 4;
                    else action = (random_byte(carry) & 2) != 0 ? 5 : 4;
                    store_work_byte(bus, 4, action);
                    if ((object.screen_x() & 0x80) == 0) {
                        action |= 8; store_work_byte(bus, 4, action);
                    }
                    store_object_byte(bus, slot, 7, action);
                }
                reset_stage();
            } else {
                // $9B20: an unadmitted $90 action preserves its stage.
                const auto action = raw_action & 0x7F;
                if (action == 0x10) {
                    if ((object.type() & 0x80) != 0 && object.screen_x() >= 0x30 && object.screen_x() < 0xD0 &&
                        state_.camera.ppu_vertical_shadow >= 0x38) {
                        store_object_byte(bus, slot, 7, 0x86); reset_stage();
                    }
                } else if (action == 6) {
                    store_object_byte(bus, slot, 7, 0x87); reset_stage();
                } else {
                    if ((object.type() & 0x80) == 0) {
                        store_object_byte(bus, slot, 7, 0x90);
                        store_work_byte(bus, 4, object.work_0c_0d(0));
                        // CMP #6 at $9B4B supplies ADC's carry at $9B6C.
                        store_object_byte(bus, slot, 10, static_cast<std::uint8_t>(
                            object.work_0c_0d(0) + (frame & 0x10) + (action >= 6)));
                        store_object_byte(bus, slot, 11, object.work_0c_0d(1));
                    }
                    reset_stage();
                }
            }
            select_script(); load_frame = true;
        }
    }
    if (load_frame) {
        if (!load_object_script_frame(bus, slot)) return std::nullopt;
        if (type_six) {
            if ((object.action_state() & 7) == 4 && object.state_byte_0e() == 4) {
                spawn_normal_projectile(bus, slot, sprites, cpu_x);
                if (state_.packed_coordinate != 0) {
                    const unsigned child = state_.object_count - 1;
                    store_object_byte(bus, child, 7, static_cast<std::uint8_t>(object_record_view(child).action_state() + 2));
                }
            }
        } else if ((object.action_state() & 7) == 5 || object.action_state() == 0x87) {
            if ((object.type() & 0x80) == 0) {
                if ((object.action_state() & 0x80) == 0) {
                    const auto result = spawn_impact_object(bus, audio, rooms, cpu_x, preflight);
                    if (!result) return std::nullopt;
                    cpu_x = *result;
                }
            } else if (object.state_byte_0e() == 0) {
                store_work_byte(bus, 7, (object.action_state() & 0x80) != 0 ? 0xF8 : 0xE8);
                store_work_byte(bus, 6, 0);
                if (spawn_projectile_from_deltas(bus, slot, sprites, cpu_x)) {
                    store_object_byte(bus, state_.object_count - 1, 7, static_cast<std::uint8_t>((state_.literal & 1) + 0x0C));
                    audio.queue_command(bus, 0x18, cpu_x);
                }
            }
        }
    }
    if (!advance_object_script_unchecked(bus, frame, cpu_x, true)) return std::nullopt;
    if (type_six && object.world_y() < 0x0C) {
        store_object_byte(bus, slot, 7, (object.action_state() & 0x80) | 0x10);
        store_object_byte(bus, slot, 5, 0x14); store_object_byte(bus, slot, 13, 0x50);
        store_object_byte(bus, slot, 9, object.work_0c_0d(0) & 15);
        store_object_byte(bus, slot, 10, object.work_0c_0d(0) & 0xF0);
    }
    return project_object(bus);
}

} // namespace golgo13::decomp
