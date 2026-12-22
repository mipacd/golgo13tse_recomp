#include "pan_zoom.hpp"

#include "audio_sequence.hpp"

namespace golgo13::decomp {

bool PanZoomManager::spawn_scatter_projectile(BootBus& bus, unsigned slot,
    SpriteMotionManager& sprites, std::uint8_t& cpu_x) {
    // $8FDE: choose one of four type-three scripts and retain the high
    // wait flags ($58 or $41). These literals are waits, not object types.
    store_work_byte(bus, 6, 0); store_work_byte(bus, 7, 0);
    if (!allocate_normal_projectile(bus, slot, sprites, cpu_x)) return false;
    const unsigned child = state_.object_count - 1;
    const auto action = static_cast<std::uint8_t>(state_.literal & 3);
    store_object_byte(bus, child, 7, action);
    store_object_byte(bus, child, 8, action < 2 ? 0x58 : 0x41);
    store_object_byte(bus, child, 5, 0);
    return true;
}

std::optional<std::uint8_t> PanZoomManager::advance_scripted_actor(BootBus& bus,
    std::uint16_t target, unsigned slot, AudioSequenceManager& audio, SpriteMotionManager& sprites,
    const RoomManager& rooms, std::uint8_t frame, std::uint8_t cpu_x, bool preflight) {
    const auto object = object_record_view(slot);
    const auto select_script = [&]() {
        const unsigned table = target == 0x9231 ? 0x9307 : target == 0x8F59 ? 0x900A : target == 0x9C47 ? 0x9CD4 :
                               target == 0x9DB9 ? 0x9E74 : 0x9FCD;
        const unsigned mask = target == 0x8F59 ? 0x0F : 0x1F;
        const unsigned address = table + 2*(object.action_state() & mask);
        store_work_byte(bus, 2, bus.read(address)); store_work_byte(bus, 3, bus.read(address+1));
    };
    select_script();
    const auto camera_impact = [&]() {
        return spawn_impact_object(bus, audio, rooms, cpu_x, preflight);
    };
    if (target == 0x9EE8 && object.action_state() == 0) {
        const bool admitted = admit_normal_entrant(bus, slot, 0x30, sprites, cpu_x);
        bool reset = admitted;
        if (!admitted && (object.work_0c_0d(0) & 0x80) != 0) {
            store_object_byte(bus, slot, 13, static_cast<std::uint8_t>(object.work_0c_0d(1) - 1));
            reset = object.work_0c_0d(1) == 0;
        }
        if (!reset) return project_object(bus);
        // $9F06 calls $9643 again, even after successful $95F4 admission.
        reposition_normal_entrant(bus, slot, sprites, cpu_x);
        store_object_byte(bus, slot, 7, 1); select_script();
        if (!load_object_script_frame(bus, slot)) return std::nullopt;
    } else if (target != 0x9DB9 || (object.type() & 0x1F) != 0x0A) {
        const auto wait = target == 0x8F59 ? object.animation_wait() & 0x3F : object.animation_wait();
        if (wait == 0) {
            const auto finished = next_object_script_stage(bus, slot);
            if (!finished) return std::nullopt;
            if (*finished) {
                if (target == 0x9231) {
                    // $926E: compare the incremented raw action before masking
                    // it for lookup. Only the exact value three restarts at zero.
                    auto action = static_cast<std::uint8_t>(object.action_state() + 1);
                    if (action == 3) {
                        if (state_.room == 0x5F && object.world_x_page_flags() == 3 &&
                            object.world_x_offset() < 0xD0)
                            store_object_byte(bus, slot, 10, 0x10);
                        action = 0;
                    }
                    store_object_byte(bus, slot, 7, action);
                    store_object_byte(bus, slot, 14, 0);
                } else if (target == 0x8F59) {
                    auto action = object.action_state();
                    bool chosen = false;
                    if (action < 2) {
                        const auto random = sprites.next_random_value(bus) & 0x0F;
                        cpu_x = sprites.state().random_index;
                        if (random < 4) { action = random & 1; chosen = true; }
                    }
                    if (!chosen) action = static_cast<std::uint8_t>((action + 1) & 7);
                    store_object_byte(bus, slot, 7, action);
                    if (action == 4) {
                        if ((object.type() & 0x80) == 0 && (object.work_0c_0d(0) & 0x80) != 0) {
                            const auto result = camera_impact(); if (!result) return std::nullopt; cpu_x = *result;
                        } else spawn_scatter_projectile(bus, slot, sprites, cpu_x);
                    }
                    store_object_byte(bus, slot, 14, 0);
                } else if (target == 0x9C47) {
                    std::uint8_t action = 0;
                    if (object.action_state() == 0) {
                        action = static_cast<std::uint8_t>((sprites.next_random_value(bus) & 1) + 1);
                        cpu_x = sprites.state().random_index;
                    }
                    store_object_byte(bus, slot, 7, action); store_object_byte(bus, slot, 14, 0);
                } else if (target == 0x9DB9) {
                    if (object.action_state() == 0) store_object_byte(bus, slot, 7, 1);
                    else if (object.action_state() != 3 && (object.type() & 0x80) == 0)
                        store_object_byte(bus, slot, 7, 0);
                    store_object_byte(bus, slot, 14, 0);
                } else store_object_byte(bus, slot, 14, 9); // $9F61's repeating suffix.
                select_script();
            }
            if (!load_object_script_frame(bus, slot)) return std::nullopt;
            if (target == 0x9231) {
                // $929F runs only when a new script frame is loaded. A visible
                // action-one actor fires on stages four and five; an offscreen
                // actor requests the camera marker only on stage four.
                const auto stage = object.state_byte_0e();
                if (object.action_state() == 1) {
                    if ((object.type() & 0x80) == 0) {
                        if ((object.work_0c_0d(0) & 0x80) != 0 && stage == 4) {
                            const auto result = camera_impact();
                            if (!result) return std::nullopt;
                            cpu_x = *result;
                        }
                    } else if (stage == 4 || stage == 5) {
                        const auto random = sprites.next_random_value(bus);
                        cpu_x = sprites.state().random_index;
                        store_work_byte(bus, 6, (random & 1) == 0 ? 8 : 0x10);
                        store_work_byte(bus, 7, 0);
                        if (spawn_projectile_from_deltas(bus, slot, sprites, cpu_x)) {
                            // $96F0 replaces scratch six with a second RNG
                            // result. Its low three bits select the child script.
                            const auto action = bus.read(static_cast<std::uint16_t>(0x92FF + (state_.literal & 7)));
                            store_object_byte(bus, state_.object_count - 1, 7, action);
                        }
                    }
                }
            } else if (target == 0x9C47) {
                const auto action = object.action_state(), stage = object.state_byte_0e();
                const bool attack = action == 0 ? stage == 1 : action == 1 ? stage == 0 || stage == 0x14
                                                                 : stage == 0 || stage == 0x16;
                if (attack) {
                    if ((object.type() & 0x80) != 0) {
                        const auto result = spawn_impact_at_object(bus, slot, audio, rooms, cpu_x, preflight);
                        if (!result) return std::nullopt; cpu_x = *result;
                    } else if ((object.work_0c_0d(0) & 0x80) != 0) {
                        const auto result = camera_impact(); if (!result) return std::nullopt; cpu_x = *result;
                    }
                }
            } else if (target == 0x9EE8) {
                const auto stage = object.state_byte_0e();
                if ((object.type() & 0x80) == 0) {
                    if ((object.work_0c_0d(0) & 0x80) != 0 && stage == 4) {
                        const auto result = camera_impact(); if (!result) return std::nullopt; cpu_x = *result;
                    }
                } else if ((stage == 4 || stage == 6) && spawn_scatter_projectile(bus, slot, sprites, cpu_x)) {
                    const unsigned child = state_.object_count - 1;
                    const auto projectile = object_record_view(child);
                    store_object_byte(bus, child, 7, projectile.action_state() & 0xFE);
                    store_object_byte(bus, child, 14, projectile.action_state() == 0 ? 1 : 2);
                    store_object_byte(bus, child, 8, 1);
                    const unsigned x = unsigned(projectile.world_x_offset()) + 2;
                    store_object_byte(bus, child, 10, static_cast<std::uint8_t>(x));
                    const unsigned page = unsigned(projectile.world_x_page_flags()) + (x >> 8);
                    store_object_byte(bus, child, 9, page & 3);
                    store_object_byte(bus, child, 11, static_cast<std::uint8_t>(projectile.world_y() + 0x0A + (page > 255)));
                }
            }
        }
    }
    const bool movement_only = target == 0x8F59 || (target == 0x9DB9 && (object.type() & 0x1F) == 0x0A);
    const auto moved_x = advance_object_script_unchecked(bus, frame, cpu_x, !movement_only);
    if (!moved_x) return std::nullopt;
    cpu_x = *moved_x;
    if (target == 0x8F59 && state_.records_remaining != 0)
        store_object_byte(bus, slot, 8, static_cast<std::uint8_t>((object.animation_wait() & 0x3F) - 1));
    if (target == 0x9DB9 && !movement_only && state_.records_remaining != 0 && object.action_state() != 0) {
        bool attack = object.animation_wait() == 0x10;
        if (object.animation_wait() == 0x20) {
            attack = (sprites.next_random_value(bus) & 1) != 0; cpu_x = sprites.state().random_index;
        }
        if (attack) {
            if ((object.type() & 0x80) == 0) {
                if ((object.work_0c_0d(0) & 0x80) != 0) {
                    const auto result = camera_impact(); if (!result) return std::nullopt; cpu_x = *result;
                }
            } else {
                store_work_byte(bus, 6, 8); store_work_byte(bus, 7, object.action_state() == 3 ? 4 : 0xFC);
                if (spawn_projectile_from_deltas(bus, slot, sprites, cpu_x))
                    store_object_byte(bus, state_.object_count-1, 7, static_cast<std::uint8_t>((state_.literal & 1) + 0x0A));
            }
        }
    }
    if (target == 0x9EE8 && object.world_y() < 8) {
        store_object_byte(bus, slot, 9, static_cast<std::uint8_t>((object.world_x_page_flags() + 1) & 3));
        store_object_byte(bus, slot, 7, 0); store_object_byte(bus, slot, 5, 0); store_object_byte(bus, slot, 13, 0xE0);
    }
    return project_object(bus);
}

} // namespace golgo13::decomp
