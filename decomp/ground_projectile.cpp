#include "sprite_motion.hpp"
#include "audio_sequence.hpp"

namespace golgo13::decomp {

std::uint8_t SpriteMotionManager::fire_ground_projectile(
    BootBus& bus, AudioSequenceManager& audio, std::uint8_t incoming_cpu_x) {
    // $EEC9 tests both ammo bytes before establishing the OAM search X.
    if ((state_.ammo_low | state_.ammo_high)==0) return incoming_cpu_x;
    if(state_.projectiles.active()) {
        for(unsigned i=0;i<4;++i) {
            auto& shot=state_.projectiles.shots[i];if(shot.active)continue;
            const bool left=(state_.scene_selector&0x10)!=0;
            const auto y=static_cast<std::uint8_t>(state_.sprites[0].y+3);
            if(y<232)shot={int(state_.projectiles.camera)+state_.sprites[0].x+(left ? -16 : 24),y,
                          static_cast<std::uint8_t>(left ? 0x40 : 0),true};
            project_side_scroll_projectile(bus,i);
            const auto cpu_x=static_cast<std::uint8_t>(0x58+4*i);
            spend_room_round(bus);bus.gameplay_event(GameplayEvent::Projectile);audio.queue_command(bus,0x0e,cpu_x);
            return cpu_x;
        }
        return 0x68;
    }
    constexpr unsigned first_projectile=8;
    constexpr unsigned projectile_end=12;
    for (unsigned index=first_projectile;index<projectile_end;++index) {
        auto& shot=state_.sprites[index];
        if (shot.y<0xE8) continue;
        const bool left=(state_.scene_selector&0x10)!=0;
        shot.y=static_cast<std::uint8_t>(state_.sprites[0].y+3);
        shot.tile=0xBE;
        shot.x=static_cast<std::uint8_t>(state_.sprites[0].x+(left ? 0xF0 : 0x18));
        shot.attributes=left ? 0x40 : 0;
        const auto cpu_x=static_cast<std::uint8_t>(0x58+4*(index-first_projectile));
        const auto destination=static_cast<std::uint16_t>(0x200+cpu_x);
        // $EF07 stores X before $EF0B stores attributes. The shared sprite
        // writer has a different order and cannot express this routine.
        bus.write(destination,shot.y);
        bus.write(destination+1,shot.tile);
        bus.write(destination+3,shot.x);
        bus.write(destination+2,shot.attributes);
        spend_room_round(bus);
        bus.gameplay_event(GameplayEvent::Projectile);
        audio.queue_command(bus,0x0E,cpu_x);
        return cpu_x;
    }
    return 0x68;
}

} // namespace golgo13::decomp
