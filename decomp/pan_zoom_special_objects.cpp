#include "pan_zoom.hpp"

#include "audio_sequence.hpp"
#include "room_manager.hpp"
#include "maze_preview_bus.hpp"

namespace golgo13::decomp {
namespace {

// $C4EB reads its switchable palette data in physical bank two. During
// admission, apply RAM stores to the caller's private overlay while keeping
// mapper writes private. Missing physical bytes must decline the transaction.
class ImpactPalettePreview final : public BootBus {
public:
    GameplayRules gameplay_rules() const noexcept override {return source_.gameplay_rules();}
    ActorViewport actor_viewport(std::uint8_t room,std::uint8_t phase,std::uint16_t camera) const noexcept override {return source_.actor_viewport(room,phase,camera);}
    const ActorSpawnAssets* actor_spawn_assets() const noexcept override {return source_.actor_spawn_assets();}
    const ActorHitboxAssets* actor_hitbox_assets() const noexcept override {return source_.actor_hitbox_assets();}
    explicit ImpactPalettePreview(BootBus& source) : source_(source) {}
    bool valid() const noexcept { return valid_; }
    std::uint8_t read(std::uint16_t address) override {
        if (address >= 0x8000 && address < 0xC000) {
            if (const auto value = source_.read_prg_bank(2, address)) return *value;
            valid_ = false; return 0;
        }
        return source_.read(address);
    }
    void write(std::uint16_t address, std::uint8_t value) override {
        if (address < 0x800) source_.write(address, value);
    }
    void wait_for_vblank() override {}
    void set_interrupts_enabled(bool) override {}
    void set_stack_pointer(std::uint8_t) override {}
private:
    BootBus& source_;
    bool valid_ = true;
};

} // namespace

bool PanZoomManager::restore_impact_palette(BootBus& bus, const RoomManager& rooms, bool preflight) {
    if (preflight) {
        ImpactPalettePreview preview(bus);
        rooms.load_palette(preview);
        if (!preview.valid()) return false;
    } else {
        // Removing the enclosing rehearsal must not remove its physical-bank
        // availability check. Keep this small palette proof on the rare
        // impact restore; its RAM/mapper effects stay private.
        if(bus.execution_contract()==ExecutionContract::ExclusiveUpdate) {
            detail::MazePreviewBus memory(bus);ImpactPalettePreview preview(memory);
            rooms.load_palette(preview);
            if(!preview.valid())return false;
        }
        rooms.load_palette(bus);
    }
    for (unsigned i = 0; i < state_.palette.size(); ++i) state_.palette[i] = bus.read(0x140+i);
    return true;
}

std::optional<std::uint8_t> PanZoomManager::activate_impact_object(BootBus& bus,
    AudioSequenceManager& audio, const RoomManager& rooms, std::uint8_t cpu_x, bool preflight) {
    // $8EA2/$8F1E: replace the previous physical type-one marker first.
    if (state_.impact_active != 0) {
        state_.literal = static_cast<std::uint16_t>((state_.literal & 0xFF00) | (state_.source & 0xFF));
        bus.write(6, static_cast<std::uint8_t>(state_.literal));
        const auto high = static_cast<std::uint8_t>(state_.source >> 8);
        const auto destination = state_.destination;
        const auto fourth = state_.records_remaining, fifth = state_.packed_coordinate;
        store_work_byte(bus, 0, 0x10); store_work_byte(bus, 1, 3);
        for (unsigned old = 0; old < state_.objects.size(); ++old) {
            if ((object_record_view(old).type() & 0x3F) == 1) {
                if (static_cast<std::uint8_t>(state_.source) < static_cast<std::uint8_t>(state_.literal)) {
                    state_.literal = static_cast<std::uint16_t>((state_.literal & 0xFF00) |
                        static_cast<std::uint8_t>(state_.literal - 16));
                    bus.write(6, static_cast<std::uint8_t>(state_.literal));
                }
                if (!remove_selected_object(bus)) return std::nullopt;
                break;
            }
            const auto next = static_cast<std::uint8_t>(state_.source + 16);
            if (next == 0) break; // $8F39 branches before the source-byte store.
            store_work_byte(bus, 0, next);
        }
        if (!restore_impact_palette(bus, rooms, preflight)) return std::nullopt;
        cpu_x = 0x20;
        state_.impact_active = 0; bus.write(0x35, 0);
        store_work_byte(bus, 5, fifth); store_work_byte(bus, 4, fourth);
        store_work_byte(bus, 3, static_cast<std::uint8_t>(destination >> 8));
        store_work_byte(bus, 2, static_cast<std::uint8_t>(destination));
        store_work_byte(bus, 1, high); store_work_byte(bus, 0, static_cast<std::uint8_t>(state_.literal));
    }
    if (state_.source < 0x300 || state_.source > 0x3F0 || (state_.source & 15) != 0) return std::nullopt;
    const unsigned slot = selected_object_slot();
    if ((object_record_view(slot).type() & 0x80) == 0) {
        if (!remove_selected_object(bus)) return std::nullopt;
        return 0;
    }
    store_object_byte(bus, slot, 7, 0x40);
    state_.impact_active = 1; bus.write(0x35, 1);
    store_object_byte(bus, slot, 0, 0xC1); store_object_byte(bus, slot, 4, 1);
    store_object_byte(bus, slot, 5, 0); store_object_byte(bus, slot, 12, 1);
    store_object_byte(bus, slot, 13, 0xFF);
    audio.queue_command(bus, 0x41, cpu_x);
    const auto x = object_record_view(slot).screen_x();
    store_object_byte(bus, slot, 14, static_cast<std::uint8_t>(object_record_view(slot).state_byte_0e() |
        (x >= 0x60 && x < 0xA0 ? 0 : 1)));
    return cpu_x;
}

std::optional<std::uint8_t> PanZoomManager::spawn_impact_object(BootBus& bus,
    AudioSequenceManager& audio, const RoomManager& rooms, std::uint8_t cpu_x, bool preflight) {
    // $AAD5: append without clearing the old contents of the physical record.
    if (state_.object_count >= 15) return cpu_x;
    const auto saved_low = static_cast<std::uint8_t>(state_.source);
    const unsigned slot = state_.object_count;
    ++state_.object_count; bus.write(0x301, state_.object_count);
    store_work_byte(bus, 0, static_cast<std::uint8_t>(state_.object_count << 4));
    const unsigned x = unsigned(state_.camera.fine) + 0xB0;
    store_object_byte(bus, slot, 10, static_cast<std::uint8_t>(x));
    const unsigned page = unsigned(state_.camera.coarse) + (x >> 8);
    store_object_byte(bus, slot, 9, static_cast<std::uint8_t>(page & 3));
    // AND #3 preserves carry from ADC coarse: $AAFE has no CLC.
    store_object_byte(bus, slot, 11,
        static_cast<std::uint8_t>(state_.camera.vertical + 0x18 + (page > 255)));
    store_object_byte(bus, slot, 0, 0xC1); store_object_byte(bus, slot, 1, 0x18);
    store_object_byte(bus, slot, 2, 0xB0); store_object_byte(bus, slot, 14, 0x80);
    const auto result = activate_impact_object(bus, audio, rooms, cpu_x, preflight);
    if (!result) return std::nullopt;
    store_work_byte(bus, 0, saved_low);
    return result;
}

std::uint8_t PanZoomManager::spawn_object_burst(BootBus& bus, unsigned slot,
    AudioSequenceManager& audio, std::uint8_t& cpu_x) {
    // $A89A: four $56 records, not a variable number of child objects.
    if (state_.object_count >= 12) return 0xFF;
    const auto saved = state_.destination;
    const unsigned first = state_.object_count;
    store_work_byte(bus, 2, static_cast<std::uint8_t>(first + 1));
    state_.object_count = static_cast<std::uint8_t>(first + 4); bus.write(0x301, state_.object_count);
    store_work_byte(bus, 2, static_cast<std::uint8_t>((first + 1) << 4)); store_work_byte(bus, 3, 3);
    for (unsigned child = 0; child < 4; ++child) {
        if (child != 0) store_work_byte(bus, 2, static_cast<std::uint8_t>(state_.destination + 16));
        for (unsigned offset = 0; offset < 9; ++offset)
            store_object_byte(bus, first + child, offset, bus.read(0xA92F + 9*child + offset));
    }
    const auto parent = object_record_view(slot);
    const unsigned x = unsigned(parent.world_x_offset()) + 4;
    for (unsigned child = 0; child < 4; ++child)
        store_object_byte(bus, first + child, 13, static_cast<std::uint8_t>(x));
    for (unsigned child = 0; child < 4; ++child)
        store_object_byte(bus, first + child, 12,
            static_cast<std::uint8_t>((parent.world_x_page_flags() + (x >> 8)) & 3));
    for (unsigned child = 0; child < 4; ++child)
        store_object_byte(bus, first + child, 14, parent.world_y());
    cpu_x = static_cast<std::uint8_t>(first << 4); audio.queue_command(bus, 0x3B, cpu_x);
    state_.work_ad = 1; bus.write(0x4AD, 1);
    store_work_byte(bus, 3, static_cast<std::uint8_t>(saved >> 8));
    store_work_byte(bus, 2, static_cast<std::uint8_t>(saved));
    return 0;
}

void PanZoomManager::change_repositioning_action(BootBus& bus, unsigned slot, SpriteMotionManager& sprites) {
    // $A0DA: count completed entries, then alternate the reposition side.
    const auto object = object_record_view(slot);
    if (object.action_state() != 4 && (object.action_state() & 1) == 0) {
        store_object_byte(bus, slot, 7, object.action_state() | 1);
        ++state_.special_work_ac; bus.write(0x4AC, state_.special_work_ac);
        const unsigned threshold = (state_.special_variant & 0x7F) == 3 ? 3 : 2;
        if ((state_.special_variant & 0x80) == 0 && state_.special_work_ac == threshold) {
            state_.special_variant |= 0x80; bus.write(0x4AA, state_.special_variant);
        }
    } else {
        if (object.action_state() != 4) store_object_byte(bus, slot, 7, 4);
        const unsigned variant = state_.special_variant & 0x7F;
        store_work_byte(bus, 4, bus.read(0xA19C + variant));
        auto random = sprites.next_random_value(bus);
        if (random >= 0xC0 || variant == 1) random &= 0x7F;
        store_work_byte(bus, 5, random);
        if ((object.work_0c_0d(0) & 0x80) != 0) {
            const unsigned x = 0x80 + unsigned(random);
            store_object_byte(bus, slot, 10, static_cast<std::uint8_t>(x));
            store_object_byte(bus, slot, 9,
                static_cast<std::uint8_t>((state_.records_remaining + (x >> 8)) & 3));
            store_object_byte(bus, slot, 12, object.work_0c_0d(0) & 0x7F);
        } else {
            store_object_byte(bus, slot, 10, static_cast<std::uint8_t>(0x80 - random));
            store_object_byte(bus, slot, 9,
                static_cast<std::uint8_t>(state_.records_remaining - (random > 0x80)) & 3);
            store_object_byte(bus, slot, 12, object.work_0c_0d(0) | 0x80);
        }
    }
    store_object_byte(bus, slot, 14, 0);
}

std::optional<std::uint8_t> PanZoomManager::advance_special_object(BootBus& bus,
    std::uint16_t target, unsigned slot, AudioSequenceManager& audio, SpriteMotionManager& sprites,
    const RoomManager& rooms, std::uint8_t frame, std::uint8_t cpu_x, bool preflight) {
    const auto object = object_record_view(slot);
    if (target == 0x8DFF) {
        if (object.work_0c_0d(0) != 0) {
            store_object_byte(bus, slot, 12, static_cast<std::uint8_t>(object.work_0c_0d(0) - 1));
            return cpu_x;
        }
        store_object_byte(bus, slot, 13, static_cast<std::uint8_t>(object.work_0c_0d(1) + 1));
        if (object.work_0c_0d(1) >= bus.read(0x8E7F)) {
            const auto source = state_.source, destination = state_.destination;
            if (!restore_impact_palette(bus, rooms, preflight)) return std::nullopt;
            store_work_byte(bus, 3, static_cast<std::uint8_t>(destination >> 8));
            store_work_byte(bus, 2, static_cast<std::uint8_t>(destination));
            store_work_byte(bus, 1, static_cast<std::uint8_t>(source >> 8));
            store_work_byte(bus, 0, static_cast<std::uint8_t>(source));
            state_.impact_active = 0; bus.write(0x35, 0);
            if (!remove_selected_object(bus)) return std::nullopt;
            return 0;
        }
        const auto index = static_cast<std::uint8_t>(object.work_0c_0d(1) << 1);
        store_object_byte(bus, slot, 12, bus.read(0x8E80 + index));
        cpu_x = bus.read(0x8E81 + index);
        if ((object.state_byte_0e() & 1) != 0) cpu_x = static_cast<std::uint8_t>(cpu_x + 8);
        for (unsigned repeat = 0; repeat < 4; ++repeat)
            for (unsigned offset = 0; offset < 4; ++offset) {
                const auto value = bus.read(0x8E92 + cpu_x + offset);
                state_.palette[4*repeat + offset] = value; bus.write(0x140 + 4*repeat + offset, value);
            }
        return cpu_x;
    }
    if (target == 0xA71D) {
        if ((frame & 1) != 0) return cpu_x;
        if (object.animation_wait() == 0x20) {
            const bool variant_four = (state_.special_variant & 0x7F) == 4;
            const bool activate = variant_four ? object.action_state() == 6 : object.action_state() == 4;
            if (object.action_state() == 6) { state_.work_ad = 0; bus.write(0x4AD, 0); }
            if (activate) {
                if ((object.type() & 0x80) != 0)
                    return activate_impact_object(bus, audio, rooms, cpu_x, preflight);
                const auto result = spawn_impact_object(bus, audio, rooms, cpu_x, preflight);
                if (!result) return std::nullopt;
            }
            if (!remove_selected_object(bus)) return std::nullopt;
            return 0;
        }
        store_work_byte(bus, 4, bus.read(0xA812 + object.action_state()));
        store_work_byte(bus, 5, bus.read(0xA813 + object.action_state()));
        store_work_byte(bus, 4, static_cast<std::uint8_t>(object.animation_wait() + state_.records_remaining));
        store_work_byte(bus, 5, static_cast<std::uint8_t>(object.animation_wait() + state_.packed_coordinate));
        const auto dx = bus.read(0xA81A + state_.records_remaining);
        const unsigned x = unsigned(dx) + object.work_0c_0d(1);
        store_object_byte(bus, slot, 10, static_cast<std::uint8_t>(x));
        auto page = object.work_0c_0d(0);
        if ((dx & 0x80) == 0 && x > 255) page = static_cast<std::uint8_t>(page + 1) & 3;
        if ((dx & 0x80) != 0 && x <= 255) page = static_cast<std::uint8_t>(page - 1) & 3;
        store_object_byte(bus, slot, 9, page);
        store_object_byte(bus, slot, 11,
            static_cast<std::uint8_t>(bus.read(0xA81A + state_.packed_coordinate) + object.state_byte_0e()));
        store_object_byte(bus, slot, 5, bus.read(0xA7F2 + object.animation_wait()));
        store_object_byte(bus, slot, 8, static_cast<std::uint8_t>(object.animation_wait() + 1));
        return project_object(bus);
    }
    const auto select_script = [&]() {
        const unsigned address = (target == 0xA0AB ? 0xA1A0 : 0xA6FC) + 2*(object.action_state() & 0x1F);
        store_work_byte(bus, 2, bus.read(address)); store_work_byte(bus, 3, bus.read(address+1));
    };
    select_script();
    if (object.animation_wait() == 0) {
        const auto finished = next_object_script_stage(bus, slot);
        if (!finished) return std::nullopt;
        if (*finished) {
            if (target == 0xA0AB) change_repositioning_action(bus, slot, sprites);
            else {
                std::uint8_t action;
                if (object.action_state() == 2) action = sprites.next_random_value(bus) & 1;
                else if ((sprites.next_random_value(bus) & 3) == 0) {
                    store_object_byte(bus, slot, 8, sprites.next_random_value(bus) & 0x0F); action = 2;
                } else action = (object.action_state() ^ 0xFF) & 1;
                store_object_byte(bus, slot, 7, action); store_object_byte(bus, slot, 14, 0);
                if (action == 2 && state_.work_ad == 0) spawn_object_burst(bus, slot, audio, cpu_x);
            }
            select_script();
        }
        if (!load_object_script_frame(bus, slot)) return std::nullopt;
        if (target == 0xA0AB && object.action_state() == 4 && object.graphic_index() == 0x0A) {
            if (state_.work_ad != 0 || spawn_object_burst(bus, slot, audio, cpu_x) != 0)
                store_object_byte(bus, slot, 8, 0x20);
        }
    }
    if (!advance_object_script_unchecked(bus, frame, cpu_x, true)) return std::nullopt;
    return project_object(bus);
}

} // namespace golgo13::decomp


