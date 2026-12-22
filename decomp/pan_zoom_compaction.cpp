#include "pan_zoom.hpp"

namespace golgo13::decomp {

// Offset zero denotes $0410. The active pan/zoom view owns retained scene
// bytes and shares named control/HUD fields rather than copying their state.
std::uint8_t PanZoomManager::compaction_tail_byte(unsigned offset) const {
    if (offset < 0x80) return state_.retained_scene_work[offset];
    if (offset >= 0xA0) return state_.hud_tiles[offset - 0xA0];
    if (offset >= 0x90 && offset < 0x98) return state_.target_codes[offset - 0x90];
    switch (offset) {
    case 0x80: return state_.shot.state;
    case 0x81: return state_.shot.stage;
    case 0x82: return state_.shot.duration;
    case 0x83: return state_.camera.delta_y;
    case 0x84: return state_.camera.delta_x;
    case 0x85: return state_.exit_stage;
    case 0x86: return state_.exit_frame;
    case 0x87: return state_.failure_status;
    case 0x88: return state_.failure_frame;
    case 0x89: return state_.failure_work_499;
    case 0x8A: return state_.countdown_frame;
    case 0x8B: case 0x8C: case 0x8D: return state_.countdown_digits[offset - 0x8B];
    case 0x8E: return state_.countdown_remaining;
    case 0x8F: return state_.reserved_49f;
    case 0x98: return state_.target_hud_request;
    case 0x99: return state_.health_warning_latch;
    case 0x9A: return state_.special_variant;
    case 0x9B: return state_.special_work_ab;
    case 0x9C: return state_.special_work_ac;
    case 0x9D: return state_.work_ad;
    case 0x9E: return static_cast<std::uint8_t>(state_.saved_ammunition);
    default: return static_cast<std::uint8_t>(state_.saved_ammunition >> 8); // $04AF, offset $9F
    }
}

void PanZoomManager::store_compaction_tail_byte(BootBus& bus, unsigned offset,
                                               std::uint8_t value) {
    if (offset < 0x80) state_.retained_scene_work[offset] = value;
    else if (offset >= 0xA0) state_.hud_tiles[offset - 0xA0] = value;
    else if (offset >= 0x90 && offset < 0x98) state_.target_codes[offset - 0x90] = value;
    else switch (offset) {
    case 0x80: state_.shot.state = value; break;
    case 0x81: state_.shot.stage = value; break;
    case 0x82: state_.shot.duration = value; break;
    case 0x83: state_.camera.delta_y = value; break;
    case 0x84: state_.camera.delta_x = value; break;
    case 0x85: state_.exit_stage = value; break;
    case 0x86: state_.exit_frame = value; break;
    case 0x87: state_.failure_status = value; break;
    case 0x88: state_.failure_frame = value; break;
    case 0x89: state_.failure_work_499 = value; break;
    case 0x8A: state_.countdown_frame = value; break;
    case 0x8B: case 0x8C: case 0x8D: state_.countdown_digits[offset - 0x8B] = value; break;
    case 0x8E: state_.countdown_remaining = value; break;
    case 0x8F: state_.reserved_49f = value; break;
    case 0x98: state_.target_hud_request = value; break;
    case 0x99: state_.health_warning_latch = value; break;
    case 0x9A: state_.special_variant = value; break;
    case 0x9B: state_.special_work_ab = value; break;
    case 0x9C: state_.special_work_ac = value; break;
    case 0x9D: state_.work_ad = value; break;
    case 0x9E:
        state_.saved_ammunition = static_cast<std::uint16_t>((state_.saved_ammunition & 0xFF00) | value);
        break;
    default: // Offset $9F is the high byte at $04AF.
        state_.saved_ammunition = static_cast<std::uint16_t>((state_.saved_ammunition & 0xFF) | (value << 8));
        break;
    }
    bus.write(static_cast<std::uint16_t>(0x410 + offset), value);
}

bool PanZoomManager::remove_selected_object(BootBus& bus) {
    // $C43D: retain low-byte pointer arithmetic, ascending copy order and
    // descending tail clear. The count can wrap independently of the pointer.
    if ((state_.source & 0xFF0F) != 0x0300) return false;
    const auto low = static_cast<std::uint8_t>(state_.source);
    unsigned source = static_cast<std::uint8_t>(low + 16);
    const unsigned count = static_cast<std::uint8_t>((state_.object_count << 4) - low);
    if (count == 0) source = low;
    std::array<EnemyDamageState,16> moved{};
    for(unsigned i=0;i<15;++i)moved[i+1]=state_.objects[i].enemy_damage;
    const unsigned last = source + (count == 0 ? 15 : count - 1);
    // Aligned lows and lengths are multiples of sixteen. Their maximum
    // exclusive end is $1E0 relative to $0300, entirely within typed storage.
    store_work_byte(bus, 2, low);
    store_work_byte(bus, 4, static_cast<std::uint8_t>(low + 16));
    store_work_byte(bus, 3, 3); store_work_byte(bus, 5, 3);
    if (count == 0) store_work_byte(bus, 4, low);
    for (unsigned i = 0; i < count; ++i) {
        const auto value = page_record_byte((source + i) / 16, (source + i) & 15);
        store_page_record_byte(bus, (low + i) / 16, (low + i) & 15, value);
    }
    for(unsigned i=0;i<count;i+=16) {
        const auto from=(source+i)/16,to=(low+i)/16;
        if(to>0 && to<16)state_.objects[to-1].enemy_damage=from<16 ? moved[from] : EnemyDamageState{};
    }
    for (unsigned i = 0; i < 16; ++i)
        store_page_record_byte(bus, (last - i) / 16, (last - i) & 15, 0);
    if(last/16>0 && last/16<16)state_.objects[last/16-1].enemy_damage={};
    --state_.object_count; bus.write(0x301, state_.object_count);
    store_work_byte(bus, 0, static_cast<std::uint8_t>(low - 16));
    return true;
}

} // namespace golgo13::decomp
