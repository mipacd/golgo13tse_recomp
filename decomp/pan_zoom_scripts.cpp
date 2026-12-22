#include "pan_zoom.hpp"

#include "audio_sequence.hpp"
#include "maze_preview_bus.hpp"
#include "pan_zoom_script_source.hpp"

namespace golgo13::decomp {
namespace {

// Field encoding for execution comparison, never a persisted save format.
// Keep owners separate: their retained views can differ at shared addresses.
class DispatchStateImage final : public BootBus {
public:
    std::array<std::uint8_t, 2048> bytes{};
    std::uint8_t read(std::uint16_t address) override { return bytes.at(address); }
    void write(std::uint16_t address, std::uint8_t value) override { bytes.at(address) = value; }
    void wait_for_vblank() override {}
    void set_interrupts_enabled(bool) override {}
    void set_stack_pointer(std::uint8_t) override {}
};

bool same_dispatch_state(const PanZoomManager& first, const PanZoomManager& second,
    const SpriteMotionManager& first_sprites, const SpriteMotionManager& second_sprites,
    const AudioSequenceManager& first_audio, const AudioSequenceManager& second_audio,
    BootBus& first_bus, BootBus& second_bus) {
    if (!(first_audio.state() == second_audio.state())) return false;
    DispatchStateImage first_image, second_image;
    first.export_legacy_state(first_image);
    second.export_legacy_state(second_image);
    if (first_image.bytes != second_image.bytes) return false;
    first_image.bytes.fill(0); second_image.bytes.fill(0);
    first_sprites.export_legacy_state(first_image);
    second_sprites.export_legacy_state(second_image);
    if (first_image.bytes != second_image.bytes) return false;
    for (unsigned address = 0; address < 2048; ++address)
        if (first_bus.read(static_cast<std::uint16_t>(address)) !=
            second_bus.read(static_cast<std::uint16_t>(address))) return false;
    return true;
}

} // namespace

std::optional<std::uint8_t> PanZoomManager::script_byte(BootBus& bus, std::uint8_t offset) const {
    return detail::PanZoomScriptSource(state_.destination).read(bus, offset);
}

bool PanZoomManager::load_object_script_frame(BootBus& bus, unsigned slot) {
    // $AA64/$AA7A: duration low six bits and the raw graphic byte.
    const auto index = static_cast<std::uint8_t>(object_record_view(slot).state_byte_0e() << 2);
    const auto duration = script_byte(bus, static_cast<std::uint8_t>(index + 1));
    if (!duration) return false;
    store_object_byte(bus, slot, 8, *duration & 0x3F);
    const auto graphic = script_byte(bus, static_cast<std::uint8_t>(index + 2));
    if (!graphic) return false;
    store_object_byte(bus, slot, 5, *graphic);
    return true;
}

std::optional<bool> PanZoomManager::next_object_script_stage(BootBus& bus, unsigned slot) {
    const auto count = script_byte(bus, 0);
    if (!count) return std::nullopt;
    store_work_byte(bus, 4, *count);
    store_object_byte(bus, slot, 14,
        static_cast<std::uint8_t>(object_record_view(slot).state_byte_0e() + 1));
    return object_record_view(slot).state_byte_0e() >= *count;
}

std::optional<std::uint8_t> PanZoomManager::advance_object_script_unchecked(
    BootBus& bus, std::uint8_t frame, std::uint8_t incoming_cpu_x, bool decrement_wait) {
    if (state_.source < 0x300 || state_.source > 0x3F0 || (state_.source & 15) != 0)
        return std::nullopt;
    const unsigned slot = selected_object_slot();
    const auto object = object_record_view(slot);
    const auto stage = object.state_byte_0e();
    // $A95D's ADC inherits carry from the second ASL (original stage bit six).
    const auto index = static_cast<std::uint8_t>(static_cast<std::uint8_t>(stage << 2)
                                               + 3 + ((stage & 0x40) != 0));
    const auto graphic = script_byte(bus, static_cast<std::uint8_t>(index - 1));
    if (!graphic) return std::nullopt;
    auto cpu_x = incoming_cpu_x;
    if ((*graphic & 0xE0) != 0) {
        // $A9BD: derive a frame-bit mask through the original ASL loop.
        const unsigned shifts = *graphic >> 5;
        std::uint8_t mask = 1; store_work_byte(bus, 4, mask);
        for (unsigned bit = 0; bit < shifts; ++bit) {
            mask = static_cast<std::uint8_t>(mask << 1); store_work_byte(bus, 4, mask);
        }
        // $A9D1/$A9D6 reread after the mask stores; the source can alias $04.
        const auto current_graphic = script_byte(bus, static_cast<std::uint8_t>(index - 1));
        if (!current_graphic) return std::nullopt;
        const auto image = static_cast<std::uint8_t>(*current_graphic + ((mask & frame) != 0));
        store_object_byte(bus, slot, 5, image & 0x1F);
        cpu_x = 0;
    }
    const auto duration = script_byte(bus, static_cast<std::uint8_t>(index - 2));
    if (!duration) return std::nullopt;
    if ((*duration & 0xC0) != 0) {
        const std::uint8_t mask = (*duration & 0xC0) == 0x40 ? 1 :
                                  (*duration & 0xC0) == 0x80 ? 3 : 7;
        store_work_byte(bus, 4, mask);
        if ((((state_.source & 0xFF) >> 4) + frame) & mask) {
            store_work_byte(bus, 4, 0);
            return cpu_x; // Neither movement nor $9ABA's countdown runs.
        }
    }
    store_work_byte(bus, 4, 1);
    const auto dx = script_byte(bus, index);
    if (!dx) return std::nullopt;
    if (*dx != 0) {
        const unsigned sum = unsigned(object.world_x_offset()) + *dx;
        store_object_byte(bus, slot, 10, static_cast<std::uint8_t>(sum));
        if ((*dx & 0x80) != 0 && sum <= 255)
            store_object_byte(bus, slot, 9,
                static_cast<std::uint8_t>(object.world_x_page_flags() - 1) & 3);
        else if ((*dx & 0x80) == 0 && sum > 255)
            store_object_byte(bus, slot, 9,
                static_cast<std::uint8_t>(object.world_x_page_flags() + 1) & 3);
    }
    const auto dy = script_byte(bus, static_cast<std::uint8_t>(index + 1));
    if (!dy) return std::nullopt;
    store_object_byte(bus, slot, 11, static_cast<std::uint8_t>(object.world_y() + *dy));
    if (decrement_wait)
        store_object_byte(bus, slot, 8, static_cast<std::uint8_t>(object.animation_wait() - 1));
    return cpu_x;
}

std::optional<std::uint8_t> PanZoomManager::advance_object_script(BootBus& bus,
    std::uint8_t frame, std::uint8_t incoming_cpu_x, bool decrement_wait) {
    if(bus.execution_contract()==ExecutionContract::ExclusiveUpdate)
        return advance_object_script_unchecked(bus,frame,incoming_cpu_x,decrement_wait);
    detail::MazePreviewBus preview_bus(bus); auto preview = *this;
    if (!preview.advance_object_script_unchecked(preview_bus, frame, incoming_cpu_x, decrement_wait))
        return std::nullopt;
    return advance_object_script_unchecked(bus, frame, incoming_cpu_x, decrement_wait);
}

std::optional<std::uint8_t> PanZoomManager::advance_object_unchecked(BootBus& bus,
    AudioSequenceManager& audio, SpriteMotionManager& sprites, const RoomManager& rooms,
    std::uint8_t frame, std::uint8_t incoming_cpu_x, bool preflight) {
    if (state_.source < 0x300 || state_.source > 0x3F0 || (state_.source & 15) != 0)
        return std::nullopt;
    const unsigned record = (state_.source - 0x300) / 16;
    const unsigned entry = 0x8DCF + 2*(page_record_byte(record, 0) & 0x3F);
    const auto target = static_cast<std::uint16_t>(bus.read(entry) | (bus.read(entry + 1) << 8));
    if (target == 0xA953) return project_object(bus);
    const unsigned slot = selected_object_slot();
    const auto object = object_record_view(slot);
    if (target == 0x8DFF || target == 0xA0AB || target == 0xA686 || target == 0xA71D)
        return advance_special_object(bus, target, slot, audio, sprites, rooms, frame, incoming_cpu_x, preflight);
    if (target == 0xA2CA || target == 0xA42E)
        return advance_linked_palette_object(bus, target, slot, audio, sprites, rooms, frame, incoming_cpu_x, preflight);
    if (target == 0x9360 || target == 0x9583 || target == 0x90A6)
        return advance_normal_entrant(bus, target, slot, audio, sprites, rooms, frame, incoming_cpu_x, preflight);
    if (target == 0x9231 || target == 0x8F59 || target == 0x9C47 || target == 0x9DB9 || target == 0x9EE8)
        return advance_scripted_actor(bus, target, slot, audio, sprites, rooms, frame, incoming_cpu_x, preflight);
    if (target == 0x97B7 || target == 0x99E0)
        return advance_returning_actor(bus, target, slot, audio, sprites, rooms, frame, incoming_cpu_x, preflight);
    if (target != 0xA007 && target != 0xA060 && target != 0x9E98) return std::nullopt;
    const auto select_script = [&]() {
        std::uint16_t script = target == 0xA007 ? 0xA03B : 0x9ED3;
        if (target == 0xA060) {
            const unsigned address = 0xA09D + 2*(object.action_state() & 0x1F);
            script = static_cast<std::uint16_t>(bus.read(address) | (bus.read(address + 1) << 8));
        }
        store_work_byte(bus, 2, static_cast<std::uint8_t>(script));
        store_work_byte(bus, 3, static_cast<std::uint8_t>(script >> 8));
    };
    select_script();
    if (object.animation_wait() == 0) {
        const auto finished = next_object_script_stage(bus, slot);
        if (!finished) return std::nullopt;
        if (*finished) {
            if (target == 0xA007 || (target == 0x9E98 && object.work_0c_0d(0) != 0)) {
                if (!remove_selected_object(bus)) return std::nullopt;
                return 0;
            }
            if (target == 0x9E98) return project_object(bus);
            // $A08C: reset the action only if nonzero; always reset the stage.
            if (object.action_state() != 0) store_object_byte(bus, slot, 7, 0);
            store_object_byte(bus, slot, 14, 0);
            select_script();
        }
        if (!load_object_script_frame(bus, slot)) return std::nullopt;
        if (target == 0xA007 && object.state_byte_0e() == 4)
            audio.queue_command(bus, 0x11, incoming_cpu_x);
    }
    if (!advance_object_script_unchecked(bus, frame, incoming_cpu_x, true)) return std::nullopt;
    return project_object(bus);
}

std::optional<std::uint8_t> PanZoomManager::advance_object(BootBus& bus,
    AudioSequenceManager& audio, SpriteMotionManager& sprites, const RoomManager& rooms,
    std::uint8_t frame, std::uint8_t incoming_cpu_x) {
    if(bus.execution_contract()==ExecutionContract::ExclusiveUpdate)
        return advance_object_unchecked(bus,audio,sprites,rooms,frame,incoming_cpu_x,false);
    detail::MazePreviewBus preview_bus(bus); auto preview = *this; auto preview_audio = audio;
    auto preview_sprites = sprites;
    if (!preview.advance_object_unchecked(preview_bus, preview_audio, preview_sprites, rooms, frame, incoming_cpu_x, true))
        return std::nullopt;
    return advance_object_unchecked(bus, audio, sprites, rooms, frame, incoming_cpu_x, false);
}

std::optional<std::uint8_t> PanZoomManager::advance_objects_unchecked(BootBus& bus,
    AudioSequenceManager& audio, SpriteMotionManager& sprites, const RoomManager& rooms,
    std::uint16_t ammunition, std::uint8_t frame, bool preflight) {
    auto cpu_x = allocate_object_oam(bus);
    if (state_.object_count != 0) {
        state_.object_dispatch_cursor = 0; bus.write(0x302, 0);
        bool wrapped_dispatch_checked = false;
        do {
            // Header projection can rewrite the cursor and count together.
            // Prove termination at the first header visit, without imposing
            // an object budget on finite continuations. Ordinary frames do
            // not pay for two extra dispatch executions.
            if ((preflight || bus.execution_contract()==ExecutionContract::ExclusiveUpdate) &&
                state_.source == 0x300 && !wrapped_dispatch_checked) {
                if (!can_finish_wrapped_dispatch(bus, audio, sprites, rooms, frame, cpu_x))
                    return std::nullopt;
                wrapped_dispatch_checked = true;
            }
            const auto more = step_object_dispatch(bus, audio, sprites, rooms, frame, cpu_x, preflight);
            if (!more) return std::nullopt;
            if (!*more) break;
        } while (true);
    }
    if (ammunition == 0 && state_.room != 0x69 && frame == 0)
        return spawn_impact_object(bus, audio, rooms, cpu_x, preflight);
    return cpu_x;
}

std::optional<bool> PanZoomManager::step_object_dispatch(BootBus& bus,
    AudioSequenceManager& audio, SpriteMotionManager& sprites, const RoomManager& rooms,
    std::uint8_t frame, std::uint8_t& cpu_x, bool preflight) {
    if (state_.source < 0x300 || state_.source > 0x3F0 || (state_.source & 15) != 0)
        return std::nullopt;
    const unsigned record = (state_.source - 0x300) / 16;
    const unsigned address = 0x8DCF + 2*(page_record_byte(record, 0) & 0x3F);
    const auto low = bus.read(address), high = bus.read(address + 1);
    state_.object_handler = static_cast<std::uint16_t>(low | (high << 8));
    bus.write(0x304, low); bus.write(0x305, high);
    const auto result = advance_object_unchecked(bus, audio, sprites, rooms, frame, cpu_x, preflight);
    if (!result) return std::nullopt;
    cpu_x = *result;
    store_work_byte(bus, 0, static_cast<std::uint8_t>(state_.source + 16));
    ++state_.object_dispatch_cursor; bus.write(0x302, state_.object_dispatch_cursor);
    return state_.object_dispatch_cursor < state_.object_count;
}

bool PanZoomManager::can_finish_wrapped_dispatch(BootBus& bus,
    const AudioSequenceManager& audio, const SpriteMotionManager& sprites,
    const RoomManager& rooms, std::uint8_t frame, std::uint8_t cpu_x) const {
    detail::MazePreviewBus fast_bus(bus), slow_bus(bus);
    auto fast = *this, slow = *this;
    auto fast_audio = audio, slow_audio = audio;
    auto fast_sprites = sprites, slow_sprites = sprites;
    auto fast_x = cpu_x, slow_x = cpu_x;
    // Floyd traversal retains constant storage. Every input here is fixed:
    // the handlers read guarded data and use the retained RNG index; room
    // state is const. CPU X, typed owners and all private RAM participate.
    // PanZoom's interrupt-result metadata is not read by any dispatch step.
    for (;;) {
        for (unsigned speed = 0; speed < 2; ++speed) {
            const auto more = fast.step_object_dispatch(fast_bus, fast_audio, fast_sprites,
                rooms, frame, fast_x, true);
            if (!more) return false;
            if (!*more) return true;
        }
        const auto more = slow.step_object_dispatch(slow_bus, slow_audio, slow_sprites,
            rooms, frame, slow_x, true);
        if (!more) return false;
        if (!*more) return true;
        if (fast_x == slow_x && same_dispatch_state(fast, slow, fast_sprites, slow_sprites,
                fast_audio, slow_audio, fast_bus, slow_bus)) return false;
    }
}

std::optional<std::uint8_t> PanZoomManager::advance_objects(BootBus& bus,
    AudioSequenceManager& audio, SpriteMotionManager& sprites, const RoomManager& rooms,
    std::uint16_t ammunition, std::uint8_t frame) {
    if(bus.execution_contract()==ExecutionContract::ExclusiveUpdate)
        return advance_objects_unchecked(bus,audio,sprites,rooms,ammunition,frame,false);
    detail::MazePreviewBus preview_bus(bus); auto preview = *this; auto preview_audio = audio;
    auto preview_sprites = sprites;
    if (!preview.advance_objects_unchecked(preview_bus, preview_audio, preview_sprites, rooms, ammunition, frame, true))
        return std::nullopt;
    return advance_objects_unchecked(bus, audio, sprites, rooms, ammunition, frame, false);
}

} // namespace golgo13::decomp
