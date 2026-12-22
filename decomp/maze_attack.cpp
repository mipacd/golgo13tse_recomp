#include "maze_room.hpp"
#include "maze_attack.hpp"
#include "maze_preview_bus.hpp"
#include "audio_sequence.hpp"
#include "gameplay_vitals.hpp"
#include "sprite_motion.hpp"

#include <cassert>

namespace golgo13::decomp {

MazeRoomManager::AttackRecordView MazeRoomManager::attack_record(std::uint8_t number) {
    if (number == 0)
        return {state_.object_page_header, state_.active_object_count,
                state_.object_update_record, state_.page_hit.graphic_index,
                state_.object_page_action_flags};
    auto& object = state_.objects[number - 1];
    return {object.type, object.y, object.x, object.graphic_index, object.action_flags};
}

bool MazeRoomManager::try_advance_input(
    BootBus& bus, std::uint8_t newly_pressed,
    SpriteMotionManager& sprites, GameplayVitalsManager& vitals,
    AudioSequenceManager& audio, std::uint8_t inherited_cpu_x) {
    if (state_.animation_busy == 0)
        return try_advance_idle_input(bus, newly_pressed, sprites, vitals);

    // Unknown words can be reached only while firing. Follow the actual
    // reverse scan on copied owners, including queue/cancel stores, before
    // committing anything to the production bus or managers.
    const bool exclusive=bus.execution_contract()==ExecutionContract::ExclusiveUpdate;
    if ((newly_pressed & 1) != 0 && !exclusive) {
        detail::MazePreviewBus memory(bus);
        auto preview = *this;
        auto preview_sprites = sprites;
        auto preview_audio = audio;
        if (!preview.advance_attack_input_unchecked(memory, newly_pressed,
                preview_sprites, preview_audio, inherited_cpu_x) || !memory.valid())
            return false;
    }
    const bool result = advance_attack_input_unchecked(
        bus, newly_pressed, sprites, audio, inherited_cpu_x);
    assert(result || exclusive);
    return result;
}

bool MazeRoomManager::advance_attack_input_unchecked(
    BootBus& bus, std::uint8_t newly_pressed, SpriteMotionManager& sprites,
    AudioSequenceManager& audio, std::uint8_t inherited_cpu_x) {
    const auto cancel = [&] {
        state_.animation_busy = 0;
        bus.write(0x006F, 0);
        state_.attack_setup_oam[0] = state_.attack_setup_oam[4] = 0xF0;
        bus.write(0x0204, 0xF0);
        bus.write(0x0208, 0xF0);
    };
    if ((newly_pressed & 1) != 0) {
        // $8DC1 queues before clearing aim. A previous $C2D9 poll leaves
        // X=1; other callers supply their actual incoming X explicitly.
        audio.queue_command(bus, 0x0E, inherited_cpu_x);
        bus.gameplay_event(GameplayEvent::Projectile);
        cancel();
        for (unsigned count = state_.active_object_count; count != 0; --count) {
            auto record = attack_record(static_cast<std::uint8_t>(count & 15));
            state_.attack_object_offset = static_cast<std::uint8_t>(count * 16);
            bus.write(0x006B, state_.attack_object_offset);
            if ((record.action_flags & 0x40) == 0)
                continue;
            const auto address = static_cast<std::uint16_t>(
                0x8E36 + 2 * (record.type & 0x3F));
            const auto low = bus.read(address);
            state_.indirect_handler = static_cast<std::uint16_t>(
                (state_.indirect_handler & 0xFF00) | low);
            bus.write(0x006D, low);
            const auto high = bus.read(static_cast<std::uint16_t>(address + 1));
            state_.indirect_handler = static_cast<std::uint16_t>(low | (high << 8));
            bus.write(0x006E, high);
            const auto handler = classify_maze_attack(state_.indirect_handler);
            if (!handler) return false;

            bool hit = false;
            switch (*handler) {
            case MazeAttackHandler::Hit: hit = true; break;
            case MazeAttackHandler::MatchAim:
            case MazeAttackHandler::MatchAimAlternate:
                hit = record.x == state_.attack_setup_oam[3];
                break;
            case MazeAttackHandler::MatchAimBelowTop:
                hit = record.y >= 0x44 &&
                    record.x == state_.attack_setup_oam[3];
                break;
            case MazeAttackHandler::MatchAimAtGraphicZero:
                hit = record.graphic_index == 0 &&
                    record.x == state_.attack_setup_oam[3];
                break;
            case MazeAttackHandler::Miss: break;
            }
            if (!hit)
                continue;
            const auto kind=static_cast<std::uint8_t>(record.type&63);
            const bool enemy=kind==1 || kind==6 || kind==10 || kind==17 || kind==39 || kind==40;
            const auto number=static_cast<unsigned>(count&15);
            if(enemy && number && state_.objects[number-1].enemy_damage.apply(bus.gameplay_rules().difficulty,kind,1)==0)
                break; // A fractional hit still consumes the shot; no piercing.
            record.action_flags = static_cast<std::uint8_t>(
                record.action_flags | 0x80);
            bus.write(static_cast<std::uint16_t>(0x0309 + state_.attack_object_offset),
                      record.action_flags);
            break; // Carry set stops the reverse object search.
        }
        sprites.spend_maze_round(bus);
        return true;
    }
    if ((newly_pressed & 2) != 0) {
        cancel();
        return true;
    }

    // Right wins over left. CMP supplies the carry to ADC/SBC at $8DEE
    // and $8E01; the second sprite always uses an explicit CLC + ADC #8.
    auto x = state_.attack_setup_oam[3];
    if ((newly_pressed & 0x80) != 0) {
        if (x >= 0x90)
            return true;
        x = static_cast<std::uint8_t>(x + 0x38);
    } else if ((newly_pressed & 0x40) != 0) {
        if (x < 0x50)
            return true;
        x = static_cast<std::uint8_t>(x - 0x38);
    } else {
        return true;
    }
    state_.attack_setup_oam[3] = x;
    state_.attack_setup_oam[7] = static_cast<std::uint8_t>(x + 8);
    bus.write(0x0207, state_.attack_setup_oam[3]);
    bus.write(0x020B, state_.attack_setup_oam[7]);
    return true;
}

} // namespace golgo13::decomp
