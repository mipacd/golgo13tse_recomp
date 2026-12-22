#include "maze_room.hpp"
#include "audio_sequence.hpp"
#include "sprite_motion.hpp"
#include "gameplay_vitals.hpp"

namespace golgo13::decomp {
namespace {
void enemy_field(BootBus& bus, std::size_t slot, unsigned field, std::uint8_t value) {
    bus.write(static_cast<std::uint16_t>(0x0310 + slot * 16 + field), value);
}
}

void MazeRoomManager::prepare_view_palette_restore(BootBus& bus, std::uint8_t& cpu_x) {
    // $AFE8 -> $95C8. This rebuilds selected bytes of the existing work
    // stream; its packet headers and terminator were prepared at room setup.
    state_.stage = 5;
    bus.write(0x0502, 5);
    state_.draw_work[4] = 0x0F;
    bus.write(0x052A, 0x0F);
    cpu_x = state_.draw_palette_index;
    const auto color = bus.read(static_cast<std::uint16_t>(0x95F4 + cpu_x));
    const auto low = static_cast<std::uint8_t>(color & 0x1F);
    const auto high = static_cast<std::uint8_t>(low + 0x10);
    state_.draw_work[8] = color;
    bus.write(0x052E, color);
    state_.draw_work[5] = state_.draw_work[9] = low;
    bus.write(0x052B, low);
    bus.write(0x052F, low);
    state_.draw_work[6] = state_.draw_work[10] = high;
    bus.write(0x052C, high);
    bus.write(0x0530, high);
}

void MazeRoomManager::advance_enemy_flash(BootBus& bus, std::uint8_t& cpu_x) {
    state_.enemy_flash_step = static_cast<std::uint8_t>(state_.enemy_flash_step + 1);
    bus.write(0x0088, state_.enemy_flash_step);
    if ((state_.enemy_flash_step & 3) != 1)
        return;
    const auto phase = static_cast<std::uint8_t>((state_.enemy_flash_step >> 2) & 3);
    if (phase == 3) {
        prepare_view_palette_restore(bus, cpu_x);
        return;
    }
    state_.stage = 5;
    bus.write(0x0502, 5);
    cpu_x = static_cast<std::uint8_t>(phase << 2);
    const auto color = [&](unsigned offset) {
        return bus.read(static_cast<std::uint16_t>(0xAFF7 + cpu_x + offset));
    };
    state_.draw_work[4] = color(0);
    bus.write(0x052A, state_.draw_work[4]);
    state_.draw_work[8] = color(1);
    bus.write(0x052E, state_.draw_work[8]);
    state_.draw_work[5] = state_.draw_work[9] = color(2);
    bus.write(0x052B, state_.draw_work[5]);
    bus.write(0x052F, state_.draw_work[9]);
    state_.draw_work[6] = state_.draw_work[10] = color(3);
    bus.write(0x052C, state_.draw_work[6]);
    bus.write(0x0530, state_.draw_work[10]);
}

void MazeRoomManager::advance_enemy_shake(BootBus& bus, std::uint8_t& cpu_x) {
    // Shared $B022. Even steps retain the incoming X and scroll shadows.
    ++state_.enemy_shake_step; bus.write(0x0089, state_.enemy_shake_step);
    if ((state_.enemy_shake_step & 1) != 0) {
        cpu_x = static_cast<std::uint8_t>((state_.enemy_shake_step >> 1) & 3);
        state_.enemy_scroll_first = bus.read(static_cast<std::uint16_t>(0xB037 + cpu_x));
        state_.enemy_scroll_second = bus.read(static_cast<std::uint16_t>(0xB03B + cpu_x));
        bus.write(0x00FD, state_.enemy_scroll_first); bus.write(0x00FC, state_.enemy_scroll_second);
    }
}

bool MazeRoomManager::apply_opponent_hit(BootBus& bus) {
    // $ABE1 runs after the stage body, including after removal changed $00.
    const auto target = current_hit_target();
    if (!target) return false;
    auto object = *target;
    const auto mirror = [&](unsigned field, std::uint8_t value) {
        bus.write(static_cast<std::uint16_t>(object.address + field), value);
    };
    if ((object.action_flags & 0x80) == 0) return true;
    object.action_flags &= 0x7F; mirror(9, object.action_flags);
    // Wrapped page-header aliases retain their original byte arithmetic.
    if(object.address!=0x0300 && bus.gameplay_rules().difficulty==Difficulty::Easy && (object.type&63)==10 && object.work_0e!=0)
        object.work_0e=static_cast<std::uint8_t>(object.work_0e>2 ? object.work_0e-2 : 0);
    else --object.work_0e;
    mirror(14, object.work_0e);
    std::uint8_t cpu_x = 0;
    if (object.work_0e != 0) {
        object.stage = 0x16; mirror(8, object.stage);
        object.timer = 0x0F; mirror(11, object.timer);
        return select_target_graphic(bus, object, 1, cpu_x);
    }
    object.timer = 0; mirror(11, 0);
    object.stage = 0x14; mirror(8, object.stage);
    object.movement_block_flags |= 0xE0; mirror(10, object.movement_block_flags);
    object.work_0d = 0xFF; mirror(13, object.work_0d);
    state_.enemy_scroll_second = state_.enemy_scroll_first = 0;
    bus.write(0x00FC, 0); bus.write(0x00FD, 0);
    prepare_view_palette_restore(bus, cpu_x);
    return select_target_graphic(bus, object, 6, cpu_x);
}

bool MazeRoomManager::advance_multi_stage_opponent(
    BootBus& bus, std::size_t slot, std::uint16_t entry, AudioSequenceManager& audio,
    SpriteMotionManager& sprites, GameplayVitalsManager& vitals) {
    auto& object = state_.objects[slot];
    const auto set = [&](std::uint8_t& field, unsigned byte, std::uint8_t value) {
        field = value; enemy_field(bus, slot, byte, value);
    };
    if (entry != 0xAA01) {
        const bool variant_a = entry == 0xAC55;
        if ((variant_a ? state_.opponent_completion_a : state_.opponent_completion_b) != 0) {
            remove_object(bus, slot); return true;
        }
        if (variant_a) {
            state_.opponent_variant_a = 1; bus.write(0x051C, 1);
            prepare_object_palette(bus, 8);
        } else {
            state_.opponent_variant_b = 1; bus.write(0x051E, 1);
        }
        set(object.work_0e, 14, variant_a ? 3 : 1);
        set(object.byte_07, 7, variant_a ? 9 : 0x1E);
        set(object.type, 0, 0xCA);
    }
    const bool incoming_carry = (object.stage & 0x80) != 0;
    std::uint8_t cpu_x = static_cast<std::uint8_t>(object.stage << 1);
    const auto table = static_cast<std::uint16_t>(0xAA1A + cpu_x);
    const auto handler = static_cast<std::uint16_t>(bus.read(table) | (bus.read(table+1) << 8));
    state_.indirect_handler = handler;
    bus.write(0x006D, static_cast<std::uint8_t>(handler));
    bus.write(0x006E, static_cast<std::uint8_t>(handler >> 8));
    const auto next = [&] { set(object.stage, 8, static_cast<std::uint8_t>(object.stage+1)); };
    const auto tick = [&] { set(object.timer, 11, static_cast<std::uint8_t>(object.timer+1)); };
    const auto graphic = [&](std::uint8_t image) { return select_object_graphic(bus, slot, image, cpu_x); };
    const auto move = [&](std::uint8_t dx, std::uint8_t dy) {
        set(object.x, 2, static_cast<std::uint8_t>(object.x+dx));
        set(object.y, 1, static_cast<std::uint8_t>(object.y+dy));
    };
    bool ok = true;
    switch (handler) {
    case 0xAA48:
        if (object.x == 0) {
            set(object.timer, 11, object.byte_07); next(); ok = graphic(0);
        } else {
            set(object.timer, 11, 1); set(object.stage, 8, 7); ok = graphic(1);
        }
        if (!ok) return false;
        prepare_object_palette(bus, state_.opponent_variant_a != 0 ? 8 : 7);
        set(object.y, 1, 0x68); set(object.x, 2, 0x40);
        load_object_action_flags(bus, slot);
        break;
    case 0xAA84:
    case 0xAA88:
        set(object.timer, 11, static_cast<std::uint8_t>(object.timer-1));
        if (object.timer == 0) { next(); audio.queue_command(bus, handler == 0xAA84 ? 0x40 : 0x0D,
                                                          handler == 0xAA84 ? 0x40 : 0x0D); }
        break;
    case 0xAA99:
        tick();
        if ((object.timer & 0x80) != 0) {
            set(object.timer, 11, object.byte_07);
            state_.enemy_scroll_first = 0;
            bus.write(0x00FD, 0); bus.write(0x00FD, 0); // The source writes $FD twice.
            prepare_view_palette_restore(bus, cpu_x); next();
            audio.queue_command(bus, 0x45, cpu_x);
        } else {
            ok = graphic(bus.read(static_cast<std::uint16_t>(0xAAD7 + ((object.timer >> 1) & 3))));
            if (!ok) return false;
            advance_enemy_flash(bus, cpu_x); advance_enemy_shake(bus, cpu_x);
            if ((object.timer & 15) == 0) {
                state_.event_cell_key = 2; bus.write(0x006A, 2); vitals.damage_maze_health(bus, 2);
            }
        }
        break;
    case 0xAADB:
    case 0xAAFC:
    case 0xAB20:
    case 0xAB41: {
        move(2, handler == 0xAADB ? 0xFB : handler == 0xAAFC ? 0xFF : handler == 0xAB20 ? 1 : 5);
        tick();
        const auto limit = handler == 0xAADB || handler == 0xAB41 ? 0x10 : 0x0C;
        if (object.timer == limit) {
            set(object.timer, 11, handler == 0xAB41 ? 9 : 0);
            if (handler != 0xAAFC) ok = graphic(handler == 0xAADB ? 5 : handler == 0xAB20 ? 4 : 0);
            if (ok) next();
        } else if (handler == 0xAADB || handler == 0xAB20) ok = graphic(handler == 0xAADB ? 4 : 5);
        break;
    }
    case 0xAB14:
        set(object.type, 0, 0x4B); set(object.stage, 8, 0); break;
    case 0xAB5E:
    case 0xAB7D:
        set(object.y, 1, static_cast<std::uint8_t>(object.y + (handler == 0xAB5E ? 0xFA : 0xFF)));
        tick();
        if (object.timer == (handler == 0xAB5E ? 0x10 : 0x0C)) {
            set(object.timer, 11, 0);
            if (handler == 0xAB5E) ok = graphic(5);
            if (ok) next();
        } else if (handler == 0xAB5E) ok = graphic(4);
        break;
    case 0xAB93:
        state_.opponent_completion_a = state_.opponent_variant_a;
        bus.write(0x0509, state_.opponent_completion_a);
        state_.opponent_completion_b = state_.opponent_variant_b;
        bus.write(0x050D, state_.opponent_completion_b);
        if (state_.opponent_variant_b == 0) {
            state_.route_gate_a = 1; bus.write(0x0508, 1); audio.queue_command(bus, 1, 10);
        }
        vitals.add_maze_health_low(bus, 50); sprites.add_maze_ammo_reward(bus, 10); next();
        break;
    case 0xA20A:
        ok = advance_defeated_object(bus, slot, incoming_carry); break;
    case 0xABBA:
        set(object.timer, 11, static_cast<std::uint8_t>(object.timer-1));
        if (object.timer == 0) {
            set(object.stage, 8, 0x11); audio.queue_command(bus, 0x0D, cpu_x);
        } else {
            state_.stage = 5; bus.write(0x0502, 5);
            prepare_object_palette(bus, bus.read(static_cast<std::uint16_t>(0xABD9 + (object.timer >> 1))));
        }
        break;
    default: return false;
    }
    return ok && apply_opponent_hit(bus);
}

bool MazeRoomManager::apply_diving_enemy_hit(
    BootBus& bus, SpriteMotionManager& sprites, GameplayVitalsManager& vitals) {
    // $A984 observes the pointer after the stage body, including removal.
    const auto target = current_hit_target();
    if (!target) return false;
    auto object = *target;
    if ((object.action_flags & 0x80) == 0) return true;
    object.action_flags &= 0x1F; bus.write(object.address + 9, object.action_flags);
    object.movement_block_flags |= 0xE0; bus.write(object.address + 10, object.movement_block_flags);
    begin_target_recoil(bus, object);
    object.stage = 7; bus.write(object.address + 8, object.stage);
    vitals.add_maze_health_low(bus, 20); sprites.add_maze_ammo_reward(bus, 5);
    std::uint8_t cpu_x = 0;
    return select_target_graphic(bus, object, 4, cpu_x);
}

bool MazeRoomManager::advance_diving_enemy(
    BootBus& bus, std::size_t slot, AudioSequenceManager& audio,
    SpriteMotionManager& sprites, GameplayVitalsManager& vitals) {
    // $A88E -> $A894, followed unconditionally by $A984.
    auto& object = state_.objects[slot];
    const bool incoming_carry = (object.stage & 0x80) != 0;
    std::uint8_t cpu_x = static_cast<std::uint8_t>(object.stage << 1);
    const auto address = static_cast<std::uint16_t>(0xA8A7 + cpu_x);
    const auto handler = static_cast<std::uint16_t>(bus.read(address) | (bus.read(address+1) << 8));
    state_.indirect_handler = handler;
    bus.write(0x006D, static_cast<std::uint8_t>(handler));
    bus.write(0x006E, static_cast<std::uint8_t>(handler >> 8));
    const auto set = [&](std::uint8_t& field, unsigned byte, std::uint8_t value) {
        field = value; enemy_field(bus, slot, byte, value);
    };
    const auto decrement = [&] { set(object.timer, 11, static_cast<std::uint8_t>(object.timer-1)); };
    const auto next = [&] { set(object.stage, 8, static_cast<std::uint8_t>(object.stage+1)); };
    const auto advance_graphic_stage = [&] {
        set(object.timer, 11, 9);
        set(object.graphic_index, 5, static_cast<std::uint8_t>(object.graphic_index+1));
        if (!select_object_graphic(bus, slot, object.graphic_index, cpu_x)) return false;
        next(); audio.queue_command(bus, 0x0D, cpu_x);
        return true;
    };
    bool ok = true;
    switch (handler) {
    case 0xA8B7: {
        if (object.x == 0 && state_.movement_animation != 0) { remove_object(bus, slot); break; }
        bool carry = false;
        const auto random = next_scene_random(bus, sprites, carry);
        set(object.timer, 11, static_cast<std::uint8_t>((random & 15) +
            bus.read(static_cast<std::uint16_t>(0xA973 + state_.selector)) + (carry ? 1 : 0)));
        position_enemy_randomly(bus, slot, sprites);
        prepare_object_palette(bus, bus.read(static_cast<std::uint16_t>(0xA8D3 + state_.selector)));
        ok = initialize_object_visual(bus, slot);
        break;
    }
    case 0xA8E4:
        decrement();
        if (object.timer == 0) {
            object.movement_block_flags |= 0xE0; enemy_field(bus, slot, 10, object.movement_block_flags);
            ok = advance_graphic_stage();
        }
        break;
    case 0xA905:
    case 0xA918:
    case 0xA924:
    case 0xA930:
    case 0xA949:
        decrement();
        if (object.timer != 0) {
            const auto delta = handler == 0xA905 ? 0xF9 : handler == 0xA918 ? 0xFC :
                               handler == 0xA924 ? 0xFE : 2;
            set(object.y, 1, static_cast<std::uint8_t>(object.y+delta));
        } else if (handler == 0xA918 || handler == 0xA924) {
            ok = advance_graphic_stage();
        } else if (handler == 0xA949) {
            set(object.stage, 8, 0); set(object.type, 0, 0x47);
            append_room_event_object(bus, 0x53);
        } else {
            set(object.timer, 11, 9); next();
            if (handler == 0xA930) {
                state_.event_cell_key = 0x1E; bus.write(0x006A, 0x1E);
                vitals.damage_maze_health(bus, 0x1E);
                audio.queue_command(bus, 0x34, cpu_x);
            }
        }
        break;
    case 0xA20A:
        ok = advance_defeated_object(bus, slot, incoming_carry); break;
    default: return false;
    }
    return ok && apply_diving_enemy_hit(bus, sprites, vitals);
}

void MazeRoomManager::apply_enemy_hit_latch(BootBus& bus) {
    // $AEC5 always executes $B012 after its state handler. Removal moves
    // $00 to the preceding record, or to the page header for slot zero.
    const auto offset = static_cast<std::uint8_t>(state_.object_cursor);
    auto& flags = offset == 0 ? state_.object_page_action_flags :
        state_.objects[(offset >> 4) - 1].action_flags;
    if ((flags & 0x80) == 0)
        return;
    auto& movement = offset == 0 ? state_.object_page_movement_flags :
        state_.objects[(offset >> 4) - 1].movement_block_flags;
    auto& stage = offset == 0 ? state_.object_page_stage :
        state_.objects[(offset >> 4) - 1].stage;
    flags = static_cast<std::uint8_t>(flags & 0x1F);
    movement = static_cast<std::uint8_t>(movement | 0xE0);
    stage = 4;
    bus.write(static_cast<std::uint16_t>(state_.object_cursor + 9), flags);
    bus.write(static_cast<std::uint16_t>(state_.object_cursor + 10), movement);
    bus.write(static_cast<std::uint16_t>(state_.object_cursor + 8), stage);
}

bool MazeRoomManager::advance_enemy_object(
    BootBus& bus, std::size_t slot, AudioSequenceManager& audio,
    SpriteMotionManager& sprites, GameplayVitalsManager& vitals) {
    auto& object = state_.objects[slot];
    const bool incoming_carry = (object.stage & 0x80) != 0;
    std::uint8_t cpu_x = static_cast<std::uint8_t>(object.stage << 1);
    const auto table = static_cast<std::uint16_t>(0xAEDE + cpu_x);
    const auto handler = static_cast<std::uint16_t>(
        bus.read(table) | (bus.read(static_cast<std::uint16_t>(table + 1)) << 8));
    state_.indirect_handler = handler;
    bus.write(0x006D, static_cast<std::uint8_t>(handler));
    bus.write(0x006E, static_cast<std::uint8_t>(handler >> 8));
    const auto set = [&](std::uint8_t& field, unsigned offset, std::uint8_t value) {
        field = value;
        enemy_field(bus, slot, offset, value);
    };
    const auto next = [&] {
        set(object.stage, 8, static_cast<std::uint8_t>(object.stage + 1));
    };
    const auto delay = [&] { // $B003 reads only the low health byte.
        set(object.timer, 11, static_cast<std::uint8_t>(
            ((static_cast<std::uint8_t>(vitals.state().health) & 0xC0) ^ 0xF0) / 4 + 1));
    };
    bool ok = true;
    switch (handler) {
    case 0xAEEE: {
        if (state_.movement_animation != 0) {
            remove_object(bus, slot);
            break;
        }
        delay();
        position_enemy_randomly(bus, slot, sprites);
        prepare_object_palette(bus, bus.read(static_cast<std::uint16_t>(0xAF04 + state_.selector)));
        ok = initialize_object_visual(bus, slot);
        break;
    }
    case 0xAF15:
        set(object.timer, 11, static_cast<std::uint8_t>(object.timer - 1));
        if (object.timer == 0) {
            delay();
            ok = select_object_graphic(bus, slot, 1, cpu_x);
            if (ok) next();
        }
        break;
    case 0xAF28:
        set(object.timer, 11, static_cast<std::uint8_t>(object.timer - 1));
        if (object.timer == 0) {
            audio.queue_command(bus, 0x40, cpu_x);
            next();
        }
        break;
    case 0xAF38: {
        set(object.timer, 11, static_cast<std::uint8_t>(object.timer + 1));
        if ((object.timer & 0x80) != 0) {
            audio.queue_command(bus, 0x45, cpu_x);
            set(object.stage, 8, 1);
            state_.enemy_scroll_second = state_.enemy_scroll_first = 0;
            bus.write(0x00FC, 0);
            bus.write(0x00FD, 0);
            prepare_view_palette_restore(bus, cpu_x);
            break;
        }
        const auto step = static_cast<std::uint8_t>(object.timer & 7);
        if (step == 0) {
            // $B402 appends a child but does not visit it in this reverse
            // update pass. Full-list rejection returns with carry set.
            if (state_.active_object_count < 15) {
                const auto child = state_.active_object_count++;
                bus.write(0x0301, state_.active_object_count);
                state_.objects[child].type = 0xD2;state_.objects[child].enemy_damage={};
                enemy_field(bus, child, 0, 0xD2);
                state_.objects[child].x = object.x;
                enemy_field(bus, child, 2, object.x);
            }
            ok = select_object_graphic(bus, slot, bus.read(0xAF7D), cpu_x);
        } else if ((step & 1) == 0) {
            ok = select_object_graphic(bus, slot,
                bus.read(static_cast<std::uint16_t>(0xAF7A + (step >> 1))), cpu_x);
        }
        if (!ok) break;
        advance_enemy_flash(bus, cpu_x);
        advance_enemy_shake(bus, cpu_x);
        break;
    }
    case 0xAF7E:
        advance_grenade_reward(bus, slot);
        break;
    case 0xAF8F:
        begin_enemy_recoil(bus, slot);
        prepare_view_palette_restore(bus, cpu_x);
        audio.queue_command(bus, 0x45, cpu_x);
        next();
        break;
    case 0xAF9D:
        vitals.add_maze_health_low(bus, 5);
        sprites.add_maze_ammo_reward(bus, 5);
        ok = select_object_graphic(bus, slot, 4, cpu_x);
        if (ok) {
            audio.queue_command(bus, 0x0E, cpu_x);
            next();
        }
        break;
    case 0xA20A:
        ok = advance_defeated_object(bus, slot, incoming_carry);
        break;
    default: return false;
    }
    if (!ok) return false;
    apply_enemy_hit_latch(bus);
    return true;
}

void MazeRoomManager::position_enemy_randomly(
    BootBus& bus, std::size_t slot, SpriteMotionManager& sprites) {
    bool carry = false;
    const auto choice = next_scene_random(bus, sprites, carry) & 7;
    state_.event_cell_list = static_cast<std::uint16_t>((state_.event_cell_list & 0xFF00) | choice);
    bus.write(0x0060, choice);
    auto& object = state_.objects[slot];
    object.y = 0x68; enemy_field(bus, slot, 1, object.y);
    object.x = bus.read(static_cast<std::uint16_t>(0xB397 + choice));
    enemy_field(bus, slot, 2, object.x);
}

std::uint8_t MazeRoomManager::next_scene_random(
    BootBus& bus, SpriteMotionManager& sprites, bool& carry) {
    // $B39F/$90C5: the RNG's cursor-wrap CMP carry feeds ADC $85.
    do {
        state_.enemy_random_phase = static_cast<std::uint8_t>(state_.enemy_random_phase + 1);
        bus.write(0x0085, state_.enemy_random_phase);
    } while (state_.enemy_random_phase == 0);
    const auto random = sprites.next_maze_random_value(bus, carry);
    const unsigned sum = unsigned(random) + state_.enemy_random_phase + (carry ? 1u : 0u);
    carry = sum > 255;
    return static_cast<std::uint8_t>(sum);
}

void MazeRoomManager::begin_enemy_recoil(BootBus& bus, std::size_t slot) {
    begin_target_recoil(bus, object_hit_target(slot));
}

void MazeRoomManager::begin_target_recoil(BootBus& bus, HitTarget object) {
    // $B42A, with its original store order.
    state_.enemy_scroll_first = state_.enemy_scroll_second = 0;
    bus.write(0x00FD, 0); bus.write(0x00FC, 0);
    object.timer = 0; bus.write(object.address + 11, object.timer);
    object.work_0d = 0xFF; bus.write(object.address + 13, object.work_0d);
    state_.movement_animation = static_cast<std::uint8_t>(state_.movement_animation + 1);
    bus.write(0x0084, state_.movement_animation);
}

bool MazeRoomManager::advance_defeated_object(BootBus& bus, std::size_t slot, bool incoming_carry) {
    // $A20A/$B3C7: the first ADC inherits the stage dispatch's ASL carry.
    auto& object = state_.objects[slot];
    const unsigned fractional = unsigned(object.work_0e) + 0x1C + (incoming_carry ? 1 : 0);
    object.work_0e = static_cast<std::uint8_t>(fractional);
    enemy_field(bus, slot, 14, object.work_0e);
    object.work_0d = static_cast<std::uint8_t>(object.work_0d + (fractional >> 8));
    enemy_field(bus, slot, 13, object.work_0d);
    object.y = static_cast<std::uint8_t>(object.y + object.work_0d);
    enemy_field(bus, slot, 1, object.y);
    object.timer = static_cast<std::uint8_t>(object.timer + 1);
    enemy_field(bus, slot, 11, object.timer);
    if (object.timer == 0x10) {
        object.graphic_index = static_cast<std::uint8_t>(object.graphic_index + 1);
        enemy_field(bus, slot, 5, object.graphic_index);
        std::uint8_t cpu_x = 0;
        return select_object_graphic(bus, slot, object.graphic_index, cpu_x);
    }
    if (object.timer == 0x1F) remove_object(bus, slot);
    return true;
}

bool MazeRoomManager::advance_throwing_enemy(
    BootBus& bus, std::size_t slot, SpriteMotionManager& sprites, GameplayVitalsManager& vitals) {
    // Type one, $A177: a four-state enemy that appends type $C2.
    auto& object = state_.objects[slot];
    const bool incoming_carry = (object.stage & 0x80) != 0;
    const auto index = static_cast<std::uint8_t>(object.stage << 1);
    const auto address = static_cast<std::uint16_t>(0xA18A + index);
    const auto handler = static_cast<std::uint16_t>(bus.read(address) | (bus.read(address+1) << 8));
    state_.indirect_handler = handler;
    bus.write(0x006D, static_cast<std::uint8_t>(handler));
    bus.write(0x006E, static_cast<std::uint8_t>(handler >> 8));
    const auto set = [&](std::uint8_t& field, unsigned offset, std::uint8_t value) {
        field = value; enemy_field(bus, slot, offset, value);
    };
    const auto reload_delay = [&] {
        set(object.timer, 11, bus.read(static_cast<std::uint16_t>(0xA231 + state_.selector)));
    };
    std::uint8_t cpu_x = index;
    switch (handler) {
    case 0xA192:
        if (state_.movement_animation != 0) { remove_object(bus, slot); return true; }
        reload_delay();
        position_enemy_randomly(bus, slot, sprites);
        prepare_object_palette(bus, bus.read(static_cast<std::uint16_t>(0xA1A8 + state_.selector)));
        return initialize_object_visual(bus, slot);
    case 0xA1B9:
        if ((object.action_flags & 0x80) != 0) {
            set(object.action_flags, 9, static_cast<std::uint8_t>(object.action_flags & 0x1F));
            set(object.movement_block_flags, 10, static_cast<std::uint8_t>(object.movement_block_flags | 0xE0));
            begin_enemy_recoil(bus, slot);
            vitals.add_maze_health_low(bus, 10);
            sprites.add_maze_ammo_reward(bus, 0); // $B44B still clamps/stores ammunition.
            if (!select_object_graphic(bus, slot, 3, cpu_x)) return false;
            set(object.stage, 8, static_cast<std::uint8_t>(object.stage + 1));
            return true;
        }
        set(object.timer, 11, static_cast<std::uint8_t>(object.timer - 1));
        if (object.timer == 0) {
            reload_delay();
            if (!select_object_graphic(bus, slot, 0, cpu_x)) return false;
            position_enemy_randomly(bus, slot, sprites);
        } else if (object.timer == 0x40 || object.timer == 0x38) {
            set(object.graphic_index, 5, static_cast<std::uint8_t>(object.graphic_index + 1));
            if (!select_object_graphic(bus, slot, object.graphic_index, cpu_x)) return false;
        } else if (object.timer == 0x30 && state_.active_object_count < 15) {
            const auto child = state_.active_object_count;
            append_room_event_object(bus, 0xC2);
            state_.objects[child].x = object.x;
            enemy_field(bus, child, 2, object.x);
        }
        return true;
    case 0xAF7E:
        advance_grenade_reward(bus, slot);
        return true;
    case 0xA20A:
        return advance_defeated_object(bus, slot, incoming_carry);
    default: return false;
    }
}

bool MazeRoomManager::advance_descending_hazard(
    BootBus& bus, std::size_t slot, AudioSequenceManager& audio,
    GameplayVitalsManager& vitals) {
    // Type $02, entry $A242. Nonzero stages share the movement body;
    // stage is tested directly here, without a wrapping dispatch table.
    auto& object = state_.objects[slot];
    const auto set = [&](std::uint8_t& field, unsigned offset, std::uint8_t value) {
        field = value;
        enemy_field(bus, slot, offset, value);
    };
    if (object.stage == 0) {
        // The outer type-mask ASL supplies X=$04 to the original queue call.
        audio.queue_command(bus, 0x19, 4);
        set(object.y, 1, 0x78);
        // $B415: +2 left of $78, +1 at $78, and -1 right of $78.
        set(object.work_0c, 12, object.x < 0x78 ? 2 : object.x == 0x78 ? 1 : 0xFF);
        return initialize_object_visual(bus, slot);
    }
    set(object.x, 2, static_cast<std::uint8_t>(object.x + object.work_0c));
    set(object.y, 1, static_cast<std::uint8_t>(object.y + 1));
    if (object.y > 0x90) {
        set(object.type, 0, 0x53); // Type $13, retaining stage/timer/graphic.
    } else if (object.y == 0x90) {
        state_.event_cell_key = 0x1E; // $B43D's damage scratch aliases this field.
        bus.write(0x006A, state_.event_cell_key);
        vitals.damage_maze_health(bus, 0x1E);
    }
    return true;
}

bool MazeRoomManager::advance_hazard_impact(
    BootBus& bus, std::size_t slot, GameplayVitalsManager& vitals) {
    // Type $13, $B08D's three-word stage table. ASL wraps, so stages
    // $80/$81/$82 alias zero/one/two without losing their stored high bit.
    auto& object = state_.objects[slot];
    const auto index = static_cast<std::uint8_t>(object.stage << 1);
    const auto table = static_cast<std::uint16_t>(0xB0A0 + index);
    const auto handler = static_cast<std::uint16_t>(
        bus.read(table) | (bus.read(table + 1) << 8));
    state_.indirect_handler = handler;
    bus.write(0x006D, static_cast<std::uint8_t>(handler));
    bus.write(0x006E, static_cast<std::uint8_t>(handler >> 8));
    switch (handler) {
    case 0xB0A6:
        load_object_action_flags(bus, slot);
        object.timer = 0;
        enemy_field(bus, slot, 11, object.timer);
        [[fallthrough]];
    case 0xB0AF:
        object.stage = static_cast<std::uint8_t>(object.stage + 1);
        enemy_field(bus, slot, 8, object.stage);
        return true;
    case 0xB0B2: {
        object.timer = static_cast<std::uint8_t>(object.timer + 1);
        enemy_field(bus, slot, 11, object.timer);
        std::uint8_t cpu_x = index;
        if (object.timer != 0x40) {
            advance_enemy_flash(bus, cpu_x);
        } else {
            state_.event_cell_key = 4;
            bus.write(0x006A, state_.event_cell_key);
            vitals.damage_maze_health(bus, 4);
            prepare_view_palette_restore(bus, cpu_x);
            remove_object(bus, slot);
        }
        return true;
    }
    default: return false;
    }
}

bool MazeRoomManager::advance_enemy_projectile(
    BootBus& bus, std::size_t slot, GameplayVitalsManager& vitals) {
    auto& object = state_.objects[slot];
    const auto set = [&](std::uint8_t& field, unsigned offset, std::uint8_t value) {
        field = value;
        enemy_field(bus, slot, offset, value);
    };
    if (object.stage == 0) {
        state_.event_cell_key = 8;
        bus.write(0x006A, 8);
        vitals.damage_maze_health(bus, 8);
        set(object.y, 1, 0x68);
        set(object.work_0d, 13, 0xFE);
        set(object.work_0c, 12, 0xFF);
        return initialize_object_visual(bus, slot);
    }
    // $B03F dispatch has no state ASL, so the type-mask ASL's carry is zero.
    const unsigned fractional = unsigned(object.work_0e) + 0x1C;
    set(object.work_0e, 14, static_cast<std::uint8_t>(fractional));
    set(object.work_0d, 13, static_cast<std::uint8_t>(object.work_0d + (fractional >> 8)));
    set(object.y, 1, static_cast<std::uint8_t>(object.y + object.work_0d));
    if (object.y >= 0x90) {
        remove_object(bus, slot);
        return true;
    }
    set(object.x, 2, static_cast<std::uint8_t>(object.x + object.work_0c));
    if (object.x < 0x28)
        set(object.work_0c, 12, 1);
    set(object.timer, 11, static_cast<std::uint8_t>(object.timer + 1));
    auto frame = static_cast<std::uint8_t>(object.timer & 0x0F);
    if (frame == 0) {
        set(object.timer, 11, static_cast<std::uint8_t>(object.timer + 1));
        frame = object.timer;
    }
    if ((frame & 3) == 3) {
        std::uint8_t cpu_x = 0;
        return select_object_graphic(bus, slot, static_cast<std::uint8_t>((frame >> 2) & 3), cpu_x);
    }
    return true;
}

} // namespace golgo13::decomp
