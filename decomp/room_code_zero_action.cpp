#include "room_code_zero_action.hpp"
#include "bank_six_spawn_handler.hpp"
#include "audio_sequence.hpp"
#include "sprite_motion.hpp"
#include "actor_hitbox_assets.hpp"
#include "maze_preview_bus.hpp"
#include "cpu_data_source.hpp"
#include <cassert>
#include <algorithm>

namespace golgo13::decomp {
void RoomCodeZeroActionManager::capture_base_palette(BootBus& bus) {
    state_.current_palette_color = bus.read(0x0153);
    state_.base_palette_color = state_.current_palette_color;
    bus.write(0x0116, state_.base_palette_color);
}

namespace {
// Direct low-level helpers keep their bus contract; checked compositions
// guard speculative metadata. Restore the policy across nested calls.
class ObjectSourceScope {
public:
    explicit ObjectSourceScope(bool& flag) : flag_(flag), previous_(flag) { flag_ = true; }
    ~ObjectSourceScope() { flag_ = previous_; }
private:
    bool& flag_;
    bool previous_;
};

bool supported_spawn_handler(std::uint16_t handler) {
    return classify_bank_six_spawn_handler(handler).has_value();
}

bool supported_scripted_handler(std::uint16_t handler) {
    switch (handler) {
    case 0x890F: case 0x8B68: case 0x8C43: case 0x8CD7:
    case 0x916F: case 0x981E: case 0x9989: case 0x9F2D:
    case 0x9F56: case 0xA099: case 0xA1F7: case 0xA397:
    case 0xA44C: case 0xA5B0: case 0xA643:
        return true;
    default:
        return false;
    }
}

bool scripted_handler_preserves_random_cursor(std::uint8_t type,
                                              std::uint8_t timer) {
    // The base/directional handlers draw only when an expired script
    // chooses a new direction. Their live-timer path cannot reach that
    // choice. The listed direct-script handlers never draw at all.
    switch (type) {
    case 0: case 2: case 3: case 4: case 5: case 7:
        return timer != 0;
    case 13: case 15: case 16: case 26: case 27: case 28:
    case 30: case 32: case 34: case 36: case 39:
        return true;
    default:
        return false;
    }
}

RoomCodeZeroActionState forecast_spent_resource_record(
    RoomCodeZeroActionState state, std::uint8_t slot) {
    // $82F5 invokes $86CD before dispatch. Preflight the type-sixteen
    // script from that post-resource state, not the old object's cursor.
    state.object_type_codes[slot] = 0xD0;
    state.object_contact_flags[slot] = 2;
    state.object_byte_08[slot] = 2;
    state.object_byte_09[slot] = static_cast<std::uint8_t>(
        (state.object_byte_09[slot] & 0x0F) | 0x10);
    state.object_byte_0e[slot] = 0;
    state.object_damage_bytes[slot] = 0x0F;
    state.object_byte_07[slot] &= 0x7F;
    return state;
}

bool scripted_projection_preserves_cpu_x(std::uint16_t handler) {
    // These scripted paths run $8932/$8A76/$8B08, possibly with an
    // A/Y-only step between projection and the visible-record return.
    // The preflight excludes cursor-end direction changes and predicts
    // visibility; $8B08 then leaves $C3FC's pointer-low X unchanged.
    return supported_scripted_handler(handler) || handler == 0x91C6 ||
        handler == 0x9A14 || handler == 0x9CD5 || handler == 0xA5F5;
}

bool supported_nonspawning_handler(std::uint16_t handler) {
    // These translated handlers update, project, or remove their current
    // record, but never reserve a new one. They are safe in the ROM's
    // ten-to-fifteen-record dispatch range.
    if (supported_scripted_handler(handler))
        return true;
    switch (handler) {
    case 0x91C6: case 0x9A14: case 0x9A84: case 0x9C1E:
    case 0x9CD5: case 0x9D24: case 0xA5F5:
        return true;
    default:
        return false;
    }
}

std::uint16_t action_record_address(std::uint8_t index, std::uint8_t field) {
    return static_cast<std::uint16_t>(0x0300 +
        ((0x10 + ((index & 15u) << 4)) & 0xFF) + field);
}
std::uint16_t object_flag_address(std::uint8_t index) {
    // $FBE0 uses an eight-bit Y offset; after sixteen records it wraps.
    return static_cast<std::uint16_t>(0x0314 + ((index & 15u) << 4));
}
std::uint16_t object_damage_address(std::uint8_t index) {
    return action_record_address(index, 6);
}
std::uint16_t action_flag_address(std::uint8_t index) {
    return action_record_address(index, 4);
}
bool axis_overlaps(std::uint8_t hitbox_start, std::uint8_t hitbox_end,
                   std::uint8_t object_start, std::uint8_t object_end) {
    // F8BE/F8CD and their X-axis counterparts use two SEC/SBC carry tests.
    // Keep the second branch: it matters when an eight-bit hitbox end wraps.
    return hitbox_start < object_end ? hitbox_end >= object_start :
                                        hitbox_end < object_start;
}
std::uint16_t object_render_word(BootBus& bus, std::uint16_t address) {
    return static_cast<std::uint16_t>(bus.read(address) |
        (bus.read(static_cast<std::uint16_t>(address + 1)) << 8));
}
bool supported_appending_handler(BootBus& bus, std::uint16_t handler) {
    // Each append routine caps its live count below the 16-record page.
    // Check the ROM pointer of every type it can
    // append before changing state; a malformed table must use the bridge.
    std::uint8_t appended_type = 0;
    std::uint16_t expected_handler = 0;
    switch (handler) {
    case 0x8DB3: case 0x92EB: case 0x945A:
        appended_type = 28; expected_handler = 0xA099; break; // $DC
    case 0x96B8:
        appended_type = 13; expected_handler = 0x981E; break; // $CD
    case 0x987F:
        appended_type = 15; expected_handler = 0x9989; break; // $CF
    case 0x9C2E:
        appended_type = 23; expected_handler = 0x9CD5; break; // $D7
    case 0x9E05:
        appended_type = 26; expected_handler = 0x9F2D; break; // $DA
    case 0xA0C2:
        appended_type = 30; expected_handler = 0xA1F7; break; // $DE
    case 0xA467:
        appended_type = 36; expected_handler = 0xA5B0; break; // $E4
    default:
        return false;
    }
    return object_render_word(bus, static_cast<std::uint16_t>(
        0x82A3 + appended_type * 2)) == expected_handler;
}
bool crowded_capacity_blocks_append(std::uint16_t handler,
                                    std::uint8_t count) {
    // These ROM helpers test the count after their handler's single
    // possible $8B08 removal. With count > gate, even that removal leaves
    // the helper at its no-allocation return. $A24A also needs an X gate.
    std::uint8_t gate = 0;
    switch (handler) {
    case 0x8DB3: case 0x945A: gate = 0x0D; break;
    case 0x92EB: case 0x9C2E: case 0xA0C2: case 0xA24A:
        gate = 10; break;
    case 0x96B8: case 0x987F: gate = 8; break;
    case 0x9E05: gate = 0x0E; break;
    case 0xA467: gate = 12; break;
    default: return false;
    }
    return count > gate;
}
bool type_sixteen_retires_at_script_end(BootBus& bus,
    const RoomCodeZeroActionState& state, std::uint8_t slot) {
    // $9A14 reads a direction script, advances byte fourteen when byte
    // eight is zero, and calls $C43D immediately if that cursor reaches
    // the script length. No projection or random draw precedes removal.
    if (state.object_byte_08[slot] != 0 ||
        object_render_word(bus, 0x82A3 + 16 * 2) != 0x9A14)
        return false;
    constexpr std::uint16_t table = 0x9A46;
    const std::uint8_t offset = static_cast<std::uint8_t>(
        (state.object_byte_09[slot] & 0xF0) >> 3);
    const std::uint16_t first_script = object_render_word(bus, table);
    if (first_script <= table || first_script >= 0xC000 ||
        static_cast<unsigned>(table) + offset + 1 >= first_script)
        return false;
    const std::uint16_t script = object_render_word(bus,
        static_cast<std::uint16_t>(table + offset));
    if (script < 0x8000 || script >= 0xC000)
        return false;
    const std::uint8_t next = static_cast<std::uint8_t>(
        state.object_byte_0e[slot] + 1);
    return next >= bus.read(script);
}
bool script_preserves_spawn_list(BootBus& bus,
    const RoomCodeZeroActionState& state, std::uint8_t slot,
    const BankSixFrameContext& frame, std::uint16_t script,
    std::uint8_t script_cursor, bool clamp_to_ground,
    std::uint8_t* resulting_y = nullptr,
    bool* valid_forecast = nullptr) {
    // $8932/$8A76/$8B08 update a script frame, project it, then remove a
    // hidden record. The chain leaves byte seven unchanged. Predict only
    // the fields that decide whether the record survives until $8117.
    if (valid_forecast != nullptr)
        *valid_forecast = false;
    if (script < 0x8000 || script >= 0xC000)
        return false;
    if (script_cursor >= bus.read(script))
        return false;
    const std::uint8_t frame_offset = static_cast<std::uint8_t>(
        script_cursor * 4 + 1);
    if (static_cast<unsigned>(script) + frame_offset + 4 >= 0xC000)
        return false;
    const std::uint8_t control = bus.read(static_cast<std::uint16_t>(
        script + frame_offset));
    const std::uint8_t interval_width = static_cast<std::uint8_t>(control >> 6);
    const std::uint8_t mask = static_cast<std::uint8_t>(
        (1u << interval_width) - 1u);
    const std::uint8_t phase = static_cast<std::uint8_t>(
        slot + 1 + frame.frame_counter); // $8932 uses record pointer / 16.
    const bool moves = (phase & mask) == 0;
    const std::uint8_t horizontal = moves ? bus.read(static_cast<std::uint16_t>(
        script + static_cast<std::uint8_t>(frame_offset + 2))) : 0;
    const std::uint8_t vertical = moves ? bus.read(static_cast<std::uint16_t>(
        script + static_cast<std::uint8_t>(frame_offset + 3))) : 0;
    const int signed_horizontal = horizontal < 0x80 ? horizontal :
        static_cast<int>(horizontal) - 0x100;
    const int fine_sum = static_cast<int>(state.object_byte_0a[slot]) +
        signed_horizontal;
    const std::uint8_t fine = static_cast<std::uint8_t>(fine_sum);
    const std::uint8_t direction = state.object_byte_09[slot];
    const std::uint8_t coarse = static_cast<std::uint8_t>(
        (direction + (fine_sum < 0 ? -1 : fine_sum > 0xFF ? 1 : 0)) & 0x0F);
    const std::uint8_t projected_coarse = static_cast<std::uint8_t>(
        coarse - (fine < frame.fine_scroll ? 1 : 0));
    std::uint8_t y = static_cast<std::uint8_t>(
        state.object_byte_0b[slot] + vertical);
    if (clamp_to_ground && y < 0x24)
        y = 0x24; // $8BE6 clamps these handlers before projection.
    if (resulting_y != nullptr)
        *resulting_y = y;
    if (valid_forecast != nullptr)
        *valid_forecast = true;
    return projected_coarse == frame.coarse_scroll && y < 0xE8;
}
bool projected_type_twenty_three_child_survives(BootBus& bus,
    const RoomCodeZeroActionState& state, std::uint8_t source,
    std::uint8_t child, std::uint8_t random_x,
    const BankSixFrameContext& frame, bool* valid_forecast) {
    // $9C55 appends $D7 using the source position and its second random
    // draw. $9CD5 later runs the fixed $9CFD script before $8B08 can cull
    // the child. Keep the original slot's byte-seven marker: $9C55 does
    // not initialize it.
    RoomCodeZeroActionState projected = state;
    projected.active_object_count = static_cast<std::uint8_t>(child + 1);
    projected.object_type_codes[child] = 0xD7;
    projected.object_damage_bytes[child] = 1;
    projected.object_byte_08[child] = 8;
    projected.object_byte_0e[child] = 0;
    projected.object_byte_0b[child] = static_cast<std::uint8_t>(
        0xC0 + (frame.frame_counter & 0x10));
    const std::uint8_t source_fine = state.object_byte_0a[source];
    const std::uint8_t source_coarse = static_cast<std::uint8_t>(
        state.object_byte_09[source] & 0x0F);
    if (random_x < 0x18) {
        projected.object_byte_0a[child] = static_cast<std::uint8_t>(
            source_fine - random_x);
        projected.object_byte_09[child] = static_cast<std::uint8_t>(
            source_coarse - (source_fine < random_x ? 1 : 0));
    } else {
        const std::uint8_t delta = static_cast<std::uint8_t>(random_x - 0x18);
        const std::uint16_t fine = static_cast<std::uint16_t>(
            source_fine + delta);
        projected.object_byte_0a[child] = static_cast<std::uint8_t>(fine);
        projected.object_byte_09[child] = static_cast<std::uint8_t>(
            source_coarse + (fine > 0xFF ? 1 : 0));
    }
    return script_preserves_spawn_list(bus, projected, child, frame, 0x9CFD,
        0, false, nullptr, valid_forecast);
}
bool type_nine_preserves_spawn_list(BootBus& bus,
    const RoomCodeZeroActionState& state, std::uint8_t slot,
    const BankSixFrameContext& frame, bool require_visible = true,
    bool* predicted_visible = nullptr) {
    // $91C6 increments byte fourteen and decodes the next script frame
    // when byte eight is zero, without selecting a new direction.
    if (object_render_word(bus, 0x82A3 + 9 * 2) != 0x91C6)
        return false;
    const std::uint8_t table_offset = static_cast<std::uint8_t>(
        (state.object_byte_09[slot] & 0xF0) >> 3);
    if (table_offset >= 0x10)
        return false; // The $91F3 table has eight direction pointers.
    const std::uint16_t script = object_render_word(bus,
        static_cast<std::uint16_t>(0x91F3 + table_offset));
    const std::uint8_t cursor = static_cast<std::uint8_t>(
        state.object_byte_0e[slot] + (state.object_byte_08[slot] == 0 ? 1 : 0));
    bool valid = false;
    const bool visible = script_preserves_spawn_list(bus, state, slot, frame,
        script, cursor, true, nullptr, &valid);
    if (predicted_visible != nullptr)
        *predicted_visible = visible;
    return valid && (!require_visible || visible);
}
bool scripted_handler_preserves_spawn_list(BootBus& bus,
    const RoomCodeZeroActionState& state, std::uint8_t slot,
    const BankSixFrameContext& frame, std::uint8_t masked_type,
    const SpriteMotionManager* sprites, bool require_visible = true,
    bool allow_random_conversion = false,
    bool inherited_x_known = false,
    bool random_cursor_unchanged = false,
    std::uint8_t* predicted_y = nullptr,
    bool* predicted_visible = nullptr) {
    // The object-loop CPU-X preflight may admit $9D81's random gate: its
    // $C2A3 call supplies X before conversion. It may also admit the $C0
    // gate after a preceding $9C1E projection establishes X. Aligned spawn
    // checks ordinarily leave both options false because conversion changes
    // the marker; the sole first-object $C0 case is forecast separately.
    // These $82A3 targets share the $8932/$8A76/$8B08 script path.
    // Type twenty-four's $86CB transformation can also clear byte seven's
    // high marker bit; the aligned-spawn caller forecasts that separately.
    // A cursor step stays on this path only while the next frame remains
    // inside the same ROM script.
    std::uint16_t handler = 0;
    std::uint16_t table = 0;
    std::uint16_t fixed_script = 0;
    bool advances_cursor_on_zero_timer = false;
    bool clamp_to_ground = false;
    switch (masked_type) {
    case 0: handler = 0x890F; table = 0x8B14;
        advances_cursor_on_zero_timer = true; break;
    case 2: case 4: handler = 0x8B68; table = 0x8BF3;
        advances_cursor_on_zero_timer = clamp_to_ground = true; break;
    case 3: handler = 0x8C43; table = 0x8C77;
        advances_cursor_on_zero_timer = clamp_to_ground = true; break;
    case 5: handler = 0x8CD7; table = 0x8D0B;
        advances_cursor_on_zero_timer = clamp_to_ground = true; break;
    case 7: handler = 0x916F; table = 0x91B8;
        advances_cursor_on_zero_timer = true; break;
    case 13: handler = 0x981E; table = 0x9839; break;
    case 15: handler = 0x9989; table = 0x99A4; break;
    case 16: handler = 0x9A14; table = 0x9A46;
        advances_cursor_on_zero_timer = true; break;
    case 22: handler = 0x9C2E; fixed_script = 0x9C50; break;
    case 23: handler = 0x9CD5; fixed_script = 0x9CFD;
        advances_cursor_on_zero_timer = true; break;
    case 24: handler = 0x9D24; table = 0x9D45; break;
    case 26: handler = 0x9F2D; table = 0x9F48; break;
    case 27: handler = 0x9F56; table = 0x9F7D;
        advances_cursor_on_zero_timer = true; break;
    case 28: handler = 0xA099; table = 0xA0B4; break;
    case 30: handler = 0xA1F7; table = 0xA212; break;
    case 32: handler = 0xA397; table = 0xA3BE;
        advances_cursor_on_zero_timer = true; break;
    case 34: handler = 0xA44C; fixed_script = 0xA462; break;
    case 36: handler = 0xA5B0; table = 0xA5CB; break;
    case 37: handler = 0xA5F5; fixed_script = 0xA621;
        advances_cursor_on_zero_timer = true; break;
    case 39: handler = 0xA643; fixed_script = 0xA659; break;
    default: return false;
    }
    if (masked_type == 22 && (frame.frame_counter & 1) == 0) {
        // $9C55 reaches its random/projectile branch only when the timer
        // after $8932 has low nibble nine. The shipped one-frame $9C50
        // script always decrements that timer on even frames.
        if (bus.read(0x9C50) != 1 || bus.read(0x9C51) != 0x3F)
            return false;
        const std::uint8_t timer = state.object_byte_08[slot];
        if (timer != 0 && (timer & 0x0F) == 0x0A) {
            // With one object, no earlier handler can consume the shared
            // random byte. A value C-F fails $9C55's allocation test.
            if (slot != 0 || state.active_object_count != 1 ||
                sprites == nullptr ||
                (sprites->peek_next_random_value(bus) & 0x0F) < 0x0C)
                return false;
        }
    }
    if (object_render_word(bus, static_cast<std::uint16_t>(
            0x82A3 + masked_type * 2)) != handler)
        return false;
    std::uint16_t script = fixed_script;
    if (table != 0) {
        const std::uint8_t offset = static_cast<std::uint8_t>(
            (state.object_byte_09[slot] & 0xF0) >> 3);
        const std::uint16_t first_script = object_render_word(bus, table);
        if (first_script <= table || first_script >= 0xC000 ||
            static_cast<unsigned>(table) + offset + 1 >= first_script)
            return false; // This direction must index the pointer table.
        script = object_render_word(bus, static_cast<std::uint16_t>(
            table + offset));
    }
    std::uint8_t cursor = static_cast<std::uint8_t>(
        state.object_byte_0e[slot] +
        (advances_cursor_on_zero_timer && state.object_byte_08[slot] == 0 ? 1 : 0));
    if (masked_type == 37 && state.object_byte_08[slot] == 0 &&
        cursor >= bus.read(script))
        cursor = 0; // Type thirty-seven resets before decoding frame zero.
    std::uint8_t resulting_y = 0;
    bool valid_forecast = false;
    const bool visible = script_preserves_spawn_list(bus, state, slot, frame,
        script, cursor, clamp_to_ground, &resulting_y, &valid_forecast);
    if (!valid_forecast || (require_visible && !visible))
        return false;
    if (predicted_y != nullptr)
        *predicted_y = resulting_y;
    if (predicted_visible != nullptr)
        *predicted_visible = visible;
    if (masked_type == 24) {
        // $9D81 only reaches $86CB from the reverse direction. Its
        // reverse arm can transform at $90/$A0/$B0 after a random test,
        // or unconditionally at $C0 and above. Every forward Y and the
        // other reverse Y values preserve the object list and marker.
        const bool reverse = (state.object_byte_09[slot] & 0x80) != 0;
        const bool random_gate = resulting_y == 0x90 ||
            resulting_y == 0xA0 || resulting_y == 0xB0;
        // $9D81 draws once at these three heights and transforms only
        // when both low random bits are zero. Peek only when the caller
        // has proved all preceding handlers preserve the random cursor.
        const bool random_gate_preserves = random_gate && sprites != nullptr &&
            random_cursor_unchanged &&
            (sprites->peek_next_random_value(bus) & 3) != 0;
        if (reverse && ((resulting_y >= 0xC0 && !inherited_x_known) ||
                        (random_gate && !allow_random_conversion &&
                         !random_gate_preserves)))
            return false;
    }
    return true;
}
bool record_retires_without_spawn(BootBus& bus,
    const RoomCodeZeroActionState& state, std::uint8_t slot,
    const BankSixFrameContext& frame) {
    if ((state.object_damage_bytes[slot] & 0x0F) == 0)
        return false;
    const std::uint8_t type = static_cast<std::uint8_t>(
        state.object_type_codes[slot] & 0x3F);
    if (type >= 0x30)
        return false;
    const std::uint16_t handler = object_render_word(bus,
        static_cast<std::uint16_t>(0x82A3 + type * 2));
    if (type == 18 && handler == 0x9C1E &&
        (state.object_type_codes[slot] & 0x40) == 0)
        return true;
    if (type == 16 && handler == 0x9A14 &&
        type_sixteen_retires_at_script_end(bus, state, slot))
        return true;
    bool visible = true;
    if (type == 9 && handler == 0x91C6)
        return type_nine_preserves_spawn_list(bus, state, slot, frame,
            false, &visible) && !visible;
    if (type == 24 && handler == 0x9D24 &&
        (state.object_byte_09[slot] & 0x80) == 0) {
        std::uint8_t projected_y = 0;
        return scripted_handler_preserves_spawn_list(bus, state, slot,
            frame, 24, nullptr, false, false, false, false,
            &projected_y, &visible) && !visible && projected_y != 0x80;
    }
    if (!supported_scripted_handler(handler) && handler != 0x9A14 &&
        handler != 0x9C2E && handler != 0x9CD5 && handler != 0xA5F5)
        return false;
    return scripted_handler_preserves_spawn_list(bus, state, slot, frame,
        type, nullptr, false, false, false, false, nullptr, &visible) &&
        !visible;
}

bool record_retires_without_random_draw(BootBus& bus,
    const RoomCodeZeroActionState& state, std::uint8_t slot,
    const BankSixFrameContext& frame) {
    const std::uint8_t type = state.object_type_codes[slot] & 0x3F;
    // Directional scripts can choose a new heading on timer expiry. The
    // direct script paths, inactive $9C1E, and forward $9D81 cull have no
    // random call before their ROM-validated $C43D retirement.
    const bool no_random_branch = type == 9 || type == 18 ||
        type == 23 || type == 37 ||
        (type == 24 && (state.object_byte_09[slot] & 0x80) == 0) ||
        scripted_handler_preserves_random_cursor(
            type, state.object_byte_08[slot]);
    return no_random_branch &&
        record_retires_without_spawn(bus, state, slot, frame);
}

bool following_records_are_live_inert(
    const RoomCodeZeroActionState& state, std::uint8_t slot) {
    // $8276 skips a masked type at or above $30. After $C43D removes the
    // current record, $8290 may revisit shifted successors, but every one
    // in this tail is inert and leaves the random cursor and markers alone.
    for (std::uint8_t later = static_cast<std::uint8_t>(slot + 1);
         later < state.active_object_count; ++later)
        if ((state.object_damage_bytes[later] & 0x0F) == 0 ||
            (state.object_type_codes[later] & 0x3F) < 0x30)
            return false;
    return true;
}

bool other_records_are_live_inert(
    const RoomCodeZeroActionState& state, std::uint8_t active_slot) {
    // $8276 skips these records without touching X, count, marker, or the
    // random cursor. $82F5 must not replace a spent one with active $D0.
    for (std::uint8_t slot = 0; slot < state.active_object_count; ++slot)
        if (slot != active_slot &&
            ((state.object_damage_bytes[slot] & 0x0F) == 0 ||
             (state.object_type_codes[slot] & 0x3F) < 0x30))
            return false;
    return true;
}

bool record_preserves_list_and_marker(BootBus& bus,
    const RoomCodeZeroActionState& state, std::uint8_t slot,
    const BankSixFrameContext& frame);

bool x_preserving_prefix_precedes_type_thirty_one_with_inert_neighbors(
    BootBus& bus,
    const RoomCodeZeroActionState& state,
    const BankSixFrameContext& frame, std::uint8_t target) {
    // $8276 skips inert records. Each surviving projection in the prefix
    // replaces X with its own $C3FC template-pointer low, so the final one
    // supplies $A24A even when earlier projections and inert gaps intervene.
    // No prefix may retire, append, or draw a random byte: that would change
    // the slot or the inherited X before the target dispatch.
    if (state.active_object_count != 10 || target == 0 || target >= 10)
        return false;
    if ((state.object_type_codes[target] & 0x3F) != 31)
        return false;
    bool projected_x = false;
    for (std::uint8_t slot = 0; slot < target; ++slot) {
        if ((state.object_damage_bytes[slot] & 0x0F) == 0)
            return false;
        const std::uint8_t prefix_type = state.object_type_codes[slot];
        const std::uint8_t masked_type = prefix_type & 0x3F;
        if (masked_type >= 0x30)
            continue;
        const std::uint16_t handler = object_render_word(bus,
            static_cast<std::uint16_t>(0x82A3 + masked_type * 2));
        const bool preserves_record = record_preserves_list_and_marker(
            bus, state, slot, frame);
        const bool visible_script = scripted_projection_preserves_cpu_x(handler) &&
            scripted_handler_preserves_random_cursor(masked_type,
                state.object_byte_08[slot]) && preserves_record;
        const bool projects_here =
            ((prefix_type & 0x7F) == 0x52 && handler == 0x9C1E) ||
            (masked_type == 9 && handler == 0x91C6 &&
             type_nine_preserves_spawn_list(bus, state, slot, frame)) ||
            visible_script;
        if (!projects_here || !preserves_record)
            return false;
        projected_x = true;
    }
    for (std::uint8_t slot = static_cast<std::uint8_t>(target + 1);
         slot < 10; ++slot)
        if ((state.object_damage_bytes[slot] & 0x0F) == 0 ||
            (state.object_type_codes[slot] & 0x3F) < 0x30)
            return false;
    return projected_x;
}

RoomCodeZeroActionState forecast_record_at_slot(
    const RoomCodeZeroActionState& state, std::uint8_t original_slot,
    std::uint8_t projected_slot, std::uint8_t projected_count) {
    // $82F5 runs before object dispatch; $C43D then copies a whole
    // 16-byte record into its new position. Keep the fields used by the
    // retirement forecast together so its script phase uses the new slot.
    RoomCodeZeroActionState projected =
        (state.object_damage_bytes[original_slot] & 0x0F) == 0 ?
        forecast_spent_resource_record(state, original_slot) : state;
    projected.active_object_count = projected_count;
    projected.object_type_codes[projected_slot] =
        projected.object_type_codes[original_slot];
    projected.object_damage_bytes[projected_slot] =
        projected.object_damage_bytes[original_slot];
    projected.object_byte_07[projected_slot] = projected.object_byte_07[original_slot];
    projected.object_byte_08[projected_slot] = projected.object_byte_08[original_slot];
    projected.object_byte_09[projected_slot] = projected.object_byte_09[original_slot];
    projected.object_byte_0a[projected_slot] = projected.object_byte_0a[original_slot];
    projected.object_byte_0b[projected_slot] = projected.object_byte_0b[original_slot];
    projected.object_byte_0e[projected_slot] = projected.object_byte_0e[original_slot];
    return projected;
}

std::uint8_t retiring_prefix_before_inert_tail(BootBus& bus,
    const RoomCodeZeroActionState& state, const BankSixFrameContext& frame) {
    if (state.active_object_count < 2 ||
        (state.object_damage_bytes[0] & 0x0F) == 0)
        return 0;
    // $C43D shifts every later record left, and backs the record pointer
    // up one slot. On return $8290 advances the cursor but revisits that
    // shifted slot while cursor < count. Repeated live, inactive type-$12
    // or ROM-validated hidden script records can each call $C43D again.
    // Once cursor >= the reduced count, remaining records are not
    // dispatched this frame. Otherwise require an inert tail.
    std::uint8_t retiring_count = 1;
    while (retiring_count * 2 < state.active_object_count) {
        const std::uint8_t original_slot = retiring_count;
        // $82F5 converts a spent record before $8264. Forecast the
        // converted record before copying it into the shifted slot.
        const RoomCodeZeroActionState shifted = forecast_record_at_slot(
            state, original_slot, 0, static_cast<std::uint8_t>(
                state.active_object_count - retiring_count));
        // $C43D copies the record bytes into slot zero, while $8290
        // advances only the dispatch cursor. The script's phase test uses
        // the copied pointer, so forecast its frame as slot zero.
        if (record_retires_without_spawn(bus, shifted, 0, frame)) {
            ++retiring_count;
            continue;
        }
        break;
    }
    if (retiring_count * 2 < state.active_object_count) {
        for (std::uint8_t slot = retiring_count;
             slot < state.active_object_count; ++slot) {
            if ((state.object_damage_bytes[slot] & 0x0F) == 0 ||
                (state.object_type_codes[slot] & 0x3F) < 0x30)
                return 0;
        }
    }
    return record_retires_without_spawn(bus, state, 0, frame) ?
        retiring_count : 0;
}

struct RetirementForecast {
    std::array<bool, 16> removed{};
    std::uint8_t removed_count = 0;

