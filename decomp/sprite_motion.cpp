#include "sprite_motion.hpp"

#include "audio_sequence.hpp"
#include <algorithm>

namespace golgo13::decomp {
namespace {
namespace ram {
constexpr std::uint16_t sprite_oam = 0x0238;
constexpr std::uint16_t room_code = 0x0013;
constexpr std::uint16_t scene_step = 0x0030;
constexpr std::uint16_t work_31 = 0x0031;
constexpr std::uint16_t horizontal_side = 0x0032;
constexpr std::uint16_t scene_end_work_33 = 0x0033;
constexpr std::uint16_t scene_end_work_34 = 0x0034;
constexpr std::uint16_t scene_selector = 0x0036;
constexpr std::uint16_t animation_state = 0x0037;
constexpr std::uint16_t ammo_low = 0x003A;
constexpr std::uint16_t ammo_high = 0x003B;
constexpr std::uint16_t weapon_mode = 0x003C;
constexpr std::uint16_t random_index = 0x0108;
}

std::uint16_t address_of(unsigned index) {
    return static_cast<std::uint16_t>(ram::sprite_oam + 4 * index);
}

void mirror_sprite(BootBus& bus, unsigned index, const SpriteRecord& sprite) {
    const std::uint16_t base = address_of(index);
    bus.write(base, sprite.y);
    bus.write(base + 1, sprite.tile);
    bus.write(base + 2, sprite.attributes);
    bus.write(base + 3, sprite.x);
}

void select_room_code_zero_pose(BootBus& bus, SpriteMotionState& state,
                                std::uint8_t pose) {
    // $EAAA keeps only facing bit four before installing the requested pose.
    state.scene_selector &= 0x10;
    bus.write(ram::scene_selector, state.scene_selector); // $EAAE precedes ORA.
    state.scene_selector = static_cast<std::uint8_t>(state.scene_selector | pose);
    bus.write(ram::scene_selector, state.scene_selector);
}

void consume_room_round(BootBus& bus, SpriteMotionState& state) {
    const auto before=static_cast<std::uint16_t>(state.ammo_low | unsigned(state.ammo_high)<<8);
    if(const auto protected_value=bus.gameplay_rules().ammunition_debit(before)) {
        state.ammo_low=static_cast<std::uint8_t>(*protected_value);
        state.ammo_high=static_cast<std::uint8_t>(*protected_value>>8);
        bus.write(ram::ammo_low,state.ammo_low);bus.write(ram::ammo_high,state.ammo_high);return;
    }
    // $EEB7 with A=$FF. Preserve ADC/STA low before the conditional DEC
    // high, including both intermediate stores when the high byte clamps.
    const bool borrow = state.ammo_low == 0;
    --state.ammo_low;
    bus.write(ram::ammo_low, state.ammo_low);
    if (!borrow) return;
    --state.ammo_high;
    bus.write(ram::ammo_high, state.ammo_high);
    if ((state.ammo_high & 0x80) == 0) return;
    state.ammo_low = state.ammo_high = 0;
    bus.write(ram::ammo_low, 0);
    bus.write(ram::ammo_high, 0);
}


}

void SpriteMotionManager::mirror_scene_step(BootBus& bus) const {
    bus.write(ram::scene_step, state_.scene_step);
}

void SpriteMotionManager::import_legacy_state(BootBus& bus) {
    state_.room_code = bus.read(ram::room_code);
    state_.scene_step = bus.read(ram::scene_step);
    state_.work_31 = bus.read(ram::work_31);
    state_.horizontal_side = bus.read(ram::horizontal_side);
    state_.scene_end_work_33 = bus.read(ram::scene_end_work_33);
    state_.scene_end_work_34 = bus.read(ram::scene_end_work_34);
    state_.scene_selector = bus.read(ram::scene_selector);
    state_.animation_state = bus.read(ram::animation_state);
    state_.ammo_low = bus.read(ram::ammo_low);
    state_.ammo_high = bus.read(ram::ammo_high);
    state_.weapon_mode = bus.read(ram::weapon_mode);
    state_.random_index = bus.read(ram::random_index);
    for (unsigned index = 0; index < state_.sprites.size(); ++index) {
        const std::uint16_t base = address_of(index);
        SpriteRecord& sprite = state_.sprites[index];
        sprite.y = bus.read(base);
        sprite.tile = bus.read(base + 1);
        sprite.attributes = bus.read(base + 2);
        sprite.x = bus.read(base + 3);
    }
}

void SpriteMotionManager::export_legacy_state(BootBus& bus) const {
    bus.write(ram::room_code, state_.room_code);
    bus.write(ram::scene_step, state_.scene_step);
    bus.write(ram::work_31, state_.work_31);
    bus.write(ram::horizontal_side, state_.horizontal_side);
    bus.write(ram::scene_end_work_33, state_.scene_end_work_33);
    bus.write(ram::scene_end_work_34, state_.scene_end_work_34);
    bus.write(ram::scene_selector, state_.scene_selector);
    bus.write(ram::animation_state, state_.animation_state);
    bus.write(ram::ammo_low, state_.ammo_low);
    bus.write(ram::ammo_high, state_.ammo_high);
    bus.write(ram::weapon_mode, state_.weapon_mode);
    bus.write(ram::random_index, state_.random_index);
    for (unsigned index = 0; index < state_.sprites.size(); ++index)
        mirror_sprite(bus, index, state_.sprites[index]);
}

void SpriteMotionManager::set_initial_ammo(BootBus& bus, std::uint8_t amount) {
    state_.ammo_low = amount;
    bus.write(ram::ammo_low, amount);
}

void SpriteMotionManager::seed_protected_ammunition(BootBus& bus) {
    const auto rules=bus.gameplay_rules();
    if((state_.ammo_low | state_.ammo_high) || !rules.protects_ammunition())return;
    const unsigned value=rules.ammunition==CounterProtection::Infinite ? 400 : 1;
    state_.ammo_low=static_cast<std::uint8_t>(value);state_.ammo_high=static_cast<std::uint8_t>(value>>8);
    bus.write(ram::ammo_low,state_.ammo_low);bus.write(ram::ammo_high,state_.ammo_high);
}

void SpriteMotionManager::spend_room_round(BootBus& bus) {
    consume_room_round(bus, state_);
}

void SpriteMotionManager::add_maze_ammo_low(BootBus& bus) {
    // $8D5F increments only $3A; the 6502 does not carry into $3B here.
    state_.ammo_low = static_cast<std::uint8_t>(state_.ammo_low + 1);
    bus.write(ram::ammo_low, state_.ammo_low);
}

void SpriteMotionManager::clamp_maze_ammo(BootBus& bus) {
    // $8D69 writes the low byte first, then the high byte.
    state_.ammo_low = 0x90;
    state_.ammo_high = 1;
    bus.write(ram::ammo_low, state_.ammo_low);
    bus.write(ram::ammo_high, state_.ammo_high);
}

void SpriteMotionManager::spend_maze_round(BootBus& bus) {
    const auto before=static_cast<std::uint16_t>(state_.ammo_low | unsigned(state_.ammo_high)<<8);
    if(const auto protected_value=bus.gameplay_rules().ammunition_debit(before)) {
        state_.ammo_low=static_cast<std::uint8_t>(*protected_value);
        state_.ammo_high=static_cast<std::uint8_t>(*protected_value>>8);
        bus.write(ram::ammo_high,state_.ammo_high);bus.write(ram::ammo_low,state_.ammo_low);return;
    }
    if (state_.ammo_low == 0) {
        state_.ammo_high = static_cast<std::uint8_t>(state_.ammo_high - 1);
        bus.write(ram::ammo_high, state_.ammo_high);
    }
    state_.ammo_low = static_cast<std::uint8_t>(state_.ammo_low - 1);
    bus.write(ram::ammo_low, state_.ammo_low);
}

void SpriteMotionManager::add_maze_ammo_reward(BootBus& bus, std::uint8_t amount) {
    const unsigned sum = unsigned(state_.ammo_low) + amount;
    auto high = static_cast<std::uint8_t>(state_.ammo_high + (sum >> 8));
    auto low = static_cast<std::uint8_t>(sum);
    if (high > 1 || (high == 1 && low >= 0x90)) {
        high = 1;
        low = 0x90;
    }
    state_.ammo_high = high;
    state_.ammo_low = low;
    bus.write(ram::ammo_high, high); // $B46F high before low.
    bus.write(ram::ammo_low, low);
}

void SpriteMotionManager::restore_maze_supply_ammo(
    BootBus& bus, AudioSequenceManager& audio, std::uint8_t incoming_cpu_x) {
    state_.ammo_high = 1;
    bus.write(ram::ammo_high, state_.ammo_high);
    audio.queue_command(bus, 1, incoming_cpu_x);
    state_.ammo_low = 0x90;
    bus.write(ram::ammo_low, state_.ammo_low);
}

std::uint8_t SpriteMotionManager::next_maze_random_value(BootBus& bus, bool& carry) {
    state_.random_index = static_cast<std::uint8_t>(state_.random_index + 1);
    bus.write(ram::random_index, state_.random_index);
    carry = state_.random_index <= 0x1F;
    if (!carry) {
        state_.random_index = 0;
        bus.write(ram::random_index, 0);
    }
    return bus.read(static_cast<std::uint16_t>(0xC2B9 + state_.random_index));
}

void SpriteMotionManager::halve_ammo_for_retry(
    BootBus& bus, std::uint8_t pending_room) {
    // $E866-$E880: LSR high byte then ROR low byte; the high-byte carry
    // becomes low-byte bit seven before the minimum-ammo rule.
    const std::uint8_t carry = state_.ammo_high & 1;
    state_.ammo_high = 0;
    bus.write(ram::ammo_high, 0);
    state_.ammo_low = static_cast<std::uint8_t>(
        (state_.ammo_low >> 1) | (carry << 7));
    bus.write(ram::ammo_low, state_.ammo_low);
    if (state_.ammo_low < 10 && pending_room != 0x77) {
        state_.ammo_low = 10;
        bus.write(ram::ammo_low, 10);
    }
}

std::uint8_t SpriteMotionManager::next_random_value(BootBus& bus) {
    state_.random_index = static_cast<std::uint8_t>(state_.random_index + 1);
    // $C2A3 stores the INC result before normalizing an out-of-range cursor.
    // Retain both writes at wrap, just as the carry-aware maze entry does.
    bus.write(ram::random_index, state_.random_index);
    if (state_.random_index > 0x1F) {
        state_.random_index = 0;
        bus.write(ram::random_index, state_.random_index);
    }
    return bus.read(static_cast<std::uint16_t>(0xC2B9 + state_.random_index));
}

std::uint8_t SpriteMotionManager::next_random_value(BootBus& bus, bool& carry) {
    return next_maze_random_value(bus, carry);
}

void SpriteMotionManager::restore_pan_zoom_ammunition(BootBus& bus, std::uint16_t amount) {
    set_ammunition(bus,amount);
}
void SpriteMotionManager::set_ammunition(BootBus& bus,std::uint16_t amount) {
    state_.ammo_low = static_cast<std::uint8_t>(amount);
    state_.ammo_high = static_cast<std::uint8_t>(amount >> 8);
    bus.write(ram::ammo_low, state_.ammo_low);
    bus.write(ram::ammo_high, state_.ammo_high);
}

void SpriteMotionManager::spend_pan_zoom_round(BootBus& bus) {
    if ((state_.ammo_low | state_.ammo_high) != 0) spend_maze_round(bus);
}

void SpriteMotionManager::add_pan_zoom_ammo_reward(BootBus& bus, std::uint8_t amount) {
    if (amount == 0) return;
    const unsigned sum = unsigned(state_.ammo_low) + amount;
    state_.ammo_low = static_cast<std::uint8_t>(sum);
    bus.write(ram::ammo_low, state_.ammo_low);
    state_.ammo_high = static_cast<std::uint8_t>(state_.ammo_high + (sum >> 8));
    bus.write(ram::ammo_high, state_.ammo_high);
    if (state_.ammo_high != 0 && state_.ammo_low >= 0x91) {
        state_.ammo_low = 0x90; bus.write(ram::ammo_low, state_.ammo_low);
    }
}

std::uint8_t SpriteMotionManager::peek_next_random_value(BootBus& bus) const {
    return peek_random_value_after(bus, 1);
}

std::uint8_t SpriteMotionManager::peek_random_value_after(
    BootBus& bus, unsigned draws) const {
    std::uint8_t index = state_.random_index;
    for (unsigned draw = 0; draw < draws; ++draw)
        index = index >= 0x1F ? 0 : static_cast<std::uint8_t>(index + 1);
    return bus.read(static_cast<std::uint16_t>(0xC2B9 + index));
}

void SpriteMotionManager::advance_room_code_0_sprites(BootBus& bus) {
    if(state_.projectiles.active()) {
        advance_owned_projectiles(bus);
        return;
    }
    // $F634: OAM offsets $58,$5C,$60,$64. Bit 6 chooses +/-6; crossing
    // the right edge hides the sprite. A hidden Y ($E8+) does not move.
    for (unsigned index = 8; index < 12; ++index) {
        SpriteRecord& sprite = state_.sprites[index];
        if (sprite.y >= 0xE8)
            continue;
        const std::uint8_t delta = (sprite.attributes & 0x40) ? 0xFA : 0x06;
        sprite.x = static_cast<std::uint8_t>(sprite.x + delta);
        bus.write(address_of(index) + 3, sprite.x);
        if (sprite.x >= 0xF6) {
            sprite.y = 0xF0;
            bus.write(address_of(index), sprite.y);
        }
    }
}

void SpriteMotionManager::begin_projectile_frame(const SideScrollProjectileFrame& frame) {
    projectile_viewport_=frame.viewport;
    auto& state=state_.projectiles;
    if(!frame.viewport.view.extended || frame.room>=79 || frame.viewport.camera<0 || frame.viewport.camera>65535 || static_cast<unsigned>(frame.kind)>2) {
        state={};return;
    }
    const bool entering=state.room!=frame.room || state.kind!=frame.kind;
    if(entering) {
        const bool adopt_native=!state.active();
        state={};state.room=frame.room;state.camera=static_cast<std::uint16_t>(frame.viewport.camera);state.kind=frame.kind;
        for(unsigned i=0;adopt_native && i<state.projected_count();++i) {
            const auto& sprite=state_.sprites[state.first_sprite()+i];
            if(sprite.y<232 && sprite.tile==state.tile())
                state.shots[i]={frame.viewport.camera+sprite.x,sprite.y,sprite.attributes,true};
        }
    } else {
        const int delta=frame.viewport.camera-state.camera;
        for(auto& shot:state.shots)if(shot.active)shot.world_x+=delta;
        state.camera=static_cast<std::uint16_t>(frame.viewport.camera);
    }
}

void SpriteMotionManager::begin_flight_frame(const FlightPlayerFrame& frame) {
    flight_viewport_=frame.viewport;
    auto& flight=state_.flight;
    if(!frame.viewport.view.extended || frame.viewport.scenery_width<frame.viewport.view.width || frame.room>=79){flight={};return;}
    if(flight.room!=frame.room){flight={};flight.room=frame.room;}
    flight.viewport_x=static_cast<std::uint16_t>(std::clamp<int>(flight.viewport_x,24,frame.viewport.view.width-32));
    flight.world_x=frame.viewport.view.world_left(frame.viewport.camera)+flight.viewport_x;
    flight.scripted=frame.viewport.camera>=frame.viewport.scenery_width-frame.viewport.view.width;
}

void SpriteMotionManager::project_side_scroll_projectile(BootBus& bus,unsigned index) {
    const auto& pool=state_.projectiles;
    if(index>=pool.projected_count())return; // Ground $60/$64 belong to actors.
    const auto& shot=pool.shots[index];
    const int x=shot.world_x-pool.camera;
    const auto slot=pool.first_sprite()+index;
    auto& sprite=state_.sprites[slot];
    sprite={shot.active && x>=0 && x<=248 ? shot.y : std::uint8_t{240},pool.tile(),shot.attributes,static_cast<std::uint8_t>(x)};
    mirror_sprite(bus,slot,sprite);
}

void SpriteMotionManager::advance_owned_projectiles(BootBus& bus) {
    const auto& viewport=projectile_viewport_;
    const int left=viewport.view.world_left(viewport.camera),right=left+viewport.view.width;
    auto& pool=state_.projectiles;
    for(unsigned i=0;i<pool.capacity();++i) {
        auto& shot=pool.shots[i];if(!shot.active)continue;
        const bool leftward=pool.kind!=ProjectileKind::Flying && (shot.attributes&0x40);
        shot.world_x+=leftward ? -pool.speed() : pool.speed();
        if(shot.world_x+int(pool.hit_width())<=left || shot.world_x>=right)shot.clear();
        project_side_scroll_projectile(bus,i);
    }
}

void SpriteMotionManager::retire_side_scroll_projectile(BootBus& bus,unsigned index) {
    if(index>=4)return;
    state_.projectiles.shots[index].clear();project_side_scroll_projectile(bus,index);
}

void SpriteMotionManager::compose_room_code_zero_animation(BootBus& bus) {
    for (unsigned index = 4; index <= 7; ++index) {
        state_.sprites[index].y = 0xF0;
        bus.write(address_of(index), 0xF0);
    }
    const std::uint8_t table_offset = static_cast<std::uint8_t>(
        state_.animation_state << 1);
    std::uint16_t stream = static_cast<std::uint16_t>(
        bus.read(static_cast<std::uint16_t>(0xEC2F + table_offset)) |
        (bus.read(static_cast<std::uint16_t>(0xEC30 + table_offset)) << 8));
    bus.write(0x0000, static_cast<std::uint8_t>(stream));
    bus.write(0x0001, static_cast<std::uint8_t>(stream >> 8));
    std::uint8_t remaining = bus.read(stream);
    stream = static_cast<std::uint16_t>(stream + 1);
    bus.write(0x0000, static_cast<std::uint8_t>(stream));
    if (static_cast<std::uint8_t>(stream) == 0)
        bus.write(0x0001, static_cast<std::uint8_t>(stream >> 8));

    std::uint8_t offset = 0;
    do {
        const unsigned sprite_index = offset >> 2;
        const std::uint8_t y = static_cast<std::uint8_t>(
            bus.read(static_cast<std::uint16_t>(stream + offset)) + bus.read(0x0238));
        bus.write(static_cast<std::uint16_t>(0x0238 + offset), y);
        if (sprite_index < state_.sprites.size())
            state_.sprites[sprite_index].y = y;
        ++offset;

        const std::uint8_t tile = bus.read(static_cast<std::uint16_t>(stream + offset));
        bus.write(static_cast<std::uint16_t>(0x0238 + offset), tile);
        if (sprite_index < state_.sprites.size())
            state_.sprites[sprite_index].tile = tile;
        ++offset;

        const std::uint8_t attributes = bus.read(
            static_cast<std::uint16_t>(stream + offset));
        bus.write(static_cast<std::uint16_t>(0x0238 + offset), attributes);
        if (sprite_index < state_.sprites.size())
            state_.sprites[sprite_index].attributes = attributes;
        ++offset;

        const std::uint8_t x = static_cast<std::uint8_t>(
            bus.read(static_cast<std::uint16_t>(stream + offset)) + bus.read(0x023B));
        bus.write(static_cast<std::uint16_t>(0x0238 + offset), x);
        if (sprite_index < state_.sprites.size())
            state_.sprites[sprite_index].x = x;
        ++offset;
        --remaining;
    } while (remaining != 0);
}

void SpriteMotionManager::try_begin_room_code_zero_jump(BootBus& bus,
    std::uint8_t pressed_buttons, std::uint8_t sampled_tile,
    std::uint8_t chr_bank_one) {
    // $EA02: poses three and above cannot start a fresh jump. A new B press
    // starts immediately; otherwise the sampled tile must be below the
    // CHR-bank-indexed threshold at $E961.
    if ((state_.scene_selector & 0x0F) >= 3)
        return;
    if ((pressed_buttons & 0x02) != 0) {
        state_.work_31 = 0;
    } else {
        const std::uint8_t threshold = bus.read(static_cast<std::uint16_t>(
            0xE961 + chr_bank_one));
        if (sampled_tile >= threshold)
            return;
        state_.work_31 = 0x20;
    }
    bus.write(ram::work_31, state_.work_31);
    state_.scene_step = 1;
    bus.write(ram::scene_step, state_.scene_step);
    select_room_code_zero_pose(bus, state_, 3);
}

void SpriteMotionManager::advance_room_code_zero_jump(BootBus& bus,
    std::uint8_t held_buttons, std::uint8_t sampled_tile,
    std::uint8_t chr_bank_one) {
    // $E971: the first $30 timer values index a signed Y-delta table;
    // subsequent frames use +6. All additions retain eight-bit NES wrap.
    const std::uint8_t elapsed = state_.work_31;
    std::uint8_t delta = bus.read(static_cast<std::uint16_t>(0xE9D2 + elapsed));
    if (elapsed >= 0x30)
        delta = 6;
    state_.sprites[0].y = static_cast<std::uint8_t>(
        state_.sprites[0].y + delta);
    bus.write(ram::sprite_oam, state_.sprites[0].y);
    state_.work_31 = static_cast<std::uint8_t>(state_.work_31 + 1);
    bus.write(ram::work_31, state_.work_31);

    if (state_.work_31 < 0x18) {
        if ((held_buttons & 0x02) == 0) {
            state_.work_31 = 0x18;
            bus.write(ram::work_31, state_.work_31);
        }
    } else {
        const std::uint8_t threshold = bus.read(static_cast<std::uint16_t>(
            0xE961 + chr_bank_one));
        if (sampled_tile >= threshold &&
            (state_.sprites[0].y >= 0x90 || (held_buttons & 0x20) == 0)) {
            state_.scene_step = 0;
            state_.scene_end_work_33 = 0;
            state_.scene_selector = static_cast<std::uint8_t>(
                state_.scene_selector & 0x10);
            state_.sprites[0].y = static_cast<std::uint8_t>(
                (state_.sprites[0].y & 0xF0) | 0x02);
            bus.write(ram::scene_step, state_.scene_step);
            bus.write(ram::scene_end_work_33, state_.scene_end_work_33);
            bus.write(ram::scene_selector, state_.scene_selector);
            bus.write(ram::sprite_oam, state_.sprites[0].y);
        }
    }
    if ((state_.scene_selector & 0x0F) < 4)
        update_room_code_zero_facing(bus, held_buttons);
}

void SpriteMotionManager::advance_room_code_zero_attack_timer(BootBus& bus) {
    // $EA2D: the attack timer wraps as an eight-bit 6502 INC. Poses four
    // and six finish after $20 ticks; other poses time out at $E0.
    state_.scene_end_work_34 = static_cast<std::uint8_t>(
        state_.scene_end_work_34 + 1);
    bus.write(ram::scene_end_work_34, state_.scene_end_work_34);
    const std::uint8_t pose = state_.scene_selector & 0x0F;
    std::uint8_t next_pose = 0;
    if (pose == 4 || pose == 6) {
        if (state_.scene_end_work_34 < 0x20)
            return;
        next_pose = pose == 4 ? 3 : 0;
    } else {
        if (state_.scene_end_work_34 < 0xE0)
            return;
    }
    select_room_code_zero_pose(bus, state_, next_pose);
    state_.scene_end_work_33 = 0;
    bus.write(ram::scene_end_work_33, 0);
}

void SpriteMotionManager::try_begin_room_code_zero_attack(BootBus& bus,
    std::uint8_t pressed_buttons, std::uint8_t weapon_mode,
    std::uint8_t inherited_cpu_x) {
    // $EA61: X is inherited on the armed pose>=4 branch. It is an explicit
    // argument so the outer $E939 translation can preserve the CPU register
    // supplied by the preceding jump helper or caller.
    if ((pressed_buttons & 1) == 0)
        return;
    const std::uint8_t pose = state_.scene_selector & 0x0F;
    std::uint8_t next_pose = 4;
    if (weapon_mode != 0 && (state_.ammo_low | state_.ammo_high) != 0) {
        if (pose < 3)
            next_pose = 6;
        else if (pose > 3)
            next_pose = inherited_cpu_x;
    } else {
        if (pose > 3)
            return;
        if (pose < 3) {
            state_.scene_step = 1;
            state_.work_31 = 0x20;
            state_.sprites[0].y = static_cast<std::uint8_t>(
                state_.sprites[0].y - 0x18);
            bus.write(ram::scene_step, state_.scene_step);
            bus.write(ram::work_31, state_.work_31);
            bus.write(ram::sprite_oam, state_.sprites[0].y);
        }
    }
    select_room_code_zero_pose(bus, state_, next_pose);
    state_.scene_end_work_33 = 1;
    state_.scene_end_work_34 = 0;
    bus.write(ram::scene_end_work_33, 1);
    bus.write(ram::scene_end_work_34, 0);
}

void SpriteMotionManager::update_room_code_zero_facing(BootBus& bus,
    std::uint8_t held_buttons) {
    // $EAB6: held left sets the facing bit; held right or both clear it.
    const std::uint8_t horizontal = held_buttons & 0xC0;
    if (horizontal == 0)
        return;
    if (horizontal == 0x40)
        state_.scene_selector = static_cast<std::uint8_t>(
            state_.scene_selector | 0x10);
    else
        state_.scene_selector = static_cast<std::uint8_t>(
            state_.scene_selector & 0x0F);
    bus.write(ram::scene_selector, state_.scene_selector);
}

void SpriteMotionManager::update_room_code_zero_movement_pose(BootBus& bus,
    std::uint8_t held_buttons) {
    // $EAD9: idle/walking and crouch transitions. The ROM's $EACF calls
    // here pass X=0, 1, or 2, so its X>=6 ammo branch cannot run.
    const std::uint8_t pose = state_.scene_selector & 0x0F;
    const bool horizontal = (held_buttons & 0xC0) != 0;
    if (pose == 0) {
        if (horizontal) {
            select_room_code_zero_pose(bus, state_, 1);
            update_room_code_zero_facing(bus, held_buttons);
        }
    } else if (pose == 1) {
        if (!horizontal) {
            select_room_code_zero_pose(bus, state_, 0);
            update_room_code_zero_facing(bus, held_buttons);
        }
    } else if (pose < 4) {
        update_room_code_zero_facing(bus, held_buttons);
    }

    const std::uint8_t current = state_.scene_selector & 0x0F;
    if (current < 2 && (held_buttons & 0x20) != 0)
        select_room_code_zero_pose(bus, state_, 2);
    else if (current == 2 && (held_buttons & 0x20) == 0)
        select_room_code_zero_pose(bus, state_, 0);
}

void SpriteMotionManager::select_room_code_zero_animation(BootBus& bus,
    std::uint8_t frame_counter, AudioSequenceManager& audio) {
    // $EB2F: pose is the low nibble of $36; facing is copied to bit four of
    // the selected animation. The temporary $02 write is RAM-observable.
    const std::uint8_t pose = state_.scene_selector & 0x0F;
    std::uint8_t animation = 7;
    if (pose == 1) {
        animation = static_cast<std::uint8_t>((frame_counter & 0x30) >> 4);
        if (animation == 2)
            animation = 0;
        else if (animation == 3)
            animation = 2;
    } else if (pose == 2) {
        animation = 4;
    } else if (pose == 3) {
        animation = state_.work_31 < 8 ? 4 : 5;
    } else if (pose == 4) {
        animation = 6;
    } else if (pose == 6) {
        const std::uint8_t attack_frame = state_.scene_end_work_34;
        if (attack_frame == 8) {
            fire_ground_projectile(bus, audio, 0);
            animation = 8;
        } else if (attack_frame < 8 || attack_frame >= 0x20) {
            animation = 7;
        } else if (attack_frame < 0x10) {
            animation = 8;
        } else if (attack_frame < 0x18) {
            animation = 9;
        } else {
            animation = 8;
        }
    } else if (pose != 0) {
        // The ROM's default branch also covers poses other than five.
        state_.scene_end_work_34 = static_cast<std::uint8_t>(
            state_.scene_end_work_34 + 1);
        bus.write(ram::scene_end_work_34, state_.scene_end_work_34);
        const std::uint8_t timer = state_.scene_end_work_34;
        if (timer < 0x20) {
            animation = 0;
        } else if (timer >= 0xE0) {
            select_room_code_zero_pose(bus, state_, 0);
        } else {
            const std::uint8_t step = timer & 0x1F;
            animation = step < 0x0A ? 0x0A : step < 0x16 ? 0x0B : 0x0C;
        }
    }
    bus.write(0x0002, animation);
    state_.animation_state = static_cast<std::uint8_t>(
        (state_.scene_selector & 0x10) | animation);
    bus.write(ram::animation_state, state_.animation_state);
}

void SpriteMotionManager::advance_room_code_2_player(BootBus& bus,
    std::uint8_t scene_lock, std::uint8_t held_buttons,
    std::uint8_t pressed_buttons, std::uint8_t frame_counter,
    AudioSequenceManager& audio) {
    // $EF1B branches to the final RTS: $35 gates the projectile path too.
    if (scene_lock != 0)
        return;
    {
        const std::uint8_t horizontal = held_buttons & 0xC0;
        if ((state_.scene_selector & 0x0F) == 0)
            update_room_code_zero_facing(bus, held_buttons); // $EAB6.
        select_room_code_zero_pose(bus, state_, 0);
        const bool facing_left = (state_.scene_selector & 0x10) != 0;
        if ((!facing_left && (horizontal & 0x80) != 0) ||
            (facing_left && (horizontal & 0x40) != 0)) {
            select_room_code_zero_pose(bus, state_, 1);
        } else if ((held_buttons & 0x30) == 0x10) {
            select_room_code_zero_pose(bus, state_, 2);
        } else if ((held_buttons & 0x30) == 0x20) {
            select_room_code_zero_pose(bus, state_, 3);
        }
        if ((held_buttons & 0x30) == 0x10)
            --state_.sprites[0].y;
        else if ((held_buttons & 0x30) != 0)
            ++state_.sprites[0].y;
        if ((held_buttons & 0x30) != 0)
            bus.write(address_of(0), state_.sprites[0].y);

        // $EF7B: the entry at $EFA5 adds a pose-specific base, then the
        // frame counter contributes its upper two bits (three maps to one).
        const std::uint8_t facing_base = (state_.scene_selector & 0x10) != 0
            ? 0x0C : 0;
        const std::uint8_t pose = state_.scene_selector & 3;
        const std::uint8_t base = bus.read(static_cast<std::uint16_t>(0xEFA5 + pose));
        std::uint8_t frame = static_cast<std::uint8_t>((frame_counter & 0x30) >> 4);
        if (frame == 3)
            frame = 1;
        state_.animation_state = facing_base;
        bus.write(ram::animation_state, state_.animation_state);
        state_.animation_state = static_cast<std::uint8_t>(state_.animation_state + base);
        bus.write(ram::animation_state, state_.animation_state);
        state_.animation_state = static_cast<std::uint8_t>(state_.animation_state + frame);
        bus.write(ram::animation_state, state_.animation_state);

        // $EFAA: each animation is a 24-byte block at $EFFD + 24*$37.
        // The first Y of each OAM record is relative unless it is $FF.
        bus.write(0x0001, 0);
        const auto times_eight = static_cast<std::uint8_t>(state_.animation_state << 3);
        const auto times_sixteen = static_cast<std::uint8_t>(times_eight << 1);
        auto high = static_cast<std::uint8_t>(times_eight >> 7);
        bus.write(0x0001, high); // $EFB5 ROL.
        bus.write(0x0000, times_sixteen);
        const auto sum = static_cast<std::uint16_t>(times_eight + times_sixteen);
        bus.write(0x0000, static_cast<std::uint8_t>(sum));
        high = static_cast<std::uint8_t>(high + (sum >> 8));
        bus.write(0x0001, high);
        const auto low_sum = static_cast<std::uint16_t>(static_cast<std::uint8_t>(sum) + 0xFD);
        bus.write(0x0000, static_cast<std::uint8_t>(low_sum));
        high = static_cast<std::uint8_t>(high + 0xEF + (low_sum >> 8));
        bus.write(0x0001, high);
        const auto layout = static_cast<std::uint16_t>((high << 8) | static_cast<std::uint8_t>(low_sum));
        for (unsigned index = 0; index < 6; ++index) {
            const std::uint16_t entry = static_cast<std::uint16_t>(layout + index * 4);
            SpriteRecord& sprite = state_.sprites[index];
            const std::uint8_t y = bus.read(entry);
            sprite.y = y == 0xFF ? y : static_cast<std::uint8_t>(
                y + state_.sprites[0].y);
            // The first record overwrites player Y before later records
            // read $0238. Preserve that exact in-place behavior.
            bus.write(address_of(index), sprite.y);
            sprite.tile = bus.read(static_cast<std::uint16_t>(entry + 1));
            sprite.attributes = bus.read(static_cast<std::uint16_t>(entry + 2));
            sprite.x = static_cast<std::uint8_t>(
                bus.read(static_cast<std::uint16_t>(entry + 3)) +
                state_.sprites[0].x);
            bus.write(address_of(index) + 1, sprite.tile);
            bus.write(address_of(index) + 2, sprite.attributes);
            bus.write(address_of(index) + 3, sprite.x);
        }
    }

    fire_underwater_projectile(bus, pressed_buttons, audio);
}

void SpriteMotionManager::fire_underwater_projectile(
    BootBus& bus, std::uint8_t pressed_buttons, AudioSequenceManager& audio) {
    // $F23D retains the low pose nibble in Y before searching OAM slots.
    if ((state_.scene_selector & 0x0F) >= 2 ||
        (pressed_buttons & 1) == 0 ||
        (state_.ammo_low | state_.ammo_high) == 0)
        return;
    if(state_.projectiles.active()) {
        auto& pool=state_.projectiles;
        for(unsigned i=0;i<pool.capacity();++i) {
            auto& shot=pool.shots[i];if(shot.active)continue;
            const bool left=(state_.scene_selector&0x10)!=0;
            const auto y=static_cast<std::uint8_t>(state_.sprites[0].y+((state_.scene_selector&15) ? 16 : 7));
            if(y<232)shot={int(pool.camera)+state_.sprites[0].x+(left ? -12 : 24),y,static_cast<std::uint8_t>(left ? 0x40 : 0),true};
            project_side_scroll_projectile(bus,i);
            audio.queue_command(bus,0x0f,static_cast<std::uint8_t>(0x54+4*i));
            spend_room_round(bus);bus.gameplay_event(GameplayEvent::Projectile);return;
        }
        return;
    }
    for (unsigned index = 7; index < 9; ++index) {
        SpriteRecord& shot = state_.sprites[index];
        if (shot.y < 0xE8)
            continue;
        const bool facing_left = (state_.scene_selector & 0x10) != 0;
        shot.y = static_cast<std::uint8_t>(state_.sprites[0].y +
            ((state_.scene_selector & 0x0F) != 0 ? 0x10 : 7));
        shot.tile = 0x3C;
        shot.attributes = facing_left ? 0x40 : 0;
        shot.x = static_cast<std::uint8_t>(state_.sprites[0].x +
            (facing_left ? 0xF4 : 0x18));
        mirror_sprite(bus, index, shot);
        audio.queue_command(bus, 0x0F,
            static_cast<std::uint8_t>(0x54 + (index - 7) * 4));
        spend_room_round(bus);
        bus.gameplay_event(GameplayEvent::Projectile);
        return;
    }
}

void SpriteMotionManager::advance_room_code_2_sprites(BootBus& bus) {
    if(state_.projectiles.active()){advance_owned_projectiles(bus);return;}
    // $F664: OAM offsets $54,$58. Bit 6 chooses +/-4; an X in [8,$EF]
    // stays visible, while the two edge bands hide the sprite.
    for (unsigned index = 7; index < 9; ++index) {
        SpriteRecord& sprite = state_.sprites[index];
        if (sprite.y >= 0xE8)
            continue;
        const std::uint8_t delta = (sprite.attributes & 0x40) ? 0xFC : 0x04;
        sprite.x = static_cast<std::uint8_t>(sprite.x + delta);
        bus.write(address_of(index) + 3, sprite.x);
        if (sprite.x < 0x08 || sprite.x >= 0xF0) {
            sprite.y = 0xF0;
            bus.write(address_of(index), sprite.y);
        }
    }
}

void SpriteMotionManager::advance_room_code_1_sprites(BootBus& bus) {
    if(state_.projectiles.active()){advance_owned_projectiles(bus);return;}
    // $F698: OAM offsets $4C,$50,$54,$58 move +8 regardless of attributes.
    for (unsigned index = 5; index < 9; ++index) {
        SpriteRecord& sprite = state_.sprites[index];
        if (sprite.y >= 0xE8)
            continue;
        sprite.x = static_cast<std::uint8_t>(sprite.x + 8);
        bus.write(address_of(index) + 3, sprite.x);
        if (sprite.x >= 0xF6) {
            sprite.y = 0xF0;
            bus.write(address_of(index), sprite.y);
        }
    }
}

void SpriteMotionManager::adjust_directional_transition_x(
    BootBus& bus, std::uint8_t held_buttons) {
    if(state_.flight.active())return; // Owned flight control supplies this motion.
    // $D0AB: only $40 is interpreted as left. The $80 and $C0 cases
    // enter the rightward branch; side two redirects left below X=$79.
    if (state_.horizontal_side == 0 || (held_buttons & 0xC0) == 0)
        return;
    SpriteRecord& player = state_.sprites[0];
    const bool left = (held_buttons & 0xC0) == 0x40;
    if (state_.horizontal_side == 1) {
        if (left) {
            if (player.x >= 0x11)
                --player.x;
            else
                return;
        } else {
            if (player.x >= 0x78)
                return;
            ++player.x;
        }
    } else if (left && player.x >= 0x79) {
        --player.x;
    } else {
        if (player.x >= 0xE0)
            return;
        ++player.x;
    }
    bus.write(0x023B, player.x);
}

void SpriteMotionManager::set_horizontal_side(BootBus& bus,
                                              std::uint8_t side) {
    state_.horizontal_side = side;
    bus.write(0x0032, side);
}

void SpriteMotionManager::advance_room_code_1_action(
    BootBus& bus, std::uint8_t held_buttons, std::uint8_t pressed_buttons,
    std::uint8_t coarse_scroll, std::uint8_t frame_counter,
    AudioSequenceManager& audio) {
    // $F39E: move the player origin. Up and down are checked separately;
    // left takes priority over right when both are held.
    SpriteRecord& player = state_.sprites[0];
    if ((held_buttons & 0x10) != 0 && player.y >= 0x12) {
        player.y = static_cast<std::uint8_t>(player.y - 1);
        bus.write(address_of(0), player.y);
    }
    if ((held_buttons & 0x20) != 0 && player.y < 0xC8) {
        player.y = static_cast<std::uint8_t>(player.y + 2);
        bus.write(address_of(0), static_cast<std::uint8_t>(player.y - 1));
        bus.write(address_of(0), player.y);
    }
    if(state_.flight.active()) {
        auto& flight=state_.flight;
        int x=flight.viewport_x;
        if(flight.scripted){if(frame_counter&1)++x;}
        else x+=(held_buttons&0x40) ? -2 : (held_buttons&0x80) ? 1 : 0;
        flight.viewport_x=static_cast<std::uint16_t>(std::clamp(x,24,flight_viewport_.view.width-32));
        flight.world_x=flight_viewport_.view.world_left(flight_viewport_.camera)+flight.viewport_x;
        player.x=static_cast<std::uint8_t>(std::clamp<int>(flight.viewport_x-flight_viewport_.view.native_x,24,224));
        bus.write(address_of(0)+3,player.x);
    } else if (coarse_scroll < 0x0F) {
        if ((held_buttons & 0x40) != 0) {
            if (player.x >= 0x18) {
                player.x = static_cast<std::uint8_t>(player.x - 2);
                bus.write(address_of(0) + 3, static_cast<std::uint8_t>(player.x + 1));
                bus.write(address_of(0) + 3, player.x);
            }
        } else if ((held_buttons & 0x80) != 0 && player.x < 0xE0) {
            player.x = static_cast<std::uint8_t>(player.x + 1);
            bus.write(address_of(0) + 3, player.x);
        }
    }

    // $F3F1: four body sprites use signed byte offsets from the player.
    for (unsigned index = 1; index <= 4; ++index) {
        SpriteRecord& sprite = state_.sprites[index];
        const std::uint16_t offset = static_cast<std::uint16_t>(0xF428 + 2 * (index - 1));
        sprite.y = static_cast<std::uint8_t>(player.y + bus.read(offset));
        sprite.x = static_cast<std::uint8_t>(player.x + bus.read(offset + 1));
        bus.write(address_of(index), sprite.y);
        bus.write(address_of(index) + 3, sprite.x);
    }
    if ((frame_counter & 0x02) == 0) {
        // $F419 issues two consecutive SBCs without resetting carry.
        const std::uint8_t first_x = state_.sprites[3].x;
        state_.sprites[3].x = static_cast<std::uint8_t>(first_x - 0x0E);
        state_.sprites[4].x = static_cast<std::uint8_t>(
            state_.sprites[3].x - 8 - (first_x < 0x0E ? 1 : 0));
        bus.write(address_of(3) + 3, state_.sprites[3].x);
        bus.write(address_of(4) + 3, state_.sprites[4].x);
    }

    // $F430: five tiles select the neutral, up, or down ROM frame and clear
    // only their attribute byte.
    const std::uint16_t frame = (held_buttons & 0x10) != 0 ? 5 :
        (held_buttons & 0x20) != 0 ? 10 : 0;
    for (unsigned index = 0; index < 5; ++index) {
        SpriteRecord& sprite = state_.sprites[index];
        sprite.tile = bus.read(static_cast<std::uint16_t>(0xF461 + frame + index));
        sprite.attributes = 0;
        bus.write(address_of(index) + 1, sprite.tile);
        bus.write(address_of(index) + 2, 0);
    }

    // $F470: an A press with ammo consumes one random-table index even when
    // all four projectile slots are occupied.
    if ((state_.ammo_low | state_.ammo_high) == 0 ||
        (pressed_buttons & 0x01) == 0)
        return;
    next_random_value(bus);

    if(state_.projectiles.active()) {
        auto& pool=state_.projectiles;
        for(unsigned i=0;i<pool.capacity();++i) {
            auto& shot=pool.shots[i];if(shot.active)continue;
            if(player.y<232)shot={state_.flight.active() ? state_.flight.world_x+8 : int(pool.camera)+player.x+8,player.y,0,true};
            project_side_scroll_projectile(bus,i);
            spend_room_round(bus);bus.gameplay_event(GameplayEvent::Projectile);
            audio.queue_command(bus,0x0f,static_cast<std::uint8_t>(0x4c+4*i));return;
        }
        return;
    }

    for (unsigned index = 5; index <= 8; ++index) {
        SpriteRecord& shot = state_.sprites[index];
        if (shot.y < 0xE8)
            continue;
        shot.y = player.y;
        shot.tile = 0x16;
        shot.attributes = 0;
        shot.x = static_cast<std::uint8_t>(player.x + 8);
        mirror_sprite(bus, index, shot);

        spend_room_round(bus);
        bus.gameplay_event(GameplayEvent::Projectile);
        audio.queue_command(bus, 0x0F,
            static_cast<std::uint8_t>(address_of(index) - 0x0200));
        return;
    }
}

void SpriteMotionManager::load_character_template(BootBus& bus) {
    // $D3D3-$D3EE. The accumulator is zeroed once, then ADC #$4C runs
    // selector times without clearing carry between additions. X wraps at
    // eight bits while the absolute source base remains $D3EF.
    std::uint8_t offset = 0;
    std::uint8_t carry = 0;
    for (unsigned repeat = 0; repeat < state_.animation_state; ++repeat) {
        const unsigned sum = static_cast<unsigned>(offset) + 0x4C + carry;
        offset = static_cast<std::uint8_t>(sum);
        carry = static_cast<std::uint8_t>(sum >> 8);
    }
    for (std::uint8_t byte = 0; byte < 0x4C; ++byte) {
        const std::uint8_t source_index = static_cast<std::uint8_t>(offset + byte);
        const std::uint8_t value = bus.read(static_cast<std::uint16_t>(0xD3EF + source_index));
        const std::uint16_t destination = static_cast<std::uint16_t>(ram::sprite_oam + byte);
        bus.write(destination, value);
        SpriteRecord& sprite = state_.sprites[byte / 4];
        switch (byte & 3) {
        case 0: sprite.y = value; break;
        case 1: sprite.tile = value; break;
        case 2: sprite.attributes = value; break;
        default: sprite.x = value; break;
        }
    }
}

void SpriteMotionManager::advance_phase_seven_intro(BootBus& bus,
                                                     std::uint8_t held_buttons) {
    // $D3A4: once started, the timer advances every frame. Before it starts,
    // player-one A is the only bit that begins the four-template sequence.
    if (state_.work_31 != 0 || (held_buttons & 0x01) != 0) {
        state_.work_31 = static_cast<std::uint8_t>(state_.work_31 + 1);
        bus.write(ram::work_31, state_.work_31);
        state_.animation_state = state_.work_31 < 0x0E ? 0 :
            state_.work_31 < 0x1C ? 1 :
            state_.work_31 < 0x2A ? 2 : 3;
        bus.write(ram::animation_state, state_.animation_state);
    }
    // $D32D enters stage one instead of copying template three.
    if (state_.animation_state >= 3) {
        state_.scene_step = static_cast<std::uint8_t>(state_.scene_step + 1);
        bus.write(ram::scene_step, state_.scene_step);
        return;
    }
    load_character_template(bus);
}

void SpriteMotionManager::reset_scene_timer(BootBus& bus) {
    state_.work_31 = 0;
    bus.write(ram::work_31, 0);
}

void SpriteMotionManager::set_scene_end_pose(BootBus& bus) {
    // $D393: park the primary player sprite and clear two scene work bytes.
    state_.sprites[0].y = 0xA1;
    state_.sprites[0].x = 0x10;
    state_.scene_end_work_33 = 0;
    state_.scene_end_work_34 = 0;
    bus.write(ram::sprite_oam, state_.sprites[0].y);
    bus.write(ram::sprite_oam + 3, state_.sprites[0].x);
    bus.write(ram::scene_end_work_33, 0);
    bus.write(ram::scene_end_work_34, 0);
}

void SpriteMotionManager::initialize_character(BootBus& bus,
                                               std::uint16_t room_record,
                                               std::uint8_t packed_scroll) {
    // $F4B8: dispatch by the high nibble of room-record byte two.
    state_.scene_step = 0;
    state_.work_31 = 0;
    bus.write(ram::scene_step, 0);
    bus.write(ram::work_31, 0);
    state_.room_code = static_cast<std::uint8_t>(bus.read(room_record + 2) >> 4);
    bus.write(ram::room_code, state_.room_code);

    const std::uint8_t row = static_cast<std::uint8_t>(packed_scroll & 0xF0);
    const std::uint8_t column = static_cast<std::uint8_t>(packed_scroll << 4);
    SpriteRecord& origin = state_.sprites[0]; // $0238-$023B.
    switch (state_.room_code) {
    case 0:
    case 2: {
        // $F4E4/$F579: construct the player origin and a template sprite.
        // The shipped ROM uses BCS at $F538/$F5C3, so only the first
        // template entry is visited from X=0; retain that control flow.
        if (state_.room_code == 0) {
            state_.animation_state = 0;
            bus.write(ram::animation_state, 0);
            origin.y = static_cast<std::uint8_t>(row + 1);
            bus.write(address_of(0), row); // $F4EC STA, then $F4EF INC.
            origin.tile = 2;
        } else {
            origin.y = row;
            origin.tile = 0;
        }
        origin.attributes = 0;
        origin.x = static_cast<std::uint8_t>(column + 8);
        mirror_sprite(bus, 0, origin);

        const std::uint16_t template_address = state_.room_code == 0 ? 0xF53E : 0xF5CB;
        SpriteRecord& first = state_.sprites[1]; // $023C-$023F.
        const std::uint8_t template_y = bus.read(template_address);
        first.y = template_y == 0xF0 ? 0xF0 :
            static_cast<std::uint8_t>(template_y + origin.y);
        bus.write(address_of(1), first.y);
        if (template_y != 0xF0) {
            first.tile = bus.read(template_address + 1);
            first.attributes = bus.read(template_address + 2);
            first.x = static_cast<std::uint8_t>(bus.read(template_address + 3) + origin.x);
            bus.write(address_of(1) + 1, first.tile);
            bus.write(address_of(1) + 2, first.attributes);
            bus.write(address_of(1) + 3, first.x);
        }
        state_.horizontal_side = origin.x == 0x78 ? 0 : origin.x < 0x78 ? 1 : 2;
        bus.write(ram::horizontal_side, state_.horizontal_side);
        break;
    }
    case 1:
    case 3: {
        // $F55A/$F5DB: these paths retain existing OAM Y/tile/X values and
        // clear only attribute bytes, five or eight records respectively.
        origin.y = row;
        origin.x = column;
        bus.write(address_of(0), origin.y);
        bus.write(address_of(0) + 3, origin.x);
        const unsigned count = state_.room_code == 1 ? 5 : 8;
        for (unsigned index = 0; index < count; ++index) {
            state_.sprites[index].attributes = 0;
            bus.write(address_of(index) + 2, 0);
        }
        break;
    }
    default:
        // $F5FA-$F605: reset template selector and copy the selected $D3EF
        // block through the native $D3D3 translation.
        state_.scene_step = 0;
        state_.work_31 = 0;
        state_.animation_state = 0;
        bus.write(ram::scene_step, 0);
        bus.write(ram::work_31, 0);
        bus.write(ram::animation_state, 0);
        load_character_template(bus);
        break;
    }
}

} // namespace golgo13::decomp
