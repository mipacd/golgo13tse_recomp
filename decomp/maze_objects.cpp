#include "maze_room.hpp"
#include "maze_transition.hpp"
#include "maze_preview_bus.hpp"
#include "audio_sequence.hpp"
#include "sprite_motion.hpp"
#include "gameplay_vitals.hpp"
#include "frame_flow.hpp"

namespace golgo13::decomp {
namespace {
std::uint16_t word(BootBus& bus, std::uint16_t address) {
    return static_cast<std::uint16_t>(bus.read(address) |
        (bus.read(static_cast<std::uint16_t>(address + 1)) << 8));
}

void mirror(BootBus& bus, std::size_t slot, unsigned field, std::uint8_t value) {
    bus.write(static_cast<std::uint16_t>(0x0310 + 16 * slot + field), value);
}

class PreviewMazeViewServices final : public MazeViewServices {
public:
    bool rebuild(BootBus& bus, MazeRoomManager& maze, AudioSequenceManager&) override {
        return maze.rebuild_view_graphics(bus);
    }
};


}

MazeObjectRecord MazeObjectRecord::decode(
    const std::array<std::uint8_t, 16>& b) noexcept {
    return {b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[7],
            b[8], b[9], b[10], b[11], b[12], b[13], b[14], b[15]};
}

std::array<std::uint8_t, 16> MazeObjectRecord::encode() const noexcept {
    return {type, y, x, oam_offset, sprite_count, graphic_index, byte_06, byte_07,
            stage, action_flags, movement_block_flags, timer,
            work_0c, work_0d, work_0e, packed_extent};
}

bool MazeRoomManager::select_object_graphic(
    BootBus& bus, std::size_t slot, std::uint8_t graphic, std::uint8_t& cpu_x) {
    return select_target_graphic(bus, object_hit_target(slot), graphic, cpu_x);
}

MazeRoomManager::HitTarget MazeRoomManager::object_hit_target(std::size_t slot) {
    auto& object = state_.objects[slot];
    return {static_cast<std::uint16_t>(0x0310 + 16 * slot), object.type,
        object.oam_offset, object.sprite_count, object.graphic_index, object.stage,
        object.action_flags, object.movement_block_flags, object.timer,
        object.work_0d, object.work_0e};
}

std::optional<MazeRoomManager::HitTarget> MazeRoomManager::current_hit_target() {
    if (state_.object_cursor == 0x0300) {
        auto& page = state_.page_hit;
        return HitTarget{0x0300, state_.object_page_header, page.oam_offset,
            page.sprite_count, page.graphic_index, state_.object_page_stage,
            state_.object_page_action_flags, state_.object_page_movement_flags,
            page.timer, page.recoil_step, page.remaining_hits};
    }
    if (state_.object_cursor < 0x0310 || state_.object_cursor > 0x03F0 ||
        (state_.object_cursor & 15) != 0) return std::nullopt;
    return object_hit_target((state_.object_cursor - 0x0310) / 16);
}

void MazeRoomManager::prepare_object_palette(BootBus& bus, std::uint8_t palette) {
    // Shared $8ECB/$8EDD triples. ASL's carry feeds the following ADC.
    state_.event_cell_list = static_cast<std::uint16_t>(
        (state_.event_cell_list & 0xFF00) | palette);
    bus.write(0x0060, palette);
    const auto first = static_cast<std::uint8_t>(
        static_cast<std::uint8_t>(palette << 1) + palette + (palette >> 7));
    const auto second = bus.read(static_cast<std::uint16_t>(0x8F53 + palette));
    for (unsigned part = 0; part < 2; ++part) {
        const unsigned destination = part == 0 ? 0x14 : 0x18;
        const auto source = part == 0 ? first : second;
        for (unsigned j = 0; j < 3; ++j) {
            const auto value = bus.read(static_cast<std::uint16_t>(0x8EF0 + source + j));
            state_.draw_work[destination + j] = value;
            bus.write(static_cast<std::uint16_t>(0x0526 + destination + j), value);
        }
    }
}

bool MazeRoomManager::initialize_object_visual(BootBus& bus, std::size_t slot) {
    // $B38C/$90EE/$8FBB: image zero, type-specific flags, stage increment.
    std::uint8_t cpu_x = 0;
    if (!select_object_graphic(bus, slot, 0, cpu_x))
        return false;
    load_object_action_flags(bus, slot);
    auto& object = state_.objects[slot];
    object.stage = static_cast<std::uint8_t>(object.stage + 1);
    mirror(bus, slot, 8, object.stage);
    return true;
}

void MazeRoomManager::load_object_action_flags(BootBus& bus, std::size_t slot) {
    // $90EE sets flags without selecting an image or advancing the stage.
    auto& object = state_.objects[slot];
    const auto type = static_cast<std::uint8_t>(object.type & 0x3F);
    object.action_flags = bus.read(static_cast<std::uint16_t>(0x9102 + type));
    mirror(bus, slot, 9, object.action_flags);
    object.movement_block_flags = bus.read(static_cast<std::uint16_t>(0x912E + type));
    mirror(bus, slot, 10, object.movement_block_flags);
}

void MazeRoomManager::remove_object(BootBus& bus, std::size_t slot) {
    compact_object_record(bus, static_cast<std::uint8_t>((slot + 1) * 16));
}

void MazeRoomManager::clear_view_objects(BootBus& bus) {
    state_.active_object_count = 0;
    bus.write(0x0301, 0);
    for (unsigned slot = 0; slot < state_.objects.size(); ++slot) {
        state_.objects[slot] = {};
        for (unsigned byte = 0; byte < 16; ++byte)
            bus.write(static_cast<std::uint16_t>(0x0310 + 16 * slot + byte), 0);
    }
}

bool MazeRoomManager::advance_pickup(
    BootBus& bus, std::size_t slot, std::uint16_t entry,
    SpriteMotionManager& sprites, GameplayVitalsManager& vitals,
    std::uint8_t newly_pressed) {
    bool ammunition = true;
    std::uint8_t mask = 0;
    switch (entry) {
    case 0xA457: break;
    case 0xA4C6: ammunition = false; break;
    case 0xA4A0: mask = 1; break;
    case 0xA4A4: mask = 2; break;
    case 0xA4A8: mask = 4; break;
    case 0xA4AC: mask = 8; break;
    case 0xA4AF: mask = 0x10; break;
    case 0xA500: ammunition = false; mask = 1; break;
    case 0xA504: ammunition = false; mask = 2; break;
    case 0xA508: ammunition = false; mask = 4; break;
    case 0xA50C: ammunition = false; mask = 8; break;
    case 0xA50F: ammunition = false; mask = 0x10; break;
    default: return false;
    }
    auto& object = state_.objects[slot];
    if (mask != 0) {
        const auto collected = ammunition ? state_.collected_ammo_pickups :
            state_.collected_health_pickups;
        if ((collected & mask) != 0) {
            remove_object(bus, slot);
            return true;
        }
        object.work_0c = mask;
        mirror(bus, slot, 12, mask);
        object.type = ammunition ? 0xC4 : 0xCE;
        mirror(bus, slot, 0, object.type);
    }
    const auto table = ammunition ? 0xA46A : 0xA4D9;
    const auto handler = word(bus, static_cast<std::uint16_t>(
        table + static_cast<std::uint8_t>(object.stage << 1)));
    state_.indirect_handler = handler;
    bus.write(0x006D, static_cast<std::uint8_t>(handler));
    bus.write(0x006E, static_cast<std::uint8_t>(handler >> 8));
    switch (handler) {
    case 0xA470:
    case 0xA4DF:
        object.timer = 10;
        mirror(bus, slot, 11, 10);
        object.y = 0xAE;
        mirror(bus, slot, 1, object.y);
        object.x = 0x80;
        mirror(bus, slot, 2, object.x);
        prepare_object_palette(bus, handler == 0xA470 ? 6 : 0);
        return initialize_object_visual(bus, slot);
    case 0xA478:
        object.timer = static_cast<std::uint8_t>(object.timer - 1);
        mirror(bus, slot, 11, object.timer);
        if (object.timer == 0) {
            object.stage = static_cast<std::uint8_t>(object.stage + 1);
            mirror(bus, slot, 8, object.stage);
        }
        return true;
    case 0xA483:
    case 0xA4E7:
        if ((newly_pressed & 1) != 0) {
            auto& collected = handler == 0xA483 ? state_.collected_ammo_pickups :
                state_.collected_health_pickups;
            collected = static_cast<std::uint8_t>(collected | object.work_0c);
            bus.write(handler == 0xA483 ? 0x051B : 0x051D, collected);
            remove_object(bus, slot);
            if (handler == 0xA483)
                sprites.clamp_maze_ammo(bus); // Writes low, then high.
            else
                vitals.restore_maze_health_low(bus); // No high-byte write.
        }
        return true;
    default: return false;
    }
}

bool MazeRoomManager::advance_trap_wall(
    BootBus& bus, std::size_t slot, AudioSequenceManager& audio) {
    auto& object = state_.objects[slot];
    bool restoring=false;
    if(wall_memory_enabled(bus) && object.stage>0 && object.stage<4) {
        const auto pose=current_wall_pose(bus);
        if(pose && state_.destroyed_walls.contains(*pose)) {
            object.type|=0xc0;object.x=0x40;object.y=0x2f;object.stage=6;object.timer=0xff;
            object.action_flags&=0x1f;object.movement_block_flags&=0x1f;
            for(unsigned field:{0u,1u,2u,8u,9u,10u,11u})mirror(bus,slot,field,object.encode()[field]);
            state_.painted_breach.reset();restoring=true;
        }
    }
    std::uint8_t cpu_x = static_cast<std::uint8_t>(object.stage << 1);
    const auto handler = word(bus, static_cast<std::uint16_t>(0xA284 + cpu_x));
    state_.indirect_handler = handler;
    bus.write(0x006D, static_cast<std::uint8_t>(handler));
    bus.write(0x006E, static_cast<std::uint8_t>(handler >> 8));
    const auto set = [&](std::uint8_t& field, unsigned offset, std::uint8_t value) {
        field = value;
        mirror(bus, slot, offset, value);
    };
    const auto next_stage = [&] {
        set(object.stage, 8, static_cast<std::uint8_t>(object.stage + 1));
    };
    const auto increment_timer = [&] {
        set(object.timer, 11, static_cast<std::uint8_t>(object.timer + 1));
        return object.timer;
    };
    const auto decrement_timer = [&] {
        set(object.timer, 11, static_cast<std::uint8_t>(object.timer - 1));
        return object.timer;
    };
    const auto ppu = [&](unsigned index, std::uint8_t value) {
        state_.ppu_work_stream[index] = value;
        bus.write(static_cast<std::uint16_t>(0x054A + index), value);
    };
    const auto graphic = [&](std::uint8_t index) {
        return select_object_graphic(bus, slot, index, cpu_x);
    };
    switch (handler) {
    case 0xA294: { // Configure background wall, palette, and initial delay.
        bus.write(0x00FF, static_cast<std::uint8_t>((bus.read(0x00FF) & 0xFB) | 2));
        set(object.y, 1, bus.read(0xA373));
        set(object.x, 2, 0xC0);
        set(object.timer, 11, 0x0F);
        prepare_object_palette(bus, state_.draw_palette_index);
        return initialize_object_visual(bus, slot);
    }
    case 0xA2AF:
        if (decrement_timer() == 0) {
            audio.queue_command(bus, 0x18, cpu_x);
            next_stage();
        }
        return true;
    case 0xA2BF: {
        const auto step = increment_timer();
        if (step >= 0x11) {
            set(object.timer, 11, 0);
            set(object.movement_block_flags, 10,
                static_cast<std::uint8_t>(object.movement_block_flags & 0x9F));
            set(object.action_flags, 9, static_cast<std::uint8_t>(object.action_flags | 0x20));
            next_stage();
        } else {
            // Keep both intermediate ROL stores and the final address-add
            // stores from $A2CA-$A2E2, in original order.
            ppu(0, 0);
            ppu(0, static_cast<std::uint8_t>(step >> 4));
            ppu(0, static_cast<std::uint8_t>(step >> 3));
            const unsigned low = static_cast<std::uint8_t>(step << 5) + 0xA4u;
            ppu(1, static_cast<std::uint8_t>(low));
            ppu(0, static_cast<std::uint8_t>(0x28 + (step >> 3) + (low >> 8)));
            ppu(2, 0x58);
            ppu(3, 3);
            ppu(4, 0xFF);
            state_.stage = 1;
            bus.write(0x0502, 1);
        }
        return true;
    }
    case 0xA311:
        if ((object.action_flags & 0x80) != 0) {
            set(object.action_flags, 9, static_cast<std::uint8_t>(object.action_flags & 0x1F));
            set(object.movement_block_flags, 10,
                static_cast<std::uint8_t>(object.movement_block_flags | 0xE0));
            set(object.type, 0, static_cast<std::uint8_t>(object.type | 0xC0));
            audio.queue_command(bus, 0x24, cpu_x);
            next_stage();
        }
        return true;
    case 0xA328: {
        const auto step = increment_timer();
        if (step >= 0x50) {
            set(object.timer, 11, 0x40);
            ppu(2, 0);
            audio.queue_command(bus, 0x45, cpu_x);
            next_stage();
            return true;
        }
        const auto half = static_cast<std::uint8_t>(step >> 1);
        if ((step & 1) == 0 || half < 0x18)
            set(object.x, 2, static_cast<std::uint8_t>(object.x - 1));
        unsigned y = bus.read(static_cast<std::uint16_t>(0xA373 + half));
        if ((step & 1) != 0)
            y = (y + bus.read(static_cast<std::uint16_t>(0xA374 + half)) + 1) >> 1;
        set(object.y, 1, static_cast<std::uint8_t>(y));
        return graphic(bus.read(static_cast<std::uint16_t>(0xA369 + (half >> 2))));
    }
    case 0xA39C:
        if (decrement_timer() == 0) {
            set(object.y, 1, 0x2F);
            set(object.x, 2, 0x40);
            if (!graphic(3))
                return false;
            audio.queue_command(bus, 0x25, cpu_x);
            next_stage();
        }
        return true;
    case 0xA3B8:
        if (object.timer == 0xFF) {
            set(object.movement_block_flags, 10,
                static_cast<std::uint8_t>(object.movement_block_flags & 0x1F));
            if (!graphic(0x0B))
                return false;
            next_stage();
            if(wall_memory_enabled(bus)) {
                const auto pose=current_wall_pose(bus);
                if(pose && !state_.destroyed_walls.contains(*pose)) {
                    if(!state_.destroyed_walls.remember(*pose))return false;
                    if(!restoring)state_.painted_breach=*pose;
                }
            }
        } else {
            const auto offset = static_cast<std::uint8_t>(object.timer << 2);
            ppu(1, bus.read(static_cast<std::uint16_t>(0xA40F + offset)));
            ppu(0, bus.read(static_cast<std::uint16_t>(0xA410 + offset)));
            ppu(2, bus.read(static_cast<std::uint16_t>(0xA411 + offset)));
            set(object.timer, 11, bus.read(static_cast<std::uint16_t>(0xA412 + offset)));
            state_.stage = 2;
            bus.write(0x0502, 2);
            set(object.work_0c, 12, static_cast<std::uint8_t>(object.work_0c + 1));
            if (!graphic(bus.read(static_cast<std::uint16_t>(0xA3FB + object.work_0c))))
                return false;
        }
        return true;
    case 0xA40E:
        return true;
    default:
        return false;
    }
}

bool MazeRoomManager::advance_spawn_controller(
    BootBus& bus, std::size_t slot, AudioSequenceManager& audio, SpriteMotionManager& sprites) {
    auto& object = state_.objects[slot];
    const auto index = static_cast<std::uint8_t>(object.stage << 1);
    const auto handler = word(bus, static_cast<std::uint16_t>(0xB0EC + index));
    state_.indirect_handler = handler;
    bus.write(0x006D, static_cast<std::uint8_t>(handler));
    bus.write(0x006E, static_cast<std::uint8_t>(handler >> 8));
    if (handler == 0xB0F2) {
        object.timer = 0x14; mirror(bus, slot, 11, object.timer);
        state_.ppu_upload_stub.stream = 0xB112;
        bus.write(0x0523, 0x12); bus.write(0x0524, 0xB1);
        state_.stage = 4; bus.write(0x0502, 4);
        prepare_object_palette(bus, state_.draw_palette_index);
        load_object_action_flags(bus, slot);
        ++object.stage; mirror(bus, slot, 8, object.stage);
        return true;
    }
    if (handler == 0xB12E) {
        --object.timer; mirror(bus, slot, 11, object.timer);
        if (object.timer == 0) {
            object.movement_block_flags &= 0x1F;
            mirror(bus, slot, 10, object.movement_block_flags);
            ++object.stage; mirror(bus, slot, 8, object.stage);
        }
    } else if (handler != 0xB143) return false;
    bool carry = false;
    if (next_scene_random(bus, sprites, carry) >= 0x20 || state_.active_object_count >= 2)
        return true;
    auto count = static_cast<std::uint8_t>(next_scene_random(bus, sprites, carry) & 7);
    if (count < 3 || count >= 6) count = 4;
    state_.event_cell_list = static_cast<std::uint16_t>((state_.event_cell_list & 0xFF00) | count);
    bus.write(0x0060, count);
    state_.event_cell_list = static_cast<std::uint16_t>(0x0100 | count);
    bus.write(0x0061, 1);
    std::uint8_t parameter = 0;
    if ((state_.route_gate_a | state_.view_overlay_gate_0a) != 0) {
        const auto random = next_scene_random(bus, sprites, carry);
        parameter = static_cast<std::uint8_t>((random & 0x2A) + 1 + (carry ? 1 : 0));
    }
    state_.event_facing_list = static_cast<std::uint16_t>((state_.event_facing_list & 0xFF00) | parameter);
    bus.write(0x0062, parameter);
    std::uint8_t cpu_x = 0;
    while (static_cast<std::uint8_t>(state_.event_cell_list) != 0) {
        const auto child = state_.active_object_count;
        append_room_event_object(bus, 0xD7);
        cpu_x = static_cast<std::uint8_t>((child + 1) << 4);
        bool found = false;
        // With the shipped $C2A3 stream and nonzero $85 phase, the RNG
        // pair repeats within 8160 steps after normalization. Preview
        // rejects a nonterminating/altered stream before production writes.
        for (unsigned attempt = 0; attempt < 8192; ++attempt) {
            state_.spawn_saved_cpu_x = cpu_x; bus.write(0x0086, cpu_x);
            const auto random = next_scene_random(bus, sprites, carry);
            const auto value = static_cast<std::uint8_t>(random + state_.view_bank_program[10] + (carry ? 1 : 0));
            if (value < 0x20 || value >= 0xE0) continue;
            state_.objects[child].x = static_cast<std::uint8_t>((value & 0xF0) | 4);
            mirror(bus, child, 2, state_.objects[child].x);
            found = true; break;
        }
        if (!found) return false;
        const auto sequence = static_cast<std::uint8_t>(state_.event_cell_list >> 8);
        state_.objects[child].timer = sequence; mirror(bus, child, 11, sequence);
        state_.event_cell_list = static_cast<std::uint16_t>(
            (static_cast<std::uint8_t>(sequence+1) << 8) | static_cast<std::uint8_t>(state_.event_cell_list));
        bus.write(0x0061, static_cast<std::uint8_t>(sequence+1));
        state_.objects[child].work_0c = parameter; mirror(bus, child, 12, parameter);
        const auto remaining = static_cast<std::uint8_t>(state_.event_cell_list - 1);
        state_.event_cell_list = static_cast<std::uint16_t>((state_.event_cell_list & 0xFF00) | remaining);
        bus.write(0x0060, remaining);
    }
    audio.queue_command(bus, 0x26, cpu_x);
    return true;
}

bool MazeRoomManager::advance_timed_effect(BootBus& bus, std::size_t slot, AudioSequenceManager& audio) {
    auto& object = state_.objects[slot];
    std::uint8_t cpu_x = static_cast<std::uint8_t>(object.stage << 1);
    const auto handler = word(bus, static_cast<std::uint16_t>(0xB1C5 + cpu_x));
    state_.indirect_handler = handler;
    bus.write(0x006D, static_cast<std::uint8_t>(handler));
    bus.write(0x006E, static_cast<std::uint8_t>(handler >> 8));
    const auto timer = [&](std::uint8_t value) { object.timer = value; mirror(bus, slot, 11, value); };
    const auto next = [&] { ++object.stage; mirror(bus, slot, 8, object.stage); };
    switch (handler) {
    case 0xB1CD:
        timer(static_cast<std::uint8_t>(object.timer-1));
        if (object.timer != 0) return true;
        if ((state_.route_gate_a | state_.view_overlay_gate_0a) == 0) {
            object.type &= 0x7F; mirror(bus, slot, 0, object.type);
        }
        object.y = 0x30; mirror(bus, slot, 1, object.y);
        return initialize_object_visual(bus, slot);
    case 0xB1ED:
        timer(static_cast<std::uint8_t>(object.timer+1));
        if (object.timer < 8) return select_object_graphic(bus, slot, object.timer, cpu_x);
        timer(object.work_0c);
        if (state_.active_object_count < 15) {
            const auto child = state_.active_object_count;
            append_room_event_object(bus, 0xD9);
            state_.objects[child].timer = static_cast<std::uint8_t>(object.timer + 8);
            mirror(bus, child, 11, state_.objects[child].timer);
            state_.objects[child].x = object.x; mirror(bus, child, 2, object.x);
        }
        next(); return true;
    case 0xB225:
        if ((object.type & 0x80) == 0) return true;
        timer(static_cast<std::uint8_t>(object.timer-1));
        if (object.timer == 0) {
            timer(8); next(); audio.queue_command(bus, 0x27, cpu_x);
            return true;
        }
        object.graphic_index = object.graphic_index == 8 ? 7 : 8;
        mirror(bus, slot, 5, object.graphic_index);
        return select_object_graphic(bus, slot, object.graphic_index, cpu_x);
    case 0xB250:
        timer(static_cast<std::uint8_t>(object.timer-1));
        cpu_x = object.timer;
        object.y = bus.read(static_cast<std::uint16_t>(0xB266 + cpu_x));
        mirror(bus, slot, 1, object.y);
        if (cpu_x == 0) { remove_object(bus, slot); return true; }
        return select_object_graphic(bus, slot, cpu_x, cpu_x);
    default: return false;
    }
}

bool MazeRoomManager::advance_effect_child(BootBus& bus, std::size_t slot) {
    auto& object = state_.objects[slot];
    std::uint8_t cpu_x = 0;
    if (object.stage == 0) {
        object.stage = 1; mirror(bus, slot, 8, 1);
        if ((state_.route_gate_a | state_.view_overlay_gate_0a) == 0) {
            object.type &= 0x7F; mirror(bus, slot, 0, object.type);
        }
        object.y = 0xA3; mirror(bus, slot, 1, object.y);
        return select_object_graphic(bus, slot, 1, cpu_x);
    }
    --object.timer; mirror(bus, slot, 11, object.timer);
    if (object.timer == 0) { remove_object(bus, slot); return true; }
    return select_object_graphic(bus, slot, static_cast<std::uint8_t>(object.timer & 1), cpu_x);
}

bool MazeRoomManager::advance_recurring_damage(BootBus& bus, std::size_t slot, GameplayVitalsManager& vitals) {
    auto& object = state_.objects[slot];
    std::uint8_t cpu_x = static_cast<std::uint8_t>(object.stage << 1);
    const auto handler = word(bus, static_cast<std::uint16_t>(0xB281 + cpu_x));
    state_.indirect_handler = handler;
    bus.write(0x006D, static_cast<std::uint8_t>(handler));
    bus.write(0x006E, static_cast<std::uint8_t>(handler >> 8));
    const auto increment_timer = [&] { ++object.timer; mirror(bus, slot, 11, object.timer); };
    const auto damage = [&](std::uint8_t amount) {
        state_.event_cell_key = amount; bus.write(0x006A, amount);
        vitals.damage_maze_health(bus, amount);
    };
    if (handler == 0xB287) {
        object.timer = 0xFF; mirror(bus, slot, 11, object.timer);
        damage(0x0D); load_object_action_flags(bus, slot);
        ++object.stage; mirror(bus, slot, 8, object.stage);
        return true;
    }
    if (handler == 0xB298) {
        increment_timer();
        if (object.timer == 0) return true;
        if (object.timer >= 0x0A) {
            object.movement_block_flags = 0; mirror(bus, slot, 10, 0);
            ++object.stage; mirror(bus, slot, 8, object.stage);
        }
    } else if (handler != 0xB2AD) return false;
    increment_timer();
    if ((object.timer & 0x0F) == 0) damage(7);
    advance_enemy_flash(bus, cpu_x);
    return true;
}

void MazeRoomManager::advance_grenade_reward(BootBus& bus, std::size_t slot) {
    // $AF7E is shared by both enemy families and the supply activation.
    if (state_.remaining_grenade_charges < 3) {
        ++state_.remaining_grenade_charges;
        bus.write(0x051F, state_.remaining_grenade_charges);
        prepare_grenade_display_slot(bus);
    }
    ++state_.objects[slot].stage;
    mirror(bus, slot, 8, state_.objects[slot].stage);
}

void MazeRoomManager::queue_indicator_stream(BootBus& bus, std::uint16_t stream) {
    // $A048/$A07E/$A099/$A0C0 queue an uploader job, without parsing it.
    state_.stage = 4; bus.write(0x0502, 4);
    state_.ppu_upload_stub.stream = stream;
    bus.write(0x0523, static_cast<std::uint8_t>(stream));
    bus.write(0x0524, static_cast<std::uint8_t>(stream >> 8));
}

bool MazeRoomManager::advance_supply_activation(
    BootBus& bus, std::size_t slot, AudioSequenceManager& audio,
    SpriteMotionManager& sprites, GameplayVitalsManager& vitals, std::uint8_t newly_pressed) {
    auto& object = state_.objects[slot];
    const auto index = static_cast<std::uint8_t>(object.stage << 1);
    const auto handler = word(bus, static_cast<std::uint16_t>(0xB305 + index));
    state_.indirect_handler = handler;
    bus.write(0x006D, static_cast<std::uint8_t>(handler));
    bus.write(0x006E, static_cast<std::uint8_t>(handler >> 8));
    const auto next = [&] { ++object.stage; mirror(bus, slot, 8, object.stage); };
    switch (handler) {
    case 0xB315:
        if (state_.route_gate_a != 0) { remove_object(bus, slot); return true; }
        object.timer = 10; mirror(bus, slot, 11, 10);
        object.y = 0xAE; mirror(bus, slot, 1, object.y);
        object.x = 0x80; mirror(bus, slot, 2, object.x);
        prepare_object_palette(bus, 5);
        return initialize_object_visual(bus, slot);
    case 0xA478:
        --object.timer; mirror(bus, slot, 11, object.timer);
        if (object.timer == 0) next();
        return true;
    case 0xB325:
        if ((newly_pressed & 1) == 0) return true;
        state_.route_gate_a = 1; bus.write(0x0508, 1);
        sprites.restore_maze_supply_ammo(bus, audio, index);
        vitals.restore_maze_health_low(bus);
        object.type &= 0x7F; mirror(bus, slot, 0, object.type);
        queue_indicator_stream(bus, 0xA0D0);
        next(); return true;
    case 0xB34D:
        state_.draw_work[12] = 0x0F; bus.write(0x0532, 0x0F);
        state_.draw_work[13] = 0; bus.write(0x0533, 0);
        state_.draw_work[14] = 0x10; bus.write(0x0534, 0x10);
        state_.stage = 5; bus.write(0x0502, 5);
        next(); return true;
    case 0xAF7E:
        advance_grenade_reward(bus, slot); return true;
    case 0xB364:
        queue_indicator_stream(bus, 0xA0A9);
        remove_object(bus, slot); return true;
    default: return false;
    }
}

bool MazeRoomManager::advance_blinking_indicator(BootBus& bus, std::size_t slot, std::uint16_t entry) {
    auto& object = state_.objects[slot];
    if (object.stage == 0) {
        if (entry == 0xAEA4) {
            if (state_.stage != 0) return true;
            state_.stage = 5; bus.write(0x0502, 5);
        }
        object.x = entry == 0xAE72 ? 0xC0 : 0xD0;
        mirror(bus, slot, 2, object.x);
        object.y = 0xC7; mirror(bus, slot, 1, object.y);
        if (entry == 0xAEA4) prepare_object_palette(bus, 0x0E);
        return initialize_object_visual(bus, slot);
    }
    // All nonzero stage bytes share $AE86, with wrapping timer and no
    // new image selection. Timer bit $10 only hides/restores the sprite Y.
    ++object.timer; mirror(bus, slot, 11, object.timer);
    object.y = (object.timer & 0x10) != 0 ? 0xF0 : 0xC7;
    mirror(bus, slot, 1, object.y);
    return true;
}

bool MazeRoomManager::advance_periodic_hazard(
    BootBus& bus, std::size_t slot, std::uint16_t entry, GameplayVitalsManager& vitals) {
    auto& object = state_.objects[slot];
    // Types 7/8/9 and B/C/D retain the threat from an enemy behind/to the
    // side of the current view (families 6 and A respectively). Turning maps
    // them back to a visible enemy through $8B69 without resetting its HP.
    // They are not the emitter/beam trap family at types $16-$19.
    const auto set_timer = [&](std::uint8_t value) {
        object.timer = value; mirror(bus, slot, 11, value);
    };
    const auto damage = [&](std::uint8_t amount) {
        state_.event_cell_key = amount; bus.write(0x006A, amount);
        vitals.damage_maze_health(bus, amount);
    };
    if (object.stage == 0) {
        if (entry == 0xA9AB) {
            set_timer(0x3C);
        } else {
            const std::uint8_t expected_movement = entry == 0xA9D9 ? 2 : 1;
            if (state_.movement_kind == expected_movement) {
                set_timer(expected_movement);
            } else {
                damage(10);
                set_timer(0xFF);
            }
        }
        load_object_action_flags(bus, slot); // No graphic selection here.
        ++object.stage; mirror(bus, slot, 8, object.stage);
        return true;
    }
    // All nonzero stage values take the shared $A9C3 body.
    set_timer(static_cast<std::uint8_t>(object.timer + 1));
    if (object.timer == 0) {
        set_timer(0x80);
        damage(15);
        append_room_event_object(bus, 0x53); // $B402 leaves other child bytes intact.
    }
    return true;
}

bool MazeRoomManager::advance_route_gate_interaction(
    BootBus& bus, std::size_t slot, std::uint16_t entry, std::uint8_t newly_pressed) {
    auto& object = state_.objects[slot];
    auto& gate = entry == 0xAC6A ? state_.view_overlay_gate_0a : state_.route_gate_c;
    const std::uint16_t gate_address = entry == 0xAC6A ? 0x050A : 0x050C;
    if (object.stage == 0) {
        if ((state_.route_gate_a | gate) != 0) { remove_object(bus, slot); return true; }
        object.timer = 10; mirror(bus, slot, 11, 10);
        object.y = 0xAE; mirror(bus, slot, 1, object.y);
        object.x = 0x80; mirror(bus, slot, 2, object.x);
        return initialize_object_visual(bus, slot);
    }
    if (object.stage == 1) {
        --object.timer; mirror(bus, slot, 11, object.timer);
        if (object.timer == 0) { ++object.stage; mirror(bus, slot, 8, object.stage); }
        return true;
    }
    // The ROM uses LSR/BNE, not a table or modulo stage: every value >=2
    // reaches this input gate, including high-bit stage values.
    if ((newly_pressed & 1) != 0) {
        ++gate; bus.write(gate_address, gate); // Preserve $FF -> $00, not a bool assignment.
        queue_indicator_stream(bus, entry == 0xAC6A ? 0xA08E : 0xA058);
        remove_object(bus, slot);
    }
    return true;
}

bool MazeRoomManager::advance_text_interaction(
    BootBus& bus, std::size_t slot, std::uint8_t newly_pressed, std::uint8_t chr_bank_one_shadow) {
    auto& object = state_.objects[slot];
    const auto index = static_cast<std::uint8_t>(object.stage << 1);
    const auto handler = word(bus, static_cast<std::uint16_t>(0xACD1 + index));
    state_.indirect_handler = handler;
    bus.write(0x006D, static_cast<std::uint8_t>(handler));
    bus.write(0x006E, static_cast<std::uint8_t>(handler >> 8));
    const auto next = [&] { ++object.stage; mirror(bus, slot, 8, object.stage); };
    const auto blank = [&] { set_ppu_mask(bus, static_cast<std::uint8_t>(bus.read(0x00FE)&0xE7)); };
    switch (handler) {
    case 0xACDF:
        if (state_.route_gate_b != 0) { remove_object(bus, slot); return true; }
        object.timer = 10; mirror(bus, slot, 11, 10);
        object.y = 0xAE; mirror(bus, slot, 1, object.y);
        object.x = 0x80; mirror(bus, slot, 2, object.x);
        return initialize_object_visual(bus, slot);
    case 0xA478:
        --object.timer; mirror(bus, slot, 11, object.timer);
        if (object.timer == 0) next();
        return true;
    case 0xACED:
        if ((newly_pressed&1) == 0) return true;
        object.type &= 0x7F; mirror(bus, slot, 0, object.type);
        object.movement_block_flags |= 0xE0; mirror(bus, slot, 10, object.movement_block_flags);
        blank(); next(); return true;
    case 0xAD05:
        blank();
        bus.write(0x00FF, 0x33); // Shadow only: the inline uploader applies it later.
        write_mmc1_chr_bank_one(bus, 0x0D); // Temporary physical bank, without changing $FA.
        state_.stage = 7; bus.write(0x0502, 7);
        next();
        bus.read(0x2002); bus.write(0x2006, 0x28); bus.write(0x2006, 0);
        for (unsigned i = 0; i < 1024; ++i) bus.write(0x2007, 0xFF);
        return upload_object_resource(bus, 0xAD36);
    case 0xAE25:
        if ((newly_pressed&2) != 0) { blank(); next(); return true; }
        for (int index = 4; index >= 0; --index) {
            state_.ppu_work_stream[index] = bus.read(static_cast<std::uint16_t>(0xAE50+index));
            bus.write(static_cast<std::uint16_t>(0x054A+index), state_.ppu_work_stream[index]);
        }
        ++object.timer; mirror(bus, slot, 11, object.timer);
        if ((object.timer&0x40) != 0) {
            state_.ppu_work_stream[3] = 0x81; bus.write(0x054D, 0x81);
        }
        state_.stage = 1; bus.write(0x0502, 1);
        return true;
    case 0xAE55:
        blank();
        bus.write(0x00FF, static_cast<std::uint8_t>(bus.read(0x00FF)&0xFC));
        write_mmc1_chr_bank_one(bus, chr_bank_one_shadow);
        ++state_.route_gate_b; bus.write(0x050B, state_.route_gate_b);
        queue_indicator_stream(bus, 0xA073);
        next(); return true;
    case 0xAE6A:
        state_.stage = 6; bus.write(0x0502, 6);
        remove_object(bus, slot); return true;
    default: return false;
    }
}

bool MazeRoomManager::apply_visual_event_destination(BootBus& bus) {
    if(bus.maze_scenario()) {
        if(!apply_scenario_arrival(bus,true))return true; // No fall portal in this authored cell.
        reload_room_descriptor(bus);return true;
    }
    const unsigned index = state_.selector & 0x7F;
    const auto fallback=MazeTransitionCatalog::stock_fall(index);
    const auto* catalog=bus.maze_transitions();
    const auto* decision=catalog ? catalog->fall(state_.selector) : fallback ? &*fallback : nullptr;
    if(!decision || (!catalog && word(bus,static_cast<std::uint16_t>(0xa721+2*index))!=decision->compatibility_handler))return false;
    const auto& transition=decision->transition;
    const auto arrival=transition.arrive(state_.selector,{state_.grid_x,state_.grid_y,static_cast<MazeFacing>(state_.facing)});
    state_.indirect_handler = decision->compatibility_handler;
    bus.write(0x006D, static_cast<std::uint8_t>(state_.indirect_handler));
    bus.write(0x006E, static_cast<std::uint8_t>(state_.indirect_handler >> 8));
    for(unsigned step=0;step<transition.room_steps;++step) {
        state_.selector=transition.room.apply(state_.selector);bus.write(0x0501,state_.selector);
    }
    if(transition.x.changes()){state_.grid_x=arrival.pose.x;bus.write(0x0518,state_.grid_x);}
    if(transition.y.changes()){state_.grid_y=arrival.pose.y;bus.write(0x0519,state_.grid_y);}
    if(transition.reload_descriptor)reload_room_descriptor(bus);
    return true;
}

bool MazeRoomManager::advance_visual_event(
    BootBus& bus, std::size_t slot, std::uint16_t entry, AudioSequenceManager& audio, MazeViewServices* views) {
    auto& object = state_.objects[slot];
    if (entry == 0xB36A) {
        for (int index = 6; index >= 0; --index)
            if (state_.movement_history[index] != bus.read(static_cast<std::uint16_t>(0xB382+index))) {
                remove_object(bus, slot); return true;
            }
        object.type = 0x45; mirror(bus, slot, 0, object.type);
        entry = 0xA526;
    }
    const auto index = static_cast<std::uint8_t>(object.stage << 1);
    const auto handler = word(bus, static_cast<std::uint16_t>((entry == 0xA7D9 ? 0xA7EC : 0xA539)+index));
    state_.indirect_handler = handler;
    bus.write(0x006D, static_cast<std::uint8_t>(handler));
    bus.write(0x006E, static_cast<std::uint8_t>(handler >> 8));
    const auto timer = [&](std::uint8_t value) { object.timer = value; mirror(bus, slot, 11, value); };
    const auto next = [&] { ++object.stage; mirror(bus, slot, 8, object.stage); };
    const auto packet = [&](unsigned offset, std::uint8_t value) {
        state_.ppu_work_stream[offset] = value; bus.write(static_cast<std::uint16_t>(0x054A+offset), value);
    };
    const auto request = [&](std::uint8_t value) { state_.stage = value; bus.write(0x0502, value); };
    const auto table_stream = [&](std::uint16_t table, std::uint8_t offset) {
        state_.ppu_upload_stub.stream = word(bus, static_cast<std::uint16_t>(table+offset));
        bus.write(0x0523, static_cast<std::uint8_t>(state_.ppu_upload_stub.stream));
        bus.write(0x0524, static_cast<std::uint8_t>(state_.ppu_upload_stub.stream >> 8));
        request(4);
    };
    const auto scroll = [&](std::uint8_t value) { state_.enemy_scroll_second = value; bus.write(0x00FC, value); };
    switch (handler) {
    case 0xA551:
        bus.gameplay_event(GameplayEvent::TrapFall);
        state_.split_ppu_address_high = 0x2B; bus.write(0x0080, 0x2B);
        audio.queue_command(bus, 0x1B, index);
        load_object_action_flags(bus, slot);
        [[fallthrough]];
    case 0xA55D: next(); return true;
    case 0xA560:
        if (object.timer == 8) { timer(0); next(); }
        else {
            const auto offset = static_cast<std::uint8_t>(object.timer << 1);
            timer(static_cast<std::uint8_t>(object.timer+1)); table_stream(0xA586, offset);
        }
        return true;
    case 0xA5BE:
        packet(0,0x28); packet(1,0); packet(2,0x60); packet(3,1); packet(4,0xFF);
        request(1); next(); return true;
    case 0xA5DF: {
        timer(static_cast<std::uint8_t>(object.timer+1));
        if (object.timer >= 0x18) { timer(0); next(); }
        else {
            const unsigned sum = unsigned(state_.ppu_work_stream[1])+0x20;
            packet(1,static_cast<std::uint8_t>(sum));
            packet(0,static_cast<std::uint8_t>(state_.ppu_work_stream[0]+(sum >> 8)));
            request(1);
        }
        return true;
    }
    case 0xA606:
        timer(static_cast<std::uint8_t>(object.timer+1));
        if (object.timer == 9) {
            timer(0); bus.write(0x00FF, static_cast<std::uint8_t>(bus.read(0x00FF)&0xFB)); next();
        } else table_stream(0xA633, static_cast<std::uint8_t>(static_cast<std::uint8_t>(object.timer-1) << 1));
        return true;
    case 0xA698:
        scroll(static_cast<std::uint8_t>(state_.enemy_scroll_second+object.work_0e));
        if (state_.enemy_scroll_second < 0xF0) {
            const unsigned sum = unsigned(object.work_0d)+0x40;
            object.work_0d = static_cast<std::uint8_t>(sum); mirror(bus, slot, 13, object.work_0d);
            const auto step = static_cast<std::uint8_t>(object.work_0e+(sum >> 8));
            object.work_0e = step >= 8 ? 7 : step; mirror(bus, slot, 14, object.work_0e);
        } else {
            bus.write(0x00FF, static_cast<std::uint8_t>(bus.read(0x00FF)|2));
            state_.split_ppu_address_high = 0x23; bus.write(0x0080, 0x23);
            scroll(0); timer(0); next();
        }
        return true;
    case 0xA6D3:
        if (state_.facing >= 4) return false;
        set_ppu_mask(bus, static_cast<std::uint8_t>(bus.read(0x00FE)&0xE7));
        request(5); reset_view_palette_work(bus); draw_facing_marker(bus); next(); return true;
    case 0xA78A: request(6); next(); return true;
    case 0xA792:
    case 0xA85C:
    case 0xA875:
        scroll(static_cast<std::uint8_t>(state_.enemy_scroll_second+8));
        if (state_.enemy_scroll_second >= 0xF0) {
            if (handler == 0xA792) scroll(0xEF);
            else {
                scroll(0);
                const auto control = bus.read(0x00FF);
                bus.write(0x00FF, handler == 0xA85C ? static_cast<std::uint8_t>(control&0xFD) :
                                                                    static_cast<std::uint8_t>(control|2));
            }
            next();
        }
        return true;
    case 0xA7A5:
        timer(static_cast<std::uint8_t>(object.timer+1));
        if (object.timer == 0x17) {
            bus.write(0x00FF, static_cast<std::uint8_t>(bus.read(0x00FF)&0xFD));
            scroll(0); remove_object(bus, slot);
        } else scroll(bus.read(static_cast<std::uint16_t>(0xA7C3+static_cast<std::uint8_t>(object.timer-1))));
        return true;
    case 0xA6E4:
    case 0xA80E: {
        if (views == nullptr) return false;
        next();
        if (handler == 0xA6E4) {
            if (!apply_visual_event_destination(bus)) return false;
        } else {
            ++state_.selector; bus.write(0x0501, state_.selector);
            reload_room_descriptor(bus);
        }
        if (state_.selector >= 18 || state_.facing >= 4) return false;
        if (!sample_map_view(bus)) return false;
        if (!views->rebuild(bus, *this, audio)) return false;
        if (handler == 0xA6E4) {
            if (!draw_grenade_charge_icons(bus)) return false;
            if (!upload_view_overlays(bus) || !upload_object_resource(bus, 0xA6F9)) return false;
        } else {
            if (!upload_object_resource(bus, 0xA820) || !upload_object_resource(bus, 0xA825)) return false;
            // $A838 recursively descends from eight, then uploads on return:
            // visible stream order is zero through eight, each via $0520.
            if (state_.ppu_upload_stub.call_opcode != 0x20 || state_.ppu_upload_stub.uploader != 0xC100 ||
                state_.ppu_upload_stub.return_opcode != 0x60) return false;
            for (unsigned stream = 0; stream <= 8; ++stream) {
                state_.ppu_upload_stub.stream = word(bus, static_cast<std::uint16_t>(0xA633+2*stream));
                bus.write(0x0523, static_cast<std::uint8_t>(state_.ppu_upload_stub.stream));
                bus.write(0x0524, static_cast<std::uint8_t>(state_.ppu_upload_stub.stream >> 8));
                if (!upload_object_resource(bus, 0x0523)) return false;
            }
            // $8475 starts at X=4: retain sprite zero, hide the other 63 Ys.
            state_.attack_setup_oam[0] = state_.attack_setup_oam[4] = 0xF0;
            bus.write(0x0204, 0xF0); bus.write(0x0208, 0xF0);
            state_.auxiliary_sprite.y = 0xF0; bus.write(0x020C, 0xF0);
            for (unsigned i = 0; i < 4; ++i) {
                state_.facing_marker_sprites[i].y = 0xF0;
                bus.write(static_cast<std::uint16_t>(0x0210+4*i), 0xF0);
            }
            for (unsigned i = 0; i < 56; ++i) {
                state_.view_sprites[i].y = 0xF0;
                bus.write(static_cast<std::uint16_t>(0x0220+4*i), 0xF0);
            }
            scroll(0);
        }
        restore_ppu_scroll(bus);
        return true;
    }
    default: return false;
    }
}

bool MazeRoomManager::advance_objects_unchecked(
    BootBus& bus, AudioSequenceManager& audio, SpriteMotionManager& sprites,
    GameplayVitalsManager& vitals, std::uint8_t newly_pressed, std::uint8_t chr_bank_one_shadow,
    MazeViewServices* views) {
    const auto load_count = [&] {
        state_.object_update_record = static_cast<std::uint8_t>(state_.active_object_count & 15);
        bus.write(0x0302, state_.object_update_record);
    };
    const auto decrement = [&] {
        --state_.object_update_record;
        bus.write(0x0302, state_.object_update_record);
    };
    const auto write_scratch_low = [&](std::uint8_t low) {
        state_.object_update_word = static_cast<std::uint16_t>(
            (state_.object_update_word & 0xFF00) | low);
        state_.object_update_word_written = true;
        bus.write(2, low);
    };
    load_count();
    if (state_.object_update_record == 0)
        return true;
    while (state_.object_update_record != 0) {
        const auto slot = std::size_t(state_.object_update_record - 1);
        const auto offset = static_cast<std::uint8_t>(state_.object_update_record << 4);
        state_.object_cursor = static_cast<std::uint16_t>(0x0300 | offset);
        bus.write(0, offset);
        bus.write(1, 3);
        state_.object_update_word = word(bus, static_cast<std::uint16_t>(
            0xB4DC + 2 * (state_.objects[slot].type & 0x3F)));
        state_.object_update_word_written = true;
        bus.write(2, static_cast<std::uint8_t>(state_.object_update_word));
        bus.write(3, static_cast<std::uint8_t>(state_.object_update_word >> 8));
        if (state_.object_update_word == 0xA526 || state_.object_update_word == 0xA7D9 ||
            state_.object_update_word == 0xB36A) {
            if (!advance_visual_event(bus, slot, state_.object_update_word, audio, views)) return false;
        } else if (state_.object_update_word == 0xAA01 || state_.object_update_word == 0xAC33 ||
            state_.object_update_word == 0xAC55) {
            if (!advance_multi_stage_opponent(bus, slot, state_.object_update_word, audio, sprites, vitals))
                return false;
        } else if (state_.object_update_word == 0xA88E) {
            if (!advance_diving_enemy(bus, slot, audio, sprites, vitals)) return false;
        } else if (state_.object_update_word == 0xA177) {
            if (!advance_throwing_enemy(bus, slot, sprites, vitals))
                return false;
        } else if (state_.object_update_word == 0xA242) {
            if (!advance_descending_hazard(bus, slot, audio, vitals))
                return false;
        } else if (state_.object_update_word == 0xB08D) {
            if (!advance_hazard_impact(bus, slot, vitals))
                return false;
        } else if (state_.object_update_word == 0xA271) {
            if (!advance_trap_wall(bus, slot, audio))
                return false;
        } else if (state_.object_update_word == 0xAEC5) {
            if (!advance_enemy_object(bus, slot, audio, sprites, vitals))
                return false;
        } else if (state_.object_update_word == 0xB03F) {
            if (!advance_enemy_projectile(bus, slot, vitals))
                return false;
        } else if (state_.object_update_word == 0xB0D9) {
            if (!advance_spawn_controller(bus, slot, audio, sprites)) return false;
        } else if (state_.object_update_word == 0xB1B2) {
            if (!advance_timed_effect(bus, slot, audio)) return false;
        } else if (state_.object_update_word == 0xB2BE) {
            if (!advance_effect_child(bus, slot)) return false;
        } else if (state_.object_update_word == 0xB26E) {
            if (!advance_recurring_damage(bus, slot, vitals)) return false;
        } else if (state_.object_update_word == 0xB2F2) {
            if (!advance_supply_activation(bus, slot, audio, sprites, vitals, newly_pressed)) return false;
        } else if (state_.object_update_word == 0xAE72 || state_.object_update_word == 0xAE99 ||
                   state_.object_update_word == 0xAEA4) {
            if (!advance_blinking_indicator(bus, slot, state_.object_update_word)) return false;
        } else if (state_.object_update_word == 0xA9AB || state_.object_update_word == 0xA9D9 ||
                   state_.object_update_word == 0xA9F6) {
            if (!advance_periodic_hazard(bus, slot, state_.object_update_word, vitals)) return false;
        } else if (state_.object_update_word == 0xAC6A || state_.object_update_word == 0xAC94) {
            if (!advance_route_gate_interaction(bus, slot, state_.object_update_word, newly_pressed)) return false;
        } else if (state_.object_update_word == 0xACBE) {
            if (!advance_text_interaction(bus, slot, newly_pressed, chr_bank_one_shadow)) return false;
        } else if (state_.object_update_word == 0xB0C9) {
            auto& object = state_.objects[slot];
            if (object.stage == 0) {
                object.y = object.x = 0x80;
                mirror(bus, slot, 1, object.y);
                mirror(bus, slot, 2, object.x);
                if (!initialize_object_visual(bus, slot))
                    return false;
            }
        } else if (state_.object_update_word != 0xB536) {
            if (!advance_pickup(bus, slot, state_.object_update_word,
                    sprites, vitals, newly_pressed))
                return false;
        }
        decrement();
    }
    write_scratch_low(bus.read(0xC34D));
    load_count();
    while (state_.object_update_record != 0) {
        const auto slot = std::size_t(state_.object_update_record - 1);
        auto& object = state_.objects[slot];
        std::uint8_t oam = 0;
        if ((object.type & 0x80) != 0) {
            const auto cursor = static_cast<std::uint8_t>(state_.object_update_word);
            // No CLC between the second ASL and ADC at $B49F/$B4A0.
            const unsigned end = static_cast<std::uint8_t>(object.sprite_count << 2) +
                unsigned(cursor) + ((object.sprite_count & 0x40) != 0 ? 1u : 0u);
            if (end < 256) {
                oam = cursor;
                write_scratch_low(static_cast<std::uint8_t>(end));
            }
        }
        object.oam_offset = oam;
        mirror(bus, slot, 3, oam);
        decrement();
    }
    return true;
}

bool MazeRoomManager::advance_objects(
    BootBus& bus, AudioSequenceManager& audio, SpriteMotionManager& sprites,
    GameplayVitalsManager& vitals, std::uint8_t newly_pressed, std::uint8_t chr_bank_one_shadow,
    MazeViewServices* views) {
    if(bus.execution_contract()==ExecutionContract::ExclusiveUpdate)
        return advance_objects_unchecked(bus,audio,sprites,vitals,newly_pressed,chr_bank_one_shadow,views);
    detail::MazePreviewBus preview_bus(bus);
    auto preview = *this;
    auto preview_audio = audio;
    auto preview_sprites = sprites;
    auto preview_vitals = vitals;
    PreviewMazeViewServices preview_views;
    if (!preview.advance_objects_unchecked(preview_bus, preview_audio,
            preview_sprites, preview_vitals, newly_pressed, chr_bank_one_shadow, views ? &preview_views : nullptr))
        return false;
    return advance_objects_unchecked(bus, audio, sprites, vitals, newly_pressed, chr_bank_one_shadow, views);
}

bool MazeRoomManager::rebuild_view_graphics(BootBus& bus) {
    state_.painted_breach.reset();
    if (!supports_native_view_builder(bus) || !upload_view_background_template(bus)) return false;
    if (!upload_view_decoration_stream(bus)) return false;
    if (!upload_map_field_graphics(bus)) return false;
    if (!upload_view_edge_details(bus)) return false;
    return true;
}

} // namespace golgo13::decomp
