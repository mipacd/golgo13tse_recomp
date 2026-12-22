#include "encounter_object.hpp"
#include "encounter_manager.hpp"
#include "encounter_data_bus.hpp"
#include "encounter.hpp"
#include "frame_flow.hpp"
#include <cassert>

namespace golgo13::decomp {

bool EncounterObjectState::bind(BootBus& bus, std::uint16_t cpu_address) {
    if (!EncounterObjectAddress(cpu_address).supported()) return false;
    address = cpu_address; retained = true; synchronize(bus); return true;
}
void EncounterObjectState::synchronize(BootBus& bus) {
    if (!valid()) return;
    for (unsigned i=0; i<sprites.size(); ++i) {
        const auto base=static_cast<std::uint16_t>(EncounterObjectAddress(address).physical_address()+4*i);
        sprites[i]={bus.read(base),bus.read(base+1),bus.read(base+2),bus.read(base+3)};
    }
}
void EncounterObjectState::store(BootBus& bus, unsigned sprite, EncounterSpriteField field,
                                  std::uint8_t value) {
    assert(valid() && sprite < sprites.size());
    auto& target=sprites[sprite];
    switch (field) {
    case EncounterSpriteField::Y: target.y=value; break;
    case EncounterSpriteField::Tile: target.tile=value; break;
    case EncounterSpriteField::Attributes: target.attributes=value; break;
    case EncounterSpriteField::X: target.x=value; break;
    }
    bus.write(static_cast<std::uint16_t>(address+4*sprite+static_cast<unsigned>(field)),value);
}
void EncounterObjectState::export_legacy_state(BootBus& bus) const {
    if (!valid()) return;
    for (unsigned i=0; i<sprites.size(); ++i) {
        const auto base=static_cast<std::uint16_t>(address+4*i);
        const auto& sprite=sprites[i];
        bus.write(base,sprite.y); bus.write(base+1,sprite.tile);
        bus.write(base+2,sprite.attributes); bus.write(base+3,sprite.x);
    }
}

bool EncounterManager::load_encounter_visual(BootBus& hardware) {
    detail::EncounterDataBus bus(hardware,native_frame_supported_);
    if (!state_.object.bind(bus,state_.object_address)) { native_frame_supported_=false; return false; }
    auto& object=state_.object;
    const auto record=state_.current_record;
    auto glyph_tile=bus.read(static_cast<std::uint16_t>(record+2)); bus.write(0,glyph_tile);
    const auto glyph_attributes=bus.read(static_cast<std::uint16_t>(record+3)); bus.write(1,glyph_attributes);
    for (unsigned glyph=0; glyph<8; ++glyph) {
        object.store(bus,3+glyph,EncounterSpriteField::Tile,glyph_tile);
        object.store(bus,3+glyph,EncounterSpriteField::Attributes,glyph_attributes);
        ++glyph_tile; bus.write(0,glyph_tile); ++glyph_tile; bus.write(0,glyph_tile);
    }
    // Read after the glyph stores: the five-byte record may overlap them.
    const auto parameter=bus.read(static_cast<std::uint16_t>(record+4));
    const auto four=static_cast<std::uint8_t>(parameter << 2); bus.write(0,four);
    const auto offset=static_cast<std::uint8_t>((four << 1)+four); bus.write(0,offset);
    const auto visual=static_cast<std::uint16_t>(0x9A2A+offset);
    bus.write(0,static_cast<std::uint8_t>(visual)); bus.write(1,static_cast<std::uint8_t>(visual >> 8));
    if (visual != state_.visual_block_pointer) {
        state_.visual_block_pointer=visual;
        bus.write(0x70,static_cast<std::uint8_t>(visual)); bus.write(0x71,static_cast<std::uint8_t>(visual >> 8));
        struct LeadingPair { std::uint8_t tile, attributes, first_x, second_x; };
        const LeadingPair leading{bus.read(visual),bus.read(visual+1),bus.read(visual+2),bus.read(visual+3)};
        bus.write(0,leading.tile); bus.write(1,leading.attributes);
        bus.write(2,leading.first_x); bus.write(3,leading.second_x);
        object.store(bus,0,EncounterSpriteField::Tile,leading.tile);
        object.store(bus,0,EncounterSpriteField::Attributes,leading.attributes);
        object.store(bus,0,EncounterSpriteField::X,static_cast<std::uint8_t>(leading.first_x-state_.first_scroll_shadow));
        bus.write(2,leading.second_x);
        if (leading.tile != 0xFF) {
            bus.write(0,static_cast<std::uint8_t>(leading.tile+1));
            bus.write(0,static_cast<std::uint8_t>(leading.tile+2));
        }
        object.store(bus,1,EncounterSpriteField::Tile,leading.tile==0xFF ? 0xFF : static_cast<std::uint8_t>(leading.tile+2));
        object.store(bus,1,EncounterSpriteField::Attributes,leading.attributes);
        object.store(bus,1,EncounterSpriteField::X,static_cast<std::uint8_t>(leading.second_x-state_.first_scroll_shadow));
        struct TrailingSprite { std::uint8_t tile, attributes, x, first_leading_duration; };
        const TrailingSprite trailing{bus.read(visual+4),bus.read(visual+5),bus.read(visual+6),bus.read(visual+7)};
        bus.write(0,trailing.tile); bus.write(1,trailing.attributes);
        bus.write(2,trailing.x); bus.write(3,trailing.first_leading_duration);
        object.store(bus,2,EncounterSpriteField::Tile,trailing.tile);
        object.store(bus,2,EncounterSpriteField::Attributes,trailing.attributes);
        object.store(bus,2,EncounterSpriteField::X,static_cast<std::uint8_t>(trailing.x-state_.first_scroll_shadow));
        state_.animation_timer_a=state_.animation_index_a=state_.animation_timer_b=state_.animation_index_b=0;
        for (std::uint16_t address=0x408; address<=0x40B; ++address) bus.write(address,0);
    }
    state_.program_offset=0; bus.write(0x41B,0);
    import_legacy_state(bus);
    return native_frame_supported_;
}

bool EncounterManager::load_current_encounter_record(BootBus& hardware) {
    detail::EncounterDataBus bus(hardware,native_frame_supported_);
    if (!state_.object.bind(bus,state_.object_address)) { native_frame_supported_=false; return false; }
    const auto record=state_.current_record;
    const auto low=bus.read(record);
    state_.program_pointer=static_cast<std::uint16_t>((state_.program_pointer & 0xFF00) | low); bus.write(0x6E,low);
    const auto high=bus.read(static_cast<std::uint16_t>(record+1));
    state_.program_pointer=static_cast<std::uint16_t>(low | (high << 8)); bus.write(0x6F,high);
    if (!load_encounter_visual(bus)) return false;
    state_.text_tile_offset=0; bus.write(0x72,0);
    state_.script_state=0; bus.write(0x418,0);
    state_.clearing_step=0; bus.write(0x41C,0);
    state_.marker_delay=0; bus.write(0x41E,0);
    state_.stage_countdown=1; bus.write(0x411,1);
    state_.queued_tile_value=0xFF; bus.write(0x419,0xFF);
    import_legacy_state(bus);
    return native_frame_supported_;
}

bool EncounterManager::initialize_active_encounter(BootBus& hardware) {
    detail::EncounterDataBus bus(hardware,native_frame_supported_);
    if (!state_.object.bind(bus,state_.object_address)) { native_frame_supported_=false; return false; }
    auto& object=state_.object;
    const auto list=encounter_program_list_address(bus,state_.encounter_id);
    state_.current_record=state_.program_list_base=list;
    bus.write(0x6C,static_cast<std::uint8_t>(list)); bus.write(0x6A,static_cast<std::uint8_t>(list));
    bus.write(0x6D,static_cast<std::uint8_t>(list >> 8)); bus.write(0x6B,static_cast<std::uint8_t>(list >> 8));
    state_.visual_block_pointer=0xFFFF; bus.write(0x70,0xFF); bus.write(0x71,0xFF);
    object.store(bus,11,EncounterSpriteField::Y,0x5E);
    object.store(bus,11,EncounterSpriteField::Tile,0xFF);
    object.store(bus,11,EncounterSpriteField::Attributes,0);
    object.store(bus,11,EncounterSpriteField::X,static_cast<std::uint8_t>(0xC0-state_.first_scroll_shadow));
    std::uint8_t row_y=0x38, x=static_cast<std::uint8_t>(0x30-state_.first_scroll_shadow);
    bus.write(0,row_y); bus.write(2,0x30); bus.write(2,x); bus.write(3,8);
    for (unsigned glyph=0; glyph<8; ++glyph) {
        if (glyph==4) {
            row_y=static_cast<std::uint8_t>(row_y+0x10); x=static_cast<std::uint8_t>(x+0xE0);
            bus.write(0,row_y); bus.write(2,x);
        }
        object.store(bus,3+glyph,EncounterSpriteField::Y,row_y);
        object.store(bus,3+glyph,EncounterSpriteField::Tile,0xFF);
        object.store(bus,3+glyph,EncounterSpriteField::X,x);
        x=static_cast<std::uint8_t>(x+8); bus.write(2,x);
        bus.write(1,static_cast<std::uint8_t>(bus.read(1)+1));
        bus.write(1,static_cast<std::uint8_t>(bus.read(1)+1)); bus.write(3,static_cast<std::uint8_t>(7-glyph));
    }
    object.store(bus,2,EncounterSpriteField::Y,row_y);
    object.store(bus,0,EncounterSpriteField::Y,static_cast<std::uint8_t>(row_y-0x10));
    object.store(bus,1,EncounterSpriteField::Y,static_cast<std::uint8_t>(row_y-0x10));
    return load_current_encounter_record(bus);
}

bool EncounterManager::leave_current_encounter(BootBus& bus) {
    // $8CA1: hide the complete object in ascending OAM-byte order.
    if (!state_.object.bind(bus,state_.object_address)) {
        native_frame_supported_=false;
        return false;
    }
    for (unsigned sprite=0; sprite<state_.object.sprites.size(); ++sprite) {
        state_.object.store(bus,sprite,EncounterSpriteField::Y,0xF0);
        state_.object.store(bus,sprite,EncounterSpriteField::Tile,0xF0);
        state_.object.store(bus,sprite,EncounterSpriteField::Attributes,0xF0);
        state_.object.store(bus,sprite,EncounterSpriteField::X,0xF0);
    }
    // A valid allocation can overlap $0403/$0414. Read their live values
    // after hiding, rather than retaining an earlier bank or scroll value.
    import_legacy_state(bus);
    const auto control=static_cast<std::uint8_t>(bus.read(0xFF)&0xFD);
    bus.write(0xFF,control);
    bus.write(0x2000,control);
    state_.first_scroll_shadow=state_.saved_scroll;
    bus.write(0xFD,state_.first_scroll_shadow);
    restore_ppu_scroll(bus);
    bus.write(0x010D,0);
    state_.route=BankThreeRoute::None;
    bus.write(0x0402,0);
    state_.prg_bank_shadow=state_.return_prg_bank;
    bus.write(0xFB,state_.prg_bank_shadow);
    import_legacy_state(bus);
    return native_frame_supported_;
}

void EncounterManager::advance_record_wait(BootBus& bus, std::uint8_t held_buttons) {
    if ((held_buttons & 1)==0) { advance_wait_marker(bus); import_legacy_state(bus); return; }
    state_.text_tile_offset=0; bus.write(0x72,0);
    state_.clearing_step=1; bus.write(0x41C,1);
    if (!load_encounter_visual(bus)) native_frame_supported_=false;
}

bool EncounterManager::hide_encounter_marker(BootBus& bus) {
    if (!state_.object.bind(bus,state_.object_address)) { native_frame_supported_=false; return false; }
    state_.object.store(bus,11,EncounterSpriteField::Tile,0xFF);
    state_.object.store(bus,11,EncounterSpriteField::X,static_cast<std::uint8_t>(0xC0-state_.first_scroll_shadow));
    state_.marker_delay=0; bus.write(0x41E,0);
    import_legacy_state(bus); return true;
}

void EncounterManager::advance_button_wait(BootBus& bus, std::uint8_t held_buttons) {
    if ((held_buttons & 1)!=0) {
        ++state_.program_offset; bus.write(0x41B,state_.program_offset);
        state_.clearing_step=1; bus.write(0x41C,1);
        state_.text_tile_offset=0; bus.write(0x72,0);
    } else advance_wait_marker(bus);
    import_legacy_state(bus);
}

void EncounterManager::begin_button_wait(BootBus& bus, std::uint8_t held_buttons) {
    if (!hide_encounter_marker(bus)) return;
    state_.script_state=1; bus.write(0x418,1);
    advance_button_wait(bus,held_buttons);
}

EncounterRecordAdvance EncounterManager::begin_next_record(BootBus& hardware, bool has_tile_byte) {
    detail::EncounterDataBus bus(hardware,native_frame_supported_);
    if (!state_.object.bind(bus,state_.object_address)) {
        native_frame_supported_=false; return EncounterRecordAdvance::EndOfList;
    }
    if (has_tile_byte) {
        ++state_.program_offset; bus.write(0x41B,state_.program_offset);
        const auto tile=bus.read(static_cast<std::uint16_t>(state_.program_pointer+state_.program_offset));
        state_.object.store(bus,0,EncounterSpriteField::Tile,tile);
        state_.object.store(bus,1,EncounterSpriteField::Tile,static_cast<std::uint8_t>(tile+2));
    }
    state_.current_record=static_cast<std::uint16_t>(state_.current_record+5);
    bus.write(0x6C,static_cast<std::uint8_t>(state_.current_record));
    bus.write(0x6D,static_cast<std::uint8_t>(state_.current_record >> 8));
    const auto low=bus.read(state_.current_record);
    bus.write(0x6E,low);
    // The high-byte read follows the low store, including source aliases.
    const auto high=bus.read(static_cast<std::uint16_t>(state_.current_record+1));
    bus.write(0x6F,high); state_.program_pointer=static_cast<std::uint16_t>(low | (high << 8));
    if (low==0xFF && high==0xFF) { import_legacy_state(bus); return EncounterRecordAdvance::EndOfList; }
    state_.script_state=2; bus.write(0x418,2);
    if (!hide_encounter_marker(bus)) return EncounterRecordAdvance::EndOfList;
    const auto held=bus.read(0x10B);
    advance_record_wait(bus,held);
    return (held & 1)!=0 ? EncounterRecordAdvance::Ready : EncounterRecordAdvance::Waiting;
}

} // namespace golgo13::decomp
