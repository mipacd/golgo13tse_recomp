#include "room_code_zero_action.hpp"
#include "sprite_motion.hpp"
#include "cpu_data_source.hpp"
#include "maze_preview_bus.hpp"

namespace golgo13::decomp {
namespace {

// Transient CPU OAM view. Other managers retain their own persistent sprite
// state; this pass publishes component writes to the shared frame buffer.
class ObjectOamFrame {
public:
    explicit ObjectOamFrame(BootBus& bus) {
        for (unsigned i=0;i<sprites_.size();++i)
            sprites_[i]={bus.read(0x200+4*i),bus.read(0x201+4*i),
                         bus.read(0x202+4*i),bus.read(0x203+4*i)};
    }
    void store(BootBus& bus, std::uint8_t offset, std::uint8_t value) {
        auto& sprite=sprites_[offset/4];
        switch (offset&3) {
        case 0: sprite.y=value; break;
        case 1: sprite.tile=value; break;
        case 2: sprite.attributes=value; break;
        case 3: sprite.x=value; break;
        }
        bus.write(0x200+offset,value);
    }
private:
    std::array<SpriteRecord,64> sprites_{};
};

struct ObjectRenderCursor {
    std::uint8_t source_low=0x10, records_remaining=0, component=0;
    std::uint8_t origin_y=0, origin_x=0, cpu_x=0;
    std::uint16_t image=0, destination=0;
    void image_low(BootBus& bus, std::uint8_t value) {
        image=static_cast<std::uint16_t>((image&0xFF00)|value); bus.write(2,value);
    }
    void image_high(BootBus& bus, std::uint8_t value) {
        image=static_cast<std::uint16_t>((image&0xFF)|(value<<8)); bus.write(3,value);
    }
};

bool clips(std::uint8_t origin, std::uint8_t delta, std::uint8_t result) {
    return ((origin^delta)&0x80)!=0 && ((origin^result)&0x80)!=0;
}
}

std::optional<std::uint8_t> RoomCodeZeroActionManager::render_objects_unchecked(
    BootBus& bus, std::uint8_t render_class, std::uint8_t gameplay_phase) {
    // The enclosing phase can publish $0300 after this manager was imported.
    // Its explicit selector is authoritative at entry; later pixel spills
    // still update this header through the typed record writer.
    state_.object_type_codes[15]=render_class;
    ObjectOamFrame oam(bus);
    ObjectRenderCursor cursor;
    const auto pair=static_cast<std::uint16_t>(0xC347+static_cast<std::uint8_t>(render_class<<1));
    auto clear_offset=bus.read(pair), clear_count=bus.read(static_cast<std::uint16_t>(pair+1));
    while (clear_count!=0) {
        oam.store(bus,clear_offset,0xF0); ++clear_offset; --clear_count;
    }
    cursor.cpu_x=clear_offset;
    cursor.records_remaining=state_.active_object_count;
    if (cursor.records_remaining==0) return cursor.cpu_x;
    bus.write(8,cursor.records_remaining);
    state_.object_dispatch_pointer_low=cursor.source_low;
    bus.write(0,cursor.source_low); bus.write(1,3);
    const auto emit = [&](std::uint8_t component, std::uint8_t value) {
        const auto address=static_cast<std::uint16_t>(cursor.destination+component);
        if (address<0x300) oam.store(bus,static_cast<std::uint8_t>(address-0x200),value);
        else write_object_memory(bus,address,value);
    };
    do {
        const auto slot=static_cast<std::uint8_t>(static_cast<std::uint8_t>(cursor.source_low-0x10)>>4);
        if (object_record(slot)[3]!=0 && (object_record(slot)[0]&0x80)!=0) {
            // $C3FC publishes the list before its indirect reads. Sources
            // can alias the cleared OAM, pointer words or current record.
            const unsigned table=gameplay_phase<0x10 ? 0xA800 : gameplay_phase<0x20 ? 0xB200 : 0xB580;
            const unsigned entry=table+2*(object_record(slot)[0]&0x3F);
            const auto list_low=bus.read(static_cast<std::uint16_t>(entry));
            const auto list_high=bus.read(static_cast<std::uint16_t>(entry+1));
            cursor.image_low(bus,list_low); cursor.image_high(bus,list_high);
            const detail::CpuDataSource list(cursor.image);
            const auto variant=static_cast<std::uint8_t>((object_record(slot)[5]&0x1F)<<1);
            const auto low=list.read(bus,variant);
            const auto high=list.read(bus,static_cast<std::uint8_t>(variant+1));
            if (!low || !high) return std::nullopt;
            cursor.cpu_x=*low;
            cursor.image_high(bus,*high); cursor.image_low(bus,*low);
            const detail::CpuDataSource header(cursor.image);
            const auto extent=header.read(bus,1);
            if (!extent) return std::nullopt;
            write_object_record_byte(bus,slot,15,*extent);
            const auto pixels=static_cast<std::uint16_t>(cursor.image+2);
            cursor.image_low(bus,static_cast<std::uint8_t>(pixels));
            cursor.image_high(bus,static_cast<std::uint8_t>(pixels>>8));
            const auto base=static_cast<std::uint8_t>(object_record(slot)[3]&0xFC);
            cursor.destination=static_cast<std::uint16_t>(0x200+base);
            bus.write(4,base); bus.write(5,2);
            const auto flags=object_record(slot)[4];
            if (flags!=0) {
                cursor.cpu_x=flags&0x3F; // Zero here means 256 sprite visits.
                cursor.origin_x=object_record(slot)[2]; bus.write(7,cursor.origin_x);
                cursor.origin_y=object_record(slot)[1]; bus.write(6,cursor.origin_y);
                cursor.component=0;
                const detail::CpuDataSource data(cursor.image);
                do {
                    const auto dy=data.read(bus,cursor.component);
                    if (!dy) return std::nullopt;
                    const unsigned y_sum=unsigned(cursor.origin_y)+*dy;
                    const auto y=static_cast<std::uint8_t>(y_sum);
                    if (clips(cursor.origin_y,*dy,y)) {
                        emit(cursor.component,0xF0);
                        cursor.component=static_cast<std::uint8_t>(cursor.component+4);
                    } else {
                        emit(cursor.component,y); ++cursor.component;
                        const auto tile=data.read(bus,cursor.component);
                        if (!tile) return std::nullopt;
                        emit(cursor.component,*tile); ++cursor.component;
                        const auto attributes=data.read(bus,cursor.component);
                        if (!attributes) return std::nullopt;
                        emit(cursor.component,*attributes); ++cursor.component;
                        const auto dx=data.read(bus,cursor.component);
                        if (!dx) return std::nullopt;
                        // $C3CC preserves carry from the Y ADC.
                        const auto x=static_cast<std::uint8_t>(cursor.origin_x+*dx+(y_sum>255));
                        if (clips(cursor.origin_x,*dx,x))
                            emit(static_cast<std::uint8_t>(cursor.component-3),0xF0);
                        else emit(cursor.component,x);
                        ++cursor.component;
                    }
                    --cursor.cpu_x;
                } while (cursor.cpu_x!=0);
            }
        }
        cursor.source_low=static_cast<std::uint8_t>(cursor.source_low+16);
        state_.object_dispatch_pointer_low=cursor.source_low; bus.write(0,cursor.source_low);
        --cursor.records_remaining; bus.write(8,cursor.records_remaining);
    } while (cursor.records_remaining!=0);
    return cursor.cpu_x;
}

bool RoomCodeZeroActionManager::supports_object_rendering(BootBus& bus,
    std::uint8_t gameplay_phase) const {
    detail::MazePreviewBus overlay(bus); auto preview=*this;
    return preview.render_objects_unchecked(overlay,state_.object_type_codes[15],gameplay_phase).has_value();
}

std::optional<std::uint8_t> RoomCodeZeroActionManager::render_bank_six_objects(
    BootBus& bus, std::uint8_t render_class, std::uint8_t gameplay_phase) {
    detail::MazePreviewBus overlay(bus); auto preview=*this;
    if (!preview.render_objects_unchecked(overlay,render_class,gameplay_phase)) return std::nullopt;
    return render_objects_unchecked(bus,render_class,gameplay_phase);
}

} // namespace golgo13::decomp