    std::uint8_t original_slot(std::uint8_t surviving_slot) const noexcept {
        std::uint8_t survivors_seen = 0;
        for (std::uint8_t slot = 0; slot < removed.size(); ++slot) {
            if (removed[slot])
                continue;
            if (survivors_seen == surviving_slot)
                return slot;
            ++survivors_seen;
        }
        return 15; // Callers pass a slot below the forecast survivor count.
    }
};

bool type_thirty_one_survives_cursor_reset(BootBus& bus,
    const RoomCodeZeroActionState& state, std::uint8_t slot,
    const BankSixFrameContext& frame, const SpriteMotionManager& sprites,
    bool* valid_forecast = nullptr) {
    // $A24A advances a zero-timer script cursor. On expiry $A316 resets
    // facing from the player X, selects the new $A286 script, and decodes
    // its first frame before $8B08 can cull this record. This proof covers
    // the script and visibility; callers separately prove the $A278 gate.
    if (valid_forecast != nullptr)
        *valid_forecast = false;
    constexpr std::uint16_t table = 0xA286;
    if ((state.object_damage_bytes[slot] & 0x0F) == 0 ||
        state.object_byte_08[slot] != 0 ||
        object_render_word(bus, 0x82A3 + 31 * 2) != 0xA24A)
        return false;
    const std::uint16_t first_script = object_render_word(bus, table);
    const std::uint8_t old_offset = static_cast<std::uint8_t>(
        (state.object_byte_09[slot] & 0xF0) >> 3);
    if (first_script <= table || first_script >= 0xC000 ||
        static_cast<unsigned>(table) + old_offset + 1 >= first_script)
        return false;
    const std::uint16_t old_script = object_render_word(bus,
        static_cast<std::uint16_t>(table + old_offset));
    if (old_script < 0x8000 || old_script >= 0xC000 ||
        bus.read(old_script) == 0 ||
        static_cast<std::uint8_t>(state.object_byte_0e[slot] + 1) <
            bus.read(old_script))
        return false; // Only the cursor-expiry sound path needs inherited X.
    RoomCodeZeroActionState projected = state;
    projected.object_byte_09[slot] = static_cast<std::uint8_t>(
        (state.object_byte_09[slot] & 0x0F) |
        (state.object_x[slot] < sprites.state().sprites[0].x ? 0 : 0x10));
    projected.object_byte_0e[slot] = 0;
    const std::uint8_t new_offset = static_cast<std::uint8_t>(
        (projected.object_byte_09[slot] & 0xF0) >> 3);
    if (static_cast<unsigned>(table) + new_offset + 1 >= first_script)
        return false;
    const std::uint16_t new_script = object_render_word(bus,
        static_cast<std::uint16_t>(table + new_offset));
    return script_preserves_spawn_list(bus, projected, slot, frame,
        new_script, 0, false, nullptr, valid_forecast);
}

bool type_thirty_one_stays_visible_before_cursor_reset(BootBus& bus,
    const RoomCodeZeroActionState& state, std::uint8_t slot,
    const BankSixFrameContext& frame) {
    // $A24A either keeps a live script cursor or advances it once when
    // byte eight is zero. Admit only an in-script frame whose projection
    // stays visible; the cursor-expiry direction reset has another proof.
    if ((state.object_damage_bytes[slot] & 0x0F) == 0 ||
        object_render_word(bus, 0x82A3 + 31 * 2) != 0xA24A)
        return false;
    constexpr std::uint16_t table = 0xA286;
    const std::uint16_t first_script = object_render_word(bus, table);
    const std::uint8_t offset = static_cast<std::uint8_t>(
        (state.object_byte_09[slot] & 0xF0) >> 3);
    if (first_script <= table || first_script >= 0xC000 ||
        static_cast<unsigned>(table) + offset + 1 >= first_script)
        return false;
    const std::uint16_t script = object_render_word(bus,
        static_cast<std::uint16_t>(table + offset));
    if (script < 0x8000 || script >= 0xC000)
        return false;
    const std::uint8_t cursor = static_cast<std::uint8_t>(
        state.object_byte_0e[slot] + (state.object_byte_08[slot] == 0 ? 1 : 0));
    return script_preserves_spawn_list(bus, state, slot, frame, script,
        cursor, true);
}

bool spawned_type_thirty_two_has_bounded_script(BootBus& bus,
    const RoomCodeZeroActionState& state,
    const BankSixFrameContext& frame) {
    // $A278 appends type $E0 at slot nine after a count-ten source retires.
    // It sets timer $1C and cursor zero. The child's $A397 script makes no
    // random draw; validate both possible facing tables before admitting
    // an append whose exact direction depends on the retired source.
    if (object_render_word(bus, 0x82A3 + 32 * 2) != 0xA397)
        return false;
    RoomCodeZeroActionState child = state;
    constexpr std::uint8_t slot = 9;
    child.active_object_count = 10;
    child.object_type_codes[slot] = 0xE0;
    child.object_damage_bytes[slot] = 1;
    child.object_byte_08[slot] = 0x1C;
    child.object_byte_0e[slot] = 0;
    for (std::uint8_t facing : {std::uint8_t{0}, std::uint8_t{0x10}}) {
        child.object_byte_09[slot] = facing;
        if (!scripted_handler_preserves_spawn_list(bus, child, slot,
                frame, 32, nullptr, false))
            return false;
    }
    return true;
}

bool appended_type_thirty_two_stays_visible(BootBus& bus,
    const RoomCodeZeroActionState& state,
    const BankSixFrameContext& frame, std::uint8_t source,
    std::uint8_t child_slot, std::uint8_t projected_count,
    std::uint8_t stale_slot) {
    // Two leading $A24A objects may append after an inert original tail.
    // Project only a child that $8290 will visit in this $8264 loop. The
    // source's first script frame can move Y by one; test every resulting
    // Y and both facing tables before promising that $8B08 keeps it.
    if (state.active_object_count < 2 || state.active_object_count > 9 ||
        source > 1 || stale_slot < state.active_object_count ||
        stale_slot > 10 || child_slot >= projected_count ||
        projected_count > 10 ||
        object_render_word(bus, 0x82A3 + 32 * 2) != 0xA397)
        return false;
    RoomCodeZeroActionState child = state;
    const std::uint8_t slot = child_slot;
    // $C43D shifts the first appended child left when the second original
    // expires. Preserve every byte that $A278 left untouched in its stale
    // append slot before projecting the child's $A397 script.
    if (slot != stale_slot) {
        child.object_type_codes[slot] = state.object_type_codes[stale_slot];
        child.object_y[slot] = state.object_y[stale_slot];
        child.object_x[slot] = state.object_x[stale_slot];
        child.object_oam_offsets[slot] = state.object_oam_offsets[stale_slot];
        child.object_contact_flags[slot] = state.object_contact_flags[stale_slot];
        child.object_damage_bytes[slot] = state.object_damage_bytes[stale_slot];
        child.object_template_indices[slot] = state.object_template_indices[stale_slot];
        child.object_byte_07[slot] = state.object_byte_07[stale_slot];
        child.object_byte_08[slot] = state.object_byte_08[stale_slot];
        child.object_byte_09[slot] = state.object_byte_09[stale_slot];
        child.object_byte_0a[slot] = state.object_byte_0a[stale_slot];
        child.object_byte_0b[slot] = state.object_byte_0b[stale_slot];
        child.object_byte_0c[slot] = state.object_byte_0c[stale_slot];
        child.object_byte_0d[slot] = state.object_byte_0d[stale_slot];
        child.object_byte_0e[slot] = state.object_byte_0e[stale_slot];
        child.object_packed_extent[slot] = state.object_packed_extent[stale_slot];
    }
    child.active_object_count = projected_count;
    child.object_type_codes[slot] = 0xE0;
    child.object_damage_bytes[slot] = 1;
    child.object_byte_08[slot] = 0x1C;
    child.object_byte_0a[slot] = state.object_byte_0a[source];
    child.object_byte_0e[slot] = 0;
    for (std::uint8_t facing : {std::uint8_t{0}, std::uint8_t{0x10}})
    for (int y_delta = -1; y_delta <= 1; ++y_delta) {
        child.object_byte_09[slot] = static_cast<std::uint8_t>(
            (state.object_byte_09[source] & 0x0F) | facing);
        child.object_byte_0b[slot] = static_cast<std::uint8_t>(
            state.object_byte_0b[source] + 6 + y_delta);
        if (!scripted_handler_preserves_spawn_list(bus, child, slot, frame,
                32, nullptr, true))
            return false;
    }
    return true;
}

bool record_preserves_list_and_marker(BootBus& bus,
    const RoomCodeZeroActionState& state, std::uint8_t slot,
    const BankSixFrameContext& frame) {
    if ((state.object_damage_bytes[slot] & 0x0F) == 0)
        return false; // $82F5 converts a spent record before dispatch.
    const std::uint8_t type = state.object_type_codes[slot];
    if ((type & 0x3F) >= 0x30)
        return true; // $8276 skips the handler.
    // Active $9C1E calls only $C3A2/$C3FC. Its projection may change
    // visibility and sprite fields, but cannot remove or append a record
    // and never changes byte seven's duplicate-spawn marker.
    if ((type & 0x7F) == 0x52 &&
        object_render_word(bus, 0x82A3 + 18 * 2) == 0x9C1E)
        return true;
    // $91C6 projects through $8B08, then changes only the following
    // frame's sprite variant. A visible ROM-validated frame keeps the
    // count and duplicate marker and consumes no random byte.
    if ((type & 0x3F) == 9)
        return type_nine_preserves_spawn_list(bus, state, slot, frame);
    if ((type & 0x3F) == 22) {
        // $9C55 returns before its random projectile branch on odd frames,
        // or when the post-script timer's low nibble is not nine. The
        // script preflight checks the ROM's $9C50 frame and rejects an
        // even-frame projectile gate without a provable random outcome.
        return scripted_handler_preserves_spawn_list(bus, state, slot,
            frame, 22, nullptr);
    }
    if ((type & 0x3F) == 24 &&
        (state.object_byte_09[slot] & 0x80) == 0) {
        // $9D81 sees Y after script motion. A frame that moves onto $80
        // draws randomness even if the old world Y was different.
        std::uint8_t projected_y = 0;
        return scripted_handler_preserves_spawn_list(bus, state, slot,
            frame, 24, nullptr, true, false, false, false,
            &projected_y) && projected_y != 0x80;
    }
    // These nonspawning script handlers run $8932/$8A76 and then cull
    // hidden records. Their extra terminal paths are excluded by the
    // ROM-frame forecast. A visible frame leaves count and marker intact.
    switch (type & 0x3F) {
    case 0: case 2: case 3: case 4: case 5: case 7:
        if (!scripted_handler_preserves_random_cursor(
                static_cast<std::uint8_t>(type & 0x3F),
                state.object_byte_08[slot]))
            return false;
        return scripted_handler_preserves_spawn_list(bus, state, slot,
            frame, static_cast<std::uint8_t>(type & 0x3F), nullptr);
    case 13: case 15: case 16: case 23:
    case 26: case 27: case 28: case 30:
    case 32: case 34: case 36: case 37: case 39:
        return scripted_handler_preserves_spawn_list(bus, state, slot,
            frame, static_cast<std::uint8_t>(type & 0x3F), nullptr);
    default:
        return false;
    }
}

bool original_prefix_preserves_slots(BootBus& bus,
    const RoomCodeZeroActionState& state, std::uint8_t through_slot,
    const BankSixFrameContext& frame) {
    // Each $9C55 source appends after the original list. Forward $9D81
    // aims can draw without changing slots. A later forward type-$18 record
    // needs only this slot proof; it does not consume inherited CPU X.
    for (std::uint8_t slot = 0; slot < through_slot; ++slot) {
        if ((state.object_type_codes[slot] & 0x3F) == 22 &&
            state.object_byte_08[slot] == 0x0A &&
            (frame.frame_counter & 1) == 0) {
            if ((state.object_damage_bytes[slot] & 0x0F) == 0 ||
                object_render_word(bus, 0x82A3 + 22 * 2) != 0x9C2E ||
                bus.read(0x9C50) != 1 || bus.read(0x9C51) != 0x3F ||
                !supported_appending_handler(bus, 0x9C2E))
                return false;
            bool valid = false;
            if (!script_preserves_spawn_list(bus, state, slot, frame,
                    0x9C50, state.object_byte_0e[slot], false, nullptr,
                    &valid) || !valid)
                return false;
        } else if ((state.object_type_codes[slot] & 0x3F) == 24 &&
                   (state.object_byte_09[slot] & 0x80) == 0) {
            if ((state.object_damage_bytes[slot] & 0x0F) == 0)
                return false; // $82F5 would replace this object first.
            std::uint8_t projected_y = 0;
            if (!scripted_handler_preserves_spawn_list(bus, state, slot,
                    frame, 24, nullptr, true, false, false, false,
                    &projected_y))
                return false;
            if (projected_y != 0x80 &&
                !record_preserves_list_and_marker(bus, state, slot, frame))
                return false;
            // At $80 a preceding forward aim draws once but cannot compact
            // an original slot or change its byte-seven marker.
        } else if (!record_preserves_list_and_marker(
                       bus, state, slot, frame)) {
            return false;
        }
    }
    return true;
}

RetirementForecast forecast_stable_list_retirements(BootBus& bus,
    const RoomCodeZeroActionState& state, const BankSixFrameContext& frame) {
    RetirementForecast forecast;
    const std::uint8_t count = state.active_object_count;
    if (count < 3 || count > 15)
        return forecast;
    const RoomCodeZeroActionState first =
        forecast_record_at_slot(state, 0, 0, count);
    if (record_retires_without_spawn(bus, first, 0, frame)) {
        forecast.removed[0] = true;
        forecast.removed_count = 1;
    } else if (!record_preserves_list_and_marker(bus, first, 0, frame)) {
        return forecast;
    }

    // $8290 advances the dispatch cursor even when $C43D compacts the
    // object list. The original slot remains the cursor value; after each
    // removal its record has shifted down by the number already retired.
    // Stop when that cursor reaches the reduced count. Records beyond it
    // are not dispatched this frame, but still retain their spawn markers.
    for (std::uint8_t original = 1;
         original < static_cast<std::uint8_t>(count - forecast.removed_count);
         ++original) {
        const std::uint8_t projected_slot = static_cast<std::uint8_t>(
            original - forecast.removed_count);
        const RoomCodeZeroActionState projected = forecast_record_at_slot(
            state, original, projected_slot,
            static_cast<std::uint8_t>(count - forecast.removed_count));
        if (record_preserves_list_and_marker(bus, projected, projected_slot,
                                             frame))
            continue;
        if (!record_retires_without_spawn(bus, projected, projected_slot, frame))
            return {}; // A visited nonretiring handler needs a fuller forecast.
        forecast.removed[original] = true;
        ++forecast.removed_count;
    }
    // The forecast intentionally models only compacting handlers and
    // survivors whose dispatch preserves count and marker. A skipped
    // record can still appear in the later rendering pass.
    std::uint8_t prior_retirements = 0;
    for (std::uint8_t original = 1; original < count; ++original) {
        if (forecast.removed[original]) {
            ++prior_retirements;
            continue;
        }
        const std::uint8_t projected_slot = static_cast<std::uint8_t>(
            original - prior_retirements);
        const RoomCodeZeroActionState projected = forecast_record_at_slot(
            state, original, projected_slot,
            static_cast<std::uint8_t>(count - prior_retirements));
        if (!record_preserves_list_and_marker(bus, projected, projected_slot,
                                              frame))
            return {};
    }
    return forecast;
}

RetirementForecast forecast_bank_six_retirements(BootBus& bus,
    const RoomCodeZeroActionState& state, const BankSixFrameContext& frame) {
    RetirementForecast forecast;
    const std::uint8_t prefix = retiring_prefix_before_inert_tail(bus, state, frame);
    if (prefix != 0) {
        for (std::uint8_t slot = 0; slot < prefix; ++slot)
            forecast.removed[slot] = true;
        forecast.removed_count = prefix;
        return forecast;
    }
    return forecast_stable_list_retirements(bus, state, frame);
}
}

void RoomCodeZeroActionManager::mirror_scene_hit_flash(BootBus& bus) const {
    bus.write(0x0114, state_.hit_flash_timer);
}

void RoomCodeZeroActionManager::import_legacy_state(BootBus& bus) {
    state_.active_object_count = bus.read(0x0301);
    state_.spawn_left_cursor = bus.read(0x0102);
    state_.spawn_right_cursor = bus.read(0x0103);
    state_.oam_allocation_cursor = bus.read(0x0303);
    state_.object_dispatch_cursor = bus.read(0x0302);
    state_.object_dispatch_pointer_low = bus.read(0x0000);
    for (unsigned index = 0; index < state_.object_oam_offsets.size(); ++index)
        state_.object_oam_offsets[index] = bus.read(action_record_address(
            static_cast<std::uint8_t>(index), 3));
    // $FA8E can overwrite X with an OAM offset and visit records beyond
    // $0301. Import the entire low-byte pointer cycle for that branch.
    for (unsigned index = 0; index < 16; ++index)
        state_.object_contact_flags[index] = bus.read(action_flag_address(
            static_cast<std::uint8_t>(index)));
    state_.indexed_overflow_contact_flag = bus.read(0x0404);
    for (unsigned i = 0; i < state_.allocation_overflow_prefix.size(); ++i)
        state_.allocation_overflow_prefix[i] = bus.read(static_cast<std::uint16_t>(0x400 + i));
    for (unsigned i = 0; i < state_.allocation_overflow_suffix.size(); ++i)
        state_.allocation_overflow_suffix[i] = bus.read(static_cast<std::uint16_t>(0x405 + i));
    for (unsigned i = 0; i < state_.retained_bank_six_work.size(); ++i)
        state_.retained_bank_six_work[i] = bus.read(static_cast<std::uint16_t>(0x410 + i));
    for (unsigned index = 0; index < 16; ++index)
        state_.object_damage_bytes[index] = bus.read(object_damage_address(
            static_cast<std::uint8_t>(index)));
    for (unsigned index = 0; index < 16; ++index) {
        const auto slot = static_cast<std::uint8_t>(index);
        state_.object_template_indices[index] = bus.read(action_record_address(slot, 5));
        state_.object_byte_07[index] = bus.read(action_record_address(slot, 7));
        state_.object_byte_08[index] = bus.read(action_record_address(slot, 8));
        state_.object_byte_09[index] = bus.read(action_record_address(slot, 9));
        state_.object_byte_0a[index] = bus.read(action_record_address(slot, 10));
        state_.object_byte_0c[index] = bus.read(action_record_address(slot, 12));
        state_.object_byte_0d[index] = bus.read(action_record_address(slot, 13));
        state_.object_byte_0e[index] = bus.read(action_record_address(slot, 14));
    }
    for (unsigned index = 0; index < 16; ++index) {
        state_.object_type_codes[index] = bus.read(action_record_address(
            static_cast<std::uint8_t>(index), 0));
        state_.object_y[index] = bus.read(action_record_address(
            static_cast<std::uint8_t>(index), 1));
        state_.object_x[index] = bus.read(action_record_address(
            static_cast<std::uint8_t>(index), 2));
        state_.object_packed_extent[index] = bus.read(action_record_address(
            static_cast<std::uint8_t>(index), 15));
        state_.object_byte_0b[index] = bus.read(action_record_address(
            static_cast<std::uint8_t>(index), 11));
    }
    for (unsigned i = 0; i < 3; ++i) {
        const std::uint16_t base = static_cast<std::uint16_t>(0x0119 + i * 5);
        ActionHitbox& hitbox = state_.player_hitboxes[i];
        hitbox.contact_bit = bus.read(base);
        hitbox.y = bus.read(base + 1);
        hitbox.x = bus.read(base + 2);
        hitbox.packed_extent = bus.read(base + 3);
    }
    state_.first_hitbox_oam_offset = bus.read(0x0122);
    state_.second_hitbox_oam_offset = bus.read(0x0127);
    state_.hit_flash_timer = bus.read(0x0114);
    state_.attack_cooldown = bus.read(0x0115);
    state_.base_palette_color = bus.read(0x0116);
    state_.current_palette_color = bus.read(0x0153);
    state_.player_health_counter = bus.read(0x0038);
    state_.scene_selector = bus.read(0x0036);
    state_.scene_end_work_34 = bus.read(0x0034);
    state_.special_hit_marker = bus.read(0x0138);
}

void RoomCodeZeroActionManager::export_legacy_state(BootBus& bus) const {
    bus.write(0x0301, state_.active_object_count);
    bus.write(0x0102, state_.spawn_left_cursor);
    bus.write(0x0103, state_.spawn_right_cursor);
    for (unsigned index = 0; index < state_.object_oam_offsets.size(); ++index)
        bus.write(action_record_address(static_cast<std::uint8_t>(index), 3),
                  state_.object_oam_offsets[index]);
    bus.write(0x0303, state_.oam_allocation_cursor);
    for (unsigned index = 0; index < 16; ++index)
        bus.write(action_flag_address(static_cast<std::uint8_t>(index)),
                  state_.object_contact_flags[index]);
    bus.write(0x0404, state_.indexed_overflow_contact_flag);
    for (unsigned i = 0; i < state_.allocation_overflow_prefix.size(); ++i)
        bus.write(static_cast<std::uint16_t>(0x400 + i), state_.allocation_overflow_prefix[i]);
    for (unsigned i = 0; i < state_.allocation_overflow_suffix.size(); ++i)
        bus.write(static_cast<std::uint16_t>(0x405 + i), state_.allocation_overflow_suffix[i]);
    for (unsigned i = 0; i < state_.retained_bank_six_work.size(); ++i)
        bus.write(static_cast<std::uint16_t>(0x410 + i), state_.retained_bank_six_work[i]);
    for (unsigned index = 0; index < 16; ++index)
        bus.write(object_damage_address(static_cast<std::uint8_t>(index)),
                  state_.object_damage_bytes[index]);
    for (unsigned index = 0; index < 16; ++index) {
        const auto slot = static_cast<std::uint8_t>(index);
        bus.write(action_record_address(slot, 5), state_.object_template_indices[index]);
        bus.write(action_record_address(slot, 7), state_.object_byte_07[index]);
        bus.write(action_record_address(slot, 8), state_.object_byte_08[index]);
        bus.write(action_record_address(slot, 9), state_.object_byte_09[index]);
        bus.write(action_record_address(slot, 10), state_.object_byte_0a[index]);
        bus.write(action_record_address(slot, 12), state_.object_byte_0c[index]);
        bus.write(action_record_address(slot, 13), state_.object_byte_0d[index]);
        bus.write(action_record_address(slot, 14), state_.object_byte_0e[index]);
    }
    for (unsigned index = 0; index < 16; ++index) {
        bus.write(action_record_address(static_cast<std::uint8_t>(index), 0),
                  state_.object_type_codes[index]);
        if (index != 15) // Record 15 byte one aliases the count at $0301.
            bus.write(action_record_address(static_cast<std::uint8_t>(index), 1),
                      state_.object_y[index]);
        if (index != 15) // Record 15 byte two aliases $0302.
            bus.write(action_record_address(static_cast<std::uint8_t>(index), 2),
                      state_.object_x[index]);
        bus.write(action_record_address(static_cast<std::uint8_t>(index), 15),
                  state_.object_packed_extent[index]);
        bus.write(action_record_address(static_cast<std::uint8_t>(index), 11),
                  state_.object_byte_0b[index]);
    }
    bus.write(0x0302, state_.object_dispatch_cursor);
    for (unsigned i = 0; i < 3; ++i) {
        const std::uint16_t base = static_cast<std::uint16_t>(0x0119 + i * 5);
        const ActionHitbox& hitbox = state_.player_hitboxes[i];
        bus.write(base, hitbox.contact_bit);
        bus.write(base + 1, hitbox.y);
        bus.write(base + 2, hitbox.x);
        bus.write(base + 3, hitbox.packed_extent);
    }
    bus.write(0x0122, state_.first_hitbox_oam_offset);
    bus.write(0x0127, state_.second_hitbox_oam_offset);
    bus.write(0x0114, state_.hit_flash_timer);
    bus.write(0x0115, state_.attack_cooldown);
    bus.write(0x0116, state_.base_palette_color);
    bus.write(0x0153, state_.current_palette_color);
    bus.write(0x0038, state_.player_health_counter);
    bus.write(0x0036, state_.scene_selector);
    bus.write(0x0034, state_.scene_end_work_34);
    bus.write(0x0138, state_.special_hit_marker);
}

std::uint8_t RoomCodeZeroActionManager::allocate_bank_six_object_oam(
    BootBus& bus, std::uint8_t room_dispatch_output) {
    for (unsigned slot = 0; slot < state_.object_oam_offsets.size(); ++slot)
        write_object_record_byte(bus, static_cast<std::uint8_t>(slot), 3, 0);
    state_.object_dispatch_pointer_low = 0x10;
    bus.write(0, 0x10); bus.write(1, 3);
    auto oam_offset = bus.read(static_cast<std::uint16_t>(
        0xC347 + static_cast<std::uint8_t>(room_dispatch_output << 1)));
    bus.write(2, oam_offset);
    ++state_.oam_allocation_cursor; bus.write(0x303, state_.oam_allocation_cursor);
    if (state_.oam_allocation_cursor >= state_.active_object_count) {
        state_.oam_allocation_cursor = 0; bus.write(0x303, 0);
    }
    auto index = state_.oam_allocation_cursor;
    bus.write(3, index);
    std::uint8_t visits = 0;
    do {
        // $C1F1's four shifts retain original index bit four in carry.
        // ADC #4 selects field five when that carry is set. ($00),Y adds
        // to $0310 as a full address, so nibble $F reaches $0400.
        const auto record = static_cast<std::uint16_t>(0x310 + 16*(index & 15));
        const auto flags_offset = static_cast<std::uint8_t>(4 + ((index & 0x10) != 0));
        if (read_object_memory(bus, record + flags_offset) != 0)
            write_object_memory(bus, record + flags_offset - 1, oam_offset);
        ++index; bus.write(3, index);
        if (index >= state_.active_object_count) { index = 0; bus.write(3, 0); }
        if ((read_object_memory(bus, record) & 0x80) != 0) {
            const unsigned end = oam_offset + unsigned((read_object_memory(bus, record + 4) & 0x1F) << 2);
            oam_offset = static_cast<std::uint8_t>(end); bus.write(2, oam_offset);
            if (end > 255) {
                write_object_memory(bus, record + 3, 0);
                return visits; // $825B skips INX on the allocation overflow.
            }
        }
        ++visits;
    } while (visits < state_.active_object_count); // Zero count still visits once.
    return visits;
}

std::optional<BankSixObjectDispatch>
RoomCodeZeroActionManager::select_bank_six_object_dispatch(BootBus& bus) {
    while (state_.object_dispatch_cursor < state_.active_object_count) {
        const std::uint8_t low = state_.object_dispatch_pointer_low;
        const std::uint8_t slot = static_cast<std::uint8_t>(
            (static_cast<std::uint8_t>(low - 0x10) >> 4) & 15);
        // A nested handler can alter $00. Aligned record pointers use the
        // typed object; an unusual unaligned pointer crosses back through
        // the legacy bus so it still reads the ROM-selected byte.
        const std::uint8_t raw_type = (low & 0x0F) == 0 ?
            state_.object_type_codes[slot] :
            bus.read(static_cast<std::uint16_t>(0x0300 + low));
        const std::uint8_t type = static_cast<std::uint8_t>(raw_type & 0x3F);
        if (type < 0x30) {
            const std::uint16_t pointer = static_cast<std::uint16_t>(
                0x82A3 + type * 2);
            const std::uint16_t handler = object_render_word(bus, pointer);
            state_.object_contact_flags[15] = static_cast<std::uint8_t>(handler);
            state_.object_template_indices[15] = static_cast<std::uint8_t>(handler >> 8);
            bus.write(0x0304, static_cast<std::uint8_t>(handler));
            bus.write(0x0305, static_cast<std::uint8_t>(handler >> 8));
            return BankSixObjectDispatch{slot, type, handler};
        }
        // $8290 advances only the low byte of the record pointer.
        state_.object_dispatch_pointer_low = static_cast<std::uint8_t>(
            state_.object_dispatch_pointer_low + 0x10);
        bus.write(0x0000, state_.object_dispatch_pointer_low);
        ++state_.object_dispatch_cursor;
        state_.object_x[15] = state_.object_dispatch_cursor;
        bus.write(0x0302, state_.object_dispatch_cursor);
    }
    return std::nullopt;
}

std::optional<BankSixObjectDispatch>
RoomCodeZeroActionManager::begin_bank_six_object_dispatch(BootBus& bus) {
    // $8264 checks the count before resetting $0302. $00/$01 still point
    // at the record page established by the preceding $81E3 OAM allocation pass.
    if (state_.active_object_count == 0)
        return std::nullopt;
    state_.object_dispatch_cursor = 0;
    state_.object_x[15] = 0;
    state_.object_dispatch_pointer_low = bus.read(0x0000);
    bus.write(0x0302, 0);
    return select_bank_six_object_dispatch(bus);
}

std::optional<BankSixObjectDispatch>
RoomCodeZeroActionManager::resume_bank_six_object_dispatch(BootBus& bus) {
    // An object handler may change $00 or $0301. Reconcile those shared
    // values before taking the return path at $8290.
    state_.object_dispatch_pointer_low = static_cast<std::uint8_t>(
        bus.read(0x0000) + 0x10);
    bus.write(0x0000, state_.object_dispatch_pointer_low);
    state_.active_object_count = bus.read(0x0301);
    state_.object_dispatch_cursor = bus.read(0x0302);
    ++state_.object_dispatch_cursor;
    state_.object_x[15] = state_.object_dispatch_cursor;
    bus.write(0x0302, state_.object_dispatch_cursor);
    return select_bank_six_object_dispatch(bus);
}

bool RoomCodeZeroActionManager::advance_bank_six_dispatched_object(
    BootBus& bus, SpriteMotionManager& sprites, AudioSequenceManager& audio,
    const BankSixObjectDispatch& dispatch, std::uint8_t coarse_scroll,
    std::uint8_t fine_scroll, std::uint8_t gameplay_phase,
    std::uint8_t frame_counter, std::uint8_t inherited_cpu_x) {
    detail::MazePreviewBus memory(bus, true);
    auto preview = *this; auto preview_sprites = sprites; auto preview_audio = audio;
    if (!preview.advance_bank_six_dispatched_object_unchecked(memory, preview_sprites, preview_audio,
            dispatch, coarse_scroll, fine_scroll, gameplay_phase, frame_counter, inherited_cpu_x) || !memory.valid())
        return false;
    return advance_bank_six_dispatched_object_unchecked(bus, sprites, audio, dispatch,
        coarse_scroll, fine_scroll, gameplay_phase, frame_counter, inherited_cpu_x);
}

bool RoomCodeZeroActionManager::advance_bank_six_dispatched_object_unchecked(
    BootBus& bus, SpriteMotionManager& sprites, AudioSequenceManager& audio,
    const BankSixObjectDispatch& dispatch, std::uint8_t coarse_scroll,
    std::uint8_t fine_scroll, std::uint8_t gameplay_phase,
    std::uint8_t frame_counter, std::uint8_t inherited_cpu_x) {
    dispatch_cpu_x_ = inherited_cpu_x;
    ObjectSourceScope source_scope(check_object_sources_);
    object_sources_valid_ = true;
    state_.cpu_x_after_object.reset();
    const std::uint16_t handler = dispatch.handler_address;
    if (advance_bank_six_scripted_object(bus, sprites, handler,
            coarse_scroll, fine_scroll, gameplay_phase, frame_counter)) {
        state_.cpu_x_after_object = dispatch_cpu_x_;
        return object_sources_valid_;
    }
    switch (handler) {
    case 0x8DB3:
        advance_bank_six_type_six_object(bus, sprites, audio,
            coarse_scroll, fine_scroll, gameplay_phase, frame_counter);
        break;
    case 0x91C6:
        advance_bank_six_type_nine_object(bus, coarse_scroll, fine_scroll,
            gameplay_phase, frame_counter);
        break;
    case 0x92EB:
        advance_bank_six_type_ten_object(bus, sprites, audio,
            coarse_scroll, fine_scroll, gameplay_phase, frame_counter);
        break;
    case 0x945A:
        advance_bank_six_type_eleven_object(bus, sprites, audio,
            coarse_scroll, fine_scroll, gameplay_phase, frame_counter);
        break;
    case 0x96B8:
        advance_bank_six_type_twelve_object(bus, sprites,
            coarse_scroll, fine_scroll, gameplay_phase, frame_counter);
        break;
    case 0x987F:
        advance_bank_six_type_fourteen_object(bus, sprites,
            coarse_scroll, fine_scroll, gameplay_phase, frame_counter);
        break;
    case 0x9A14:
        advance_bank_six_type_sixteen_object(bus, coarse_scroll, fine_scroll,
            gameplay_phase, frame_counter);
        break;
    case 0x9A84:
        advance_bank_six_type_seventeen_object(bus, sprites,
            coarse_scroll, fine_scroll, gameplay_phase, frame_counter);
        break;
    case 0x9C1E:
        advance_bank_six_type_eighteen_object(bus, coarse_scroll,
            fine_scroll, gameplay_phase);
        break;
    case 0x9C2E:
        advance_bank_six_type_twenty_two_object(bus, sprites,
            coarse_scroll, fine_scroll, gameplay_phase, frame_counter);
        break;
    case 0x9CD5:
        advance_bank_six_type_twenty_three_object(bus,
            coarse_scroll, fine_scroll, gameplay_phase, frame_counter);
        break;
    case 0x9D24:
        advance_bank_six_type_twenty_four_object(bus, sprites, audio,
            coarse_scroll, fine_scroll, gameplay_phase, frame_counter,
            inherited_cpu_x);
        break;
    case 0x9E05:
        advance_bank_six_type_twenty_five_object(bus, sprites, audio,
            coarse_scroll, fine_scroll, gameplay_phase, frame_counter);
        break;
    case 0xA0C2:
        advance_bank_six_type_twenty_nine_object(bus, sprites, audio,
            coarse_scroll, fine_scroll, gameplay_phase, frame_counter);
        break;
    case 0xA24A:
        advance_bank_six_type_thirty_one_object(bus, sprites, audio,
            coarse_scroll, fine_scroll, gameplay_phase, frame_counter,
            inherited_cpu_x);
        break;
    case 0xA467:
        advance_bank_six_type_thirty_five_object(bus, sprites, audio,
            coarse_scroll, fine_scroll, gameplay_phase, frame_counter);
        break;
    case 0xA5F5:
        advance_bank_six_type_thirty_seven_object(bus,
            coarse_scroll, fine_scroll, gameplay_phase, frame_counter);
        break;
    default:
        return false;
    }
    state_.cpu_x_after_object = dispatch_cpu_x_;
    return object_sources_valid_;
}

bool RoomCodeZeroActionManager::supports_native_bank_six_objects(
    BootBus& bus, std::uint8_t frame_counter,
    const BankSixFrameContext* frame,
    const SpriteMotionManager* sprites) const {
    // $8264 can visit fifteen records. Above nine, allow only handlers that
    // cannot append a record into the aliased sixteenth slot.
    if (state_.active_object_count > 15)
        return false;
    if (frame != nullptr && forecast_bank_six_retirements(
            bus, state_, *frame).removed_count != 0)
        return true;
    if (frame != nullptr && sprites != nullptr &&
        state_.active_object_count >= 2 && state_.active_object_count <= 15 &&
        (state_.object_type_codes[0] & 0x3F) == 31 &&
        (state_.object_type_codes[1] & 0x3F) == 31 &&
        state_.object_byte_08[0] != 0 &&
        state_.object_byte_08[1] == 0 &&
        following_records_are_live_inert(state_, 1) &&
        type_thirty_one_stays_visible_before_cursor_reset(
            bus, state_, 0, *frame)) {
        bool valid_second = false;
        const bool second_visible = type_thirty_one_survives_cursor_reset(
            bus, state_, 1, *frame, *sprites, &valid_second);
        const bool allocation_tick = (frame_counter & 0x3F) == 0x0D &&
            state_.active_object_count < 10;
        const bool first_draw_spawns =
            (sprites->peek_random_value_after(bus, 1) & 0x0F) >= 9;
        const bool second_draw_occurs = allocation_tick &&
            !(state_.active_object_count == 9 && first_draw_spawns &&
              second_visible);
        const bool second_draw_spawns = second_draw_occurs &&
            (sprites->peek_random_value_after(bus, 2) & 0x0F) >= 9;
        const bool neither_child_spawns = allocation_tick &&
            !first_draw_spawns && !second_draw_spawns;
        const std::uint8_t child_slot = state_.active_object_count;
        const bool single_child_is_skipped = allocation_tick &&
            valid_second &&
            !second_visible && first_draw_spawns != second_draw_spawns;
        const bool single_child_is_bounded = allocation_tick &&
            valid_second &&
            second_visible && first_draw_spawns != second_draw_spawns &&
            appended_type_thirty_two_stays_visible(bus, state_, *frame,
                first_draw_spawns ? 0 : 1, child_slot,
                static_cast<std::uint8_t>(child_slot + 1), child_slot);
        const bool two_children_are_bounded = allocation_tick &&
            valid_second &&
            second_visible && first_draw_spawns && second_draw_spawns &&
            appended_type_thirty_two_stays_visible(bus, state_, *frame,
                0, child_slot, static_cast<std::uint8_t>(child_slot + 2),
                child_slot) &&
            appended_type_thirty_two_stays_visible(bus, state_, *frame,
                1, static_cast<std::uint8_t>(child_slot + 1),
                static_cast<std::uint8_t>(child_slot + 2),
                static_cast<std::uint8_t>(child_slot + 1));
        const bool shifted_first_child_is_bounded = allocation_tick &&
            valid_second && !second_visible && first_draw_spawns &&
            second_draw_spawns &&
            appended_type_thirty_two_stays_visible(bus, state_, *frame,
                0, static_cast<std::uint8_t>(child_slot - 1),
                static_cast<std::uint8_t>(child_slot + 1), child_slot);
        if (valid_second && second_visible &&
            (!allocation_tick || neither_child_spawns))
            // $A338 either skips both draws or makes two rejected draws.
            // The first $A24A leaves its projection X, or the first
            // $C2A3 random index, for the second cursor-end sound.
            // Neither path appends a child before the inert tail.
            return true;
        if (valid_second && !second_visible &&
            state_.active_object_count <= 9 &&
            (!allocation_tick || neither_child_spawns))
            // $8B08 retires the second source; $C43D shifts only inert
            // originals. On an ordinary tick $A338 makes no draw. On
            // tick $0D both rejected draws still advance the random cursor,
            // but neither adds a child for the offset pointer to dispatch.
            return true;
        if (valid_second && !second_visible &&
            state_.active_object_count == 10 &&
            (frame_counter & 0x3F) == 0x0D)
            // The first $A278 sees ten records and does not draw. The
            // second source retires, reopening slot nine before its own
            // $A278. Its sole draw may append a child there, but $8290's
            // cursor stays one slot ahead of the physical record pointer
            // and skips that last child this frame.
            return true;
        if (valid_second && !second_visible &&
            state_.active_object_count >= 10 &&
            (state_.active_object_count >= 11 ||
             (frame_counter & 0x3F) != 0x0D))
            // The first source is already at $A278's ten-object cap.
            // After the second source retires, at least ten records remain
            // for counts eleven and above. At count ten on other ticks,
            // the frame gate is closed. Neither source draws or appends.
            return true;
        if (single_child_is_skipped)
            // Exactly one $A338 appends a child. The hidden second object
            // retires through $8B08. $C43D backs up the record pointer;
            // $8290 then advances the cursor one slot ahead of that
            // pointer. The sole child ends at the final physical slot and
            // is skipped, even when inert originals precede it.
            return true;
        if (single_child_is_bounded)
            // Either source can append at slot two. All possible first
            // script-frame Y steps and both child facing scripts project
            // visibly, so its later $A397 dispatch preserves the list.
            return true;
        if (two_children_are_bounded)
            // Both sources append. The two $A397 scripts cannot remove
            // either child, so $8290 visits slots two and three in order.
            return true;
        if (shifted_first_child_is_bounded)
            // $C43D shifts the first child into the last dispatched slot;
            // the second child remains one slot beyond $8290's cursor.
            return true;
    }
    bool first_handler = true;
    bool stable_prefix = true;
    bool projection_x_known = false;
    bool preceding_type_twenty_two_supplies_x = false;
    unsigned preceding_type_twenty_two_random_draws = 0;
    for (std::uint8_t slot = 0; slot < state_.active_object_count; ++slot) {
        // $82F5 runs before $8264: a spent record becomes type $D0,
        // whose masked type $10 selects the translated $9A14 handler.
        const bool spent = (state_.object_damage_bytes[slot] & 0x0F) == 0;
        const std::uint8_t type = spent ? 0x10 :
            static_cast<std::uint8_t>(state_.object_type_codes[slot] & 0x3F);
        if (type >= 0x30)
            continue; // $8276 skips this record without changing X.
        const std::uint16_t handler = object_render_word(bus,
            static_cast<std::uint16_t>(0x82A3 + type * 2));
        const bool x_from_type_twenty_two = preceding_type_twenty_two_supplies_x;
        preceding_type_twenty_two_supplies_x = false;
        const unsigned random_draws_before_this_handler =
            preceding_type_twenty_two_random_draws;
        preceding_type_twenty_two_random_draws = 0;
        const bool x_from_projecting_prefix =
            slot != 0 && stable_prefix && projection_x_known &&
            frame != nullptr &&
            x_preserving_prefix_precedes_type_thirty_one_with_inert_neighbors(
                bus, state_, *frame,
                slot);
        // $A278 tests count after this handler's possible $8B08 removal.
        // Eleven originals still leave at least ten. With exactly ten,
        // a proved visible record keeps the capacity gate closed; a proved
        // retirement can spend a failed allocation draw, or append one
        // validated $E0 child after an inert tail. The separate room-spawn
        // preflight decides whether an aligned spawn is also safe.
        bool reset_forecast_valid = false;
        const bool reset_record_survives =
            handler == 0xA24A &&
            (x_from_type_twenty_two || first_handler ||
             x_from_projecting_prefix) &&
            state_.active_object_count == 10 && frame != nullptr &&
            sprites != nullptr && state_.object_byte_08[slot] == 0 &&
            ((frame_counter & 0x3F) == 0x0D || first_handler ||
             x_from_projecting_prefix) &&
            type_thirty_one_survives_cursor_reset(bus, state_, slot,
                *frame, *sprites, &reset_forecast_valid);
        const bool reset_attempts_allocation = reset_forecast_valid &&
            !reset_record_survives && sprites != nullptr &&
            (frame_counter & 0x3F) == 0x0D;
        const std::uint8_t allocation_low = reset_attempts_allocation ?
            static_cast<std::uint8_t>(sprites->peek_random_value_after(bus,
                random_draws_before_this_handler + 1) & 0x0F) : 0;
        const bool reset_allocation_rejected =
            reset_attempts_allocation && allocation_low < 9;
        const bool reset_allocation_is_bounded =
            reset_attempts_allocation && allocation_low >= 9 &&
            frame != nullptr &&
            following_records_are_live_inert(state_, slot) &&
            spawned_type_thirty_two_has_bounded_script(bus, state_, *frame);
        const bool sourced_type_thirty_one_is_forecast =
            handler == 0xA24A && x_from_type_twenty_two &&
            state_.object_byte_08[slot] == 0 &&
            ((frame_counter & 0x3F) != 0x0D ||
             state_.active_object_count >= 11 ||
             reset_record_survives || reset_allocation_rejected ||
             reset_allocation_is_bounded);
        const bool first_reset_type_thirty_one_is_forecast =
            handler == 0xA24A && first_handler &&
            state_.active_object_count == 10 && frame != nullptr &&
            state_.object_byte_08[slot] == 0 &&
            following_records_are_live_inert(state_, slot) &&
            reset_forecast_valid &&
            ((frame_counter & 0x3F) != 0x0D ||
             reset_record_survives || reset_allocation_rejected ||
             reset_allocation_is_bounded);
        const bool projected_reset_type_thirty_one_is_forecast =
            handler == 0xA24A && x_from_projecting_prefix &&
            state_.object_byte_08[slot] == 0 && reset_forecast_valid &&
            ((frame_counter & 0x3F) != 0x0D ||
             reset_record_survives || reset_allocation_rejected ||
             reset_allocation_is_bounded);
        const bool projected_bounded_type_thirty_one_is_visible =
            handler == 0xA24A && x_from_projecting_prefix &&
            frame != nullptr &&
            type_thirty_one_stays_visible_before_cursor_reset(bus, state_,
                slot, *frame);
        const bool first_bounded_type_thirty_one_is_visible =
            handler == 0xA24A && first_handler &&
            state_.active_object_count == 10 && frame != nullptr &&
            following_records_are_live_inert(state_, slot) &&
            type_thirty_one_stays_visible_before_cursor_reset(bus, state_, slot,
                *frame);
        const bool capacity_blocks_append = state_.active_object_count > 9 &&
            stable_prefix && crowded_capacity_blocks_append(
                handler, state_.active_object_count);
        bool source_has_no_allocation_draw = false;
        if (state_.active_object_count >= 10 && handler == 0x9C2E &&
            frame != nullptr &&
            (state_.object_damage_bytes[slot] & 0x0F) != 0 &&
            original_prefix_preserves_slots(bus, state_, slot, *frame)) {
            bool earlier_source = false;
            for (std::uint8_t earlier = 0; earlier < slot; ++earlier)
                earlier_source |=
                    (state_.object_type_codes[earlier] & 0x3F) == 22;
            source_has_no_allocation_draw = !earlier_source &&
                scripted_handler_preserves_spawn_list(bus, state_, slot,
                    *frame, 22, nullptr);
        }
        bool source_allocation_rejected = false;
        unsigned source_allocation_draws = 0;
        if (state_.active_object_count == 10 && handler == 0x9C2E &&
            frame != nullptr && sprites != nullptr &&
            (frame_counter & 1) == 0 &&
            (state_.object_damage_bytes[slot] & 0x0F) != 0 &&
            state_.object_byte_08[slot] == 0x0A &&
            bus.read(0x9C50) == 1 && bus.read(0x9C51) == 0x3F &&
            supported_appending_handler(bus, handler) &&
            original_prefix_preserves_slots(bus, state_, slot, *frame)) {
            unsigned allocation_draw = 1;
            bool preceding_draws_known = true;
            for (std::uint8_t earlier = 0; earlier < slot; ++earlier) {
                const std::uint8_t earlier_type =
                    state_.object_type_codes[earlier] & 0x3F;
                if (earlier_type == 24 &&
                    (state_.object_byte_09[earlier] & 0x80) == 0) {
                    std::uint8_t projected_y = 0;
                    if (!scripted_handler_preserves_spawn_list(bus, state_,
                            earlier, *frame, 24, nullptr, true, false,
                            false, false, &projected_y)) {
                        preceding_draws_known = false;
                        break;
                    }
                    allocation_draw += projected_y == 0x80 ? 1 : 0;
                } else if (earlier_type == 22 ||
                           !record_preserves_list_and_marker(
                               bus, state_, earlier, *frame)) {
                    preceding_draws_known = false;
                    break;
                }
            }
            bool valid_source = false;
            const bool source_visible = script_preserves_spawn_list(bus,
                state_, slot, *frame, 0x9C50,
                state_.object_byte_0e[slot], false, nullptr, &valid_source);
            source_allocation_rejected = preceding_draws_known &&
                valid_source && source_visible &&
                (sprites->peek_random_value_after(bus, allocation_draw) & 0x0F)
                    >= 0x0C;
            source_allocation_draws = allocation_draw;
        }
        if (state_.active_object_count > 9 &&
            !supported_nonspawning_handler(handler) &&
            !capacity_blocks_append && !source_allocation_rejected &&
            !source_has_no_allocation_draw &&
            !sourced_type_thirty_one_is_forecast &&
            !first_reset_type_thirty_one_is_forecast &&
            !first_bounded_type_thirty_one_is_visible &&
            !projected_reset_type_thirty_one_is_forecast &&
            !projected_bounded_type_thirty_one_is_visible)
            return false;
        if (first_reset_type_thirty_one_is_forecast ||
            projected_reset_type_thirty_one_is_forecast) {
            // $81E3/$825E supplies X to the first $A24A handler. A
            // retirement leaves nine originals; the bounded $A278 child
            // is the only possible append before inert originals.
            stable_prefix = false;
            first_handler = false;
            continue;
        }
        if (first_bounded_type_thirty_one_is_visible ||
            projected_bounded_type_thirty_one_is_visible) {
            // The OAM allocation pass supplies X to the first handler. Its visible
            // script preserves all ten slots and $A278 cannot allocate.
            stable_prefix = false;
            first_handler = false;
            continue;
        }
        if (handler == 0x9A84) {
            // $9B27 writes four consecutive satellite records. In a
            // crowded frame, keep those writes inside the active list;
            // $9BF6 may compact them but never allocates another slot.
            if (state_.active_object_count > 9 &&
                static_cast<unsigned>(slot) + 4 >= state_.active_object_count)
                return false;
            stable_prefix = false;
            first_handler = false;
            continue;
        }
        if (capacity_blocks_append && !source_has_no_allocation_draw &&
            (handler != 0xA24A || first_handler ||
             state_.object_byte_08[slot] != 0)) {
            // No projectile/clone can be allocated. For $A24A, the
            // timer-pass X is known only for the first handler; a later
            // handler is safe when its sound branch is skipped.
            stable_prefix = false;
            first_handler = false;
            continue;
        }
        if (source_allocation_rejected) {
            // $9C55 consumes the failed allocation byte and leaves X at
            // its new random index. No $D7 record enters the dispatch list.
            preceding_type_twenty_two_supplies_x = true;
            preceding_type_twenty_two_random_draws = source_allocation_draws;
            stable_prefix = false;
            first_handler = false;
            continue;
        }
        if (source_has_no_allocation_draw) {
            // This visible $9C2E projection misses the even-frame timer
            // gate (or runs on an odd frame), so $9C55 cannot draw or
            // append. $8B08 leaves its projection pointer-low X available.
            preceding_type_twenty_two_supplies_x = true;
            for (std::uint8_t earlier = 0; earlier < slot; ++earlier) {
                if ((state_.object_type_codes[earlier] & 0x3F) != 24 ||
                    (state_.object_byte_09[earlier] & 0x80) != 0)
                    continue;
                std::uint8_t projected_y = 0;
                if (scripted_handler_preserves_spawn_list(bus, state_,
                        earlier, *frame, 24, nullptr, true, false,
                        false, false, &projected_y) && projected_y == 0x80)
                    ++preceding_type_twenty_two_random_draws;
            }
            stable_prefix = false;
            first_handler = false;
            continue;
        }
        if (handler == 0x91C6 && stable_prefix && frame != nullptr &&
            type_nine_preserves_spawn_list(bus, state_, slot, *frame)) {
            // $92D3 changes only A and Y after projection; $8B08 leaves
            // $C3FC's X untouched when the scripted record stays visible.
            projection_x_known = true;
            first_handler = false;
            continue;
        }
        if (scripted_projection_preserves_cpu_x(handler) &&
            stable_prefix && frame != nullptr &&
            scripted_handler_preserves_spawn_list(bus,
                spent ? forecast_spent_resource_record(state_, slot) : state_,
                slot, *frame,
                type, nullptr)) {
            // A surviving script projects through $8A76, then $8B08
            // returns with $C3FC's pointer-low X also available in $02.
            projection_x_known = true;
            first_handler = false;
            continue;
        }
        if (supported_scripted_handler(handler) || handler == 0x91C6 ||
            handler == 0x9A14 || handler == 0x9C1E ||
            handler == 0x9CD5 || handler == 0xA5F5) {
            // $9C1E with its active bit set only projects this record.
            // Other earlier handlers may compact slots before a later
            // X-sensitive type-thirty-one handler is reached.
            stable_prefix = stable_prefix && handler == 0x9C1E &&
                (state_.object_type_codes[slot] & 0x40) != 0 && !spent;
            projection_x_known = stable_prefix && handler == 0x9C1E;
            first_handler = false;
            continue;
        }
        if (handler == 0x9D24 && stable_prefix &&
            ((state_.object_byte_09[slot] & 0x80) == 0 ||
             (frame != nullptr && scripted_handler_preserves_spawn_list(
                 bus, state_, slot, *frame, 24, nullptr, false, true,
                 projection_x_known)))) {
            // Forward $9D81 cannot convert. A reverse script is also safe
            // when it misses the unconditional $C0 gate. At $90/$A0/$B0,
            // $C2A3 establishes X before any possible $86CB conversion.
            // At $C0, earlier stable $9C1E projections leave X in $02.
            // Earlier records must preserve this slot and direction.
            stable_prefix = false;
            first_handler = false;
            continue;
        }
        if (handler == 0x9D24 && frame != nullptr &&
            following_records_are_live_inert(state_, slot) &&
            (state_.object_byte_09[slot] & 0x80) == 0 &&
            record_retires_without_spawn(bus, state_, slot, *frame) &&
            original_prefix_preserves_slots(bus, state_, slot, *frame)) {
            bool preceding_source = false;
            for (std::uint8_t earlier = 0; earlier < slot; ++earlier)
                preceding_source |=
                    (state_.object_type_codes[earlier] & 0x3F) == 22;
            if (!preceding_source) {
                // $9D81's forward arm has no conversion or inherited-X
                // branch. The hidden script reaches $8B08/$C43D; only
                // inert originals follow, so shifted slots are skipped.
                stable_prefix = false;
                first_handler = false;
                continue;
            }
        }
        if (handler == 0x9D24 && frame != nullptr &&
            (state_.object_byte_09[slot] & 0x80) == 0 &&
            original_prefix_preserves_slots(
                bus, state_, slot, *frame)) {
            if (!scripted_handler_preserves_spawn_list(
                    bus, state_, slot, *frame, 24, nullptr,
                    true, false, false, false))
                return false;
            // The forward $9D81 path cannot compact this record. At $80
            // it draws its own random byte for aiming; otherwise it does
            // not use inherited X. The earlier $9C55 child appends after
            // original records, so this slot remains stable.
            stable_prefix = false;
            first_handler = false;
            continue;
        }
        if (handler == 0x9C2E && stable_prefix && frame != nullptr &&
            (state_.object_damage_bytes[slot] & 0x0F) != 0 &&
            bus.read(0x9C50) == 1 && bus.read(0x9C51) == 0x3F &&
            supported_appending_handler(bus, handler)) {
            bool valid = false;
            const bool visible = script_preserves_spawn_list(bus, state_,
                slot, *frame, 0x9C50, state_.object_byte_0e[slot], false,
                nullptr, &valid);
            if (valid && visible) {
                // A visible $8B08 return leaves the projection's pointer
                // low byte in X. On even frames with nonzero timer ending
                // in $A, $9C55 draws instead and $C2A3 leaves the new
                // random index in X. Neither return shifts the next
                // original record; appended children follow it.
                preceding_type_twenty_two_supplies_x = true;
                stable_prefix = false;
                first_handler = false;
                continue;
            }
        }
        if (handler == 0xA24A && x_from_type_twenty_two &&
            state_.object_byte_08[slot] == 0 &&
            ((frame_counter & 0x3F) != 0x0D ||
             object_render_word(bus, 0x82A3 + 32 * 2) == 0xA397)) {
            // This original record follows the visible type-$16 source.
            // It inherits either projection X or the random-table X;
            // appended children dispatch after all originals.
            stable_prefix = false;
            first_handler = false;
            continue;
        }
        if (handler == 0x9D24 && x_from_type_twenty_two && frame != nullptr &&
            (state_.object_byte_09[slot] & 0x80) != 0) {
            if (scripted_handler_preserves_spawn_list(bus, state_, slot,
                    *frame, 24, nullptr, true, true, true)) {
                // $C0+ uses the inherited projection/random X;
                // $90/$A0/$B0 draw their own X before conversion. Other
                // visible reverse heights cannot consume inherited X.
                // The source's child appends after this original record.
                stable_prefix = false;
                first_handler = false;
                continue;
            }
        }
        // $9C55 tests $0010 bit zero before its random/projectile path.
        // On odd frames this handler cannot append a new dispatch record.
        if (handler == 0x9C2E && (frame_counter & 1) != 0) {
            stable_prefix = false;
            first_handler = false;
            continue;
        }
        // These handlers can append translated projectile or clone types.
        // A later X-sensitive original handler is still rejected below.
        if (supported_appending_handler(bus, handler)) {
            stable_prefix = false;
            first_handler = false;
            continue;
        }
        if (first_handler && (handler == 0x9D24 ||
            (handler == 0xA24A &&
             ((frame_counter & 0x3F) != 0x0D ||
              object_render_word(bus, 0x82A3 + 32 * 2) == 0xA397)))) {
            stable_prefix = false;
            first_handler = false;
            continue;
        }
        if (handler == 0xA24A && stable_prefix &&
            (state_.object_byte_08[slot] != 0 || projection_x_known) &&
            ((frame_counter & 0x3F) != 0x0D ||
             object_render_word(bus, 0x82A3 + 32 * 2) == 0xA397)) {
            // A live timer skips the inherited-X sound. On cursor expiry,
            // $A278/$8A66/$A316 use only A and Y before $C22C, so the
            // preceding stable projection supplies X for that queue.
            stable_prefix = false;
            first_handler = false;
            continue;
        }
        return false;
    }
    return true;
}

bool RoomCodeZeroActionManager::supports_aligned_bank_six_spawn(
    BootBus& bus, const BankSixFrameContext& frame,
    const SpriteMotionManager* sprites) const {
    if (state_.active_object_count > 15)
        return false;
    bool right = false;
    if (frame.player_x != 0x78 &&
        (frame.gameplay_phase == 4 || frame.gameplay_phase == 6)) {
        right = true;
    } else {
        const std::uint8_t horizontal = frame.held_buttons & 0xC0;
        if (horizontal == 0)
            return true; // $803B exits before reading a spawn entry.
        right = horizontal != 0x40;
    }
    const std::uint8_t room_offset = static_cast<std::uint8_t>(
        frame.active_room << 1);
    const std::uint16_t list = object_render_word(bus,
        static_cast<std::uint16_t>(0xB500 + room_offset));
    const std::uint8_t cursor = right ? state_.spawn_right_cursor :
                                        state_.spawn_left_cursor;
    const std::uint8_t coordinate = static_cast<std::uint8_t>(
        (static_cast<std::uint8_t>(frame.coarse_scroll + (right ? 1 : 0)) << 4) |
        (frame.fine_scroll >> 4));
    const std::uint8_t entry_coordinate = bus.read(static_cast<std::uint16_t>(
        list + static_cast<std::uint8_t>(cursor + 1)));
    if (entry_coordinate >= 0xFE || entry_coordinate != coordinate)
        return true;
    const std::uint8_t original_count = state_.active_object_count;
    if (original_count == 10) {
        for (std::uint8_t target = 1; target < original_count; ++target) {
            if (!x_preserving_prefix_precedes_type_thirty_one_with_inert_neighbors(
                    bus, state_, frame,
                    target))
                continue;
            if (type_thirty_one_stays_visible_before_cursor_reset(bus, state_,
                    target, frame))
                return true;
            if (sprites != nullptr) {
                bool valid_target = false;
                const bool visible_target = type_thirty_one_survives_cursor_reset(
                    bus, state_, target, frame, *sprites, &valid_target);
                if (valid_target && ((frame.frame_counter & 0x3F) != 0x0D ||
                    visible_target ||
                    spawned_type_thirty_two_has_bounded_script(bus, state_, frame)))
                    return true;
            }
        }
    }
    if (original_count == 10) {
        for (std::uint8_t target = 0; target < original_count; ++target) {
            if ((state_.object_type_codes[target] & 0x3F) != 31 ||
                !other_records_are_live_inert(state_, target))
                continue;
            if (type_thirty_one_stays_visible_before_cursor_reset(bus,
                    state_, target, frame))
                return true; // All ten slots survive before $8117.
            if (sprites != nullptr &&
                (frame.frame_counter & 0x3F) != 0x0D) {
                bool valid_first = false;
                type_thirty_one_survives_cursor_reset(bus, state_, target,
                    frame, *sprites, &valid_first);
                if (valid_first)
                    return true; // No $A278 allocation on this tick.
            }
        }
    }
    if (original_count == 10 && sprites != nullptr &&
        (frame.frame_counter & 0x3F) == 0x0D) {
        for (std::uint8_t target = 0; target < original_count; ++target) {
            if ((state_.object_type_codes[target] & 0x3F) != 31 ||
                !other_records_are_live_inert(state_, target))
                continue;
            bool valid_first = false;
            const bool first_visible = type_thirty_one_survives_cursor_reset(
                bus, state_, target, frame, *sprites, &valid_first);
            if (valid_first && (first_visible ||
                spawned_type_thirty_two_has_bounded_script(bus, state_, frame)))
                return true; // Count is ten or nine after the first handler.
        }
        // A visible no-draw $16 source followed by a cursor-expiring $1F
        // leaves ten records, or retires $1F and leaves nine. $A278 can
        // append one $E0 child in the latter case; that child can itself
        // retire, but the count never falls below nine. $8117 therefore
        // declines the aligned room spawn regardless of its marker/type.
        for (std::uint8_t source = 0; source + 1 < original_count; ++source) {
            const std::uint8_t target = static_cast<std::uint8_t>(source + 1);
            if ((state_.object_type_codes[source] & 0x3F) != 22 ||
                (state_.object_damage_bytes[source] & 0x0F) == 0 ||
                (state_.object_type_codes[target] & 0x3F) != 31 ||
                !original_prefix_preserves_slots(bus, state_, source, frame) ||
                !scripted_handler_preserves_spawn_list(bus, state_, source,
                    frame, 22, nullptr) ||
                !following_records_are_live_inert(state_, target))
                continue;
            bool earlier_source = false;
            for (std::uint8_t earlier = 0; earlier < source; ++earlier)
                earlier_source |=
                    (state_.object_type_codes[earlier] & 0x3F) == 22;
            if (earlier_source)
                continue;
            bool valid_target = false;
            const bool target_visible =
                type_thirty_one_survives_cursor_reset(bus, state_, target,
                    frame, *sprites, &valid_target);
            if (valid_target && (target_visible ||
                spawned_type_thirty_two_has_bounded_script(bus, state_, frame)))
                return true;
        }
    }
    if (original_count >= 11 && sprites != nullptr &&
        (frame.frame_counter & 0x3F) == 0x0D) {
        // One cursor-expiring $1F may retire through $8B08, but eleven
        // originals still leave at least ten. $A278 returns before its
        // random/projectile branch and $8117 cannot reserve a room object.
        for (std::uint8_t target = 0; target < original_count; ++target) {
            if ((state_.object_type_codes[target] & 0x3F) != 31 ||
                !original_prefix_preserves_slots(bus, state_, target, frame) ||
                !following_records_are_live_inert(state_, target))
                continue;
            bool valid_target = false;
            type_thirty_one_survives_cursor_reset(bus, state_, target,
                frame, *sprites, &valid_target);
            if (valid_target)
                return true;
        }
    }
    bool stable_prefix = original_count >= 2 && original_count <= 9;
    // At most eight source records can precede the ninth, retiring record.
    std::array<std::uint8_t, 8> retiring_sources{};
    std::uint8_t retiring_source_count = 0;
    // Projectile gates may run before the final retirement. Every
    // other earlier handler must preserve its record, marker, and the shared
    // random cursor, including handlers before the projectile source.
    for (std::uint8_t slot = 0;
         stable_prefix && slot + 1 < original_count; ++slot) {
        const bool projectile_gate =
            (state_.object_type_codes[slot] & 0x3F) == 22 &&
            state_.object_byte_08[slot] == 0x0A;
        if (projectile_gate) {
            if (retiring_source_count == retiring_sources.size())
                stable_prefix = false;
            else
                retiring_sources[retiring_source_count++] = slot;
        } else {
            stable_prefix = record_preserves_list_and_marker(
                bus, state_, slot, frame);
        }
    }
    const std::uint8_t retiring_slot = static_cast<std::uint8_t>(
        original_count - 1);
    if (stable_prefix && retiring_source_count != 0 &&
        (state_.object_damage_bytes[retiring_slot] & 0x0F) != 0 &&
        (frame.frame_counter & 1) == 0 &&
        object_render_word(bus, 0x82A3 + 22 * 2) == 0x9C2E &&
        record_retires_without_spawn(bus, state_, retiring_slot, frame) &&
        bus.read(0x9C50) == 1 && bus.read(0x9C51) == 0x3F &&
        supported_appending_handler(bus, 0x9C2E)) {
        bool sources_visible = true;
        for (std::uint8_t index = 0;
             sources_visible && index < retiring_source_count; ++index) {
            const std::uint8_t source = retiring_sources[index];
            bool valid = false;
            sources_visible = (state_.object_damage_bytes[source] & 0x0F) != 0 &&
                script_preserves_spawn_list(bus, state_, source, frame,
                    0x9C50, state_.object_byte_0e[source], false,
                    nullptr, &valid) && valid;
        }
        if (sources_visible) {
            const std::uint8_t marker = bus.read(static_cast<std::uint16_t>(
                list + static_cast<std::uint8_t>(cursor + 3)));
            // The final original record retires through $C43D. It shifts
            // appended $D7 children left. $C43D backs up the record
            // pointer, while $8290 advances its separate dispatch cursor.
            if (marker != 0)
                for (std::uint8_t slot = 0;
                     slot < retiring_slot; ++slot)
                    if (state_.object_byte_07[slot] == marker)
                        return true;
            if (sprites != nullptr) {
                unsigned random_draws = 0;
                std::uint8_t projected_count = original_count;
                std::uint8_t appended_children = 0;
                struct ShiftedChild {
                    std::uint8_t source = 0;
                    std::uint8_t random_x = 0;
                    bool removed = false;
                };
                std::array<ShiftedChild, 8> children{};
                for (std::uint8_t index = 0;
                     index < retiring_source_count; ++index) {
                    const std::uint8_t allocation =
                        sprites->peek_random_value_after(bus, ++random_draws);
                    if ((allocation & 0x0F) >= 0x0C || projected_count >= 10)
                        continue;
                    ++projected_count;
                    const std::uint8_t random_x = static_cast<std::uint8_t>(
                        sprites->peek_random_value_after(bus,
                            ++random_draws) & 0x3F);
                    children[appended_children++] = ShiftedChild{
                        retiring_sources[index], random_x, false};
                }
                projected_count = static_cast<std::uint8_t>(
                    projected_count - 1); // Final original record retires.
                std::uint8_t physical_slot = retiring_slot;
                std::uint8_t dispatch_cursor = original_count;
                std::uint8_t child_index = 0;
                while (dispatch_cursor < projected_count &&
                       child_index < appended_children) {
                    ShiftedChild& child = children[child_index++];
                    bool valid = false;
                    const bool visible =
                        projected_type_twenty_three_child_survives(bus,
                            state_, child.source,
                            physical_slot, child.random_x,
                            frame, &valid);
                    if (!valid)
                        return false;
                    if (visible)
                        ++physical_slot;
                    else {
                        child.removed = true;
                        --projected_count;
                    }
                    ++dispatch_cursor;
                }
                if (projected_count >= 9)
                    return true; // $8117 cannot reserve another record.
                if (marker != 0) {
                    for (std::uint8_t child = 0;
                         child < appended_children; ++child)
                        if (!children[child].removed &&
                            state_.object_byte_07[original_count + child] == marker)
                            return true;
                }
                const std::uint8_t spawn_type = bus.read(
                    static_cast<std::uint16_t>(list + cursor));
                const std::uint16_t spawn_handler = object_render_word(bus,
                    static_cast<std::uint16_t>(0x8158 +
                        static_cast<std::uint8_t>(spawn_type << 1)));
                return supported_spawn_handler(spawn_handler);
            }
        }
    }
    bool stable_neighbors = state_.active_object_count >= 1 &&
        state_.active_object_count <= 15;
    std::uint8_t projectile_source = 0xFF;
    std::uint8_t projectile_source_count = 0;
    std::array<bool, 16> forward_aim_draws{};
    bool has_forecast_random_draw = false;
    std::uint8_t no_draw_retirement_slot = 0xFF;
    // The general survivor proof covers handlers that preserve the list,
    // byte-seven marker, and ROM random cursor. The type-$16 source below
    // is separate because its $9C55 projectile branch can append a child.
    for (std::uint8_t slot = 0;
         stable_neighbors && slot < state_.active_object_count; ++slot) {
        const bool live = (state_.object_damage_bytes[slot] & 0x0F) != 0;
        const std::uint8_t type = state_.object_type_codes[slot] & 0x3F;
        if (!live)
            stable_neighbors = false;
        else if (type == 22) {
            if (!record_preserves_list_and_marker(bus, state_, slot, frame)) {
                if (projectile_source_count == 0)
                    projectile_source = slot;
                ++projectile_source_count;
            }
        } else if (following_records_are_live_inert(state_, slot) &&
                   record_retires_without_random_draw(
                       bus, state_, slot, frame)) {
            // ROM-validated $C43D retirement without a random branch.
            // Every shifted original is inert, so preceding aim draws and
            // surviving markers retain their ROM dispatch order.
            no_draw_retirement_slot = slot;
        } else if (type == 24 &&
                   (state_.object_byte_09[slot] & 0x80) == 0) {
            std::uint8_t projected_y = 0;
            const bool visible = scripted_handler_preserves_spawn_list(
                bus, state_, slot, frame, 24, nullptr, true, false, false,
                false, &projected_y);
            forward_aim_draws[slot] = visible && projected_y == 0x80;
            has_forecast_random_draw |= forward_aim_draws[slot];
            if (!forward_aim_draws[slot])
                stable_neighbors = record_preserves_list_and_marker(
                    bus, state_, slot, frame);
        } else if (!record_preserves_list_and_marker(
                       bus, state_, slot, frame))
            stable_neighbors = false;
    }
    if (stable_neighbors && no_draw_retirement_slot != 0xFF &&
        projectile_source_count != 0) {
        // A single visible $9C55 source can precede aims and a retiring
        // record. $9C55 draws for allocation and, on success, placement.
        // $C43D shifts any appended $D7 child left, while $8290's separate
        // cursor skips that child after visiting the inert original tail.
        if (projectile_source_count != 1 || sprites == nullptr ||
            (frame.frame_counter & 1) != 0 ||
            state_.object_byte_08[projectile_source] != 0x0A ||
            object_render_word(bus, 0x82A3 + 22 * 2) != 0x9C2E ||
            bus.read(0x9C50) != 1 || bus.read(0x9C51) != 0x3F ||
            !supported_appending_handler(bus, 0x9C2E))
            return false;
        bool valid_source = false;
        const bool source_visible = script_preserves_spawn_list(bus, state_,
            projectile_source, frame, 0x9C50,
            state_.object_byte_0e[projectile_source], false, nullptr,
            &valid_source);
        if (!valid_source || !source_visible)
            return false;
        unsigned allocation_draw = 1;
        for (std::uint8_t slot = 0; slot < projectile_source; ++slot)
            if (forward_aim_draws[slot])
                ++allocation_draw;
        const bool allocation_passes =
            (sprites->peek_random_value_after(bus, allocation_draw) & 0x0F) < 0x0C;
        if (allocation_passes && state_.active_object_count >= 10)
            return false; // Crowded source allocation has a separate guard.
        const bool child_appends = allocation_passes;
        if (child_appends && (bus.read(0x9C53) != 0 || bus.read(0x9C54) != 0))
            return false; // The fixed script must end before the child path.
        const std::uint8_t surviving_count = static_cast<std::uint8_t>(
            state_.active_object_count - 1 + (child_appends ? 1 : 0));
        if (surviving_count >= 9)
            return true;
        const std::uint8_t marker = bus.read(static_cast<std::uint16_t>(
            list + static_cast<std::uint8_t>(cursor + 3)));
        if (marker != 0)
            for (std::uint8_t slot = 0;
                 slot < state_.active_object_count; ++slot)
                if (slot != no_draw_retirement_slot &&
                    state_.object_byte_07[slot] == marker)
                    return true;
        if (child_appends && marker != 0 &&
            state_.object_byte_07[state_.active_object_count] == marker)
            return true; // $9C55 leaves child byte seven at its stale value.
        const std::uint8_t spawn_type = bus.read(
            static_cast<std::uint16_t>(list + cursor));
        const std::uint16_t spawn_handler = object_render_word(bus,
            static_cast<std::uint16_t>(0x8158 +
                static_cast<std::uint8_t>(spawn_type << 1)));
        return supported_spawn_handler(spawn_handler);
    }
    if (stable_neighbors && projectile_source_count >= 2 &&
        (frame.frame_counter & 1) == 0 &&
        object_render_word(bus, 0x82A3 + 22 * 2) == 0x9C2E &&
        bus.read(0x9C50) == 1 && bus.read(0x9C51) == 0x3F &&
        supported_appending_handler(bus, 0x9C2E)) {
        const std::uint8_t marker = bus.read(static_cast<std::uint16_t>(
            list + static_cast<std::uint8_t>(cursor + 3)));
        bool duplicate = false;
        bool sources_visible = true;
        for (std::uint8_t slot = 0;
             sources_visible && slot < state_.active_object_count; ++slot) {
            if (marker != 0 && state_.object_byte_07[slot] == marker)
                duplicate = true;
            if ((state_.object_type_codes[slot] & 0x3F) != 22)
                continue;
            bool valid = false;
            const bool visible = script_preserves_spawn_list(bus, state_,
                slot, frame, 0x9C50, state_.object_byte_0e[slot], false,
                nullptr, &valid);
            sources_visible = state_.object_byte_08[slot] == 0x0A &&
                valid && visible;
        }
        // Each original marker survives the visible source scripts. Any
        // children are appended after those records and cannot remove the
        // duplicate that $80B5 checks before reserving an aligned spawn.
        if (sources_visible) {
            if (duplicate || state_.active_object_count >= 9)
                return true;
            // Each source spends one random byte testing allocation. A
            // successful append spends a second to place its $D7 child.
            // A forward aim at $80 draws at its original dispatch slot;
            // account for it even when another source follows. It changes
            // neither markers nor count. All original records dispatch
            // before their appended children.
            // $C43D compacts a hidden child, but $8290 still advances its
            // cursor. Track both the physical slot and dispatch cursor so
            // a shifted child is visited only when the ROM would visit it.
            if (sprites != nullptr && bus.read(0x9C53) == 0 &&
                bus.read(0x9C54) == 0) {
                struct ProjectileChild {
                    std::uint8_t source = 0;
                    std::uint8_t random_x = 0;
                    std::uint8_t marker = 0;
                    bool removed = false;
                };
                std::array<ProjectileChild, 10> children{};
                unsigned draws = 0;
                std::uint8_t projected_count = state_.active_object_count;
                std::uint8_t appended_children = 0;
                bool children_valid = true;
                for (std::uint8_t slot = 0;
                     slot < state_.active_object_count; ++slot) {
                    if (forward_aim_draws[slot]) {
                        ++draws; // $9D81 consumes one $C2A3 random byte.
                        continue;
                    }
                    if ((state_.object_type_codes[slot] & 0x3F) != 22)
                        continue;
                    const std::uint8_t allocation =
                        sprites->peek_random_value_after(bus, ++draws);
                    if ((allocation & 0x0F) >= 0x0C ||
                        projected_count >= 10)
                        continue;
                    const std::uint8_t random_x = static_cast<std::uint8_t>(
                        sprites->peek_random_value_after(bus, ++draws) & 0x3F);
                    children[appended_children++] = ProjectileChild{
                        slot, random_x, state_.object_byte_07[projected_count],
                        false};
                    ++projected_count;
                }
                std::uint8_t physical_slot = state_.active_object_count;
                std::uint8_t dispatch_cursor = physical_slot;
                std::uint8_t child_index = 0;
                while (dispatch_cursor < projected_count &&
                       child_index < appended_children) {
                    ProjectileChild& child = children[child_index++];
                    bool valid = false;
                    const bool visible =
                        projected_type_twenty_three_child_survives(bus,
                            state_, child.source, physical_slot,
                            child.random_x, frame, &valid);
                    if (!valid) {
                        children_valid = false;
                        break;
                    }
                    if (visible)
                        ++physical_slot;
                    else {
                        child.removed = true;
                        --projected_count;
                    }
                    ++dispatch_cursor;
                }
                if (children_valid) {
                    if (projected_count >= 9)
                        return true; // $8117 sees a full list.
                    if (marker != 0) {
                        for (std::uint8_t child = 0;
                             child < appended_children; ++child)
                            if (!children[child].removed &&
                                children[child].marker == marker)
                                return true;
                    }
                    const std::uint8_t spawn_type = bus.read(
                        static_cast<std::uint16_t>(list + cursor));
                    const std::uint16_t spawn_handler = object_render_word(bus,
                        static_cast<std::uint16_t>(0x8158 +
                            static_cast<std::uint8_t>(spawn_type << 1)));
                    return supported_spawn_handler(spawn_handler);
                }
            }
        }
    }
    if (stable_neighbors && projectile_source_count == 1 &&
        state_.object_byte_08[projectile_source] == 0x0A &&
        (frame.frame_counter & 1) == 0 &&
        object_render_word(bus, 0x82A3 + 22 * 2) == 0x9C2E &&
        bus.read(0x9C50) == 1 && bus.read(0x9C51) == 0x3F) {
        const std::uint8_t marker = bus.read(static_cast<std::uint16_t>(
            list + static_cast<std::uint8_t>(cursor + 3)));
        bool valid = false;
        const bool visible = script_preserves_spawn_list(bus, state_,
            projectile_source, frame, 0x9C50,
            state_.object_byte_0e[projectile_source], false, nullptr, &valid);
        // Forward aims before the source consume their random bytes first.
        // The source's fixed script does not draw; $9C55 then draws once
        // for allocation and, on success, once more for placement.
        unsigned source_allocation_draw = 1;
        for (std::uint8_t slot = 0; slot < projectile_source; ++slot)
            if (forward_aim_draws[slot])
                ++source_allocation_draw;
        // A ninth original already blocks $8117. At eight originals a new
        // child may still retire before spawning, so forecast it below.
        const bool capacity_blocks_spawn = state_.active_object_count == 9;
        const bool supported_projectile = valid && visible &&
            supported_appending_handler(bus, 0x9C2E);
        if (supported_projectile &&
            ((marker != 0 &&
              state_.object_byte_07[projectile_source] == marker) ||
             capacity_blocks_spawn)) {
            // $9C55 may append type $D7 after its random draw, but it does
            // not alter the live source record's byte-seven marker. The
            // stable neighbors cannot compact the source; later forward
            // aims draw only after this source's allocation decision.
            // Either $80B5 sees that marker or $8117 sees a full list.
            return true;
        }
        if (supported_projectile && sprites != nullptr &&
            bus.read(0x9C53) == 0 && bus.read(0x9C54) == 0) {
            // Forecast the child before $80B5. $9C55's first draw decides
            // whether it appends $D7; its second draw places that child.
            // The fixed source script has no X/Y delta. Later forward
            // type-$18 aims may draw, but preserve count and markers; their
            // draws follow the source's allocation/placement bytes and
            // precede a child with no random branch.
            bool child_survives = false;
            bool child_valid = true;
            const std::uint8_t count = state_.active_object_count;
            if ((sprites->peek_random_value_after(bus,
                    source_allocation_draw) & 0x0F) < 0x0C &&
                count < 10) {
                const std::uint8_t child = count;
                const std::uint8_t random_x = static_cast<std::uint8_t>(
                    sprites->peek_random_value_after(bus,
                        source_allocation_draw + 1) & 0x3F);
                child_survives = projected_type_twenty_three_child_survives(
                    bus, state_, projectile_source, child, random_x, frame,
                    &child_valid);
            }
            if (child_valid) {
                const std::uint8_t projected_count = static_cast<std::uint8_t>(
                    count + (child_survives ? 1 : 0));
                bool duplicate = false;
                if (marker != 0) {
                    for (std::uint8_t slot = 0; slot < count; ++slot)
                        duplicate = duplicate || state_.object_byte_07[slot] == marker;
                    if (child_survives)
                        duplicate = duplicate || state_.object_byte_07[count] == marker;
                }
                if (duplicate || projected_count >= 9)
                    return true;
                const std::uint8_t spawn_type = bus.read(static_cast<std::uint16_t>(
                    list + cursor));
                const std::uint16_t spawn_handler = object_render_word(bus,
                    static_cast<std::uint16_t>(0x8158 +
                        static_cast<std::uint8_t>(spawn_type << 1)));
                return supported_spawn_handler(spawn_handler);
            }
        }
    }
    if (stable_neighbors && projectile_source_count == 0 &&
        (has_forecast_random_draw || state_.active_object_count >= 9)) {
        // Forward $9D81 aiming draws change only each object's direction
        // and the shared random cursor. Every validated original survives
        // with the same byte-seven marker, so $80B5/$8117 need only the
        // original markers and count, except for a proved $C43D retirement
        // with no later random draw. That removes only the retiring marker
        // and frees one slot after the aim draws; a shifted inert tail keeps
        // its original marker.
        // The native initializer then sees the
        // post-retirement random cursor.
        const std::uint8_t surviving_count = static_cast<std::uint8_t>(
            state_.active_object_count -
            (no_draw_retirement_slot != 0xFF ? 1 : 0));
        if (surviving_count >= 9)
            return true;
        const std::uint8_t marker = bus.read(static_cast<std::uint16_t>(
            list + static_cast<std::uint8_t>(cursor + 3)));
        if (marker != 0)
            for (std::uint8_t slot = 0;
                 slot < state_.active_object_count; ++slot)
                if (slot != no_draw_retirement_slot &&
                    state_.object_byte_07[slot] == marker)
                    return true;
        const std::uint8_t spawn_type = bus.read(static_cast<std::uint16_t>(
            list + cursor));
        const std::uint16_t spawn_handler = object_render_word(bus,
            static_cast<std::uint16_t>(0x8158 +
                static_cast<std::uint8_t>(spawn_type << 1)));
        return supported_spawn_handler(spawn_handler);
    }
    if (has_forecast_random_draw)
        return false; // Other list changes were not forecast with aim draws.
    if (state_.active_object_count != 0) {
        // Forecast the post-dispatch count and markers before $8117 tests
        // the aligned spawn. $82F5 may first replace a spent record with
        // type $D0, so inspect that converted script where necessary.
        bool random_cursor_unchanged = true;
        bool projected_x_known = false;
        std::uint8_t surviving_count = state_.active_object_count;
        const RetirementForecast retirements = forecast_bank_six_retirements(
            bus, state_, frame);
        surviving_count = static_cast<std::uint8_t>(
            surviving_count - retirements.removed_count);
        std::array<bool, 16> type_twenty_four_transforms{};
        for (std::uint8_t slot = 0;
             retirements.removed_count == 0 &&
             slot < state_.active_object_count; ++slot) {
            if ((state_.object_damage_bytes[slot] & 0x0F) == 0) {
                // $82F5 turns this spent record into type $D0 before the
                // dispatcher runs. Forecast its actual post-conversion
                // script state; the resource delta changes only player
                // vitals, and $86CD preserves byte seven's low marker.
                const RoomCodeZeroActionState converted =
                    forecast_spent_resource_record(state_, slot);
                if (!scripted_handler_preserves_spawn_list(bus, converted,
                        slot, frame, 16, sprites))
                    return false;
                // $9A14's surviving script projects through $C3FC and
                // does not draw a random byte. The next object can inherit
                // its X and can still peek the current random cursor.
                projected_x_known = true;
                continue;
            }
            const std::uint8_t type = state_.object_type_codes[slot];
            if ((type & 0x3F) >= 0x30)
                continue;
            if ((type & 0x7F) == 0x12 &&
                object_render_word(bus, 0x82A3 + 18 * 2) == 0x9C1E &&
                slot + 1 == state_.active_object_count) {
                // Inactive $9C1E calls $C43D immediately. When it is the
                // final record, compaction shifts no later dispatch slot.
                // Its marker disappears and the count falls by one before
                // the aligned spawn's duplicate and capacity checks.
                --surviving_count;
                projected_x_known = false;
                continue;
            }
            if ((type & 0x3F) == 16 &&
                slot + 1 == state_.active_object_count &&
                type_sixteen_retires_at_script_end(bus, state_, slot)) {
                --surviving_count;
                projected_x_known = false;
                continue;
            }
            if ((type & 0x3F) == 9 &&
                slot + 1 == state_.active_object_count) {
                bool visible = true;
                if (type_nine_preserves_spawn_list(bus, state_, slot, frame,
                        false, &visible) && !visible) {
                    // $91C6 changes the variant after projection, then
                    // $8B08 removes a hidden final record. It never draws
                    // randomness or appends another dispatch record.
                    --surviving_count;
                    projected_x_known = false;
                    continue;
                }
            }
            const std::uint8_t masked_type = static_cast<std::uint8_t>(type & 0x3F);
            const std::uint16_t handler = object_render_word(bus,
                static_cast<std::uint16_t>(0x82A3 + masked_type * 2));
            if (slot + 1 == state_.active_object_count &&
                (supported_scripted_handler(handler) || handler == 0x9A14 ||
                 handler == 0x9CD5 || handler == 0xA5F5)) {
                bool visible = true;
                if (scripted_handler_preserves_spawn_list(bus, state_, slot,
                        frame, masked_type, sprites, false, false, false,
                        random_cursor_unchanged, nullptr, &visible) && !visible) {
                    // This family projects its ROM script and runs $8B08.
                    // When the final record is hidden, no later dispatch
                    // slot shifts before the aligned spawn checks markers.
                    --surviving_count;
                    projected_x_known = false;
                    continue;
                }
            }
            // $9C1E only projects when bit six is set. It neither removes
            // the source nor writes record byte seven, which is the ROM's
            // duplicate-spawn marker.
            if ((type & 0x7F) == 0x52 &&
                object_render_word(bus, 0x82A3 + 18 * 2) == 0x9C1E) {
                projected_x_known = true; // $C3FC leaves its pointer-low X.
                continue;
            }
            if ((type & 0x3F) == 9 &&
                type_nine_preserves_spawn_list(bus, state_, slot, frame)) {
                // $91C6 selects, moves, projects, and changes a variant;
                // none of those branches calls the ROM random table.
                projected_x_known = true;
                continue;
            }
            if ((type & 0x3F) == 24 &&
                (state_.object_byte_09[slot] & 0x80) != 0 &&
                sprites != nullptr) {
                std::uint8_t projected_y = 0;
                if (scripted_handler_preserves_spawn_list(bus, state_, slot,
                        frame, 24, sprites, true, random_cursor_unchanged,
                        slot == 0 || projected_x_known,
                        random_cursor_unchanged, &projected_y)) {
                    const bool random_gate = projected_y == 0x90 ||
                        projected_y == 0xA0 || projected_y == 0xB0;
                    type_twenty_four_transforms[slot] = projected_y >= 0xC0 ||
                        (random_gate &&
                         (sprites->peek_next_random_value(bus) & 3) == 0);
                    // The first handler has timer-pass X at $C0. At the
                    // random gates, $C2A3 supplies X even for later slots.
                    // A transformation keeps the visible record and clears
                    // byte seven's high marker bit.
                    random_cursor_unchanged = false;
                    projected_x_known = false;
                    continue;
                }
            }
            if (scripted_handler_preserves_spawn_list(bus, state_, slot, frame,
                    static_cast<std::uint8_t>(type & 0x3F), sprites,
                    true, false, false, random_cursor_unchanged)) {
                if (!scripted_handler_preserves_random_cursor(
                        static_cast<std::uint8_t>(type & 0x3F),
                        state_.object_byte_08[slot]))
                    random_cursor_unchanged = false;
                projected_x_known = scripted_projection_preserves_cpu_x(
                    object_render_word(bus, static_cast<std::uint16_t>(
                        0x82A3 + (type & 0x3F) * 2)));
                continue;
            }
            return false;
        }
        const std::uint8_t marker = bus.read(static_cast<std::uint16_t>(
            list + static_cast<std::uint8_t>(cursor + 3)));
        if (marker != 0) {
            for (std::uint8_t slot = 0; slot < surviving_count; ++slot) {
                const std::uint8_t source = retirements.removed_count != 0 ?
                    retirements.original_slot(slot) : slot;
                const std::uint8_t surviving_marker =
                    (state_.object_damage_bytes[source] & 0x0F) == 0 ||
                    type_twenty_four_transforms[source] ?
                    static_cast<std::uint8_t>(state_.object_byte_07[source] & 0x7F) :
                    state_.object_byte_07[source];
                if (surviving_marker == marker)
                    return true; // $80B5 rejects this duplicate before $8117.
            }
        }
        if (surviving_count >= 9)
            return true; // $8117 declines to reserve a tenth spawn slot.
    }
    const std::uint8_t type = bus.read(static_cast<std::uint16_t>(list + cursor));
    const std::uint16_t handler = object_render_word(bus,
        static_cast<std::uint16_t>(0x8158 + static_cast<std::uint8_t>(type << 1)));
    return supported_spawn_handler(handler);
}

bool RoomCodeZeroActionManager::try_advance_bank_six_body(BootBus& bus,
    SpriteMotionManager& sprites, AudioSequenceManager& audio, const BankSixFrameContext& frame) {
    constexpr std::array<std::uint8_t, 15> entry{{
        0x20,0xF5,0x82,0x20,0xE3,0x81,0x20,0x09,0xC3,0x20,0x1F,0x80,0x4C,0xE0,0xC0
    }};
    for (unsigned i = 0; i < entry.size(); ++i)
        if (bus.read(static_cast<std::uint16_t>(0x8010 + i)) != entry[i])
            return false;
    const auto commit = [&]() {
        const auto result = advance_bank_six_body_impl(bus, sprites, audio, frame, true);
        if (result != BankSixBodyResult::Complete) return false;
        import_legacy_state(bus);
        sprites.import_legacy_state(bus);
        audio.import_legacy_state(bus);
        return true;
    };
    // The native session owns this whole interrupt and faults on rejection.
    // Execute it once; checked source reads and dispatch/termination admission
    // remain in the body. A partial failure cannot be retried or published.
    if (bus.execution_contract() == ExecutionContract::ExclusiveUpdate)
        return commit();
    detail::MazePreviewBus preview_bus(bus, true);
    auto preview = *this;
    auto preview_sprites = sprites;
    auto preview_audio = audio;
    if (preview.advance_bank_six_body_impl(preview_bus, preview_sprites,
            preview_audio, frame, true) != BankSixBodyResult::Complete || !preview_bus.valid())
        return false;
    const bool complete = commit();
    assert(complete);
    return complete;
}

BankSixBodyResult RoomCodeZeroActionManager::advance_bank_six_body(
    BootBus& bus, SpriteMotionManager& sprites, AudioSequenceManager& audio,
    const BankSixFrameContext& frame) {
    return advance_bank_six_body_impl(bus,sprites,audio,frame,false);
}

BankSixBodyResult RoomCodeZeroActionManager::advance_bank_six_body_impl(
    BootBus& bus, SpriteMotionManager& sprites, AudioSequenceManager& audio,
    const BankSixFrameContext& frame, bool require_safe_rendering) {
    // Bank six $8010 runs these four JSRs before jumping to fixed-bank
    // $C0E0. $81E3 falls directly into $8264's object dispatch loop.
    ObjectSourceScope source_scope(check_object_sources_);
    struct ViewportScope {
        ActorViewport& current; ActorViewport previous;
        bool& flight;bool previous_flight;
        ~ViewportScope() { current=previous;flight=previous_flight; }
    } viewport_scope{actor_viewport_,actor_viewport_,flight_target_,flight_target_};
    actor_viewport_=frame.viewport;
    flight_target_=frame.gameplay_phase==4 && sprites.state().flight.active() && sprites.state().flight.room==frame.active_room;
    object_sources_valid_ = true;
    state_.object_type_codes[15] = frame.room_dispatch_output;
    advance_bank_six_resource_records(bus, sprites, audio);
    std::uint8_t cpu_x = allocate_bank_six_object_oam(bus, state_.object_type_codes[15]);
    bool dispatch_proven = false;
    for (auto dispatch = begin_bank_six_object_dispatch(bus); dispatch;
         dispatch = resume_bank_six_object_dispatch(bus)) {
        if (require_safe_rendering && !dispatch_proven &&
            (state_.active_object_count > 15 || dispatch->object_slot == 15)) {
            if (!can_finish_bank_six_dispatch(bus, sprites, audio, *dispatch, frame, cpu_x))
                return BankSixBodyResult::UnsupportedObject;
            dispatch_proven = true;
        }
        // $8278-$828C and record skips preserve X. Each native helper now
        // records its own register writes, including projection, compaction,
        // mask loops and post-projection projectile/clone preparation.
        if (!advance_bank_six_dispatched_object_unchecked(bus, sprites, audio, *dispatch,
                frame.coarse_scroll, frame.fine_scroll, frame.gameplay_phase,
                frame.frame_counter, cpu_x))
            return BankSixBodyResult::UnsupportedObject;
        assert(state_.cpu_x_after_object.has_value());
        cpu_x = *state_.cpu_x_after_object;
    }
    const auto rendered = require_safe_rendering
        ? render_bank_six_objects(bus,state_.object_type_codes[15],frame.gameplay_phase)
        : render_objects_unchecked(bus,state_.object_type_codes[15],frame.gameplay_phase);
    if (!rendered)
        return BankSixBodyResult::UnsupportedObject;
    if(!advance_wide_spawns(bus,sprites,audio,frame))return BankSixBodyResult::UnsupportedSpawn;
    const auto spawn = prepare_bank_six_spawn(bus, frame.active_room,
        frame.coarse_scroll, frame.fine_scroll, frame.player_x,
        frame.gameplay_phase, frame.held_buttons);
    if (!object_sources_valid_) return BankSixBodyResult::UnsupportedSpawn;
    const auto before_spawn=spawn ? std::uint8_t(state_.active_object_count-1) : state_.active_object_count;
    if (spawn && !initialize_bank_six_spawn(bus, sprites, *spawn,
            frame.coarse_scroll, frame.fine_scroll, frame.held_buttons,
            &audio, frame.frame_counter))
        return BankSixBodyResult::UnsupportedSpawn;
    if (spawn)
        finish_bank_six_spawn(bus);
    if(spawn && frame.viewport.view.extended && state_.wide_spawns.room==frame.active_room && state_.active_object_count>before_spawn &&
       spawn->entry_offset>=4 && !(spawn->entry_offset&3)) {
        const auto handler=classify_bank_six_spawn_handler(spawn->handler_address);
        if(handler && ActorSpawnAssets::eligible(*handler,frame.frame_counter))
            state_.wide_spawns.set((spawn->entry_offset-4)/4);
    }
    return BankSixBodyResult::Complete;
}

bool RoomCodeZeroActionManager::advance_wide_spawns(BootBus& bus,SpriteMotionManager& sprites,
    AudioSequenceManager& audio,const BankSixFrameContext& frame) {
    if(!frame.viewport.view.extended){state_.wide_spawns={};return true;}
    const auto* assets=bus.actor_spawn_assets();
    if(!assets)return true; // Raw checked adapters retain their original spawn pass.
    const auto* list=assets->room(frame.active_room);if(!list)return false;
    auto& history=state_.wide_spawns;
    if(history.room!=frame.active_room)history={frame.active_room,0};
    std::array<std::uint8_t,16> scratch;for(unsigned i=0;i<scratch.size();++i)scratch[i]=bus.read(i);
    const auto complete=[&]() {
        const int camera=frame.viewport.camera,left=frame.viewport.view.world_left(camera),right=left+frame.viewport.view.width;
        for(unsigned i=0;i<list->entries.size();++i){
            const auto& entry=list->entries[i];const int x=entry.world_x();
            if(x<left || x>=right){history.set(i,false);continue;}
            if(history.contains(i) || (x>=camera && x<camera+256))continue;
            if(state_.active_object_count>=9)continue;
            bool duplicate=false;
            if(entry.marker)for(unsigned slot=0;slot<state_.active_object_count;++slot)
                if(state_.object_byte_07[slot]==entry.marker){duplicate=true;break;}
            if(duplicate){history.set(i);continue;}
            const auto handler=classify_bank_six_spawn_handler(entry.handler);if(!handler)return false;
            if(!ActorSpawnAssets::eligible(*handler,frame.frame_counter))continue;
            const bool from_right=x>=camera+256;
            // The initializer receives an explicit edge origin. The real room
            // camera and native list cursors are never changed or impersonated.
            const unsigned origin=from_right ? unsigned(x-256) : unsigned(x);
            const auto previous=state_.active_object_count;
            ++state_.active_object_count;state_.object_y[15]=state_.active_object_count;
            bus.write(0x0301,state_.active_object_count);bus.write(0x000a,std::uint8_t(state_.active_object_count<<4));bus.write(0x000b,3);
            state_.object_contact_flags[15]=std::uint8_t(entry.handler);state_.object_template_indices[15]=std::uint8_t(entry.handler>>8);
            bus.write(0x0304,std::uint8_t(entry.handler));bus.write(0x0305,std::uint8_t(entry.handler>>8));bus.write(8,from_right ? 1 : 0);
            const BankSixSpawnDispatch dispatch{previous,entry.selector,entry.handler,list->compatibility_address,entry.offset,from_right,
                BankSixSpawnDispatch::Data{entry.auxiliary,entry.marker}};
            if(!initialize_bank_six_spawn(bus,sprites,dispatch,std::uint8_t(origin>>8),std::uint8_t(origin),frame.held_buttons,&audio,frame.frame_counter))return false;
            if(state_.active_object_count>previous){
                finish_bank_six_spawn(bus);history.set(i);
                for(unsigned slot=previous;slot<state_.active_object_count && slot<15;++slot){
                    const int world_x=(state_.object_byte_09[slot]&15)*256+state_.object_byte_0a[slot];
                    if(world_x<camera || world_x>=camera+256)
                        write_object_record_byte(bus,std::uint8_t(slot),0,state_.object_type_codes[slot]&0x7f);
                }
            }
        }
        return true;
    }();
    for(unsigned i=0;i<scratch.size();++i)bus.write(std::uint16_t(i),scratch[i]);
    import_legacy_state(bus);sprites.import_legacy_state(bus);audio.import_legacy_state(bus);
    return complete;
}

std::uint8_t RoomCodeZeroActionManager::read_object_data(
    BootBus& bus, std::uint16_t base, std::uint8_t offset) {
    // Direct low-level composition retains its original bus-read contract.
    // Checked dispatch/body entries enable the speculative source policy.
    if (!check_object_sources_)
        return bus.read(static_cast<std::uint16_t>(base + offset));
    const auto value = detail::CpuDataSource(base).read(bus, offset);
    if (!value) {
        object_sources_valid_ = false;
        return 0;
    }
    return *value;
}

bool RoomCodeZeroActionManager::can_finish_bank_six_dispatch(BootBus& bus,
    const SpriteMotionManager& sprites, const AudioSequenceManager& audio,
    const BankSixObjectDispatch& dispatch, const BankSixFrameContext& frame,
    std::uint8_t cpu_x) const {
    // The raw count/cursor bytes can bring the page header into the actor
    // loop. Its handlers may change those same bytes. Prove termination by
    // comparing complete future inputs, rather than imposing a step budget.
    detail::MazePreviewBus fast_bus(bus, true), slow_bus(bus, true);
    auto fast = *this, slow = *this;
    auto fast_sprites = sprites, slow_sprites = sprites;
    auto fast_audio = audio, slow_audio = audio;
    std::optional<BankSixObjectDispatch> fast_next = dispatch, slow_next = dispatch;
    auto fast_x = cpu_x, slow_x = cpu_x;
    const auto step = [&](RoomCodeZeroActionManager& manager,
        SpriteMotionManager& motion, AudioSequenceManager& sound,
        detail::MazePreviewBus& memory, std::optional<BankSixObjectDispatch>& next,
        std::uint8_t& x) -> std::optional<bool> {
        if (!manager.advance_bank_six_dispatched_object_unchecked(memory,
                motion, sound, *next, frame.coarse_scroll, frame.fine_scroll,
                frame.gameplay_phase, frame.frame_counter, x) || !memory.valid())
            return std::nullopt;
        x = *manager.state_.cpu_x_after_object;
        next = manager.resume_bank_six_object_dispatch(memory);
        if (!memory.valid()) return std::nullopt;
        return next.has_value();
    };
    // Independent owner encodings preserve retained typed views even where
    // several owners share a legacy address. These are comparison images,
    // not a persisted save format.
    class Image final : public BootBus {
    public:
        std::array<std::uint8_t, 2048> bytes{};
        std::uint8_t read(std::uint16_t address) override { return bytes.at(address); }
        void write(std::uint16_t address, std::uint8_t value) override { bytes.at(address) = value; }
        void wait_for_vblank() override {}
        void set_interrupts_enabled(bool) override {}
        void set_stack_pointer(std::uint8_t) override {}
    };
    for (;;) {
        for (unsigned speed = 0; speed < 2; ++speed) {
            const auto more = step(fast, fast_sprites, fast_audio, fast_bus, fast_next, fast_x);
            if (!more) return false;
            if (!*more) return true;
        }
        const auto more = step(slow, slow_sprites, slow_audio, slow_bus, slow_next, slow_x);
        if (!more) return false;
        if (!*more) return true;
        if (fast_x != slow_x || fast_next->object_slot != slow_next->object_slot ||
            fast_next->type_index != slow_next->type_index ||
            fast_next->handler_address != slow_next->handler_address ||
            fast.state_.object_dispatch_pointer_low != slow.state_.object_dispatch_pointer_low ||
            !(fast_audio.state() == slow_audio.state())) continue;
        Image first, second;
        fast.export_legacy_state(first); slow.export_legacy_state(second);
        if (first.bytes != second.bytes) continue;
        first.bytes.fill(0); second.bytes.fill(0);
        fast_sprites.export_legacy_state(first); slow_sprites.export_legacy_state(second);
        if (first.bytes != second.bytes) continue;
        bool equal = true;
        for (unsigned address = 0; address < 2048; ++address)
            if (fast_bus.read(static_cast<std::uint16_t>(address)) !=
                slow_bus.read(static_cast<std::uint16_t>(address))) {
                equal = false; break;
            }
        if (equal) return false;
    }
}

void RoomCodeZeroActionManager::finish_bank_six_spawn(BootBus& bus) {
    // $81AA uses the live destination pointer, not the original dispatch
    // slot/count. An initializer may clone records or cancel its reservation.
    const auto record = static_cast<std::uint16_t>(bus.read(0x000A) |
        (bus.read(0x000B) << 8));
    const auto type = static_cast<std::uint8_t>(read_object_memory(bus, record) & 0x3F);
    write_object_memory(bus, static_cast<std::uint16_t>(record + 6),
        bus.read(static_cast<std::uint16_t>(0x81B9 + type)));
}

void RoomCodeZeroActionManager::refresh_bank_six_spawn_cursors(
    BootBus& bus, std::uint8_t active_room, std::uint8_t coarse_scroll,
    std::uint8_t fine_scroll) {
    object_sources_valid_ = true;
    // $808E selects the physical bank-six room list. The first four bytes
    // are a header; four-byte spawn entries begin at offset four and the
    // coordinate compared by $80D8 is each entry's second byte.
    const std::uint8_t table_offset = static_cast<std::uint8_t>(active_room << 1);
    const std::uint16_t list = object_render_word(bus,
        static_cast<std::uint16_t>(0xB500 + table_offset));
    bus.write(0x0000, static_cast<std::uint8_t>(list));
    bus.write(0x0001, static_cast<std::uint8_t>(list >> 8));
    const std::uint8_t fine_tiles = static_cast<std::uint8_t>(fine_scroll >> 4);
    const std::uint8_t left = static_cast<std::uint8_t>(
        (coarse_scroll << 4) | fine_tiles);
    const std::uint8_t left_limit = static_cast<std::uint8_t>(left + 1);
    bus.write(0x0002, static_cast<std::uint8_t>(coarse_scroll << 4));
    bus.write(0x0002, left);
    bus.write(0x0002, left_limit); // $80DE INC $02.
    std::uint8_t offset = 5;
    // After 64 increments of four, Y repeats. No writes occur in the loop,
    // so failure to find an exit is an exact cycle, not a truncated result.
    bool found = false;
    for (unsigned entry = 0; entry < 64; ++entry) {
        const std::uint8_t coordinate = read_object_data(bus, list, offset);
        if (!object_sources_valid_) return;
        if (coordinate == 0xFF || coordinate >= left_limit) { found = true; break; }
        offset = static_cast<std::uint8_t>(offset + 4);
    }
    if (!found) { object_sources_valid_ = false; return; }
    state_.spawn_left_cursor = static_cast<std::uint8_t>(offset - 5);
    bus.write(0x0102, state_.spawn_left_cursor);

    // $80AE adds one coarse page before $C1F8's four LSR instructions.
    const std::uint8_t right = static_cast<std::uint8_t>(
        (static_cast<std::uint8_t>(coarse_scroll + 1) << 4) | fine_tiles);
    bus.write(0x0002, static_cast<std::uint8_t>((coarse_scroll + 1) << 4));
    bus.write(0x0002, right);
    offset = 5;
    found = false;
    for (unsigned entry = 0; entry < 64; ++entry) {
        const std::uint8_t coordinate = read_object_data(bus, list, offset);
        if (!object_sources_valid_) return;
        if (coordinate == 0xFF || coordinate > right) { found = true; break; }
        offset = static_cast<std::uint8_t>(offset + 4);
    }
    if (!found) { object_sources_valid_ = false; return; }
    state_.spawn_right_cursor = static_cast<std::uint8_t>(offset - 1);
    bus.write(0x0103, state_.spawn_right_cursor);
}

std::optional<BankSixSpawnDispatch> RoomCodeZeroActionManager::prepare_bank_six_spawn(
    BootBus& bus, std::uint8_t active_room, std::uint8_t coarse_scroll,
    std::uint8_t fine_scroll, std::uint8_t player_x,
    std::uint8_t gameplay_phase, std::uint8_t held_buttons) {
    object_sources_valid_ = true;
    // $801F refreshes the cursor near each tile edge. At exact alignment
    // it tests one entry on the side selected by phase, X, and held input.
    const std::uint8_t fine_nibble = static_cast<std::uint8_t>(fine_scroll & 0x0F);
    if (fine_nibble != 0) {
        if (fine_nibble < 3 || fine_nibble >= 0x0E)
            refresh_bank_six_spawn_cursors(bus, active_room,
                                           coarse_scroll, fine_scroll);
        return std::nullopt;
    }
    bool right = false;
    if (player_x != 0x78 && (gameplay_phase == 4 || gameplay_phase == 6)) {
        right = true;
    } else {
        const std::uint8_t horizontal = static_cast<std::uint8_t>(held_buttons & 0xC0);
        if (horizontal == 0)
            return std::nullopt;
        right = horizontal != 0x40;
    }

    const std::uint8_t table_offset = static_cast<std::uint8_t>(active_room << 1);
    const std::uint16_t list = object_render_word(bus,
        static_cast<std::uint16_t>(0xB500 + table_offset));
    bus.write(0x0000, static_cast<std::uint8_t>(list));
    bus.write(0x0001, static_cast<std::uint8_t>(list >> 8));
    const std::uint8_t coordinate = static_cast<std::uint8_t>(
        ((static_cast<std::uint8_t>(coarse_scroll + (right ? 1 : 0)) << 4) |
         (fine_scroll >> 4)));
    bus.write(0x0002, static_cast<std::uint8_t>((coarse_scroll + (right ? 1 : 0)) << 4));
    bus.write(0x0002, coordinate);
    const std::uint8_t cursor = right ? state_.spawn_right_cursor :
        state_.spawn_left_cursor;
    bus.write(0x0008, right ? 1 : 0);
    const std::uint8_t entry_coordinate = read_object_data(bus, list,
        static_cast<std::uint8_t>(cursor + 1));
    if (!object_sources_valid_) return std::nullopt;
    if (entry_coordinate >= 0xFE || entry_coordinate != coordinate)
        return std::nullopt;
    if(actor_viewport_.view.extended && state_.wide_spawns.room==active_room && cursor>=4 && !(cursor&3) &&
        state_.wide_spawns.contains((cursor-4)/4))return std::nullopt;

    const std::uint8_t marker = read_object_data(bus, list,
        static_cast<std::uint8_t>(cursor + 3));
    if (!object_sources_valid_) return std::nullopt;
    if (marker != 0) {
        bus.write(0x0006, marker);
        if (state_.active_object_count != 0) {
            std::uint8_t marker_address = 0x17;
            bus.write(0x0004, marker_address);
            bus.write(0x0005, 3);
            for (unsigned record = 0; record < state_.active_object_count; ++record) {
                if (state_.object_byte_07[record & 15] == marker)
                    return std::nullopt;
                marker_address = static_cast<std::uint8_t>(marker_address + 0x10);
                bus.write(0x0004, marker_address);
            }
        }
    }
    if (state_.active_object_count >= 9)
        return std::nullopt;

    // $8117 reserves the slot before its indirect jump. The caller will
    // eventually run the selected type initializer at handler_address.
    state_.active_object_count = static_cast<std::uint8_t>(
        state_.active_object_count + 1);
    state_.enemy_damage[(state_.active_object_count-1)&15]={};
    bus.write(0x0301, state_.active_object_count);
    bus.write(0x000A, static_cast<std::uint8_t>(state_.active_object_count << 4));
    bus.write(0x000B, 3);
    const std::uint8_t type = read_object_data(bus, list, cursor);
    if (!object_sources_valid_) return std::nullopt;
    const std::uint16_t handler = object_render_word(bus,
        static_cast<std::uint16_t>(0x8158 + static_cast<std::uint8_t>(type << 1)));
    // Low-byte record wrapping aliases slot fifteen's bytes four/five to
    // the dispatch pointer at $0304/$0305. Keep the snapshot view coherent.
    state_.object_contact_flags[15] = static_cast<std::uint8_t>(handler);
    state_.object_template_indices[15] = static_cast<std::uint8_t>(handler >> 8);
    bus.write(0x0304, static_cast<std::uint8_t>(handler));
    bus.write(0x0305, static_cast<std::uint8_t>(handler >> 8));
    return BankSixSpawnDispatch{
        static_cast<std::uint8_t>(state_.active_object_count - 1), type, handler,
        list, cursor, right};
}

std::array<std::uint8_t, 16> RoomCodeZeroActionManager::object_record(
    std::uint8_t slot) const noexcept {
    // $8475 copies all sixteen bytes, including work bytes not yet named.
    return {state_.object_type_codes[slot],
        slot == 15 ? state_.active_object_count : state_.object_y[slot],
        slot == 15 ? state_.object_dispatch_cursor : state_.object_x[slot],
        slot == 15 ? state_.oam_allocation_cursor : state_.object_oam_offsets[slot],
        state_.object_contact_flags[slot], state_.object_template_indices[slot],
        state_.object_damage_bytes[slot], state_.object_byte_07[slot],
        state_.object_byte_08[slot], state_.object_byte_09[slot],
        state_.object_byte_0a[slot], state_.object_byte_0b[slot],
        state_.object_byte_0c[slot], state_.object_byte_0d[slot],
        state_.object_byte_0e[slot], state_.object_packed_extent[slot]};
}

void RoomCodeZeroActionManager::write_object_record_byte(
    BootBus& bus, std::uint8_t slot, std::uint8_t field, std::uint8_t value) {
    switch (field) {
    case 0: state_.object_type_codes[slot] = value; break;
    case 1:
        state_.object_y[slot] = value;
        if (slot == 15) state_.active_object_count = value;
        break;
    case 2:
        state_.object_x[slot] = value;
        if (slot == 15) state_.object_dispatch_cursor = value;
        break;
    case 3:
        if (slot == 15) state_.oam_allocation_cursor = value;
        else state_.object_oam_offsets[slot] = value;
        break;
    case 4: state_.object_contact_flags[slot] = value; break;
    case 5: state_.object_template_indices[slot] = value; break;
    case 6: state_.object_damage_bytes[slot] = value; break;
    case 7: state_.object_byte_07[slot] = value; break;
    case 8: state_.object_byte_08[slot] = value; break;
    case 9: state_.object_byte_09[slot] = value; break;
    case 10: state_.object_byte_0a[slot] = value; break;
    case 11: state_.object_byte_0b[slot] = value; break;
    case 12: state_.object_byte_0c[slot] = value; break;
    case 13: state_.object_byte_0d[slot] = value; break;
    case 14: state_.object_byte_0e[slot] = value; break;
    case 15: state_.object_packed_extent[slot] = value; break;
    default: return;
    }
    bus.write(action_record_address(slot, field), value);
}

std::uint8_t RoomCodeZeroActionManager::read_object_memory(
    BootBus& bus, std::uint16_t address) const {
    if (address == 0x0404)
        return state_.indexed_overflow_contact_flag;
    if (address >= 0x400 && address < 0x404)
        return state_.allocation_overflow_prefix[address - 0x400];
    if (address >= 0x405 && address < 0x410)
        return state_.allocation_overflow_suffix[address - 0x405];
    if (address >= 0x410 && address < 0x500)
        return state_.retained_bank_six_work[address - 0x410];
    if ((address & 0xFF00) != 0x0300)
        return bus.read(address);
    const std::uint8_t low = static_cast<std::uint8_t>(address);
    const std::uint8_t slot = static_cast<std::uint8_t>(
        static_cast<std::uint8_t>(low - 0x10) >> 4);
    return object_record(slot)[low & 0x0F];
}

void RoomCodeZeroActionManager::write_object_memory(
    BootBus& bus, std::uint16_t address, std::uint8_t value) {
    if (address == 0x0404)
        state_.indexed_overflow_contact_flag = value;
    else if (address >= 0x400 && address < 0x404)
        state_.allocation_overflow_prefix[address - 0x400] = value;
    else if (address >= 0x405 && address < 0x410)
        state_.allocation_overflow_suffix[address - 0x405] = value;
    else if (address >= 0x410 && address < 0x500)
        state_.retained_bank_six_work[address - 0x410] = value;
    if ((address & 0xFF00) != 0x0300) {
        bus.write(address, value);
        return;
    }
    const std::uint8_t low = static_cast<std::uint8_t>(address);
    const std::uint8_t slot = static_cast<std::uint8_t>(
        static_cast<std::uint8_t>(low - 0x10) >> 4);
    write_object_record_byte(bus, slot, static_cast<std::uint8_t>(low & 0x0F),
                             value);
}

std::uint8_t RoomCodeZeroActionManager::next_bank_six_random(
    BootBus& bus, SpriteMotionManager& sprites) {
    const auto value = sprites.next_random_value(bus);
    dispatch_cpu_x_ = sprites.state().random_index; // $C2B2 LDX $0108.
    return value;
}
int RoomCodeZeroActionManager::player_horizontal_offset(BootBus& bus,const SpriteMotionManager& sprites,
    std::uint16_t record,std::uint8_t projected_x) const {
    if(!has_world_target(record))return int(sprites.state().sprites[0].x)-projected_x;
    const int source=(read_object_memory(bus,record+9)&15)*256+read_object_memory(bus,record+10);
    const int player=flight_target_ ? sprites.state().flight.world_x : actor_viewport_.camera+sprites.state().sprites[0].x;
    return player-source;
}

void RoomCodeZeroActionManager::remove_bank_six_object(BootBus& bus) {
    const auto damage_before=state_.enemy_damage;
    // $C43D uses two page-three indirect pointers, with an eight-bit copy
    // length. Their indexed addresses may carry into page four.
    const std::uint8_t destination_low = bus.read(0x0000);
    const std::uint8_t source_low = static_cast<std::uint8_t>(
        destination_low + 0x10);
    bus.write(0x0002, destination_low);
    bus.write(0x0004, source_low);
    bus.write(0x0003, 3);
    bus.write(0x0005, 3);
    const std::uint8_t copied_bytes = static_cast<std::uint8_t>(
        static_cast<std::uint8_t>(state_.active_object_count << 4) -
        destination_low);
    for (unsigned offset = 0; offset < copied_bytes; ++offset) {
        const std::uint8_t value = read_object_memory(bus,
            static_cast<std::uint16_t>(0x0300 + source_low + offset));
        write_object_memory(bus,
            static_cast<std::uint16_t>(0x0300 + destination_low + offset),
            value);
    }
    for(unsigned offset=0;offset<copied_bytes;offset+=16) {
        const unsigned from=source_low+offset,to=destination_low+offset;
        if(to<256)state_.enemy_damage[((to-16)&255)/16]=from<256 ? damage_before[((from-16)&255)/16] : EnemyDamageState{};
    }
    // $C457-$C459 redirect the clear pointer to the removed slot when
    // there is nothing to copy. Otherwise clear the former last slot.
    const std::uint8_t clear_low = copied_bytes == 0 ? destination_low : source_low;
    if (copied_bytes == 0)
        bus.write(0x0004, clear_low);
    std::uint8_t offset = copied_bytes == 0 ? 0x0F :
        static_cast<std::uint8_t>(copied_bytes - 1);
    const unsigned cleared=clear_low+offset;
    if(cleared<256)state_.enemy_damage[(((cleared&0xF0)-16)&255)/16]={};
    for (unsigned byte = 0; byte < 16; ++byte) {
        write_object_memory(bus,
            static_cast<std::uint16_t>(0x0300 + clear_low + offset), 0);
        --offset;
    }
    --state_.active_object_count;
    state_.object_y[15] = state_.active_object_count;
    bus.write(0x0301, state_.active_object_count);
    state_.object_dispatch_pointer_low = static_cast<std::uint8_t>(
        destination_low - 0x10);
    bus.write(0x0000, state_.object_dispatch_pointer_low);
    dispatch_cpu_x_ = 0; // $C473's final DEX, also when no records move.
}

void RoomCodeZeroActionManager::finish_bank_six_object_update(BootBus& bus) {
    const std::uint16_t record = static_cast<std::uint16_t>(
        0x0300 + bus.read(0x0000));
    if ((read_object_memory(bus, record) & 0x80) != 0) return;
    if(actor_viewport_.view.extended && record>=0x0310 && record<=0x03f0 && (record&15)==0) {
        const unsigned slot=(record-0x0310)/16;
        const int world_x=(state_.object_byte_09[slot]&15)*256+state_.object_byte_0a[slot];
        if(actor_viewport_.retains(world_x,state_.object_byte_0b[slot]))return;
    }
    remove_bank_six_object(bus);
}

void RoomCodeZeroActionManager::advance_bank_six_object_projection(
    BootBus& bus, std::uint8_t coarse_scroll, std::uint8_t fine_scroll,
    std::uint8_t gameplay_phase) {
    // The dispatcher owns $00/$01. Its low byte normally points at one of
    // the typed 16-byte records; the memory bridge covers unusual pointers.
    const std::uint16_t record = static_cast<std::uint16_t>(
        bus.read(0x0000) | (bus.read(0x0001) << 8));
    std::uint8_t object_coarse = static_cast<std::uint8_t>(
        read_object_memory(bus, record + 9) & 0x0F);
    bus.write(0x0004, object_coarse);
    const std::uint8_t object_fine = read_object_memory(bus, record + 10);
    const std::uint8_t relative_x = static_cast<std::uint8_t>(
        object_fine - fine_scroll);
    bus.write(0x0005, relative_x);
    if (object_fine < fine_scroll) {
        --object_coarse;
        bus.write(0x0004, object_coarse);
    }
    const bool on_current_coarse =
        static_cast<std::uint8_t>(object_coarse - coarse_scroll) == 0;
    std::uint8_t type = read_object_memory(bus, record);
    if (on_current_coarse) {
        write_object_memory(bus, record + 2, relative_x);
        const std::uint8_t y = read_object_memory(bus, record + 11);
        write_object_memory(bus, record + 1, y);
        type = y < 0xE8 ? static_cast<std::uint8_t>(type | 0x80) :
                          static_cast<std::uint8_t>(type & 0x7F);
    } else {
        type = static_cast<std::uint8_t>(type & 0x7F);
    }
    write_object_memory(bus, record, type);

    // $C3FC chooses a type table by gameplay phase, then a variant pointer
    // from object byte five. Keep the two scratch-pointer write orders.
    const std::uint16_t table = gameplay_phase < 0x10 ? 0xA800 :
        gameplay_phase < 0x20 ? 0xB200 : 0xB580;
    const std::uint8_t type_index = static_cast<std::uint8_t>(type & 0x3F);
    const std::uint16_t type_table = object_render_word(bus,
        static_cast<std::uint16_t>(table + type_index * 2));
    bus.write(0x0002, static_cast<std::uint8_t>(type_table));
    bus.write(0x0003, static_cast<std::uint8_t>(type_table >> 8));
    const std::uint8_t variant = static_cast<std::uint8_t>(
        read_object_memory(bus, record + 5) & 0x1F);
    const auto image_low = read_object_data(bus, type_table, static_cast<std::uint8_t>(variant * 2));
    const auto image_high = read_object_data(bus, type_table, static_cast<std::uint8_t>(variant * 2 + 1));
    const std::uint16_t sprite_template = static_cast<std::uint16_t>(image_low | (image_high << 8));
    bus.write(0x0003, static_cast<std::uint8_t>(sprite_template >> 8));
    bus.write(0x0002, static_cast<std::uint8_t>(sprite_template));
    dispatch_cpu_x_ = static_cast<std::uint8_t>(sprite_template); // $C434 TAX.
    const std::uint8_t contacts = static_cast<std::uint8_t>(
        read_object_data(bus, sprite_template, 0) & 0x1F);
    bus.write(0x0006, contacts);
    const std::uint8_t flags = static_cast<std::uint8_t>(
        (read_object_memory(bus, record + 4) & 0xC0) | contacts);
    write_object_memory(bus, record + 4, flags);
    if (static_cast<std::uint16_t>(
            static_cast<std::uint8_t>(flags << 2) +
            read_object_memory(bus, record + 3)) > 0xFF) {
        write_object_memory(bus, record + 3, 0);
        write_object_memory(bus, record + 4, 0);
    }
}

std::uint16_t RoomCodeZeroActionManager::select_bank_six_object_script(
    BootBus& bus, BankSixScriptTable table) {
    const std::uint16_t record = static_cast<std::uint16_t>(
        bus.read(0x0000) | (bus.read(0x0001) << 8));
    // $89A7 keeps the upper nibble of byte nine and shifts it three times.
    // The resulting even byte offset indexes a ROM pointer table.
    const std::uint8_t offset = static_cast<std::uint8_t>(
        (read_object_memory(bus, record + 9) & 0xF0) >> 3);
    std::uint16_t base = 0x8B14;
    switch (table) {
    case BankSixScriptTable::Base: base = 0x8B14; break;
    case BankSixScriptTable::TypeTwoFour: base = 0x8BF3; break;
    case BankSixScriptTable::TypeThree: base = 0x8C77; break;
    case BankSixScriptTable::TypeFive: base = 0x8D0B; break;
    case BankSixScriptTable::TypeSix: base = 0x8E11; break;
    case BankSixScriptTable::TypeSeven: base = 0x91B8; break;
    case BankSixScriptTable::TypeNine: base = 0x91F3; break;
    case BankSixScriptTable::TypeTen: base = 0x9325; break;
    case BankSixScriptTable::TypeEleven: base = 0x94BE; break;
    case BankSixScriptTable::TypeTwelve: base = 0x96E2; break;
    case BankSixScriptTable::TypeThirteen: base = 0x9839; break;
    case BankSixScriptTable::TypeFourteen: base = 0x989D; break;
    case BankSixScriptTable::TypeFifteen: base = 0x99A4; break;
    case BankSixScriptTable::TypeSixteen: base = 0x9A46; break;
    case BankSixScriptTable::TypeSeventeen: base = 0x9B19; break;
    case BankSixScriptTable::TypeTwentyFour: base = 0x9D45; break;
    case BankSixScriptTable::TypeTwentyFive: base = 0x9E39; break;
    case BankSixScriptTable::TypeTwentySix: base = 0x9F48; break;
    case BankSixScriptTable::TypeTwentySeven: base = 0x9F7D; break;
    case BankSixScriptTable::TypeTwentyEight: base = 0xA0B4; break;
    case BankSixScriptTable::TypeTwentyNine: base = 0xA0F6; break;
    case BankSixScriptTable::TypeThirty: base = 0xA212; break;
    case BankSixScriptTable::TypeThirtyOne: base = 0xA286; break;
    case BankSixScriptTable::TypeThirtyTwo: base = 0xA3BE; break;
    case BankSixScriptTable::TypeThirtyFive: base = 0xA49B; break;
    case BankSixScriptTable::TypeThirtySix: base = 0xA5CB; break;
    }
    const std::uint16_t script = object_render_word(bus,
        static_cast<std::uint16_t>(base + offset));
    bus.write(0x0002, static_cast<std::uint8_t>(script));
    bus.write(0x0003, static_cast<std::uint8_t>(script >> 8));
    return script;
}

void RoomCodeZeroActionManager::decode_bank_six_object_script_frame(
    BootBus& bus, std::uint16_t script_pointer) {
    const std::uint16_t record = static_cast<std::uint16_t>(
        bus.read(0x0000) | (bus.read(0x0001) << 8));
    const std::uint8_t frame_offset = static_cast<std::uint8_t>(
        read_object_memory(bus, record + 14) * 4 + 1);
    bus.write(0x0006, frame_offset);
    const std::uint8_t animation = static_cast<std::uint8_t>(
        read_object_data(bus, script_pointer, frame_offset) & 0x3F);
    write_object_memory(bus, record + 8, animation);
    const std::uint8_t variant = static_cast<std::uint8_t>(
        read_object_data(bus, script_pointer, static_cast<std::uint8_t>(frame_offset + 1)) & 0x1F);
    write_object_memory(bus, record + 5, variant);
}

std::uint8_t RoomCodeZeroActionManager::advance_bank_six_object_script_cursor(
    BootBus& bus, std::uint16_t script_pointer) {
    const std::uint16_t record = static_cast<std::uint16_t>(
        bus.read(0x0000) | (bus.read(0x0001) << 8));
    const std::uint8_t frame_count = read_object_data(bus, script_pointer, 0);
    bus.write(0x0004, frame_count);
    const std::uint8_t next = static_cast<std::uint8_t>(
        read_object_memory(bus, record + 14) + 1);
    write_object_memory(bus, record + 14, next);
    return next;
}

void RoomCodeZeroActionManager::clamp_bank_six_object_y(BootBus& bus) {
    const std::uint16_t record = static_cast<std::uint16_t>(
        bus.read(0x0000) | (bus.read(0x0001) << 8));
    if (read_object_memory(bus, record + 11) < 0x24)
        write_object_memory(bus, record + 11, 0x24);
}

void RoomCodeZeroActionManager::choose_bank_six_object_direction(
    BootBus& bus, SpriteMotionManager& sprites) {
    const std::uint16_t record = static_cast<std::uint16_t>(
        bus.read(0x0000) | (bus.read(0x0001) << 8));
    const std::uint8_t random = next_bank_six_random(bus, sprites);
    bus.write(0x0008, random);
    const std::uint8_t object_y = read_object_memory(bus, record + 1);
    const std::uint8_t object_x = read_object_memory(bus, record + 2);
    bus.write(0x0004, object_y);
    bus.write(0x0005, object_x);

    std::uint8_t movement = 0;
    if (object_x < 0x28) {
        // $8A0A: left edge reverses when the low three random bits are 5+.
        movement = (random & 7) < 5 ? 0 : 0x40;
    } else if (object_x >= 0xC0) {
        // $8A15: the right edge uses the opposite random choice.
        movement = (random & 7) < 5 ? 0x40 : 0;
    } else {
        const std::uint8_t facing = static_cast<std::uint8_t>(
            read_object_memory(bus, record + 9) & 0x40);
        bus.write(0x0007, facing);
        const bool toward_player = object_y < 0x24 ||
            (object_y < 0xA8 && sprites.state().sprites[0].y >= object_y);
        movement = static_cast<std::uint8_t>((random & 0x10) |
            (toward_player ? 0x20 : 0) | facing);
    }

    write_bank_six_direction(bus, record, movement);
}

void RoomCodeZeroActionManager::write_bank_six_direction(
    BootBus& bus, std::uint16_t record, std::uint8_t movement) {
    // $8A53 preserves the low nibble and restarts the four-byte script.
    bus.write(0x0006, movement);
    const std::uint8_t old_direction = read_object_memory(bus, record + 9);
    write_object_memory(bus, record + 9,
        static_cast<std::uint8_t>((old_direction & 0x0F) | movement));
    write_object_memory(bus, record + 14, 0);
}

void RoomCodeZeroActionManager::choose_bank_six_base_direction(
    BootBus& bus, SpriteMotionManager& sprites) {
    const std::uint16_t record = static_cast<std::uint16_t>(
        bus.read(0x0000) | (bus.read(0x0001) << 8));
    // $8AF4 packs the low four coarse bits and high four fine bits into
    // the room's boundary coordinate. The intermediate $04 write matters.
    const std::uint8_t coarse = read_object_memory(bus, record + 9);
    const std::uint8_t coarse_part = static_cast<std::uint8_t>(coarse << 4);
    bus.write(0x0004, coarse_part);
    const std::uint8_t fine = read_object_memory(bus, record + 10);
    const std::uint8_t position = static_cast<std::uint8_t>(
        coarse_part | (fine >> 4));
    bus.write(0x0004, position);

    const std::uint8_t lower = read_object_memory(bus, record + 12);
    const std::uint8_t upper = read_object_memory(bus, record + 13);
    const bool left_bound = lower != 0 && lower >= position;
    const bool right_bound = !left_bound && upper != 0 && upper < position;
    std::uint8_t random = bus.read(0x0008);
    if (!left_bound && !right_bound) {
        random = next_bank_six_random(bus, sprites);
        bus.write(0x0008, random);
        const std::uint8_t screen_x = read_object_memory(bus, record + 2);
        bus.write(0x0005, screen_x);
        if (screen_x < 0x20) {
            // $8A0A is shared with the other object direction chooser.
            write_bank_six_direction(bus, record,
                (random & 7) < 5 ? 0 : 0x40);
            return;
        }
        if (screen_x >= 0xE0) {
            write_bank_six_direction(bus, record,
                (random & 7) < 5 ? 0x40 : 0);
            return;
        }
        const std::uint8_t facing = static_cast<std::uint8_t>(coarse & 0x40);
        bus.write(0x0007, facing);
        const bool turn = facing == 0 ? screen_x < 0x58 : screen_x >= 0x98;
        const std::uint8_t vertical = turn ? static_cast<std::uint8_t>(
            (random & 0x30) != 0 ? random & 0x30 : 0x10) : 0;
        write_bank_six_direction(bus, record,
            static_cast<std::uint8_t>(vertical | facing));
        return;
    }
    // These branches jump into $8A0A/$8A15 before the random-table call;
    // they consume the previous $08 value and leave its cursor untouched.
    write_bank_six_direction(bus, record, left_bound ?
        ((random & 7) < 5 ? 0 : 0x40) :
        ((random & 7) < 5 ? 0x40 : 0));
}

void RoomCodeZeroActionManager::choose_bank_six_type_six_direction(
    BootBus& bus, SpriteMotionManager& sprites) {
    const std::uint16_t record = static_cast<std::uint16_t>(
        bus.read(0x0000) | (bus.read(0x0001) << 8));
    const std::uint8_t object_x = read_object_memory(bus, record + 2);
    const std::uint8_t facing = player_horizontal_offset(bus,sprites,record,object_x)<=0 ?
        0x80 : 0;
    bus.write(0x0004, facing);
    const std::uint8_t movement = static_cast<std::uint8_t>(
        facing | (next_bank_six_random(bus, sprites) & 0x70));
    bus.write(0x0004, movement);
    const std::uint8_t old_direction = read_object_memory(bus, record + 9);
    write_object_memory(bus, record + 9,
        static_cast<std::uint8_t>((old_direction & 0x0F) | movement));
    write_object_memory(bus, record + 14, 0);
}

void RoomCodeZeroActionManager::choose_bank_six_type_seven_direction(
    BootBus& bus, SpriteMotionManager& sprites) {
    const std::uint16_t record = static_cast<std::uint16_t>(
        bus.read(0x0000) | (bus.read(0x0001) << 8));
    const std::uint8_t movement = static_cast<std::uint8_t>(
        next_bank_six_random(bus, sprites) & 0x10);
    bus.write(0x0004, movement);
    const std::uint8_t old_direction = read_object_memory(bus, record + 9);
    write_object_memory(bus, record + 9,
        static_cast<std::uint8_t>((old_direction & 0x0F) | movement));
    write_object_memory(bus, record + 14, 0);
}

void RoomCodeZeroActionManager::advance_bank_six_script_motion(
    BootBus& bus, std::uint16_t script_pointer, std::uint8_t frame_counter) {
    const std::uint8_t pointer_low = bus.read(0x0000);
    const std::uint16_t record = static_cast<std::uint16_t>(
        pointer_low | (bus.read(0x0001) << 8));
    const std::uint8_t frame_offset = static_cast<std::uint8_t>(
        read_object_memory(bus, record + 14) * 4 + 1);
    bus.write(0x0006, static_cast<std::uint8_t>(frame_offset - 1)); // $8938 STA.
    bus.write(0x0006, frame_offset);
    const auto script_byte = [&](std::uint8_t offset) {
        return read_object_data(bus, script_pointer, offset);
    };

    // $8AD9 selects one counter bit using the high three frame bits.
    // SEC precedes the ROL loop, so only that bit is set in the mask.
    const std::uint8_t variant_byte = script_byte(
        static_cast<std::uint8_t>(frame_offset + 1));
    const std::uint8_t variant_width = static_cast<std::uint8_t>(
        variant_byte >> 5);
    if (variant_width != 0) {
        dispatch_cpu_x_ = 0; // $8ADC-$8AE1 mask loop exits with X zero.
        const std::uint8_t mask = static_cast<std::uint8_t>(
            1u << (variant_width - 1));
        const std::uint8_t variant = static_cast<std::uint8_t>(
            ((variant_byte & 0x1F) + ((mask & frame_counter) != 0)) & 0x1F);
        write_object_memory(bus, record + 5, variant);
    }

    const std::uint8_t interval_width = static_cast<std::uint8_t>(
        script_byte(frame_offset) >> 6);
    if (interval_width != 0) {
        dispatch_cpu_x_ = 0; // $8951-$8956, including a skipped movement tick.
        const std::uint8_t mask = static_cast<std::uint8_t>(
            (1u << interval_width) - 1u);
        bus.write(0x0004, mask);
        const std::uint8_t phase = static_cast<std::uint8_t>(
            (pointer_low >> 4) + frame_counter);
        if ((phase & mask) != 0)
            return;
    }

    const std::uint8_t delta_offset = static_cast<std::uint8_t>(
        frame_offset + 2);
    bus.write(0x0006, static_cast<std::uint8_t>(frame_offset + 1)); // $8967 INC.
    bus.write(0x0006, delta_offset);
    const std::uint8_t horizontal = script_byte(delta_offset);
    if (horizontal != 0) {
        const std::uint8_t old_fine = read_object_memory(bus, record + 10);
        const std::uint16_t sum = static_cast<std::uint16_t>(old_fine) + horizontal;
        write_object_memory(bus, record + 10, static_cast<std::uint8_t>(sum));
        const bool page_crossed = horizontal & 0x80 ? sum <= 0xFF : sum > 0xFF;
        if (page_crossed) {
            const std::uint8_t coarse = read_object_memory(bus, record + 9);
            write_object_memory(bus, record + 9, static_cast<std::uint8_t>(
                coarse + ((horizontal & 0x80) ? -1 : 1)));
        }
    }
    const std::uint8_t vertical = script_byte(static_cast<std::uint8_t>(
        delta_offset + 1));
    const std::uint8_t old_y = read_object_memory(bus, record + 11);
    write_object_memory(bus, record + 11, static_cast<std::uint8_t>(
        old_y + vertical));
    const std::uint8_t animation = read_object_memory(bus, record + 8);
    write_object_memory(bus, record + 8, static_cast<std::uint8_t>(animation - 1));
}

bool RoomCodeZeroActionManager::advance_bank_six_scripted_object(
    BootBus& bus, SpriteMotionManager& sprites,
    std::uint16_t handler_address, std::uint8_t coarse_scroll,
    std::uint8_t fine_scroll, std::uint8_t gameplay_phase,
    std::uint8_t frame_counter) {
    if (!supported_scripted_handler(handler_address))
        return false;
    if (handler_address == 0x981E || handler_address == 0x9989 ||
        handler_address == 0x9F2D || handler_address == 0xA099 ||
        handler_address == 0xA1F7 || handler_address == 0xA44C ||
        handler_address == 0xA5B0 || handler_address == 0xA643) {
        // These handlers call only the shared $8932/$8A76/$8B08 chain.
        // $8932 consumes the existing timer and script cursor itself.
        std::uint16_t script = 0;
        if (handler_address == 0xA44C || handler_address == 0xA643) {
            // $A459/$A650 load a fixed pointer without direction indexing.
            script = handler_address == 0xA44C ? 0xA462 : 0xA659;
            bus.write(0x0002, static_cast<std::uint8_t>(script));
            bus.write(0x0003, static_cast<std::uint8_t>(script >> 8));
        } else {
            BankSixScriptTable table = BankSixScriptTable::TypeThirteen;
            switch (handler_address) {
            case 0x9989: table = BankSixScriptTable::TypeFifteen; break;
            case 0x9F2D: table = BankSixScriptTable::TypeTwentySix; break;
            case 0xA099: table = BankSixScriptTable::TypeTwentyEight; break;
            case 0xA1F7: table = BankSixScriptTable::TypeThirty; break;
            case 0xA5B0: table = BankSixScriptTable::TypeThirtySix; break;
            default: break; // $981E uses type thirteen.
            }
            script = select_bank_six_object_script(bus, table);
        }
        advance_bank_six_script_motion(bus, script, frame_counter);
        advance_bank_six_object_projection(bus, coarse_scroll, fine_scroll,
                                           gameplay_phase);
        finish_bank_six_object_update(bus);
        return true;
    }
    if (handler_address == 0x9F56 || handler_address == 0xA397) {
        const BankSixScriptTable table = handler_address == 0x9F56 ?
            BankSixScriptTable::TypeTwentySeven : BankSixScriptTable::TypeThirtyTwo;
        const std::uint16_t script = select_bank_six_object_script(bus, table);
        const std::uint16_t record = static_cast<std::uint16_t>(
            bus.read(0x0000) | (bus.read(0x0001) << 8));
        if (read_object_memory(bus, record + 8) == 0) {
            advance_bank_six_object_script_cursor(bus, script);
            decode_bank_six_object_script_frame(bus, script);
        }
        advance_bank_six_script_motion(bus, script, frame_counter);
        advance_bank_six_object_projection(bus, coarse_scroll, fine_scroll,
                                           gameplay_phase);
        finish_bank_six_object_update(bus);
        return true;
    }
    const BankSixScriptTable table = handler_address == 0x890F ?
        BankSixScriptTable::Base : handler_address == 0x8B68 ?
        BankSixScriptTable::TypeTwoFour : handler_address == 0x8C43 ?
        BankSixScriptTable::TypeThree : handler_address == 0x8CD7 ?
        BankSixScriptTable::TypeFive : BankSixScriptTable::TypeSeven;

    std::uint16_t script = select_bank_six_object_script(bus, table);
    const std::uint16_t record = static_cast<std::uint16_t>(
        bus.read(0x0000) | (bus.read(0x0001) << 8));
    if (read_object_memory(bus, record + 8) == 0) {
        const std::uint8_t next = advance_bank_six_object_script_cursor(bus,
            script);
        if (next >= bus.read(0x0004)) {
            if (handler_address == 0x890F)
                choose_bank_six_base_direction(bus, sprites);
            else if (handler_address == 0x916F)
                choose_bank_six_type_seven_direction(bus, sprites);
            else
                choose_bank_six_object_direction(bus, sprites);
            script = select_bank_six_object_script(bus, table);
        }
        decode_bank_six_object_script_frame(bus, script);
    }
    advance_bank_six_script_motion(bus, script, frame_counter);
    if (handler_address != 0x890F && handler_address != 0x916F)
        clamp_bank_six_object_y(bus);
    advance_bank_six_object_projection(bus, coarse_scroll, fine_scroll,
                                       gameplay_phase);
    finish_bank_six_object_update(bus);
    return true;
}

bool RoomCodeZeroActionManager::spawn_bank_six_type_six_projectile(
    BootBus& bus, AudioSequenceManager& audio) {
    if (state_.active_object_count >= 0x0D)
        return false;
    const std::uint16_t source = static_cast<std::uint16_t>(
        bus.read(0x0000) | (bus.read(0x0001) << 8));
    const std::uint8_t cursor = read_object_memory(bus, source + 14);
    dispatch_cpu_x_ = cursor; // $910A TAX precedes every later fire gate.
    const std::uint8_t timer = read_object_memory(bus, source + 8);
    bus.write(0x0004, timer);
    const std::uint8_t direction = static_cast<std::uint8_t>(
        read_object_memory(bus, source + 9) & 0x70);
    const bool fire = direction == 0x60 ?
        cursor == 4 && timer == 0x27 : direction == 0x70 ?
        (cursor == 4 && timer == 0x23) ||
        (cursor == 6 && timer == 0x17) ||
        (cursor == 8 && timer == 0x37) : false;
    if (!fire)
        return false;

    return append_bank_six_projectile(bus, audio, source, 6, 0x10, 0x80);
}

bool RoomCodeZeroActionManager::append_bank_six_projectile(
    BootBus& bus, AudioSequenceManager& audio, std::uint16_t source,
    std::uint8_t y_offset, std::uint8_t right_delta,
    std::uint8_t left_direction_bit) {
    ++state_.active_object_count;
    bus.write(0x0301, state_.active_object_count);
    const std::uint8_t destination_low = static_cast<std::uint8_t>(
        state_.active_object_count << 4);
    bus.write(0x000A, destination_low);
    bus.write(0x000B, 3);
    const std::uint16_t destination = static_cast<std::uint16_t>(
        0x0300 + destination_low);
    write_object_memory(bus, destination + 11, static_cast<std::uint8_t>(
        read_object_memory(bus, source + 11) + y_offset));

    const std::uint8_t source_direction = read_object_memory(bus, source + 9);
    const std::uint8_t source_fine = read_object_memory(bus, source + 10);
    std::uint8_t projectile_facing = 0;
    if ((source_direction & left_direction_bit) != 0) {
        const std::uint8_t fine = static_cast<std::uint8_t>(source_fine - 8);
        write_object_memory(bus, destination + 10, fine);
        write_object_memory(bus, destination + 9, static_cast<std::uint8_t>(
            (source_direction - (source_fine < 8 ? 1 : 0)) & 0x0F));
    } else {
        const std::uint16_t fine = static_cast<std::uint16_t>(source_fine) +
            right_delta;
        write_object_memory(bus, destination + 10, static_cast<std::uint8_t>(fine));
        write_object_memory(bus, destination + 9, static_cast<std::uint8_t>(
            ((source_direction + (fine > 0xFF ? 1 : 0)) & 0x0F) | 0x10));
        projectile_facing = 1;
    }
    write_object_memory(bus, destination + 5, projectile_facing);
    write_object_memory(bus, destination, 0xDC);
    write_object_memory(bus, destination + 8, 0x3F);
    write_object_memory(bus, destination + 6, 1);
    dispatch_cpu_x_ = projectile_facing; // $9682/$9697, preserved by $C22C.
    audio.queue_command(bus, 0x0F, projectile_facing);
    return true;
}

void RoomCodeZeroActionManager::advance_bank_six_type_six_object(
    BootBus& bus, SpriteMotionManager& sprites, AudioSequenceManager& audio,
    std::uint8_t coarse_scroll, std::uint8_t fine_scroll,
    std::uint8_t gameplay_phase, std::uint8_t frame_counter) {
    std::uint16_t script = select_bank_six_object_script(bus,
        BankSixScriptTable::TypeSix);
    const std::uint16_t record = static_cast<std::uint16_t>(
        bus.read(0x0000) | (bus.read(0x0001) << 8));
    if (read_object_memory(bus, record + 8) == 0) {
        const std::uint8_t next = advance_bank_six_object_script_cursor(bus,
            script);
        if (next >= bus.read(0x0004)) {
            choose_bank_six_type_six_direction(bus, sprites);
            script = select_bank_six_object_script(bus,
                BankSixScriptTable::TypeSix);
        }
        decode_bank_six_object_script_frame(bus, script);
    }
    advance_bank_six_script_motion(bus, script, frame_counter);
    advance_bank_six_object_projection(bus, coarse_scroll, fine_scroll,
                                       gameplay_phase);
    finish_bank_six_object_update(bus);
    spawn_bank_six_type_six_projectile(bus, audio);
}

void RoomCodeZeroActionManager::advance_bank_six_type_nine_object(
    BootBus& bus, std::uint8_t coarse_scroll, std::uint8_t fine_scroll,
    std::uint8_t gameplay_phase, std::uint8_t frame_counter) {
    const std::uint16_t script = select_bank_six_object_script(bus,
        BankSixScriptTable::TypeNine);
    const std::uint16_t record = static_cast<std::uint16_t>(
        bus.read(0x0000) | (bus.read(0x0001) << 8));
    if (read_object_memory(bus, record + 8) == 0) {
        advance_bank_six_object_script_cursor(bus, script);
        decode_bank_six_object_script_frame(bus, script);
    }
    advance_bank_six_script_motion(bus, script, frame_counter);
    clamp_bank_six_object_y(bus);
    advance_bank_six_object_projection(bus, coarse_scroll, fine_scroll,
                                       gameplay_phase);
    // $92D3 deliberately runs after $8A76, so this variant affects the
    // following frame's template rather than the current contact count.
    const std::uint8_t facing = static_cast<std::uint8_t>(
        (read_object_memory(bus, record + 9) & 0x40) >> 4);
    bus.write(0x0004, facing);
    const std::uint8_t variant = static_cast<std::uint8_t>(
        ((frame_counter & 0x0C) >> 2) | facing);
    write_object_memory(bus, record + 5, variant);
    finish_bank_six_object_update(bus);
}

void RoomCodeZeroActionManager::update_bank_six_type_ten_variant(
    BootBus& bus, std::uint8_t frame_counter) {
    const std::uint16_t record = static_cast<std::uint16_t>(
        bus.read(0x0000) | (bus.read(0x0001) << 8));
    std::uint8_t phase = static_cast<std::uint8_t>(
        (frame_counter & 0x30) >> 4);
    if (phase == 3)
        phase = 1;
    bus.write(0x0004, phase);
    const std::uint8_t direction = read_object_memory(bus, record + 9);
    const std::uint8_t variant = static_cast<std::uint8_t>(
        phase + (direction >= 0x40 ? 3 : 0));
    write_object_memory(bus, record + 5, variant);
}

bool RoomCodeZeroActionManager::spawn_bank_six_type_ten_projectile(
    BootBus& bus, SpriteMotionManager& sprites, AudioSequenceManager& audio) {
    if (state_.active_object_count >= 10)
        return false;
    const std::uint16_t source = static_cast<std::uint16_t>(
        bus.read(0x0000) | (bus.read(0x0001) << 8));
    if (read_object_memory(bus, source + 8) != 0x1A)
        return false;
    const std::uint8_t direction = read_object_memory(bus, source + 9);
    if ((direction & 0x30) >= 0x20)
        return false;
    const std::uint8_t random = next_bank_six_random(bus, sprites);
    if ((random & 0x0F) >= 9)
        return false;
    const std::uint8_t facing = static_cast<std::uint8_t>(direction & 0x40);
    bus.write(0x0004, facing);
    const std::uint8_t screen_x = read_object_memory(bus, source + 2);
    const int player_offset=player_horizontal_offset(bus,sprites,source,screen_x);
    if (facing == 0 ? player_offset>0 : player_offset<=0)
        return false;

    ++state_.active_object_count;
    bus.write(0x0301, state_.active_object_count);
    const std::uint8_t destination_low = static_cast<std::uint8_t>(
        state_.active_object_count << 4);
    bus.write(0x000A, destination_low);
    bus.write(0x000B, 3);
    const std::uint16_t destination = static_cast<std::uint16_t>(
        0x0300 + destination_low);
    write_object_memory(bus, destination, 0xDC);
    write_object_memory(bus, destination + 11, static_cast<std::uint8_t>(
        read_object_memory(bus, source + 11) + 1));
    const std::uint8_t source_fine = read_object_memory(bus, source + 10);
    if (facing == 0) {
        const std::uint8_t fine = static_cast<std::uint8_t>(source_fine - 8);
        write_object_memory(bus, destination + 10, fine);
        write_object_memory(bus, destination + 9, static_cast<std::uint8_t>(
            (direction - (source_fine < 8 ? 1 : 0)) & 0x0F));
    } else {
        const std::uint16_t fine = static_cast<std::uint16_t>(source_fine) + 0x18;
        write_object_memory(bus, destination + 10, static_cast<std::uint8_t>(fine));
        write_object_memory(bus, destination + 9, static_cast<std::uint8_t>(
            ((direction + (fine > 0xFF ? 1 : 0)) & 0x0F) | 0x10));
    }
    write_object_memory(bus, destination + 8, 0x3F);
    write_object_memory(bus, destination + 6, 1);
    // $C2A3 leaves X equal to its index; $93C1 does not overwrite X.
    audio.queue_command(bus, 0x0F, sprites.state().random_index);
    return true;
}

void RoomCodeZeroActionManager::advance_bank_six_type_ten_object(
    BootBus& bus, SpriteMotionManager& sprites, AudioSequenceManager& audio,
    std::uint8_t coarse_scroll, std::uint8_t fine_scroll,
    std::uint8_t gameplay_phase, std::uint8_t frame_counter) {
    std::uint16_t script = select_bank_six_object_script(bus,
        BankSixScriptTable::TypeTen);
    const std::uint16_t record = static_cast<std::uint16_t>(
        bus.read(0x0000) | (bus.read(0x0001) << 8));
    if (read_object_memory(bus, record + 8) == 0) {
        const std::uint8_t next = advance_bank_six_object_script_cursor(bus,
            script);
        if (next >= bus.read(0x0004)) {
            choose_bank_six_object_direction(bus, sprites);
            script = select_bank_six_object_script(bus,
                BankSixScriptTable::TypeTen);
        }
        decode_bank_six_object_script_frame(bus, script);
    }
    advance_bank_six_script_motion(bus, script, frame_counter);
    clamp_bank_six_object_y(bus);
    advance_bank_six_object_projection(bus, coarse_scroll, fine_scroll,
                                       gameplay_phase);
    update_bank_six_type_ten_variant(bus, frame_counter);
    finish_bank_six_object_update(bus);
    spawn_bank_six_type_ten_projectile(bus, sprites, audio);
}

void RoomCodeZeroActionManager::constrain_bank_six_type_eleven_facing(
    BootBus& bus) {
    const std::uint16_t record = static_cast<std::uint16_t>(
        bus.read(0x0000) | (bus.read(0x0001) << 8));
    const std::uint8_t screen_x = read_object_memory(bus, record + 2);
    dispatch_cpu_x_ = screen_x; // $949B TAX.
    const std::uint8_t direction = read_object_memory(bus, record + 9);
    const std::uint8_t facing = static_cast<std::uint8_t>(direction & 0x40);
    if (facing == 0 ? screen_x < 0x50 : screen_x >= 0xA0)
        return;
    bus.write(0x0007, facing);
    write_object_memory(bus, record + 9, static_cast<std::uint8_t>(
        (direction & 0x0F) | facing));
}

void RoomCodeZeroActionManager::reroll_bank_six_type_eleven_facing(
    BootBus& bus, SpriteMotionManager& sprites) {
    const std::uint16_t record = static_cast<std::uint16_t>(
        bus.read(0x0000) | (bus.read(0x0001) << 8));
    const std::uint8_t cursor = read_object_memory(bus, record + 14);
    if (cursor != 5 && cursor != 7)
        return;
    if ((next_bank_six_random(bus, sprites) & 7) >= 3)
        return;
    const std::uint8_t screen_x = read_object_memory(bus, record + 2);
    const std::uint8_t facing =
        player_horizontal_offset(bus,sprites,record,screen_x)<=0 ? 0x40 : 0;
    bus.write(0x0004, facing);
    const std::uint8_t direction = read_object_memory(bus, record + 9);
    write_object_memory(bus, record + 9, static_cast<std::uint8_t>(
        (direction & 0x3F) | facing));
}

bool RoomCodeZeroActionManager::spawn_bank_six_type_eleven_projectile(
    BootBus& bus, AudioSequenceManager& audio) {
    if (state_.active_object_count >= 0x0D)
        return false;
    const std::uint16_t source = static_cast<std::uint16_t>(
        bus.read(0x0000) | (bus.read(0x0001) << 8));
    if (read_object_memory(bus, source + 8) != 0x17)
        return false;
    const std::uint8_t direction = static_cast<std::uint8_t>(
        read_object_memory(bus, source + 9) & 0xF0);
    if (direction == 0 || direction == 0x40)
        return false;
    const std::uint8_t cursor = read_object_memory(bus, source + 14);
    const bool fire = direction == 0x30 || direction == 0x70 ?
        cursor == 4 : cursor == 4 || cursor == 6 || cursor == 8;
    if (!fire)
        return false;
    return append_bank_six_projectile(bus, audio, source, 0, 0x10, 0x40);
}

void RoomCodeZeroActionManager::advance_bank_six_type_eleven_object(
    BootBus& bus, SpriteMotionManager& sprites, AudioSequenceManager& audio,
    std::uint8_t coarse_scroll, std::uint8_t fine_scroll,
    std::uint8_t gameplay_phase, std::uint8_t frame_counter) {
    std::uint16_t script = select_bank_six_object_script(bus,
        BankSixScriptTable::TypeEleven);
    const std::uint16_t record = static_cast<std::uint16_t>(
        bus.read(0x0000) | (bus.read(0x0001) << 8));
    if (read_object_memory(bus, record + 8) == 0) {
        const std::uint8_t next = advance_bank_six_object_script_cursor(bus,
            script);
        if (next >= bus.read(0x0004)) {
            choose_bank_six_object_direction(bus, sprites);
            constrain_bank_six_type_eleven_facing(bus);
            script = select_bank_six_object_script(bus,
                BankSixScriptTable::TypeEleven);
        }
        decode_bank_six_object_script_frame(bus, script);
        reroll_bank_six_type_eleven_facing(bus, sprites);
    }
    advance_bank_six_script_motion(bus, script, frame_counter);
    clamp_bank_six_object_y(bus);
    advance_bank_six_object_projection(bus, coarse_scroll, fine_scroll,
                                       gameplay_phase);
    finish_bank_six_object_update(bus);
    spawn_bank_six_type_eleven_projectile(bus, audio);
}

bool RoomCodeZeroActionManager::spawn_bank_six_type_twelve_clones(
    BootBus& bus, SpriteMotionManager& sprites) {
    if (state_.active_object_count >= 8)
        return false;
    const std::uint8_t pointer_low = bus.read(0x0000);
    const std::uint16_t source = static_cast<std::uint16_t>(
        pointer_low | (bus.read(0x0001) << 8));
    const std::uint8_t screen_x = read_object_memory(bus, source + 2);
    if (!has_world_target(source) && screen_x >= 0xD0)
        return false;
    const std::uint8_t distance = static_cast<std::uint8_t>(
        screen_x - sprites.state().sprites[0].x);
    dispatch_cpu_x_ = distance; // $976D TAX precedes both distance tests.
    const bool odd_slot = (pointer_low & 0x10) != 0;
    const int aim_distance=has_world_target(source) ? -player_horizontal_offset(bus,sprites,source,screen_x) : distance;
    if (odd_slot ? (aim_distance < 0x3C || aim_distance >= 0x42) :
                   (aim_distance < 0x34 || aim_distance >= 0x3A))
        return false;

    const std::uint8_t direction = static_cast<std::uint8_t>(
        read_object_memory(bus, source + 9) & 0x70);
    std::uint8_t base = direction == 0 ? 0x20 :
        direction < 0x40 ? 0 : 0x40;
    bus.write(0x0006, base);
    base = static_cast<std::uint8_t>(
        base + (next_bank_six_random(bus, sprites) & 0x30));
    bus.write(0x0006, base);

    const std::uint8_t first_slot = state_.active_object_count;
    dispatch_cpu_x_ = static_cast<std::uint8_t>(first_slot << 4); // $97B2 TAX.
    state_.active_object_count = static_cast<std::uint8_t>(
        state_.active_object_count + 3);
    for (std::uint8_t count = first_slot + 1;
         count <= state_.active_object_count; ++count)
        bus.write(0x0301, count);
    const std::uint8_t world_y = static_cast<std::uint8_t>(
        read_object_memory(bus, source + 11) + 8);
    const std::uint8_t fine = read_object_memory(bus, source + 10);
    std::uint8_t coarse = static_cast<std::uint8_t>(
        (read_object_memory(bus, source + 9) & 0x0F) | base);
    constexpr std::array<std::uint8_t, 3> timers{0x3F, 0x26, 0x13};
    const auto slot = [&](std::uint8_t index) {
        return static_cast<std::uint8_t>(first_slot + index);
    };
    // $97BC-$981A fills each field across the three slots before moving
    // to the next field; preserve that RAM write order.
    for (std::uint8_t index = 0; index < 3; ++index)
        write_object_record_byte(bus, slot(index), 0, 0xCD);
    for (std::uint8_t index = 0; index < 3; ++index)
        write_object_record_byte(bus, slot(index), 11, world_y);
    for (std::uint8_t index = 0; index < 3; ++index)
        write_object_record_byte(bus, slot(index), 10, fine);
    for (std::uint8_t index = 0; index < 3; ++index) {
        write_object_record_byte(bus, slot(index), 9, coarse);
        coarse = static_cast<std::uint8_t>(coarse + 0x10);
    }
    for (std::uint8_t index = 0; index < 3; ++index)
        write_object_record_byte(bus, slot(index), 8, timers[index]);
    for (std::uint8_t index = 0; index < 3; ++index)
        write_object_record_byte(bus, slot(index), 14, 0);
    for (std::uint8_t index = 0; index < 3; ++index)
        write_object_record_byte(bus, slot(index), 6, 1);
    return true;
}

void RoomCodeZeroActionManager::advance_bank_six_type_twelve_object(
    BootBus& bus, SpriteMotionManager& sprites,
    std::uint8_t coarse_scroll, std::uint8_t fine_scroll,
    std::uint8_t gameplay_phase, std::uint8_t frame_counter) {
    const std::uint16_t script = select_bank_six_object_script(bus,
        BankSixScriptTable::TypeTwelve);
    const std::uint16_t record = static_cast<std::uint16_t>(
        bus.read(0x0000) | (bus.read(0x0001) << 8));
    if (read_object_memory(bus, record + 8) == 0) {
        advance_bank_six_object_script_cursor(bus, script);
        decode_bank_six_object_script_frame(bus, script);
    }
    advance_bank_six_script_motion(bus, script, frame_counter);
    advance_bank_six_object_projection(bus, coarse_scroll, fine_scroll,
                                       gameplay_phase);
    finish_bank_six_object_update(bus);
    spawn_bank_six_type_twelve_clones(bus, sprites);
}

bool RoomCodeZeroActionManager::spawn_bank_six_type_fourteen_projectile(
    BootBus& bus, SpriteMotionManager& sprites) {
    if (state_.active_object_count >= 8)
        return false;
    const std::uint16_t source = static_cast<std::uint16_t>(
        bus.read(0x0000) | (bus.read(0x0001) << 8));
    if ((read_object_memory(bus, source + 8) & 7) != 4)
        return false;

    // $C2A3 leaves carry clear only when its index wraps past $1F. The
    // first SBC at $98C9 deliberately inherits that carry through AND #1.
    const bool random_carry = sprites.state().random_index < 0x1F;
    if ((next_bank_six_random(bus, sprites) & 1) != 0)
        return false;
    const std::uint8_t source_y = read_object_memory(bus, source + 1);
    const std::uint8_t source_x = read_object_memory(bus, source + 2);
    const std::uint8_t player_y = sprites.state().sprites[0].y;
    const unsigned y_borrow = random_carry ? 0u : 1u;
    const std::uint8_t delta_y = static_cast<std::uint8_t>(
        player_y - source_y - y_borrow);
    const bool below_source = static_cast<unsigned>(player_y) >=
        static_cast<unsigned>(source_y) + y_borrow;
    bus.write(0x0004, delta_y);
    const unsigned x_borrow = below_source ? 0u : 1u;
    const int horizontal=player_horizontal_offset(bus,sprites,source,source_x)-int(x_borrow);
    const std::uint8_t delta_x=static_cast<std::uint8_t>(horizontal);
    const bool right_of_source=horizontal>=0;
    bus.write(0x0005, delta_x);

    const std::uint8_t abs_y = below_source ? delta_y :
        static_cast<std::uint8_t>(-delta_y);
    const unsigned abs_x=has_world_target(source) ? unsigned(horizontal<0 ? -horizontal : horizontal) :
        right_of_source ? delta_x : static_cast<std::uint8_t>(-delta_x);
    std::uint8_t direction = below_source ?
        (right_of_source ? 0xC0 : 0x80) :
        (right_of_source ? 0x00 : 0x40);
    bus.write(0x0006, direction);
    if (!right_of_source) {
        bus.write(0x0005, static_cast<std::uint8_t>(delta_x ^ 0xFF));
        bus.write(0x0005, static_cast<std::uint8_t>(abs_x));
    }
    // $98DD/$98F3/$9912/$992D choose which 45-degree sector wins.
    const bool diagonal = below_source ?
        (right_of_source ? abs_y > abs_x : abs_y >= abs_x) :
        (right_of_source ? abs_y >= abs_x : abs_y < abs_x);
    if (diagonal) {
        direction = static_cast<std::uint8_t>(direction + 0x20);
        bus.write(0x0006, direction);
    }
    std::uint8_t jitter = static_cast<std::uint8_t>(
        (next_bank_six_random(bus, sprites) & 7) << 4);
    if (jitter >= 0x50)
        jitter &= 0x30;
    direction = static_cast<std::uint8_t>(direction + jitter);
    bus.write(0x0006, direction);

    const std::uint8_t slot = state_.active_object_count;
    dispatch_cpu_x_ = static_cast<std::uint8_t>(slot << 4); // $9952 TAX.
    ++state_.active_object_count;
    bus.write(0x0301, state_.active_object_count);
    write_object_record_byte(bus, slot, 0, 0xCF);
    write_object_record_byte(bus, slot, 11, static_cast<std::uint8_t>(
        read_object_memory(bus, source + 11) + 8));
    const std::uint16_t fine_sum = static_cast<std::uint16_t>(
        read_object_memory(bus, source + 10) + 0x14);
    write_object_record_byte(bus, slot, 10,
        static_cast<std::uint8_t>(fine_sum));
    const std::uint8_t coarse = static_cast<std::uint8_t>(
        (read_object_memory(bus, source + 9) + (fine_sum >> 8)) & 0x0F);
    write_object_record_byte(bus, slot, 9,
        static_cast<std::uint8_t>(coarse | direction));
    write_object_record_byte(bus, slot, 8, 0x3F);
    write_object_record_byte(bus, slot, 14, 0);
    write_object_record_byte(bus, slot, 6, 1);
    return true;
}

void RoomCodeZeroActionManager::advance_bank_six_type_fourteen_object(
    BootBus& bus, SpriteMotionManager& sprites,
    std::uint8_t coarse_scroll, std::uint8_t fine_scroll,
    std::uint8_t gameplay_phase, std::uint8_t frame_counter) {
    const std::uint16_t script = select_bank_six_object_script(bus,
        BankSixScriptTable::TypeFourteen);
    advance_bank_six_script_motion(bus, script, frame_counter);
    advance_bank_six_object_projection(bus, coarse_scroll, fine_scroll,
                                       gameplay_phase);
    finish_bank_six_object_update(bus);
    spawn_bank_six_type_fourteen_projectile(bus, sprites);
}

void RoomCodeZeroActionManager::advance_bank_six_type_sixteen_object(
    BootBus& bus, std::uint8_t coarse_scroll, std::uint8_t fine_scroll,
    std::uint8_t gameplay_phase, std::uint8_t frame_counter) {
    std::uint16_t script = select_bank_six_object_script(bus,
        BankSixScriptTable::TypeSixteen);
    const std::uint16_t record = static_cast<std::uint16_t>(
        bus.read(0x0000) | (bus.read(0x0001) << 8));
    if (read_object_memory(bus, record + 8) == 0) {
        const std::uint8_t next = advance_bank_six_object_script_cursor(bus,
            script);
        if (next >= bus.read(0x0004)) {
            remove_bank_six_object(bus);
            return;
        }
        decode_bank_six_object_script_frame(bus, script);
        script = select_bank_six_object_script(bus,
            BankSixScriptTable::TypeSixteen);
    }
    advance_bank_six_script_motion(bus, script, frame_counter);
    advance_bank_six_object_projection(bus, coarse_scroll, fine_scroll,
                                       gameplay_phase);
    finish_bank_six_object_update(bus);
}

void RoomCodeZeroActionManager::track_bank_six_type_seventeen_player_y(
    BootBus& bus, const SpriteMotionManager& sprites,
    std::uint8_t frame_counter) {
    if ((frame_counter & 3) != 0)
        return;
    const std::uint16_t record = static_cast<std::uint16_t>(
        bus.read(0x0000) | (bus.read(0x0001) << 8));
    const std::uint8_t world_y = read_object_memory(bus, record + 11);
    const std::uint8_t player_y = sprites.state().sprites[0].y;
    const std::uint8_t delta = world_y < player_y ? 1 : 0xFF;
    write_object_memory(bus, record + 11,
        static_cast<std::uint8_t>(world_y + delta));
}

void RoomCodeZeroActionManager::reset_bank_six_type_seventeen_direction(
    BootBus& bus, const SpriteMotionManager& sprites) {
    const std::uint16_t record = static_cast<std::uint16_t>(
        bus.read(0x0000) | (bus.read(0x0001) << 8));
    std::uint8_t horizontal = 0;
    if ((read_object_memory(bus, record) & 0x80) != 0) {
        const std::uint8_t age = static_cast<std::uint8_t>(
            read_object_memory(bus, record + 12) + 1);
        write_object_memory(bus, record + 12, age);
        if (age < 0x40 &&
            player_horizontal_offset(bus,sprites,record,read_object_memory(bus,record+2))>0)
            horizontal = 0x10;
    }
    bus.write(0x0002, horizontal);
    write_object_memory(bus, record + 9, static_cast<std::uint8_t>(
        (read_object_memory(bus, record + 9) & 0x0F) | horizontal));
    write_object_memory(bus, record + 14, 0);
}

void RoomCodeZeroActionManager::retire_bank_six_type_seventeen_satellite(
    BootBus& bus) {
    const std::uint16_t record = static_cast<std::uint16_t>(
        bus.read(0x0000) | (bus.read(0x0001) << 8));
    const std::uint8_t count = read_object_memory(bus, record + 6);
    const std::uint8_t satellite = static_cast<std::uint8_t>(count & 0x0F);
    bus.write(0x0004, static_cast<std::uint8_t>(count & 0xF0));
    if (satellite >= 5)
        return;
    const std::uint8_t next = static_cast<std::uint8_t>(satellite - 1);
    write_object_memory(bus, record + 6,
        static_cast<std::uint8_t>((count & 0xF0) | next));
    // $C1F1 shifts the decremented nibble four times with eight-bit wrap.
    const std::uint8_t offset = static_cast<std::uint8_t>((next << 4) + 0x16);
    write_object_memory(bus, static_cast<std::uint16_t>(record + offset), 0);
}

void RoomCodeZeroActionManager::cull_bank_six_type_seventeen_satellites(
    BootBus& bus, std::uint8_t coarse_scroll, std::uint8_t fine_scroll) {
    const std::uint16_t record = static_cast<std::uint16_t>(
        bus.read(0x0000) | (bus.read(0x0001) << 8));
    const std::uint8_t object_coarse = static_cast<std::uint8_t>(
        read_object_memory(bus, record + 9) & 0x0F);
    const bool left_of_scroll = object_coarse < coarse_scroll ||
        (object_coarse == coarse_scroll &&
         read_object_memory(bus, record + 10) < fine_scroll);
    if (!left_of_scroll)
        return;
    remove_bank_six_object(bus);
    const std::uint16_t rewound = static_cast<std::uint16_t>(
        bus.read(0x0000) | (bus.read(0x0001) << 8));
    for (std::uint8_t offset = 0x10; offset < 0x50; offset += 0x10) {
        const std::uint16_t address = static_cast<std::uint16_t>(rewound + offset);
        write_object_memory(bus, address, static_cast<std::uint8_t>(
            read_object_memory(bus, address) & 0x3F));
    }
}

void RoomCodeZeroActionManager::position_bank_six_type_seventeen_satellites(
    BootBus& bus) {
    const std::uint16_t record = static_cast<std::uint16_t>(
        bus.read(0x0000) | (bus.read(0x0001) << 8));
    if (read_object_memory(bus, record + 6) < 4)
        return;
    std::uint8_t table_index = static_cast<std::uint8_t>(
        read_object_memory(bus, record + 13) + 2);
    if (table_index >= 12)
        table_index = 0;
    write_object_memory(bus, record + 13, table_index);
    const std::uint8_t coarse = read_object_memory(bus, record + 9);
    const std::uint8_t fine = read_object_memory(bus, record + 10);
    const std::uint8_t world_y = read_object_memory(bus, record + 11);
    bus.write(0x0002, coarse);
    bus.write(0x0003, fine);
    bus.write(0x0004, world_y);
    for (std::uint8_t satellite = 1; satellite <= 4; ++satellite) {
        const std::uint16_t target = static_cast<std::uint16_t>(
            record + static_cast<std::uint16_t>(satellite) * 16);
        const std::uint8_t dy = bus.read(static_cast<std::uint16_t>(
            0x9BA3 + table_index));
        const std::uint8_t encoded_dx = bus.read(static_cast<std::uint16_t>(
            0x9BA4 + table_index));
        write_object_memory(bus, target + 11,
            static_cast<std::uint8_t>(world_y + dy));
        if ((encoded_dx & 0x80) == 0) {
            const std::uint16_t sum = static_cast<std::uint16_t>(
                fine + encoded_dx);
            write_object_memory(bus, target + 10,
                static_cast<std::uint8_t>(sum));
            write_object_memory(bus, target + 9, static_cast<std::uint8_t>(
                coarse + (sum > 0xFF ? 1 : 0)));
        } else {
            const std::uint8_t magnitude = static_cast<std::uint8_t>(
                encoded_dx & 0x7F);
            bus.write(0x0005, magnitude);
            write_object_memory(bus, target + 10,
                static_cast<std::uint8_t>(fine - magnitude));
            write_object_memory(bus, target + 9, static_cast<std::uint8_t>(
                coarse - (fine < magnitude ? 1 : 0)));
        }
        table_index = static_cast<std::uint8_t>(table_index + 12);
        if (table_index >= 48)
            table_index = static_cast<std::uint8_t>(table_index - 48);
    }
    dispatch_cpu_x_ = table_index; // $9B98, including the fourth iteration.
}

void RoomCodeZeroActionManager::advance_bank_six_type_seventeen_object(
    BootBus& bus, SpriteMotionManager& sprites,
    std::uint8_t coarse_scroll, std::uint8_t fine_scroll,
    std::uint8_t gameplay_phase, std::uint8_t frame_counter) {
    const std::uint16_t record = static_cast<std::uint16_t>(
        bus.read(0x0000) | (bus.read(0x0001) << 8));
    if ((read_object_memory(bus, record) & 0x40) != 0) {
        std::uint16_t script = select_bank_six_object_script(bus,
            BankSixScriptTable::TypeSeventeen);
        if (read_object_memory(bus, record + 8) == 0) {
            const std::uint8_t next = advance_bank_six_object_script_cursor(
                bus, script);
            if (next >= bus.read(0x0004)) {
                reset_bank_six_type_seventeen_direction(bus, sprites);
                script = select_bank_six_object_script(bus,
                    BankSixScriptTable::TypeSeventeen);
            }
            decode_bank_six_object_script_frame(bus, script);
        }
        advance_bank_six_script_motion(bus, script, frame_counter);
        track_bank_six_type_seventeen_player_y(bus, sprites, frame_counter);
    }
    advance_bank_six_object_projection(bus, coarse_scroll, fine_scroll,
                                       gameplay_phase);
    position_bank_six_type_seventeen_satellites(bus);
    retire_bank_six_type_seventeen_satellite(bus);
    cull_bank_six_type_seventeen_satellites(bus, coarse_scroll, fine_scroll);
}

void RoomCodeZeroActionManager::advance_bank_six_type_eighteen_object(
    BootBus& bus, std::uint8_t coarse_scroll, std::uint8_t fine_scroll,
    std::uint8_t gameplay_phase) {
    const std::uint16_t record = static_cast<std::uint16_t>(
        bus.read(0x0000) | (bus.read(0x0001) << 8));
    if ((read_object_memory(bus, record) & 0x40) == 0) {
        remove_bank_six_object(bus);
        return;
    }
    advance_bank_six_object_projection(bus, coarse_scroll, fine_scroll,
                                       gameplay_phase);
}

bool RoomCodeZeroActionManager::spawn_bank_six_type_twenty_two_projectile(
    BootBus& bus, SpriteMotionManager& sprites, std::uint8_t frame_counter) {
    if ((frame_counter & 1) != 0)
        return false;
    const std::uint16_t source = static_cast<std::uint16_t>(
        bus.read(0x0000) | (bus.read(0x0001) << 8));
    if ((read_object_memory(bus, source + 8) & 0x0F) != 9)
        return false;
    if ((next_bank_six_random(bus, sprites) & 0x0F) >= 0x0C ||
        state_.active_object_count >= 10)
        return false;

    const std::uint8_t slot = state_.active_object_count;
    ++state_.active_object_count;
    bus.write(0x0301, state_.active_object_count);
    bus.write(0x000A, static_cast<std::uint8_t>(state_.active_object_count << 4));
    bus.write(0x000B, 3);
    write_object_record_byte(bus, slot, 0, 0xD7);
    // Four ASLs on a count of at most ten leave carry clear before ADC #$C0.
    write_object_record_byte(bus, slot, 11, static_cast<std::uint8_t>(
        0xC0 + (frame_counter & 0x10)));

    const std::uint8_t random_x = static_cast<std::uint8_t>(
        next_bank_six_random(bus, sprites) & 0x3F);
    const std::uint8_t source_fine = read_object_memory(bus, source + 10);
    const std::uint8_t source_coarse = static_cast<std::uint8_t>(
        read_object_memory(bus, source + 9) & 0x0F);
    if (random_x < 0x18) {
        bus.write(0x0004, random_x);
        write_object_record_byte(bus, slot, 10, static_cast<std::uint8_t>(
            source_fine - random_x));
        write_object_record_byte(bus, slot, 9, static_cast<std::uint8_t>(
            source_coarse - (source_fine < random_x ? 1 : 0)));
    } else {
        const std::uint8_t delta = static_cast<std::uint8_t>(random_x - 0x18);
        const std::uint16_t fine = static_cast<std::uint16_t>(source_fine + delta);
        write_object_record_byte(bus, slot, 10,
            static_cast<std::uint8_t>(fine));
        write_object_record_byte(bus, slot, 9, static_cast<std::uint8_t>(
            source_coarse + (fine > 0xFF ? 1 : 0)));
    }
    write_object_record_byte(bus, slot, 8, 8);
    write_object_record_byte(bus, slot, 14, 0);
    write_object_record_byte(bus, slot, 6, 1);
    return true;
}

void RoomCodeZeroActionManager::advance_bank_six_type_twenty_two_object(
    BootBus& bus, SpriteMotionManager& sprites,
    std::uint8_t coarse_scroll, std::uint8_t fine_scroll,
    std::uint8_t gameplay_phase, std::uint8_t frame_counter) {
    constexpr std::uint16_t script = 0x9C50;
    bus.write(0x0002, static_cast<std::uint8_t>(script));
    bus.write(0x0003, static_cast<std::uint8_t>(script >> 8));
    const std::uint16_t record = static_cast<std::uint16_t>(
        bus.read(0x0000) | (bus.read(0x0001) << 8));
    if (read_object_memory(bus, record + 8) == 0)
        decode_bank_six_object_script_frame(bus, script);
    advance_bank_six_script_motion(bus, script, frame_counter);
    advance_bank_six_object_projection(bus, coarse_scroll, fine_scroll,
                                       gameplay_phase);
    finish_bank_six_object_update(bus);
    spawn_bank_six_type_twenty_two_projectile(bus, sprites, frame_counter);
}

void RoomCodeZeroActionManager::advance_bank_six_type_twenty_three_object(
    BootBus& bus, std::uint8_t coarse_scroll, std::uint8_t fine_scroll,
    std::uint8_t gameplay_phase, std::uint8_t frame_counter) {
    constexpr std::uint16_t script = 0x9CFD;
    bus.write(0x0002, static_cast<std::uint8_t>(script));
    bus.write(0x0003, static_cast<std::uint8_t>(script >> 8));
    const std::uint16_t record = static_cast<std::uint16_t>(
        bus.read(0x0000) | (bus.read(0x0001) << 8));
    if (read_object_memory(bus, record + 8) == 0) {
        // $9CDE increments the cursor inline; unlike $8A66 it does not
        // copy the script's frame count into scratch $04.
        write_object_memory(bus, record + 14, static_cast<std::uint8_t>(
            read_object_memory(bus, record + 14) + 1));
        decode_bank_six_object_script_frame(bus, script);
    }
    advance_bank_six_script_motion(bus, script, frame_counter);
    advance_bank_six_object_projection(bus, coarse_scroll, fine_scroll,
                                       gameplay_phase);
    if (read_object_memory(bus, record + 1) >= 0xF0)
        remove_bank_six_object(bus);
    else
        finish_bank_six_object_update(bus);
}

void RoomCodeZeroActionManager::transform_bank_six_type_twenty_four(
    BootBus& bus, AudioSequenceManager& audio,
    std::uint8_t inherited_cpu_x) {
    // Bank six $86CB is shared with a spawn initializer. It clears the
    // movement nibble, switches to type $D0, and makes the shot vulnerable.
    const std::uint16_t record = static_cast<std::uint16_t>(
        bus.read(0x0000) | (bus.read(0x0001) << 8));
    bus.write(0x0004, 0);
    write_object_memory(bus, record, 0xD0);
    write_object_memory(bus, record + 4, 2);
    write_object_memory(bus, record + 8, 2);
    write_object_memory(bus, record + 9, static_cast<std::uint8_t>(
        read_object_memory(bus, record + 9) & 0x0F));
    write_object_memory(bus, record + 14, 0);
    write_object_memory(bus, record + 6, 0x0F);
    write_object_memory(bus, record + 7, static_cast<std::uint8_t>(
        read_object_memory(bus, record + 7) & 0x7F));
    audio.queue_command(bus, 0x10, inherited_cpu_x);
}

void RoomCodeZeroActionManager::update_bank_six_type_twenty_four_ai(
    BootBus& bus, SpriteMotionManager& sprites,
    AudioSequenceManager& audio, std::uint8_t inherited_cpu_x) {
    const std::uint16_t record = static_cast<std::uint16_t>(
        bus.read(0x0000) | (bus.read(0x0001) << 8));
    const std::uint8_t direction = read_object_memory(bus, record + 9);
    const std::uint8_t world_y = read_object_memory(bus, record + 11);
    if (direction < 0x80) {
        if (world_y == 0x80) {
            if ((next_bank_six_random(bus, sprites) & 1) == 0)
                return;
        } else if (world_y < 0x90) {
            return;
        }
        const std::uint8_t movement =
            player_horizontal_offset(bus,sprites,record,read_object_memory(bus,record+2))>0
                ? 0x80 : 0x90;
        bus.write(0x0004, movement);
        write_object_memory(bus, record + 9, static_cast<std::uint8_t>(
            (direction & 0x0F) | movement));
        write_object_memory(bus, record + 8, 0x3F);
        return;
    }
    if (world_y == 0x90 || world_y == 0xA0 || world_y == 0xB0) {
        if ((next_bank_six_random(bus, sprites) & 3) != 0)
            return;
        inherited_cpu_x = sprites.state().random_index;
    } else if (world_y < 0xC0) {
        return;
    }
    transform_bank_six_type_twenty_four(bus, audio, inherited_cpu_x);
}

void RoomCodeZeroActionManager::update_bank_six_type_twenty_four_variant(
    BootBus& bus, std::uint8_t frame_counter) {
    const std::uint16_t record = static_cast<std::uint16_t>(
        bus.read(0x0000) | (bus.read(0x0001) << 8));
    std::uint8_t variant = static_cast<std::uint8_t>(
        (frame_counter & 6) >> 1);
    write_object_memory(bus, record + 5, variant);
    const std::uint8_t movement = static_cast<std::uint8_t>(
        read_object_memory(bus, record + 9) & 0xF0);
    if (movement != 0x80 && movement >= 0x40) {
        variant = static_cast<std::uint8_t>(variant | 4);
        write_object_memory(bus, record + 5, variant);
    }
}

void RoomCodeZeroActionManager::advance_bank_six_type_twenty_four_object(
    BootBus& bus, SpriteMotionManager& sprites, AudioSequenceManager& audio,
    std::uint8_t coarse_scroll, std::uint8_t fine_scroll,
    std::uint8_t gameplay_phase, std::uint8_t frame_counter,
    std::uint8_t inherited_cpu_x) {
    dispatch_cpu_x_ = inherited_cpu_x;
    const std::uint16_t script = select_bank_six_object_script(bus,
        BankSixScriptTable::TypeTwentyFour);
    advance_bank_six_script_motion(bus, script, frame_counter);
    update_bank_six_type_twenty_four_ai(bus, sprites, audio, dispatch_cpu_x_);
    advance_bank_six_object_projection(bus, coarse_scroll, fine_scroll,
                                       gameplay_phase);
    update_bank_six_type_twenty_four_variant(bus, frame_counter);
    finish_bank_six_object_update(bus);
}

void RoomCodeZeroActionManager::reset_bank_six_type_thirty_one_direction(
    BootBus& bus, const SpriteMotionManager& sprites) {
    const std::uint16_t record = static_cast<std::uint16_t>(
        bus.read(0x0000) | (bus.read(0x0001) << 8));
    const std::uint8_t facing =
        player_horizontal_offset(bus,sprites,record,read_object_memory(bus,record+2))>0
            ? 0 : 0x10;
    write_object_memory(bus, record + 9, static_cast<std::uint8_t>(
        (read_object_memory(bus, record + 9) & 0x0F) | facing));
    write_object_memory(bus, record + 14, 0);
}

void RoomCodeZeroActionManager::align_bank_six_type_thirty_one_direction(
    BootBus& bus, const SpriteMotionManager& sprites) {
    const std::uint16_t record = static_cast<std::uint16_t>(
        bus.read(0x0000) | (bus.read(0x0001) << 8));
    const std::uint8_t old_direction = read_object_memory(bus, record + 9);
    const std::uint8_t direction =
        player_horizontal_offset(bus,sprites,record,read_object_memory(bus,record+2))>0
            ? static_cast<std::uint8_t>(old_direction & 0x0F)
            : static_cast<std::uint8_t>(old_direction | 0x10);
    write_object_memory(bus, record + 9, direction);
}

bool RoomCodeZeroActionManager::spawn_bank_six_type_thirty_one_projectile(
    BootBus& bus, SpriteMotionManager& sprites,
    std::uint8_t frame_counter) {
    if (state_.active_object_count >= 10 ||
        (frame_counter & 0x3F) != 0x0D)
        return false;
    if ((next_bank_six_random(bus, sprites) & 0x0F) < 9)
        return false;
    const std::uint16_t source = static_cast<std::uint16_t>(
        bus.read(0x0000) | (bus.read(0x0001) << 8));
    const std::uint8_t source_direction = read_object_memory(bus, source + 9);
    const std::uint8_t facing = static_cast<std::uint8_t>(
        source_direction & 0x10);
    bus.write(0x0004, facing);
    const std::uint8_t slot = state_.active_object_count;
    ++state_.active_object_count;
    bus.write(0x0301, state_.active_object_count);
    bus.write(0x000A, static_cast<std::uint8_t>(state_.active_object_count << 4));
    bus.write(0x000B, 3);
    write_object_record_byte(bus, slot, 0, 0xE0);
    write_object_record_byte(bus, slot, 8, 0x1C);
    write_object_record_byte(bus, slot, 9, static_cast<std::uint8_t>(
        (source_direction & 0x0F) | facing));
    write_object_record_byte(bus, slot, 10,
        read_object_memory(bus, source + 10));
    write_object_record_byte(bus, slot, 11, static_cast<std::uint8_t>(
        read_object_memory(bus, source + 11) + 6));
    write_object_record_byte(bus, slot, 14, 0);
    write_object_record_byte(bus, slot, 6, 1);
    return true;
}

void RoomCodeZeroActionManager::advance_bank_six_type_thirty_one_object(
    BootBus& bus, SpriteMotionManager& sprites, AudioSequenceManager& audio,
    std::uint8_t coarse_scroll, std::uint8_t fine_scroll,
    std::uint8_t gameplay_phase, std::uint8_t frame_counter,
    std::uint8_t inherited_cpu_x) {
    std::uint16_t script = select_bank_six_object_script(bus,
        BankSixScriptTable::TypeThirtyOne);
    const std::uint16_t record = static_cast<std::uint16_t>(
        bus.read(0x0000) | (bus.read(0x0001) << 8));
    if (read_object_memory(bus, record + 8) == 0) {
        const std::uint8_t next = advance_bank_six_object_script_cursor(bus,
            script);
        if (next >= bus.read(0x0004)) {
            reset_bank_six_type_thirty_one_direction(bus, sprites);
            audio.queue_command(bus, 0x32, inherited_cpu_x);
            script = select_bank_six_object_script(bus,
                BankSixScriptTable::TypeThirtyOne);
        }
        decode_bank_six_object_script_frame(bus, script);
        align_bank_six_type_thirty_one_direction(bus, sprites);
    }
    advance_bank_six_script_motion(bus, script, frame_counter);
    advance_bank_six_object_projection(bus, coarse_scroll, fine_scroll,
                                       gameplay_phase);
    finish_bank_six_object_update(bus);
    spawn_bank_six_type_thirty_one_projectile(bus, sprites, frame_counter);
}

bool RoomCodeZeroActionManager::spawn_bank_six_type_twenty_five_projectile(
    BootBus& bus, SpriteMotionManager& sprites, AudioSequenceManager& audio) {
    if (state_.active_object_count >= 0x0E)
        return false;
    const std::uint16_t source = static_cast<std::uint16_t>(
        bus.read(0x0000) | (bus.read(0x0001) << 8));
    const std::uint8_t separation = static_cast<std::uint8_t>(
        read_object_memory(bus, source + 1) - sprites.state().sprites[0].y);
    if (separation >= 0x18 && separation < 0xE8)
        return false;
    if (read_object_memory(bus, source + 8) != 0x31)
        return false;
    const std::uint8_t source_direction = read_object_memory(bus, source + 9);
    const std::uint8_t high_direction = static_cast<std::uint8_t>(
        source_direction & 0xF0);
    if (high_direction != 0 && high_direction != 0x20)
        return false;
    const std::uint8_t projectile_direction = high_direction == 0 ? 0x10 : 0;
    bus.write(0x0004, projectile_direction);

    const std::uint8_t slot = state_.active_object_count;
    ++state_.active_object_count;
    bus.write(0x0301, state_.active_object_count);
    bus.write(0x000A, static_cast<std::uint8_t>(state_.active_object_count << 4));
    bus.write(0x000B, 3);
    const std::uint8_t random = next_bank_six_random(bus, sprites);
    write_object_record_byte(bus, slot, 11, static_cast<std::uint8_t>(
        read_object_memory(bus, source + 11) + (random & 0x10)));
    write_object_record_byte(bus, slot, 0, 0xDA);
    write_object_record_byte(bus, slot, 8, 0x3F);
    write_object_record_byte(bus, slot, 9, static_cast<std::uint8_t>(
        (source_direction & 0x0F) | projectile_direction));
    write_object_record_byte(bus, slot, 10,
        read_object_memory(bus, source + 10));
    write_object_record_byte(bus, slot, 14, 0);
    write_object_record_byte(bus, slot, 6, 1);
    audio.queue_command(bus, 0x36, sprites.state().random_index);
    return true;
}

void RoomCodeZeroActionManager::advance_bank_six_type_twenty_five_object(
    BootBus& bus, SpriteMotionManager& sprites, AudioSequenceManager& audio,
    std::uint8_t coarse_scroll, std::uint8_t fine_scroll,
    std::uint8_t gameplay_phase, std::uint8_t frame_counter) {
    std::uint16_t script = select_bank_six_object_script(bus,
        BankSixScriptTable::TypeTwentyFive);
    const std::uint16_t record = static_cast<std::uint16_t>(
        bus.read(0x0000) | (bus.read(0x0001) << 8));
    if (read_object_memory(bus, record + 8) == 0) {
        const std::uint8_t next = advance_bank_six_object_script_cursor(bus,
            script);
        if (next >= bus.read(0x0004)) {
            // $9E75 compares screen X with the player, then combines that
            // side with the old direction before restarting the script.
            const std::uint8_t screen_x = read_object_memory(bus, record + 2);
            const std::uint8_t direction = read_object_memory(bus, record + 9);
            std::uint8_t movement = 0;
            if (player_horizontal_offset(bus,sprites,record,screen_x)>0)
                movement = direction < 0x20 ? 0x00 : 0x10;
            else
                movement = direction < 0x20 ? 0x30 : 0x20;
            bus.write(0x0004, movement);
            write_object_memory(bus, record + 9, static_cast<std::uint8_t>(
                (direction & 0x0F) | movement));
            write_object_memory(bus, record + 14, 0);
            script = select_bank_six_object_script(bus,
                BankSixScriptTable::TypeTwentyFive);
        }
        decode_bank_six_object_script_frame(bus, script);
    }
    advance_bank_six_script_motion(bus, script, frame_counter);
    advance_bank_six_object_projection(bus, coarse_scroll, fine_scroll,
                                       gameplay_phase);
    finish_bank_six_object_update(bus);
    spawn_bank_six_type_twenty_five_projectile(bus, sprites, audio);
}

bool RoomCodeZeroActionManager::spawn_bank_six_type_twenty_nine_projectile(
    BootBus& bus, SpriteMotionManager& sprites, AudioSequenceManager& audio) {
    if (state_.active_object_count >= 10)
        return false;
    const std::uint16_t source = static_cast<std::uint16_t>(
        bus.read(0x0000) | (bus.read(0x0001) << 8));
    const std::uint8_t source_direction = read_object_memory(bus, source + 9);
    if ((source_direction & 0x30) == 0 ||
        read_object_memory(bus, source + 14) != 1 ||
        read_object_memory(bus, source + 8) != 1)
        return false;

    const std::uint8_t facing = (source_direction & 0x40) == 0 ? 0x40 : 0;
    bus.write(0x0004, facing);
    const std::uint8_t direction = static_cast<std::uint8_t>(
        facing | (next_bank_six_random(bus, sprites) & 0x30));
    bus.write(0x0004, direction);
    const std::uint8_t slot = state_.active_object_count;
    ++state_.active_object_count;
    bus.write(0x0301, state_.active_object_count);
    bus.write(0x000A, static_cast<std::uint8_t>(state_.active_object_count << 4));
    bus.write(0x000B, 3);
    write_object_record_byte(bus, slot, 0, 0xDE);
    write_object_record_byte(bus, slot, 8, 0x3F);

    const std::uint8_t source_fine = read_object_memory(bus, source + 10);
    const std::uint8_t coarse = static_cast<std::uint8_t>(
        source_direction & 0x0F);
    if (direction < 0x40) {
        write_object_record_byte(bus, slot, 10,
            static_cast<std::uint8_t>(source_fine - 4));
        write_object_record_byte(bus, slot, 9, static_cast<std::uint8_t>(
            ((coarse - (source_fine < 4 ? 1 : 0)) & 0x0F) | direction));
    } else {
        const std::uint16_t fine = static_cast<std::uint16_t>(source_fine + 0x0C);
        write_object_record_byte(bus, slot, 10,
            static_cast<std::uint8_t>(fine));
        write_object_record_byte(bus, slot, 9, static_cast<std::uint8_t>(
            ((coarse + (fine > 0xFF ? 1 : 0)) & 0x0F) | direction));
    }
    write_object_record_byte(bus, slot, 11, static_cast<std::uint8_t>(
        read_object_memory(bus, source + 11) - 2));
    write_object_record_byte(bus, slot, 14, 0);
    write_object_record_byte(bus, slot, 6, 2);
    audio.queue_command(bus, 0x3F, sprites.state().random_index);
    return true;
}

void RoomCodeZeroActionManager::advance_bank_six_type_twenty_nine_object(
    BootBus& bus, SpriteMotionManager& sprites, AudioSequenceManager& audio,
    std::uint8_t coarse_scroll, std::uint8_t fine_scroll,
    std::uint8_t gameplay_phase, std::uint8_t frame_counter) {
    std::uint16_t script = select_bank_six_object_script(bus,
        BankSixScriptTable::TypeTwentyNine);
    const std::uint16_t record = static_cast<std::uint16_t>(
        bus.read(0x0000) | (bus.read(0x0001) << 8));
    if (read_object_memory(bus, record + 8) == 0) {
        const std::uint8_t next = advance_bank_six_object_script_cursor(bus,
            script);
        if (next >= bus.read(0x0004)) {
            const std::uint8_t screen_x = read_object_memory(bus, record + 2);
            const std::uint8_t old_direction = read_object_memory(bus, record + 9);
            const std::uint8_t facing =
                player_horizontal_offset(bus,sprites,record,screen_x)<=0 ? 0x40 : 0;
            const std::uint8_t base = static_cast<std::uint8_t>(
                (old_direction & 0x0F) | facing);
            bus.write(0x0004, base);
            const std::uint8_t movement = static_cast<std::uint8_t>(
                base | (next_bank_six_random(bus, sprites) & 0x30));
            write_object_memory(bus, record + 9, movement);
            write_object_memory(bus, record + 14, 0);
            script = select_bank_six_object_script(bus,
                BankSixScriptTable::TypeTwentyNine);
        }
        decode_bank_six_object_script_frame(bus, script);
    }
    advance_bank_six_script_motion(bus, script, frame_counter);
    advance_bank_six_object_projection(bus, coarse_scroll, fine_scroll,
                                       gameplay_phase);
    finish_bank_six_object_update(bus);
    spawn_bank_six_type_twenty_nine_projectile(bus, sprites, audio);
}

bool RoomCodeZeroActionManager::spawn_bank_six_type_thirty_five_projectile(
    BootBus& bus, SpriteMotionManager& sprites, AudioSequenceManager& audio) {
    if (state_.active_object_count >= 12)
        return false;
    const std::uint16_t source = static_cast<std::uint16_t>(
        bus.read(0x0000) | (bus.read(0x0001) << 8));
    const std::uint8_t screen_x = read_object_memory(bus, source + 2);
    if (screen_x < 0x28 || screen_x >= 0xC8 ||
        read_object_memory(bus, source + 8) != 0x20)
        return false;
    if ((next_bank_six_random(bus, sprites) & 1) != 0)
        return false;

    const std::uint8_t slot = state_.active_object_count;
    ++state_.active_object_count;
    bus.write(0x0301, state_.active_object_count);
    bus.write(0x000A, static_cast<std::uint8_t>(state_.active_object_count << 4));
    bus.write(0x000B, 3);
    const std::uint8_t direction = static_cast<std::uint8_t>(
        read_object_memory(bus, source + 5) << 4);
    bus.write(0x0004, direction);
    write_object_record_byte(bus, slot, 0, 0xE4);
    write_object_record_byte(bus, slot, 8, 0x3F);
    write_object_record_byte(bus, slot, 9, static_cast<std::uint8_t>(
        (read_object_memory(bus, source + 9) & 0x0F) | direction));
    write_object_record_byte(bus, slot, 10, static_cast<std::uint8_t>(
        read_object_memory(bus, source + 10) + 6));
    write_object_record_byte(bus, slot, 11, static_cast<std::uint8_t>(
        read_object_memory(bus, source + 11) + 6));
    write_object_record_byte(bus, slot, 14, 0);
    write_object_record_byte(bus, slot, 6, 1);
    audio.queue_command(bus, 0x3F, sprites.state().random_index);
    return true;
}

void RoomCodeZeroActionManager::advance_bank_six_type_thirty_five_object(
    BootBus& bus, SpriteMotionManager& sprites, AudioSequenceManager& audio,
    std::uint8_t coarse_scroll, std::uint8_t fine_scroll,
    std::uint8_t gameplay_phase, std::uint8_t frame_counter) {
    std::uint16_t script = select_bank_six_object_script(bus,
        BankSixScriptTable::TypeThirtyFive);
    const std::uint16_t record = static_cast<std::uint16_t>(
        bus.read(0x0000) | (bus.read(0x0001) << 8));
    if (read_object_memory(bus, record + 8) == 0) {
        const std::uint8_t next = advance_bank_six_object_script_cursor(bus,
            script);
        if (next >= bus.read(0x0004)) {
            const std::uint8_t variant = read_object_memory(bus, record + 5);
            const std::uint8_t facing = variant >= 3 ? 0x40 : 0;
            bus.write(0x0004, facing);
            const std::uint8_t movement = static_cast<std::uint8_t>(
                facing | (next_bank_six_random(bus, sprites) & 0x30));
            bus.write(0x0004, movement);
            const std::uint8_t old_direction = read_object_memory(bus, record + 9);
            write_object_memory(bus, record + 9, static_cast<std::uint8_t>(
                (old_direction & 0x0F) | movement));
            write_object_memory(bus, record + 14, 0);
            script = select_bank_six_object_script(bus,
                BankSixScriptTable::TypeThirtyFive);
        }
        decode_bank_six_object_script_frame(bus, script);
    }
    advance_bank_six_script_motion(bus, script, frame_counter);
    advance_bank_six_object_projection(bus, coarse_scroll, fine_scroll,
                                       gameplay_phase);
    finish_bank_six_object_update(bus);
    spawn_bank_six_type_thirty_five_projectile(bus, sprites, audio);
}

void RoomCodeZeroActionManager::advance_bank_six_type_thirty_seven_object(
    BootBus& bus, std::uint8_t coarse_scroll, std::uint8_t fine_scroll,
    std::uint8_t gameplay_phase, std::uint8_t frame_counter) {
    constexpr std::uint16_t script = 0xA621;
    const auto mirror_script_pointer = [&]() {
        bus.write(0x0002, static_cast<std::uint8_t>(script));
        bus.write(0x0003, static_cast<std::uint8_t>(script >> 8));
    };
    mirror_script_pointer();
    const std::uint16_t record = static_cast<std::uint16_t>(
        bus.read(0x0000) | (bus.read(0x0001) << 8));
    if (read_object_memory(bus, record + 8) == 0) {
        const std::uint8_t next = advance_bank_six_object_script_cursor(bus,
            script);
        if (next >= bus.read(0x0004)) {
            write_object_memory(bus, record + 8, 0x0C);
            write_object_memory(bus, record + 14, 0);
            mirror_script_pointer();
        }
        decode_bank_six_object_script_frame(bus, script);
    }
    advance_bank_six_script_motion(bus, script, frame_counter);
    advance_bank_six_object_projection(bus, coarse_scroll, fine_scroll,
                                       gameplay_phase);
    finish_bank_six_object_update(bus);
}

void RoomCodeZeroActionManager::clone_bank_six_spawn(
    BootBus& bus, SpriteMotionManager& sprites, std::uint8_t slot) {
    // $8475 copies the entire base record into one or two following slots.
    // Publish destination scratch before the count gate/random draw,
    // matching $8475-$849C even when only one clone will be selected.
    const std::uint8_t first = static_cast<std::uint8_t>(slot + 1);
    const std::uint8_t second = static_cast<std::uint8_t>(slot + 2);
    bus.write(0x000D, 3);
    bus.write(0x000F, 3);
    bus.write(0x000C, static_cast<std::uint8_t>((first + 1) << 4));
    bus.write(0x000E, static_cast<std::uint8_t>((second + 1) << 4));
    if (state_.active_object_count>=10) return;
    const bool two_clones=state_.active_object_count<9 && (next_bank_six_random(bus,sprites)&1)!=0;
    if (!two_clones)
        bus.write(0x000E, static_cast<std::uint8_t>((first + 1) << 4));

    const auto base = object_record(slot);
    for (std::uint8_t field_index = 0; field_index < base.size(); ++field_index) {
        write_object_record_byte(bus, first, field_index, base[field_index]);
        write_object_record_byte(bus, two_clones ? second : first,
                                 field_index, base[field_index]);
    }
    // CPY #$10 leaves carry set. Both ADC #$1C operations therefore
    // advance record byte eleven by $1D, wrapping at eight bits.
    write_object_record_byte(bus, first, 11,
        static_cast<std::uint8_t>(base[11] + 0x1D));
    write_object_record_byte(bus, first, 6, 1);
    write_object_record_byte(bus, first, 14,
        static_cast<std::uint8_t>(next_bank_six_random(bus, sprites) & 3));
    ++state_.active_object_count;
    bus.write(0x0301, state_.active_object_count);
    if (two_clones) {
        write_object_record_byte(bus, second, 11,
            static_cast<std::uint8_t>(state_.object_byte_0b[first] + 0x1D));
        write_object_record_byte(bus, second, 6, 1);
        write_object_record_byte(bus, second, 14,
            static_cast<std::uint8_t>(next_bank_six_random(bus, sprites) & 3));
        ++state_.active_object_count;
        bus.write(0x0301, state_.active_object_count);
    }
}

bool RoomCodeZeroActionManager::initialize_bank_six_spawn(
    BootBus& bus, SpriteMotionManager& sprites,
    const BankSixSpawnDispatch& dispatch, std::uint8_t coarse_scroll,
    std::uint8_t fine_scroll, std::uint8_t held_buttons,
    AudioSequenceManager* audio, std::uint8_t frame_counter) {
    const auto selected=classify_bank_six_spawn_handler(dispatch.handler_address);
    if (!selected || dispatch.object_slot>=state_.active_object_count) return false;
    const auto handler=*selected;
    const bool type_zero=handler==BankSixSpawnHandler::TypeC0;
    const bool type_0b=handler==BankSixSpawnHandler::TypeCB;
    const bool type_c2=handler==BankSixSpawnHandler::TypeC2;
    const bool type_c3=handler==BankSixSpawnHandler::TypeC3;
    const bool type_c7=handler==BankSixSpawnHandler::TypeC7;
    const bool type_c6=handler==BankSixSpawnHandler::TypeC6;
    const bool type_c5=handler==BankSixSpawnHandler::TypeC5;
    const bool type_c9=handler==BankSixSpawnHandler::TypeC9;
    const bool type_ca=handler==BankSixSpawnHandler::TypeCA;
    const bool type_cc=handler==BankSixSpawnHandler::TypeCC;
    const bool type_ce=handler==BankSixSpawnHandler::TypeCE;
    const bool type_d6=handler==BankSixSpawnHandler::TypeD6;
    const bool type_51=handler==BankSixSpawnHandler::Type51Group;
    const bool type_d8=handler==BankSixSpawnHandler::TypeD8Pair;
    const bool type_d9=handler==BankSixSpawnHandler::TypeD9;
    const bool type_db=handler==BankSixSpawnHandler::TypeDB;
    const bool type_dd=handler==BankSixSpawnHandler::TypeDD;
    const bool type_df=handler==BankSixSpawnHandler::TypeDF;
    const bool type_e2=handler==BankSixSpawnHandler::TypeE2;
    const bool type_e3=handler==BankSixSpawnHandler::TypeE3;
    const bool type_e5=handler==BankSixSpawnHandler::TypeE5;
    const bool type_e7=handler==BankSixSpawnHandler::TypeE7;
    // Audio is a dependency only on branches that actually queue sound.
    const bool needs_audio=type_cc || type_df ||
        (type_ce && (frame_counter&1)==0) ||
        (type_d8 && state_.active_object_count<0x0D && (held_buttons&0xC0)!=0);
    if (needs_audio && audio==nullptr) return false;
    struct ReconcileSpawn {
        RoomCodeZeroActionManager& actions;
        SpriteMotionManager& sprites;
        AudioSequenceManager* audio;
        BootBus& bus;
        ~ReconcileSpawn() {
            // Spawn and sound share scratch and header aliases. A copied
            // manager snapshot must retain the values after this entry.
            actions.import_legacy_state(bus);
            sprites.import_legacy_state(bus);
            if (audio) audio->import_legacy_state(bus);
        }
    } reconcile{*this,sprites,audio,bus};
    if (type_c5 && state_.active_object_count >= 8) {
        // $843D discards the slot reserved at $8117 before $83F4 runs.
        --state_.active_object_count;
        bus.write(0x0301, state_.active_object_count);
        return true;
    }
    if (type_ca && ((held_buttons & 0xC0) == 0 ||
                    state_.active_object_count >= 7)) {
        // $8591 rejects a missing direction or a reserved count of seven.
        --state_.active_object_count;
        bus.write(0x0301, state_.active_object_count);
        return true;
    }
    if (type_51 && (((frame_counter & 1) == 0) ||
                    state_.active_object_count >= 9)) {
        // $8708 accepts odd frames only, with room for four satellites.
        --state_.active_object_count;
        bus.write(0x0301, state_.active_object_count);
        return true;
    }
    if (type_e7 && state_.special_hit_marker != 0) {
        // $88F6 discards the reserved slot when the shared $0138 marker is
        // set; the record has not been initialized yet.
        --state_.active_object_count;
        state_.object_y[15] = state_.active_object_count; // $0301 alias.
        bus.write(0x0301, state_.active_object_count);
        return true;
    }
    if (type_d8 && (state_.active_object_count >= 0x0D ||
                    (held_buttons & 0xC0) == 0)) {
        // $8797 rejects a full list or absent horizontal input before
        // touching the reserved object's record.
        --state_.active_object_count;
        state_.object_y[15] = state_.active_object_count;
        bus.write(0x0301, state_.active_object_count);
        return true;
    }
    const std::uint8_t slot = dispatch.object_slot;
    const auto field = [slot](std::uint8_t offset) {
        return action_record_address(slot, offset);
    };

    if (type_d8) {
        // $87A9-$8836 calls $83D3 directly: unlike $83F4 it does not read
        // the list marker or clear byte fourteen. Build its 16-bit scroll
        // coordinate, then copy the complete base record to one new slot.
        std::uint8_t origin_coarse = coarse_scroll;
        std::uint8_t origin_fine = fine_scroll;
        if (dispatch.from_right) {
            origin_fine = static_cast<std::uint8_t>(fine_scroll - 1);
            origin_coarse = static_cast<std::uint8_t>(coarse_scroll +
                (fine_scroll != 0 ? 1 : 0));
            write_object_record_byte(bus, slot, 10, origin_fine);
            write_object_record_byte(bus, slot, 9, origin_coarse);
        } else {
            write_object_record_byte(bus, slot, 9, origin_coarse);
            write_object_record_byte(bus, slot, 10, origin_fine);
        }
        std::uint16_t position = static_cast<std::uint16_t>(
            (origin_coarse << 8) | origin_fine);
        position = static_cast<std::uint16_t>(position +
            ((held_buttons & 0xC0) == 0x40 ? 0x50 : -0x60));
        write_object_record_byte(bus, slot, 10,
            static_cast<std::uint8_t>(position));
        write_object_record_byte(bus, slot, 9,
            static_cast<std::uint8_t>(position >> 8));
        write_object_record_byte(bus, slot, 11, 0x10);
        write_object_record_byte(bus, slot, 0, 0xD8);
        write_object_record_byte(bus, slot, 8, 0x3F);
        write_object_record_byte(bus, slot, 6, 1);
        ++state_.active_object_count;
        state_.object_y[15] = state_.active_object_count;
        bus.write(0x0301, state_.active_object_count);

        const std::uint8_t clone = static_cast<std::uint8_t>(slot + 1);
        bus.write(0x0004, static_cast<std::uint8_t>(bus.read(0x000A) + 0x10));
        bus.write(0x0005, 3);
        const auto base = object_record(slot);
        for (std::uint8_t offset = 0; offset < base.size(); ++offset)
            write_object_record_byte(bus, clone, offset, base[offset]);
        // $8803's CPY #$10 exits with carry set, so ADC #$1C adds $1D.
        write_object_record_byte(bus, clone, 11,
            static_cast<std::uint8_t>(base[11] + 0x1D));
        write_object_record_byte(bus, slot, 9, static_cast<std::uint8_t>(
            state_.object_byte_09[slot] |
            (next_bank_six_random(bus, sprites) & 0x70)));
        write_object_record_byte(bus, clone, 9, static_cast<std::uint8_t>(
            state_.object_byte_09[clone] |
            (next_bank_six_random(bus, sprites) & 0x70)));
        audio->queue_command(bus, 0x3D, sprites.state().random_index);
        return true;
    }

    if (type_c9) {
        // $852A exits without undoing the reservation when no horizontal
        // direction is held. $8587 chooses the opposite scroll origin.
        const std::uint8_t horizontal = static_cast<std::uint8_t>(
            held_buttons & 0xC0);
        if (horizontal == 0)
            return true;
        if (dispatch.from_right) {
            write_object_record_byte(bus, slot, 9, coarse_scroll);
            write_object_record_byte(bus, slot, 10, fine_scroll);
        } else {
            write_object_record_byte(bus, slot, 10,
                static_cast<std::uint8_t>(fine_scroll - 1));
            write_object_record_byte(bus, slot, 9,
                static_cast<std::uint8_t>(coarse_scroll + (fine_scroll != 0 ? 1 : 0)));
        }
        const std::uint8_t direction = horizontal == 0x40 ? 0 : 0x40;
        bus.write(0x0004, direction);
        const std::uint8_t random_flags = static_cast<std::uint8_t>(
            next_bank_six_random(bus, sprites) & 0x30);
        write_object_record_byte(bus, slot, 9, static_cast<std::uint8_t>(
            state_.object_byte_09[slot] | direction | random_flags));
        if ((state_.object_byte_09[slot] & 0x30) != 0) {
            // $863C chooses a player-relative Y and clamps to $18..$C8.
            const std::uint8_t random_y = static_cast<std::uint8_t>(
                next_bank_six_random(bus, sprites) & 0x30);
            const std::uint8_t candidate = static_cast<std::uint8_t>(
                0xE8 + random_y + sprites.state().sprites[0].y);
            write_object_record_byte(bus, slot, 11,
                candidate < 0x18 ? 0x18 : candidate >= 0xC8 ? 0xC8 : candidate);
        } else {
            // Four interleaved (byte eleven, byte fourteen) pairs at $857F.
            const std::uint8_t variant = static_cast<std::uint8_t>(
                next_bank_six_random(bus, sprites) & 3);
            write_object_record_byte(bus, slot, 11,
                bus.read(static_cast<std::uint16_t>(0x857F + variant * 2)));
            write_object_record_byte(bus, slot, 14,
                bus.read(static_cast<std::uint16_t>(0x8580 + variant * 2)));
        }
        write_object_record_byte(bus, slot, 0, 0xC9);
        write_object_record_byte(bus, slot, 8, 0x18);
        return true;
    }

    if (type_ca) {
        // $8591: $8587 chooses the opposite spawn origin. $85F3 copies
        // the marker at list entry + 3, while $85C9 selects an independent
        // byte-eleven value from the eight-entry $85EB table.
        if (dispatch.from_right) {
            write_object_record_byte(bus, slot, 9, coarse_scroll);
            write_object_record_byte(bus, slot, 10, fine_scroll);
        } else {
            write_object_record_byte(bus, slot, 10,
                static_cast<std::uint8_t>(fine_scroll - 1));
            write_object_record_byte(bus, slot, 9,
                static_cast<std::uint8_t>(coarse_scroll + (fine_scroll != 0 ? 1 : 0)));
        }
        write_object_record_byte(bus, slot, 7, bus.read(
            static_cast<std::uint16_t>(dispatch.list_address +
                static_cast<std::uint8_t>(dispatch.entry_offset + 3))));
        const std::uint8_t variant = static_cast<std::uint8_t>(
            next_bank_six_random(bus, sprites) & 7);
        write_object_record_byte(bus, slot, 11,
            bus.read(static_cast<std::uint16_t>(0x85EB + variant)));
        const std::uint8_t side = dispatch.from_right ? 0x40 : 0;
        bus.write(0x0008, side);
        write_object_record_byte(bus, slot, 9,
            static_cast<std::uint8_t>(state_.object_byte_09[slot] | side |
                (next_bank_six_random(bus, sprites) & 0x30)));
        write_object_record_byte(bus, slot, 14, 0); // $83FA only clears this byte.
        write_object_record_byte(bus, slot, 0, 0xCA);
        write_object_record_byte(bus, slot, 6, 1);
        write_object_record_byte(bus, slot, 8, 0x28);
        clone_bank_six_spawn(bus, sprites, slot);
        return true;
    }

    if (type_cc) {
        // $8621/$863C: wrap the random offset around the player's OAM Y,
        // then clamp the unsigned result to the visible $18..$C8 interval.
        const std::uint8_t random_y = static_cast<std::uint8_t>(
            next_bank_six_random(bus, sprites) & 0x30);
        const std::uint8_t candidate = static_cast<std::uint8_t>(
            0xE8 + random_y + sprites.state().sprites[0].y);
        write_object_record_byte(bus, slot, 11,
            candidate < 0x18 ? 0x18 : candidate >= 0xC8 ? 0xC8 : candidate);
        if (dispatch.from_right) {
            write_object_record_byte(bus, slot, 10,
                static_cast<std::uint8_t>(fine_scroll - 1));
            write_object_record_byte(bus, slot, 9,
                static_cast<std::uint8_t>(coarse_scroll + (fine_scroll != 0 ? 1 : 0)));
        } else {
            write_object_record_byte(bus, slot, 9, coarse_scroll);
            write_object_record_byte(bus, slot, 10, fine_scroll);
        }
        write_object_record_byte(bus, slot, 9,
            static_cast<std::uint8_t>(state_.object_byte_09[slot] |
                (next_bank_six_random(bus, sprites) & 0x70)));
        write_object_record_byte(bus, slot, 0, 0xCC);
        write_object_record_byte(bus, slot, 8, 6);
        // $865C leaves X at the second random index for $C22C.
        audio->queue_command(bus, 0x16, sprites.state().random_index);
        return true;
    }

    if (type_ce) {
        // $8668 leaves the reserved slot untouched on odd frames.
        if ((frame_counter & 1) != 0)
            return true;
        if (dispatch.from_right) {
            write_object_record_byte(bus, slot, 10,
                static_cast<std::uint8_t>(fine_scroll - 1));
            write_object_record_byte(bus, slot, 9,
                static_cast<std::uint8_t>(coarse_scroll + (fine_scroll != 0 ? 1 : 0)));
        } else {
            write_object_record_byte(bus, slot, 9, coarse_scroll);
            write_object_record_byte(bus, slot, 10, fine_scroll);
        }
        // $86BA uses SEC/SBC #$FC followed by SBC #$00. For a fine byte
        // below $FC, the coarse byte decreases while fine increases by four.
        const std::uint8_t original_fine = state_.object_byte_0a[slot];
        write_object_record_byte(bus, slot, 10,
            static_cast<std::uint8_t>(original_fine + 4));
        write_object_record_byte(bus, slot, 9,
            static_cast<std::uint8_t>(state_.object_byte_09[slot] -
                (original_fine < 0xFC ? 1 : 0)));
        const bool player_above = sprites.state().sprites[0].y < 0x70;
        const std::uint8_t base_y = player_above ? 0x28 : 0x88;
        write_object_record_byte(bus, slot, 9, static_cast<std::uint8_t>(
            state_.object_byte_09[slot] | (player_above ? 0x10 : 0)));
        write_object_record_byte(bus, slot, 5,
            static_cast<std::uint8_t>(state_.object_byte_09[slot] >> 4)); // $C1F8: four LSRs.
        bus.write(0x0006,base_y); // $868C retains entry X before the random draw.
        // $C2A3 leaves carry set (its CMP #$1F sees an index <= $1F).
        write_object_record_byte(bus, slot, 11, static_cast<std::uint8_t>(
            base_y + (next_bank_six_random(bus, sprites) & 0x30) + 1));
        write_object_record_byte(bus, slot, 0, 0xCE);
        write_object_record_byte(bus, slot, 8, 2);
        audio->queue_command(bus, 0x33, sprites.state().random_index);
        return true;
    }

    if (type_d6) {
        // $877B leaves the reserved record as it was on odd frames.
        if ((frame_counter & 1) != 0)
            return true;
        if (dispatch.from_right) {
            write_object_record_byte(bus, slot, 10,
                static_cast<std::uint8_t>(fine_scroll - 1));
            write_object_record_byte(bus, slot, 9,
                static_cast<std::uint8_t>(coarse_scroll + (fine_scroll != 0 ? 1 : 0)));
        } else {
            write_object_record_byte(bus, slot, 9, coarse_scroll);
            write_object_record_byte(bus, slot, 10, fine_scroll);
        }
        write_object_record_byte(bus, slot, 11, 0xC8);
        write_object_record_byte(bus, slot, 0, 0xD6);
        write_object_record_byte(bus, slot, 8, 0x3F);
        return true;
    }

    if (type_51) {
        // $8708/$8746: preserve the carry left by $83D3 before adding $18
        // to the scroll fine byte. Right-origin $83D3 can leave carry set
        // only when coarse $FF receives a nonzero fine-scroll increment.
        bool carry = false;
        if (dispatch.from_right) {
            write_object_record_byte(bus, slot, 10,
                static_cast<std::uint8_t>(fine_scroll - 1));
            const std::uint16_t coarse_sum = static_cast<std::uint16_t>(
                coarse_scroll + (fine_scroll != 0 ? 1 : 0));
            write_object_record_byte(bus, slot, 9,
                static_cast<std::uint8_t>(coarse_sum));
            carry = coarse_sum > 0xFF;
        } else {
            write_object_record_byte(bus, slot, 9, coarse_scroll);
            write_object_record_byte(bus, slot, 10, fine_scroll);
        }
        const std::uint16_t fine_sum = static_cast<std::uint16_t>(
            state_.object_byte_0a[slot] + 0x18 + (carry ? 1 : 0));
        write_object_record_byte(bus, slot, 10,
            static_cast<std::uint8_t>(fine_sum));
        write_object_record_byte(bus, slot, 9,
            static_cast<std::uint8_t>(state_.object_byte_09[slot] +
                (fine_sum > 0xFF ? 1 : 0)));
        write_object_record_byte(bus, slot, 11, sprites.state().sprites[0].y);
        for (std::uint8_t delta = 1; delta <= 4; ++delta) {
            const std::uint8_t satellite = static_cast<std::uint8_t>(slot + delta);
            write_object_record_byte(bus, satellite, 0, 0x52);
        }
        for (std::uint8_t delta = 1; delta <= 4; ++delta) {
            const std::uint8_t satellite = static_cast<std::uint8_t>(slot + delta);
            write_object_record_byte(bus, satellite, 6, 0x0F);
        }
        for (unsigned added = 0; added < 4; ++added) {
            ++state_.active_object_count;
            bus.write(0x0301, state_.active_object_count);
        }
        write_object_record_byte(bus, slot, 0, 0x51);
        write_object_record_byte(bus, slot, 8, 0x3F);
        return true;
    }

    // $83F4 -> $83BE: an entry stores its even-aligned auxiliary byte in
    // record byte eleven and its unique marker in byte seven.
    const std::uint8_t marker = dispatch.data ? dispatch.data->marker : bus.read(static_cast<std::uint16_t>(
        dispatch.list_address + static_cast<std::uint8_t>(dispatch.entry_offset + 3)));
    state_.object_byte_0b[slot] = static_cast<std::uint8_t>((dispatch.data ? dispatch.data->auxiliary : bus.read(
        static_cast<std::uint16_t>(dispatch.list_address +
        static_cast<std::uint8_t>(dispatch.entry_offset + 2)))) & 0xFE);
    bus.write(field(11), state_.object_byte_0b[slot]);
    state_.object_byte_07[slot] = marker;
    bus.write(field(7), marker);

    // $83D3 represents a right-edge spawn as fine scroll minus one, with
    // carry into the coarse byte except when fine scroll was zero.
    if (dispatch.from_right) {
        state_.object_byte_0a[slot] = static_cast<std::uint8_t>(fine_scroll - 1);
        bus.write(field(10), state_.object_byte_0a[slot]);
        state_.object_byte_09[slot] = static_cast<std::uint8_t>(
            coarse_scroll + (fine_scroll != 0 ? 1 : 0));
        bus.write(field(9), state_.object_byte_09[slot]);
    } else {
        state_.object_byte_09[slot] = coarse_scroll;
        bus.write(field(9), coarse_scroll);
        state_.object_byte_0a[slot] = fine_scroll;
        bus.write(field(10), fine_scroll);
    }
    state_.object_byte_0e[slot] = 0;
    bus.write(field(14), 0);

    if (type_d9) {
        // $8837 chooses bits four/five from the 0/1 spawn-side marker.
        write_object_record_byte(bus, slot, 9, static_cast<std::uint8_t>(
            state_.object_byte_09[slot] |
            (dispatch.from_right ? 0x30 : 0x10)));
        write_object_record_byte(bus, slot, 0, 0xD9);
        write_object_record_byte(bus, slot, 8, 0x0C);
        return true;
    }

    if (type_db) {
        // $8858/$886B: $C1F0 shifts the 0/1 side marker five places and
        // stores it back to scratch $08. One random entry supplies bit four.
        const std::uint8_t side = dispatch.from_right ? 0x20 : 0;
        bus.write(0x0008, side);
        write_object_record_byte(bus, slot, 9, static_cast<std::uint8_t>(
            state_.object_byte_09[slot] | side |
            (next_bank_six_random(bus, sprites) & 0x10)));
        write_object_record_byte(bus, slot, 0, 0xDB);
        write_object_record_byte(bus, slot, 8, 0x20);
        return true;
    }

    if (type_dd) {
        // $8880: $C1F1 shifts the side marker four places. This path
        // neither changes scratch $08 nor advances the random table.
        write_object_record_byte(bus, slot, 9, static_cast<std::uint8_t>(
            state_.object_byte_09[slot] | (dispatch.from_right ? 0x10 : 0)));
        write_object_record_byte(bus, slot, 0, 0xDD);
        write_object_record_byte(bus, slot, 8, 0x20);
        return true;
    }

    if (type_df) {
        // $889B: four side shifts, type $DF, timer eight and sound $32.
        // $813D set X to the live doubled selector; $83F4 and $C1F1
        // leave it intact for $C22C's saved-X field.
        write_object_record_byte(bus, slot, 9, static_cast<std::uint8_t>(
            state_.object_byte_09[slot] | (dispatch.from_right ? 0x10 : 0)));
        write_object_record_byte(bus, slot, 0, 0xDF);
        write_object_record_byte(bus, slot, 8, 8);
        audio->queue_command(bus, 0x32, static_cast<std::uint8_t>(dispatch.type_code<<1));
        return true;
    }

    if (type_e2 || type_e7) {
        // $88BB/$88FF: the common $83F4 setup is followed only by an
        // active type and a fixed timer; neither route consumes randomness.
        write_object_record_byte(bus, slot, 0, type_e2 ? 0xE2 : 0xE7);
        write_object_record_byte(bus, slot, 8, 0x3F);
        return true;
    }

    if (type_e3) {
        // $88CB: $83F4 has loaded the marker, scroll origin and cleared
        // byte fourteen. One random-table step contributes bits 4-6 to the
        // origin byte before this object becomes active as type $E3.
        write_object_record_byte(bus, slot, 9, static_cast<std::uint8_t>(
            state_.object_byte_09[slot] |
            (next_bank_six_random(bus, sprites) & 0x70)));
        write_object_record_byte(bus, slot, 0, 0xE3);
        write_object_record_byte(bus, slot, 8, 0x0C);
        return true;
    }

    if (type_e5) {
        // $88E6: common $83F4 setup followed by two fixed record fields.
        write_object_record_byte(bus, slot, 0, 0xE5);
        write_object_record_byte(bus, slot, 8, 0x0C);
        return true;
    }

    if (type_c5) {
        // $843D: base object $C5, followed by one or two complete clones.
        // $C1EF shifts the side marker six places; the random table supplies
        // bits four and five. Keep each random call in its ROM order.
        write_object_record_byte(bus, slot, 0, 0xC5);
        write_object_record_byte(bus, slot, 6, 1);
        write_object_record_byte(bus, slot, 8, 8);
        const std::uint8_t side = dispatch.from_right ? 0x40 : 0;
        bus.write(0x0008, side);
        const std::uint8_t base_flags = static_cast<std::uint8_t>(
            state_.object_byte_09[slot] | side |
            (next_bank_six_random(bus, sprites) & 0x30));
        write_object_record_byte(bus, slot, 9, base_flags);

        clone_bank_six_spawn(bus, sprites, slot);
        return true;
    }

    if (type_zero) {
        // $840D/$8401: low random bits choose a variant; side bit six is
        // ORed into record byte nine after the scroll origin was written.
        state_.object_byte_0e[slot] = static_cast<std::uint8_t>(
            next_bank_six_random(bus, sprites) & 3);
        bus.write(field(14), state_.object_byte_0e[slot]);
        state_.object_byte_09[slot] = static_cast<std::uint8_t>(
            state_.object_byte_09[slot] | (dispatch.from_right ? 0x40 : 0));
        bus.write(field(9), state_.object_byte_09[slot]);
        state_.object_type_codes[slot] = 0xC0;
        bus.write(field(0), 0xC0);
        state_.object_byte_08[slot] = 1;
        bus.write(field(8), 1);
        return true;
    }

    if (type_c2 || type_c3 || type_c7) {
        // $8417/$842A share $8401's side flag. $851A omits that call,
        // leaving byte nine at the scroll origin written by $83D3.
        if (!type_c7) {
            state_.object_byte_09[slot] = static_cast<std::uint8_t>(
                state_.object_byte_09[slot] | (dispatch.from_right ? 0x40 : 0));
            bus.write(field(9), state_.object_byte_09[slot]);
        }
        state_.object_type_codes[slot] = type_c2 ? 0xC2 :
            type_c3 ? 0xC3 : 0xC7;
        bus.write(field(0), state_.object_type_codes[slot]);
        state_.object_byte_08[slot] = type_c2 ? 0x30 :
            type_c3 ? 0x28 : 0x3F;
        bus.write(field(8), state_.object_byte_08[slot]);
        return true;
    }

    if (type_c6) {
        // $84EC calls $840D once, then $84FC calls the random table again.
        // The second helper clears both byte eight and the temporary byte
        // fourteen variant before activating object $C6.
        state_.object_byte_0e[slot] = static_cast<std::uint8_t>(
            next_bank_six_random(bus, sprites) & 3);
        bus.write(field(14), state_.object_byte_0e[slot]);
        const std::uint8_t random_flags = static_cast<std::uint8_t>(
            next_bank_six_random(bus, sprites) & 0x70);
        bus.write(0x0004, random_flags);
        state_.object_byte_09[slot] = static_cast<std::uint8_t>(
            state_.object_byte_09[slot] | random_flags |
            (dispatch.from_right ? 0x80 : 0));
        bus.write(field(9), state_.object_byte_09[slot]);
        state_.object_byte_08[slot] = 0;
        bus.write(field(8), 0);
        state_.object_byte_0e[slot] = 0;
        bus.write(field(14), 0);
        state_.object_type_codes[slot] = 0xC6;
        bus.write(field(0), 0xC6);
        return true;
    }

    // $85FD: side six is retained in scratch $08 and random bits four/five
    // join the existing scroll byte before type $CB becomes active.
    const std::uint8_t side = dispatch.from_right ? 0x40 : 0;
    bus.write(0x0008, side);
    const std::uint8_t random = next_bank_six_random(bus, sprites);
    state_.object_byte_09[slot] = static_cast<std::uint8_t>(
        state_.object_byte_09[slot] | side | (random & 0x30));
    bus.write(field(9), state_.object_byte_09[slot]);
    state_.object_type_codes[slot] = 0xCB;
    bus.write(field(0), 0xCB);
    state_.object_byte_08[slot] = 1;
    bus.write(field(8), 1);
    return true;
}

void RoomCodeZeroActionManager::apply_bank_six_resource_delta(
    BootBus& bus, SpriteMotionManager& sprites, std::uint8_t object_type) {
    // $831C-$8353: zero health suppresses both resource additions. The
    // object type is masked to six bits before indexing the ROM tables.
    if (state_.player_health_counter == 0)
        return;
    const std::uint8_t type = static_cast<std::uint8_t>(object_type & 0x3F);
    const std::uint16_t health_sum = static_cast<std::uint16_t>(
        state_.player_health_counter +
        bus.read(static_cast<std::uint16_t>(0x8354 + type)));
    state_.player_health_counter = health_sum >= 0xC8 ? 0xC8 :
        static_cast<std::uint8_t>(health_sum);
    bus.write(0x0038, state_.player_health_counter);

    SpriteMotionState player = sprites.state();
    const std::uint16_t ammo_sum = static_cast<std::uint16_t>(
        player.ammo_low + bus.read(static_cast<std::uint16_t>(0x837E + type)));
    player.ammo_low = static_cast<std::uint8_t>(ammo_sum);
    player.ammo_high = static_cast<std::uint8_t>(
        player.ammo_high + (ammo_sum >> 8));
    bus.write(0x003A, player.ammo_low);
    bus.write(0x003B, player.ammo_high);
    if (player.ammo_high >= 1 && player.ammo_low >= 0x90) {
        player.ammo_low = 0x90;
        bus.write(0x003A, player.ammo_low);
    }
    sprites.restore(player);
}

void RoomCodeZeroActionManager::advance_bank_six_resource_records(
    BootBus& bus, SpriteMotionManager& sprites, AudioSequenceManager& audio) {
    // $82F5: the low byte of the $0310 record pointer wraps after sixteen
    // records. X starts at the object count and decreases only after each
    // record, so $C22C observes the remaining count as its saved CPU X.
    if (state_.active_object_count == 0)
        return;
    std::uint8_t pointer_low = 0x10;
    bus.write(0x0000, pointer_low);
    bus.write(0x0001, 3);
    for (unsigned index = 0; index < state_.active_object_count; ++index) {
        const unsigned slot = index & 15u;
        if ((state_.object_damage_bytes[slot] & 0x0F) == 0) {
            apply_bank_six_resource_delta(bus, sprites,
                                          state_.object_type_codes[slot]);
            // $8703 -> $86CD: terminal object fields and sound $10.
            bus.write(0x0004, 0x10);
            state_.object_type_codes[slot] = 0xD0;
            state_.object_contact_flags[slot] = 2;
            state_.object_byte_08[slot] = 2;
            state_.object_byte_09[slot] = static_cast<std::uint8_t>(
                (state_.object_byte_09[slot] & 0x0F) | 0x10);
            state_.object_byte_0e[slot] = 0;
            state_.object_damage_bytes[slot] = 0x0F;
            state_.object_byte_07[slot] &= 0x7F;
            const auto record = static_cast<std::uint8_t>(slot);
            bus.write(action_record_address(record, 0), state_.object_type_codes[slot]);
            bus.write(action_record_address(record, 4), state_.object_contact_flags[slot]);
            bus.write(action_record_address(record, 8), state_.object_byte_08[slot]);
            bus.write(action_record_address(record, 9), state_.object_byte_09[slot]);
            bus.write(action_record_address(record, 14), state_.object_byte_0e[slot]);
            bus.write(action_record_address(record, 6), state_.object_damage_bytes[slot]);
            bus.write(action_record_address(record, 7), state_.object_byte_07[slot]);
            audio.import_legacy_state(bus);
            audio.queue_command(bus, 0x10, static_cast<std::uint8_t>(
                state_.active_object_count - index));
        }
        pointer_low = static_cast<std::uint8_t>(pointer_low + 0x10);
        bus.write(0x0000, pointer_low);
    }
}

void RoomCodeZeroActionManager::clear_object_contact_flags(BootBus& bus) {
    if (state_.active_object_count == 0)
        return;
    bus.write(0x0000, 0x10);
    bus.write(0x0001, 0x03);
    for (unsigned record = 0; record < state_.active_object_count; ++record) {
        const unsigned slot = record & 15u;
        if (slot == 15) {
            state_.indexed_overflow_contact_flag &= 0x1F;
            bus.write(0x0404, state_.indexed_overflow_contact_flag);
        } else {
            state_.object_contact_flags[slot] &= 0x1F;
            bus.write(object_flag_address(static_cast<std::uint8_t>(slot)),
                      state_.object_contact_flags[slot]);
        }
    }
}

void RoomCodeZeroActionManager::scan_object_collisions(BootBus& bus) {
    std::array<std::uint8_t, 3> hitbox_end_y{};
    std::array<std::uint8_t, 3> hitbox_end_x{};
    for (unsigned i = 0; i < 3; ++i) {
        const ActionHitbox& hitbox = state_.player_hitboxes[i];
        if (hitbox.contact_bit == 0)
            continue;
        hitbox_end_y[i] = static_cast<std::uint8_t>(hitbox.y +
            ((hitbox.packed_extent & 0xF0) >> 2));
        hitbox_end_x[i] = static_cast<std::uint8_t>(hitbox.x +
            ((hitbox.packed_extent & 0x0F) << 2));
        bus.write(static_cast<std::uint16_t>(0x0008 + i * 2), hitbox_end_y[i]);
        bus.write(static_cast<std::uint16_t>(0x0009 + i * 2), hitbox_end_x[i]);
    }
    if (state_.active_object_count == 0)
        return;

    std::uint8_t pointer_low = 0x10;
    bus.write(0x0000, pointer_low);
    bus.write(0x0001, 0x03);
    for (unsigned record = 0; record < state_.active_object_count; ++record) {
        const std::uint8_t slot = static_cast<std::uint8_t>(
            static_cast<std::uint8_t>(pointer_low - 0x10) >> 4);
        if ((state_.object_type_codes[slot] & 0xC0) == 0xC0 &&
            state_.object_packed_extent[slot] != 0) {
            const std::uint8_t object_y = slot == 15 ?
                state_.active_object_count : state_.object_y[slot];
            // The wrapped header's X field is the live dispatch cursor;
            // its array cache is not an independent state owner.
            const std::uint8_t object_x = slot == 15 ?
                state_.object_dispatch_cursor : state_.object_x[slot];
            bus.write(0x0002, object_y);
            bus.write(0x0003, object_x);
            const unsigned end_y = object_y +
                ((state_.object_packed_extent[slot] & 0xF0) >> 2);
            const std::uint8_t object_end_y = static_cast<std::uint8_t>(end_y);
            bus.write(0x0004, object_end_y);
            if (end_y < 0x100) {
                const unsigned end_x = object_x +
                    ((state_.object_packed_extent[slot] & 0x0F) << 2);
                const std::uint8_t object_end_x = static_cast<std::uint8_t>(end_x);
                bus.write(0x0005, object_end_x);
                if (end_x < 0x100) {
                    for (unsigned hitbox_index = 0; hitbox_index < 3; ++hitbox_index) {
                        const ActionHitbox& hitbox = state_.player_hitboxes[hitbox_index];
                        if (hitbox.contact_bit == 0 ||
                            (hitbox_index == 0 && hitbox.y >= 0xE0))
                            continue;
                        if (axis_overlaps(hitbox.y, hitbox_end_y[hitbox_index],
                                          object_y, object_end_y) &&
                            axis_overlaps(hitbox.x, hitbox_end_x[hitbox_index],
                                          object_x, object_end_x)) {
                            state_.object_contact_flags[slot] |= hitbox.contact_bit;
                            bus.write(action_flag_address(slot),
                                      state_.object_contact_flags[slot]);
                        }
                    }
                }
            }
        }
        pointer_low = static_cast<std::uint8_t>(pointer_low + 0x10);
        bus.write(0x0000, pointer_low);
    }
}

void RoomCodeZeroActionManager::resolve_object_hits(
    BootBus& bus, AudioSequenceManager& audio) {
    if (state_.attack_cooldown != 0) {
        --state_.attack_cooldown;
        bus.write(0x0115, state_.attack_cooldown);
        return;
    }
    bus.write(0x0000, 0x10);
    bus.write(0x0001, 0x03);
    if (state_.active_object_count == 0)
        return;
    for (unsigned record = 0; record < state_.active_object_count; ++record) {
        const unsigned slot = record & 15u;
        if ((state_.object_contact_flags[slot] & 0x40) != 0) {
            state_.attack_cooldown = 0x40;
            bus.write(0x0115, state_.attack_cooldown);
            // $C22C saves/restores X, which is the remaining record count.
            audio.queue_command(bus, 0x0D, static_cast<std::uint8_t>(
                state_.active_object_count - record));
            if (state_.object_damage_bytes[slot] != 0) {
                auto& packed=state_.object_damage_bytes[slot];
                const auto hp=static_cast<std::uint8_t>(packed&15);
                if(slot<15 && hp && hp!=15 && bus.gameplay_rules().difficulty!=Difficulty::Normal) {
                    const auto amount=state_.enemy_damage[slot].apply(bus.gameplay_rules().difficulty,
                        state_.object_type_codes[slot]&63,hp);
                    packed=static_cast<std::uint8_t>((packed&0xF0)|(hp>amount ? hp-amount : 0));
                } else --packed;
                bus.write(object_damage_address(static_cast<std::uint8_t>(slot)),
                          state_.object_damage_bytes[slot]);
            }
        }
        state_.object_contact_flags[slot] &= 0x3F;
        bus.write(action_flag_address(static_cast<std::uint8_t>(slot)),
                  state_.object_contact_flags[slot]);
        bus.write(0x0000, static_cast<std::uint8_t>(
            0x10 + (record + 1) * 0x10));
    }
}

void RoomCodeZeroActionManager::advance_object_hit_reactions(BootBus& bus) {
    bus.write(0x0000, 0x10);
    bus.write(0x0001, 0x03);
    std::uint8_t remaining = state_.active_object_count;
    if (remaining == 0)
        return;
    std::uint8_t pointer_low = 0x10;
    do {
        const std::uint8_t slot = static_cast<std::uint8_t>(
            static_cast<std::uint8_t>(pointer_low - 0x10) >> 4);
        std::uint8_t& damage = state_.object_damage_bytes[slot];
        std::uint8_t& flags = state_.object_contact_flags[slot];
        if ((damage & 0xF0) != 0) {
            damage = static_cast<std::uint8_t>(damage - 0x10);
            bus.write(object_damage_address(slot), damage);
        } else if ((flags & 0x60) != 0 &&
                   (damage & 0x0F) != 0 && (damage & 0x0F) != 0x0F) {
            const auto hp=static_cast<std::uint8_t>(damage&15);
            const auto amount=slot<15 ? state_.enemy_damage[slot].apply(bus.gameplay_rules().difficulty,
                state_.object_type_codes[slot]&63,hp) : 1;
            damage = static_cast<std::uint8_t>((hp>amount ? hp-amount : 0) | 0xF0);
            bus.write(object_damage_address(slot), damage);
            if ((flags & 0x60) == 0x40) {
                remaining = state_.first_hitbox_oam_offset;
            } else {
                remaining = state_.second_hitbox_oam_offset;
                if (remaining >= 0x40) {
                    remaining = 0x5C;
                    bus.write(static_cast<std::uint16_t>(0x0204 + remaining), 0xF0);
                }
            }
            bus.write(static_cast<std::uint16_t>(0x0200 + remaining), 0xF0);
        }
        flags &= 0x1F;
        bus.write(action_flag_address(slot), flags);
        pointer_low = static_cast<std::uint8_t>(pointer_low + 0x10);
        bus.write(0x0000, pointer_low);
        --remaining;
    } while (remaining != 0);
}

void RoomCodeZeroActionManager::resolve_player_damage(
    BootBus& bus, AudioSequenceManager& audio) {
    if (state_.hit_flash_timer != 0)
        return;
    bus.write(0x0000, 0x10);
    bus.write(0x0001, 0x03);
    if (state_.active_object_count == 0)
        return;

    std::uint8_t pointer_low = 0x10;
    for (unsigned record = 0; record < state_.active_object_count; ++record) {
        const std::uint8_t slot = static_cast<std::uint8_t>(
            static_cast<std::uint8_t>(pointer_low - 0x10) >> 4);
        std::uint8_t& flags = state_.object_contact_flags[slot];
        if ((flags & 0x80) != 0) {
            const std::uint8_t type = state_.object_type_codes[slot] & 0x3F;
            if (type == 0)
                return;
            if (type == 0x27 && (state_.scene_selector & 0x0F) < 3) {
                state_.scene_selector = 7;
                state_.scene_end_work_34 = 0;
                state_.player_health_counter = 0xC8;
                state_.object_byte_0b[slot] = 0xF0;
                state_.special_hit_marker = 1;
                bus.write(0x0036, state_.scene_selector);
                bus.write(0x0034, state_.scene_end_work_34);
                bus.write(0x0038, state_.player_health_counter);
                bus.write(action_record_address(slot, 11), 0xF0);
                bus.write(0x0138, state_.special_hit_marker);
                return;
            }

            // $C22C restores X, so the saved value is the remaining count.
            audio.queue_command(bus, 0x43, static_cast<std::uint8_t>(
                state_.active_object_count - record));
            state_.hit_flash_timer = 0x10;
            bus.write(0x0114, state_.hit_flash_timer);
            const std::uint8_t damage = bus.gameplay_rules().player_damage(bus.read(static_cast<std::uint16_t>(
                0xFA1D + type)));
            if(damage)bus.gameplay_event(GameplayEvent::Damage);
            const auto protected_value=bus.gameplay_rules().health_debit(state_.player_health_counter,damage);
            state_.player_health_counter = protected_value ? static_cast<std::uint8_t>(*protected_value) :
                damage > state_.player_health_counter ? 0 :
                static_cast<std::uint8_t>(state_.player_health_counter - damage);
            bus.write(0x0038, state_.player_health_counter);
            if (type == 0x09 || type == 0x16 || type == 0x18 ||
                type == 0x22 || type == 0x25) {
                state_.object_damage_bytes[slot] = 0;
                bus.write(object_damage_address(slot), 0);
            }
            return;
        }
        // The ROM stores the masked byte even when bit seven was clear.
        flags &= 0x7F;
        bus.write(action_flag_address(slot), flags);
        pointer_low = static_cast<std::uint8_t>(pointer_low + 0x10);
        bus.write(0x0000, pointer_low);
    }
}

void RoomCodeZeroActionManager::select_palette_color(
    BootBus& bus, std::uint8_t frame_counter,
    std::uint8_t primary_count_low) {
    state_.current_palette_color = state_.hit_flash_timer == 0 ?
        state_.base_palette_color :
        (frame_counter & 2) == 0 ? 0x16 : primary_count_low;
    bus.write(0x0153, state_.current_palette_color);
}

void RoomCodeZeroActionManager::advance_room_code_zero(
    BootBus& bus, AudioSequenceManager& audio, std::uint8_t frame_counter,SpriteMotionManager* projectiles) {
    const bool world_shots=projectiles && projectiles->state().projectiles.active();
    if(world_shots) {
        // Owned bullets use world hitboxes below, including the two slots
        // which share raw OAM with actors. Do not reuse a prior shot hitbox
        // as this frame's melee attack or duplicate a native-edge contact.
        state_.player_hitboxes[1].contact_bit=0;state_.player_hitboxes[2].contact_bit=0;
        bus.write(0x011e,0);bus.write(0x0123,0);
    }
    ActionHitbox& primary = state_.player_hitboxes[0];
    if (state_.hit_flash_timer != 0) {
        if ((frame_counter & 1) == 0) {
            --state_.hit_flash_timer;
            bus.write(0x0114, state_.hit_flash_timer);
        }
        primary.contact_bit = 0;
    } else {
        const std::uint8_t pose = state_.scene_selector & 0x0F;
        const bool pose_two = pose == 2;
        // $FB26 inherits carry from CMP #$02, including the equal path.
        primary.y = static_cast<std::uint8_t>(bus.read(0x0238) +
            (pose_two ? 0x12 : 0x08) + (pose >= 2 ? 1 : 0));
        bus.write(0x011A, primary.y);
        primary.x = static_cast<std::uint8_t>(bus.read(0x023B) + 6);
        bus.write(0x011B, primary.x);
        primary.packed_extent = pose_two ? 0x61 : 0x81;
        bus.write(0x011C, primary.packed_extent);
        primary.contact_bit = 0x80;
    }
    bus.write(0x0119, primary.contact_bit);

    ActionHitbox& secondary = state_.player_hitboxes[1];
    if (state_.attack_cooldown != 0) {
        --state_.attack_cooldown;
        bus.write(0x0115, state_.attack_cooldown);
    } else {
        if ((state_.scene_selector & 0x0F) == 4 &&
            state_.scene_end_work_34 == 2) {
            // Both preceding CMP instructions leave carry set for this ADC.
            secondary.y = static_cast<std::uint8_t>(bus.read(0x0238) + 0x11);
            bus.write(0x011F, secondary.y);
            secondary.x = static_cast<std::uint8_t>(bus.read(0x023B) +
                ((state_.scene_selector & 0x10) != 0 ? 0xEE : 0x0E));
            bus.write(0x0120, secondary.x);
            secondary.packed_extent = 0x35;
            bus.write(0x0121, secondary.packed_extent);
            secondary.contact_bit = 0x40;
        } else {
            secondary.contact_bit = 0;
        }
        bus.write(0x011E, secondary.contact_bit);
    }

    clear_object_contact_flags(bus);
    scan_object_collisions(bus);
    resolve_player_damage(bus, audio);
    resolve_object_hits(bus, audio);

    if(world_shots) {
        state_.player_hitboxes[1].contact_bit=0;state_.player_hitboxes[2].contact_bit=0;
        bus.write(0x011e,0);bus.write(0x0123,0);
        clear_object_contact_flags(bus);scan_object_collisions(bus);
        const auto before_aging=state_.object_damage_bytes;
        advance_object_hit_reactions(bus);
        resolve_world_projectile_hits(bus,*projectiles,before_aging,frame_counter);
        select_palette_color(bus,frame_counter,state_.player_health_counter);return;
    }

    if (bus.read(0x0258) < 0xE8) {
        secondary.y = bus.read(0x0258);
        bus.write(0x011F, secondary.y);
        secondary.x = bus.read(0x025B);
        bus.write(0x0120, secondary.x);
        secondary.packed_extent = 0x12;
        bus.write(0x0121, secondary.packed_extent);
        state_.first_hitbox_oam_offset = 0x58;
        bus.write(0x0122, state_.first_hitbox_oam_offset);
        secondary.contact_bit = 0x40;
    } else {
        secondary.contact_bit = 0;
    }
    bus.write(0x011E, secondary.contact_bit);

    ActionHitbox& tertiary = state_.player_hitboxes[2];
    if (bus.read(0x025C) < 0xE8) {
        tertiary.y = bus.read(0x025C);
        bus.write(0x0124, tertiary.y);
        tertiary.x = bus.read(0x025F);
        bus.write(0x0125, tertiary.x);
        tertiary.packed_extent = 0x12;
        bus.write(0x0126, tertiary.packed_extent);
        state_.second_hitbox_oam_offset = 0x5C;
        bus.write(0x0127, state_.second_hitbox_oam_offset);
        tertiary.contact_bit = 0x20;
    } else {
        tertiary.contact_bit = 0;
    }
    bus.write(0x0123, tertiary.contact_bit);

    clear_object_contact_flags(bus);
    scan_object_collisions(bus);
    advance_object_hit_reactions(bus);
    select_palette_color(bus, frame_counter, state_.player_health_counter);
}

void RoomCodeZeroActionManager::resolve_world_projectile_hits(BootBus& bus,SpriteMotionManager& projectiles,
    const std::array<std::uint8_t,16>& before_aging,std::uint8_t frame_counter) {
    const auto& pool=projectiles.state().projectiles;const auto& shots=pool.shots;
    for(unsigned slot=0;slot<std::min<unsigned>(state_.active_object_count,15);++slot) {
        auto& damage=state_.object_damage_bytes[slot];const unsigned health=damage&15;
        if((before_aging[slot]&0xf0) || !health || health==15 || !(state_.object_type_codes[slot]&0x40))continue;
        const auto* catalog=bus.actor_hitbox_assets();
        const auto definition=catalog ? catalog->ground(state_.object_type_codes[slot],state_.object_template_indices[slot]) : std::nullopt;
        const unsigned extent=catalog ? (definition ? definition->packed_extent : 0) : state_.object_packed_extent[slot];
        if(!extent)continue;
        const int x=(state_.object_byte_09[slot]&15)*256+state_.object_byte_0a[slot];
        const unsigned y=state_.object_byte_0b[slot],width=(extent&15)*4,height=(extent&0xf0)>>2;
        if(y>=232 || y+height>=256)continue;
        for(unsigned i=0;i<pool.capacity();++i) {
            // $FC1A checks $4C/$50 on even frames, $54/$58 on odd frames.
            if(pool.kind==ProjectileKind::Flying && i/2!=(frame_counter&1))continue;
            const auto& shot=shots[i];if(!shot.active)continue;
            // The original hitbox's end-point test includes equality on its
            // leading edge. World X deliberately avoids byte carry/wrap.
            if(shot.world_x>=x+int(width) || shot.world_x+int(pool.hit_width())<x || shot.y>=y+height || unsigned(shot.y)+4<y)continue;
            const auto amount=state_.enemy_damage[slot].apply(bus.gameplay_rules().difficulty,state_.object_type_codes[slot]&63,
                static_cast<std::uint8_t>(health));
            damage=static_cast<std::uint8_t>(0xf0|(health>amount ? health-amount : 0));
            bus.write(object_damage_address(static_cast<std::uint8_t>(slot)),damage);
            projectiles.retire_side_scroll_projectile(bus,i);break;
        }
    }
}

void RoomCodeZeroActionManager::prepare_primary_hitbox(
    BootBus& bus, std::uint8_t frame_counter, std::uint8_t packed_extent) {
    ActionHitbox& primary = state_.player_hitboxes[0];
    if (state_.hit_flash_timer != 0) {
        if ((frame_counter & 1) == 0) {
            --state_.hit_flash_timer;
            bus.write(0x0114, state_.hit_flash_timer);
        }
        primary.contact_bit = 0;
    } else {
        primary.y = bus.read(0x0238);
        bus.write(0x011A, primary.y);
        primary.x = bus.read(0x023B);
        bus.write(0x011B, primary.x);
        primary.packed_extent = packed_extent;
        bus.write(0x011C, primary.packed_extent);
        primary.contact_bit = 0x80;
    }
    bus.write(0x0119, primary.contact_bit);
}

void RoomCodeZeroActionManager::prepare_auxiliary_hitboxes(
    BootBus& bus, std::uint8_t first_oam_offset) {
    for (unsigned i = 0; i < 2; ++i) {
        ActionHitbox& hitbox = state_.player_hitboxes[i + 1];
        const std::uint8_t oam_offset = static_cast<std::uint8_t>(
            first_oam_offset + 4 * i);
        const std::uint16_t oam_address = static_cast<std::uint16_t>(
            0x0200 + oam_offset);
        const std::uint16_t hitbox_address = static_cast<std::uint16_t>(
            0x011E + 5 * i);
        const std::uint8_t y = bus.read(oam_address);
        if (y >= 0xE8) {
            hitbox.contact_bit = 0;
        } else {
            hitbox.y = y;
            bus.write(hitbox_address + 1, hitbox.y);
            hitbox.x = bus.read(static_cast<std::uint16_t>(oam_address + 3));
            bus.write(hitbox_address + 2, hitbox.x);
            if (hitbox.x >= 0xE0) {
                hitbox.contact_bit = 0;
            } else {
                hitbox.packed_extent = 0x14;
                bus.write(hitbox_address + 3, hitbox.packed_extent);
                if (i == 0)
                    state_.first_hitbox_oam_offset = oam_offset;
                else
                    state_.second_hitbox_oam_offset = oam_offset;
                bus.write(hitbox_address + 4, oam_offset);
                hitbox.contact_bit = i == 0 ? 0x40 : 0x20;
            }
        }
        bus.write(hitbox_address, hitbox.contact_bit);
    }
}

void RoomCodeZeroActionManager::advance_shared_collision_tail(
    BootBus& bus, AudioSequenceManager& audio, std::uint8_t frame_counter,SpriteMotionManager* projectiles) {
    const bool owned=projectiles && projectiles->state().projectiles.active();
    if(owned)for(unsigned i=1;i<3;++i){state_.player_hitboxes[i].contact_bit=0;bus.write(0x0119+5*i,0);}
    clear_object_contact_flags(bus);
    const bool flight=projectiles && projectiles->state().flight.active();
    const auto primary_bit=state_.player_hitboxes[0].contact_bit;
    if(flight)state_.player_hitboxes[0].contact_bit=0;
    scan_object_collisions(bus);
    if(flight){state_.player_hitboxes[0].contact_bit=primary_bit;scan_flight_contacts(bus,*projectiles);}
    resolve_player_damage(bus, audio);
    const auto before_aging=state_.object_damage_bytes;
    advance_object_hit_reactions(bus);
    if(owned)resolve_world_projectile_hits(bus,*projectiles,before_aging,frame_counter);
    select_palette_color(bus, frame_counter, state_.player_health_counter);
}

void RoomCodeZeroActionManager::scan_flight_contacts(BootBus& bus,const SpriteMotionManager& sprites) {
    const auto& primary=state_.player_hitboxes[0];
    if(!primary.contact_bit || primary.y>=224)return;
    const int offset=((int(primary.x)-sprites.state().sprites[0].x+128)&255)-128;
    const int x=sprites.state().flight.world_x+offset;
    const unsigned width=(primary.packed_extent&15)*4,height=(primary.packed_extent>>4)*4;
    for(unsigned slot=0;slot<std::min<unsigned>(state_.active_object_count,15);++slot) {
        if(!(state_.object_type_codes[slot]&0x40))continue;
        const auto* catalog=bus.actor_hitbox_assets();
        const auto definition=catalog ? catalog->ground(state_.object_type_codes[slot],state_.object_template_indices[slot]) : std::nullopt;
        const unsigned extent=catalog ? (definition ? definition->packed_extent : 0) : state_.object_packed_extent[slot];
        if(!extent)continue;
        const int actor_x=(state_.object_byte_09[slot]&15)*256+state_.object_byte_0a[slot];
        const unsigned y=state_.object_byte_0b[slot],actor_width=(extent&15)*4,actor_height=(extent>>4)*4;
        if(y>=232 || y+actor_height>=256 || x>=actor_x+int(actor_width) || x+int(width)<actor_x ||
            primary.y>=y+actor_height || unsigned(primary.y)+height<y)continue;
        state_.object_contact_flags[slot]|=primary.contact_bit;
        bus.write(action_flag_address(static_cast<std::uint8_t>(slot)),state_.object_contact_flags[slot]);
    }
}

void RoomCodeZeroActionManager::advance_room_code_one(
    BootBus& bus, AudioSequenceManager& audio, std::uint8_t frame_counter,SpriteMotionManager* projectiles) {
    prepare_primary_hitbox(bus, frame_counter, 0x44);
    prepare_auxiliary_hitboxes(bus, (frame_counter & 1) == 0 ? 0x4C : 0x54);
    advance_shared_collision_tail(bus, audio, frame_counter,projectiles);
}

void RoomCodeZeroActionManager::advance_room_code_two(
    BootBus& bus, AudioSequenceManager& audio, std::uint8_t frame_counter,SpriteMotionManager* projectiles) {
    const std::uint8_t size = (state_.scene_selector & 0x0F) == 1 ? 0x44 : 0x63;
    prepare_primary_hitbox(bus, frame_counter, size);
    prepare_auxiliary_hitboxes(bus, 0x54);
    advance_shared_collision_tail(bus, audio, frame_counter,projectiles);
}

} // namespace golgo13::decomp
