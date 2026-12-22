#include "opening_engine.hpp"
#include "opening_frame_dispatch.hpp"

#include "frame_flow.hpp"
#include "scene_controller.hpp"
#include "audio_sequence.hpp"
#include "ppu_stream.hpp"

#include <initializer_list>

namespace golgo13::decomp {
namespace {
namespace ram {
constexpr std::uint16_t gameplay_phase = 0x0014;
constexpr std::uint16_t pending_scene = 0x0028;
constexpr std::uint16_t handoff_timer = 0x0038;
constexpr std::uint16_t handoff_palette_hold = 0x0035;
constexpr std::uint16_t prg_bank_shadow = 0x00FB;
constexpr std::uint16_t setup_selector = 0x0106;
constexpr std::uint16_t transition_rotate_work = 0x0005;
constexpr std::uint16_t opening_section = 0x012A;
constexpr std::uint16_t handoff_flag = 0x013E;
constexpr std::uint16_t death_room = 0x013F;
constexpr std::uint16_t frame_index = 0x0500;
constexpr std::uint16_t scene_handoff_marker = 0x0507;
constexpr std::uint16_t cutscene_script_tick = 0x0505;
constexpr std::uint16_t cutscene_random_tick = 0x0503;
constexpr std::uint16_t random_index = 0x0108;
constexpr std::uint16_t script_palette_tick = 0x0504;
constexpr std::uint16_t cutscene_pose = 0x0510;
constexpr std::uint16_t cutscene_template_limit = 0x0511;
constexpr std::uint16_t tableau_step = 0x0512;
constexpr std::uint16_t setup_variant = 0x050F;
constexpr std::uint16_t countdown = 0x0526;
constexpr std::uint16_t work_low = 0x0528;
constexpr std::uint16_t work_high = 0x0529;
constexpr std::uint16_t work_flag = 0x052A;
constexpr std::uint16_t scene_animation_frame = 0x052B;
constexpr std::uint16_t transition_wait = 0x052C;
constexpr std::uint16_t transition_kind = 0x052D;
constexpr std::uint16_t scene_formation_stage = 0x052E;
constexpr std::uint16_t scene_formation_delay = 0x052F;
constexpr std::uint16_t sprite_frame = 0x053F;
constexpr std::uint16_t ppu_stream_frame = 0x0540;
constexpr std::uint16_t scene_origin_x = 0x0531;
constexpr std::uint16_t scene_origin_y = 0x0532;
constexpr std::uint16_t scene_animation_tick = 0x0533;
constexpr std::uint16_t scene_scroll_previous = 0x0534;
constexpr std::uint16_t scene_scroll_current = 0x0535;
constexpr std::uint16_t scene_palette_cursor = 0x0536;
constexpr std::uint16_t scene_motion_x = 0x0539;
constexpr std::uint16_t scene_motion_y = 0x053C;
constexpr std::uint16_t scene_timer = 0x0541;
constexpr std::uint16_t scene_stream_offset = 0x0543;
constexpr std::uint16_t scene_stream_page = 0x0544;
constexpr std::uint16_t scene_stream_selector = 0x0545;
constexpr std::uint16_t scene_upload_pending = 0x0546;
constexpr std::uint16_t scene_scroll_delay = 0x0547;
constexpr std::uint16_t scene_upload_address = 0x0109;
constexpr std::uint16_t scene_upload_tiles = 0x0548;
constexpr std::uint16_t mode = 0x0600;
}

// Read-only execution plan for $E684-$E6CA. The selected list may live in
// RAM, including the fields written while decoding its own record.
class RetryListReader {
public:
    RetryListReader(BootBus& source, std::uint16_t address, std::uint8_t variant)
        : source_(source) {
        result_.list_cpu_address = address;
        result_.sound_variant = variant;
    }

    std::optional<RetryRoom> select(std::uint8_t death_room) {
        const auto count = read(0);
        if (!count) return std::nullopt;
        if (*count == 0) return result_;
        // X is never decremented. Y visits exactly 1,5,...,253 before
        // repeating; this is an offset-cycle proof, not a record-count bound.
        std::uint8_t cursor = 1;
        for (unsigned probe = 0; probe < 64; ++probe) {
            const auto room = read(cursor);
            if (!room) return std::nullopt;
            if (*room == death_room) return decode_record(cursor);
            cursor = static_cast<std::uint8_t>(cursor + 4);
        }
        return std::nullopt;
    }
private:
    std::optional<std::uint8_t> read(std::uint8_t offset) {
        const auto cpu_address = static_cast<std::uint16_t>(result_.list_cpu_address + offset);
        if (cpu_address >= 0x2000 && cpu_address < 0x6000) return std::nullopt;
        // Resolve the effective read, not the saved indirect pointer. Its
        // original high byte is still published at $05 and can itself be
        // read through a mirror of pointer scratch.
        const auto address = static_cast<std::uint16_t>(
            cpu_address < 0x2000 ? cpu_address & 0x07FF : cpu_address);
        // $E66E clears the flag before publishing the indirect pointer.
        // These stores can change both the count and a later record field.
        if (address == 0x013E) return 0;
        if (address == 0x0004) return static_cast<std::uint8_t>(result_.list_cpu_address);
        if (address == 0x0005) return static_cast<std::uint8_t>(result_.list_cpu_address >> 8);
        if (address == 0x0029 && selected_pending_) return *selected_pending_;
        if (address == 0x002A && selected_scroll_) return *selected_scroll_;
        if (address == 0x0100 && selected_variant_) return *selected_variant_;
        return source_.read(address);
    }
    std::optional<RetryRoom> decode_record(std::uint8_t cursor) {
        cursor = static_cast<std::uint8_t>(cursor + 1);
        selected_pending_ = read(cursor);
        if (!selected_pending_) return std::nullopt;
        cursor = static_cast<std::uint8_t>(cursor + 1);
        const auto packed = read(cursor);
        if (!packed) return std::nullopt;
        selected_scroll_ = static_cast<std::uint8_t>(*packed & 0xF0);
        // $E6B1 rereads after STA $2A. If the source IS $2A, its low
        // nibble is now zero; caching the first packed read is incorrect.
        const auto packed_again = read(cursor);
        if (!packed_again) return std::nullopt;
        selected_variant_ = static_cast<std::uint8_t>(*packed_again & 0x0F);
        cursor = static_cast<std::uint8_t>(cursor + 1);
        const auto spawn = read(cursor);
        if (!spawn) return std::nullopt;
        result_.pending_room = *selected_pending_;
        result_.packed_scroll = *selected_scroll_;
        result_.sound_variant = *selected_variant_;
        result_.spawn_coordinate = *spawn;
        result_.found = true;
        return result_;
    }
    BootBus& source_;
    RetryRoom result_{};
    std::optional<std::uint8_t> selected_pending_, selected_scroll_, selected_variant_;
};

}

OpeningTransitionScratch OpeningTransitionScratch::read(BootBus& bus) {
    return {bus.read(ram::transition_rotate_work)};
}

void OpeningTransitionScratch::write(BootBus& bus) const {
    bus.write(ram::transition_rotate_work, value);
}

void OpeningEngineManager::import_legacy_state(BootBus& bus) {
    state_.frame_index = bus.read(ram::frame_index);
    state_.bank_four_scene = bus.read(0x0501);
    state_.bank_four_stage = bus.read(0x0502);
    state_.cutscene_random_tick = bus.read(ram::cutscene_random_tick);
    state_.scene_handoff_marker = bus.read(ram::scene_handoff_marker);
    state_.cutscene_script_tick = bus.read(ram::cutscene_script_tick);
    state_.script_palette_tick = bus.read(ram::script_palette_tick);
    state_.cutscene_pose = bus.read(ram::cutscene_pose);
    state_.cutscene_template_limit = bus.read(ram::cutscene_template_limit);
    state_.tableau_step = bus.read(ram::tableau_step);
    state_.countdown = bus.read(ram::countdown);
    state_.work_low = bus.read(ram::work_low);
    state_.work_high = bus.read(ram::work_high);
    state_.work_flag = bus.read(ram::work_flag);
    state_.scene_animation_frame = bus.read(ram::scene_animation_frame);
    state_.transition_wait = bus.read(ram::transition_wait);
    state_.transition_kind = bus.read(ram::transition_kind);
    state_.scene_formation_stage = bus.read(ram::scene_formation_stage);
    state_.scene_formation_delay = bus.read(ram::scene_formation_delay);
    state_.sprite_frame = bus.read(ram::sprite_frame);
    state_.ppu_stream_frame = bus.read(ram::ppu_stream_frame);
    state_.setup_variant = bus.read(ram::setup_variant);
    state_.mode = bus.read(ram::mode);
    state_.opening_section = bus.read(ram::opening_section);
    state_.random_index = bus.read(ram::random_index);
    state_.handoff_flag = bus.read(ram::handoff_flag);
    state_.death_room = bus.read(ram::death_room);
    state_.setup_selector = bus.read(ram::setup_selector);
    state_.gameplay_phase = bus.read(ram::gameplay_phase);
    state_.prg_bank_shadow = bus.read(ram::prg_bank_shadow);
    state_.mapper_control_shadow = bus.read(0x00F8);
    state_.chr_bank_zero_shadow = bus.read(0x00F9);
    state_.chr_bank_one_shadow = bus.read(0x00FA);
    state_.handoff_timer = bus.read(ram::handoff_timer);
    state_.handoff_palette_hold = bus.read(ram::handoff_palette_hold);
    state_.scene_origin_x = bus.read(ram::scene_origin_x);
    state_.scene_origin_y = bus.read(ram::scene_origin_y);
    state_.scene_animation_tick = bus.read(ram::scene_animation_tick);
    state_.scene_scroll_previous = bus.read(ram::scene_scroll_previous);
    state_.scene_scroll_current = bus.read(ram::scene_scroll_current);
    for (std::uint16_t i = 0; i < state_.scene_palette_cursor.size(); ++i)
        state_.scene_palette_cursor[i] = bus.read(static_cast<std::uint16_t>(
            ram::scene_palette_cursor + i));
    state_.scene_motion.horizontal_position = static_cast<std::uint16_t>(
        (bus.read(ram::scene_motion_x) << 8) |
        bus.read(ram::scene_motion_x + 1));
    state_.scene_motion.horizontal_step = bus.read(ram::scene_motion_x + 2);
    state_.scene_motion.vertical_position = static_cast<std::uint16_t>(
        (bus.read(ram::scene_motion_y) << 8) |
        bus.read(ram::scene_motion_y + 1));
    state_.scene_motion.vertical_step = bus.read(ram::scene_motion_y + 2);
    state_.scene_timer = static_cast<std::uint16_t>(
        bus.read(ram::scene_timer) |
        (bus.read(ram::scene_timer + 1) << 8));
    state_.scene_stream_offset = bus.read(ram::scene_stream_offset);
    state_.scene_stream_page = bus.read(ram::scene_stream_page);
    state_.scene_stream_selector = bus.read(ram::scene_stream_selector);
    state_.scene_upload_pending = bus.read(ram::scene_upload_pending);
    state_.scene_scroll_delay = bus.read(ram::scene_scroll_delay);
    state_.scene_upload_address = static_cast<std::uint16_t>(
        (bus.read(ram::scene_upload_address) << 8) |
        bus.read(ram::scene_upload_address + 1));
    for (std::uint16_t i = 0; i < state_.scene_upload_tiles.size(); ++i)
        state_.scene_upload_tiles[i] = bus.read(static_cast<std::uint16_t>(
            ram::scene_upload_tiles + i));
    for (std::uint16_t i = 0; i < 4; ++i)
        state_.pending_scene[i] = bus.read(static_cast<std::uint16_t>(ram::pending_scene + i));
    for (std::uint16_t i = 0; i < state_.transition_palette.size(); ++i)
        state_.transition_palette[i] = bus.read(static_cast<std::uint16_t>(0x0140 + i));
    for (std::uint16_t i = 0; i < state_.opening_oam.size(); ++i)
        state_.opening_oam[i] = bus.read(static_cast<std::uint16_t>(0x0200 + i));
    for (std::uint16_t i = 0; i < state_.ppu_upload_stub.size(); ++i)
        state_.ppu_upload_stub[i] = bus.read(static_cast<std::uint16_t>(0x051E + i));
    for (std::uint16_t i = 0; i < state_.scene_scroll_stub.size(); ++i)
        state_.scene_scroll_stub[i] = bus.read(static_cast<std::uint16_t>(0x0513 + i));
    for (std::uint16_t i = 0; i < state_.banked_ppu_stub.size(); ++i)
        state_.banked_ppu_stub[i] = bus.read(static_cast<std::uint16_t>(0x05B8 + i));
    for (std::uint16_t i = 0; i < state_.scene_ram_program.size(); ++i)
        state_.scene_ram_program[i] = bus.read(static_cast<std::uint16_t>(0x0568 + i));
}

void OpeningEngineManager::synchronize_gameplay_gate(BootBus& bus) {
    state_.mode = bus.read(ram::mode);
    state_.handoff_flag = bus.read(ram::handoff_flag);
    state_.death_room = bus.read(ram::death_room);
}

std::optional<RetryRoom> OpeningEngineManager::retry_room(
    BootBus& bus, std::uint8_t sound_variant, std::uint8_t death_room) const {
    RetryRoom result;
    result.sound_variant = sound_variant;
    if (death_room == 0x69) {
        // $E6D7 points directly at the four-byte room-$69 record.
        result.list_cpu_address = 0xE85A;
        result.pending_room = bus.read(0xE85B);
        const std::uint8_t packed = bus.read(0xE85C);
        result.packed_scroll = packed & 0xF0;
        result.sound_variant = packed & 0x0F;
        result.spawn_coordinate = bus.read(0xE85D);
        result.found = true;
        return result;
    }
    if (death_room >= 0x50)
        return result; // These routes do not consult the retry list.
    // $E682 ASL wraps in eight bits. Every variant has the same pointer
    // word as its high-bit alias, even beyond the sixteen named entries.
    const std::uint8_t pointer_offset = static_cast<std::uint8_t>(
        sound_variant << 1);
    const std::uint16_t pointer = static_cast<std::uint16_t>(
        0xE712 + pointer_offset);
    result.list_cpu_address = static_cast<std::uint16_t>(
        bus.read(pointer) | (bus.read(pointer + 1) << 8));
    RetryListReader reader(bus, result.list_cpu_address, sound_variant);
    return reader.select(death_room);
}

void OpeningEngineManager::clear_gameplay_handoff(BootBus& bus) {
    state_.handoff_flag = 0;
    bus.write(ram::handoff_flag, 0);
}

void OpeningEngineManager::select_retry_bank(BootBus& bus, std::uint8_t bank) {
    select_prg_bank_shadow(bus, bank);
}

void OpeningEngineManager::select_prg_bank_shadow(BootBus& bus, std::uint8_t bank) {
    state_.prg_bank_shadow = bank;
    bus.write(ram::prg_bank_shadow, bank);
}

void OpeningEngineManager::prepare_retry_banked_scene(
    BootBus& bus, std::uint8_t death_room) {
    state_.bank_four_scene = static_cast<std::uint8_t>(death_room - 0x78);
    state_.frame_index = 3;
    state_.bank_four_stage = 0;
    bus.write(0x0501, state_.bank_four_scene);
    bus.write(ram::frame_index, state_.frame_index);
    bus.write(0x0502, state_.bank_four_stage);
}

void OpeningEngineManager::export_legacy_state(BootBus& bus) const {
    bus.write(ram::frame_index, state_.frame_index);
    bus.write(0x0501, state_.bank_four_scene);
    bus.write(0x0502, state_.bank_four_stage);
    bus.write(ram::scene_handoff_marker, state_.scene_handoff_marker);
    bus.write(ram::countdown, state_.countdown);
    bus.write(ram::work_low, state_.work_low);
    bus.write(ram::work_high, state_.work_high);
    bus.write(ram::work_flag, state_.work_flag);
    bus.write(ram::scene_animation_frame, state_.scene_animation_frame);
    bus.write(ram::transition_wait, state_.transition_wait);
    bus.write(ram::transition_kind, state_.transition_kind);
    bus.write(ram::setup_variant, state_.setup_variant);
    bus.write(ram::mode, state_.mode);
    bus.write(ram::opening_section, state_.opening_section);
    bus.write(ram::handoff_flag, state_.handoff_flag);
    bus.write(ram::death_room, state_.death_room);
    bus.write(ram::setup_selector, state_.setup_selector);
    bus.write(ram::gameplay_phase, state_.gameplay_phase);
    bus.write(ram::prg_bank_shadow, state_.prg_bank_shadow);
    bus.write(ram::handoff_timer, state_.handoff_timer);
    bus.write(ram::handoff_palette_hold, state_.handoff_palette_hold);
    for (std::uint16_t i = 0; i < 4; ++i)
        bus.write(static_cast<std::uint16_t>(ram::pending_scene + i), state_.pending_scene[i]);
    if (state_.prg_bank_shadow == 5) {
        bus.write(ram::cutscene_random_tick, state_.cutscene_random_tick);
        bus.write(ram::random_index, state_.random_index);
        bus.write(ram::script_palette_tick, state_.script_palette_tick);
        bus.write(ram::cutscene_script_tick, state_.cutscene_script_tick);
        bus.write(ram::cutscene_pose, state_.cutscene_pose);
        bus.write(ram::cutscene_template_limit, state_.cutscene_template_limit);
        bus.write(ram::tableau_step, state_.tableau_step);
        bus.write(ram::scene_formation_stage, state_.scene_formation_stage);
        bus.write(ram::scene_formation_delay, state_.scene_formation_delay);
        bus.write(ram::scene_origin_x, state_.scene_origin_x);
        bus.write(ram::scene_origin_y, state_.scene_origin_y);
        bus.write(ram::scene_animation_tick, state_.scene_animation_tick);
        bus.write(ram::scene_scroll_previous, state_.scene_scroll_previous);
        bus.write(ram::scene_scroll_current, state_.scene_scroll_current);
        for (std::uint16_t i = 0; i < state_.scene_palette_cursor.size(); ++i)
            bus.write(static_cast<std::uint16_t>(ram::scene_palette_cursor + i),
                      state_.scene_palette_cursor[i]);
        bus.write(ram::scene_motion_x,
                  static_cast<std::uint8_t>(state_.scene_motion.horizontal_position >> 8));
        bus.write(ram::scene_motion_x + 1,
                  static_cast<std::uint8_t>(state_.scene_motion.horizontal_position));
        bus.write(ram::scene_motion_x + 2,
                  state_.scene_motion.horizontal_step);
        bus.write(ram::scene_motion_y,
                  static_cast<std::uint8_t>(state_.scene_motion.vertical_position >> 8));
        bus.write(ram::scene_motion_y + 1,
                  static_cast<std::uint8_t>(state_.scene_motion.vertical_position));
        bus.write(ram::scene_motion_y + 2,
                  state_.scene_motion.vertical_step);
        bus.write(ram::scene_timer,
                  static_cast<std::uint8_t>(state_.scene_timer));
        bus.write(ram::scene_timer + 1,
                  static_cast<std::uint8_t>(state_.scene_timer >> 8));
        bus.write(ram::scene_stream_offset, state_.scene_stream_offset);
        bus.write(ram::scene_stream_page, state_.scene_stream_page);
        bus.write(ram::scene_stream_selector, state_.scene_stream_selector);
        bus.write(ram::scene_upload_pending, state_.scene_upload_pending);
        bus.write(ram::scene_scroll_delay, state_.scene_scroll_delay);
        bus.write(ram::scene_upload_address,
                  static_cast<std::uint8_t>(state_.scene_upload_address >> 8));
        bus.write(ram::scene_upload_address + 1,
                  static_cast<std::uint8_t>(state_.scene_upload_address));
        for (std::uint16_t i = 0; i < state_.scene_upload_tiles.size(); ++i)
            bus.write(static_cast<std::uint16_t>(ram::scene_upload_tiles + i),
                      state_.scene_upload_tiles[i]);
        bus.write(0x00F8, state_.mapper_control_shadow);
        bus.write(0x00F9, state_.chr_bank_zero_shadow);
        bus.write(0x00FA, state_.chr_bank_one_shadow);
        bus.write(ram::sprite_frame, state_.sprite_frame);
        bus.write(ram::ppu_stream_frame, state_.ppu_stream_frame);
        for (std::uint16_t i = 0; i < state_.transition_palette.size(); ++i)
            bus.write(static_cast<std::uint16_t>(0x0140 + i),
                      state_.transition_palette[i]);
        for (std::uint16_t i = 0; i < state_.opening_oam.size(); ++i)
            bus.write(static_cast<std::uint16_t>(0x0200 + i),
                      state_.opening_oam[i]);
        for (std::uint16_t i = 0; i < state_.ppu_upload_stub.size(); ++i)
            bus.write(static_cast<std::uint16_t>(0x051E + i),
                      state_.ppu_upload_stub[i]);
        for (std::uint16_t i = 0; i < state_.scene_scroll_stub.size(); ++i)
            bus.write(static_cast<std::uint16_t>(0x0513 + i),
                      state_.scene_scroll_stub[i]);
        for (std::uint16_t i = 0; i < state_.banked_ppu_stub.size(); ++i)
            bus.write(static_cast<std::uint16_t>(0x05B8 + i),
                      state_.banked_ppu_stub[i]);
        for (std::uint16_t i = 0; i < state_.scene_ram_program.size(); ++i)
            bus.write(static_cast<std::uint16_t>(0x0568 + i),
                      state_.scene_ram_program[i]);
    }
}

void OpeningEngineManager::enter_banked_room(BootBus& bus,
                                             std::uint8_t pending_room,
                                             std::uint8_t packed_scroll) {
    if (pending_room < 0x90) {
        // $DC0A: the packed scroll selects a bank-four frame routine, while
        // the pending room selects its scene index. Bank-four $915B later
        // accepts selectors $00-$11 and loads a maze descriptor at $91CB;
        // the supplied $86 maze saves retain selector $0E. This handoff
        // changes only the mapper shadow here.
        state_.bank_four_scene = static_cast<std::uint8_t>(pending_room - 0x78);
        state_.frame_index = packed_scroll;
        state_.bank_four_stage = 0;
        state_.prg_bank_shadow = 4;
        bus.write(0x0501, state_.bank_four_scene);
        bus.write(ram::frame_index, state_.frame_index);
        bus.write(0x0502, state_.bank_four_stage);
    } else {
        // $DC23: later special rooms jump directly into bank-five states.
        state_.frame_index = static_cast<std::uint8_t>(pending_room - 0x8F);
        state_.prg_bank_shadow = 5;
        bus.write(ram::frame_index, state_.frame_index);
    }
    bus.write(ram::prg_bank_shadow, state_.prg_bank_shadow);
}

void OpeningEngineManager::begin_death_handoff(
    BootBus& bus, std::uint8_t active_room, AudioSequenceManager& audio) {
    select_death_opening(bus, active_room);
    // $E8D3's final black-palette pass leaves X=$20 at $C22C.
    audio.queue_command(bus, 0x0B, 0x20);
}

void OpeningEngineManager::select_death_opening(
    BootBus& bus, std::uint8_t retry_room) {
    state_.prg_bank_shadow = 5;
    bus.write(ram::prg_bank_shadow, state_.prg_bank_shadow);
    state_.frame_index = 3;
    bus.write(ram::frame_index, state_.frame_index);
    state_.death_room = retry_room;
    bus.write(ram::death_room, state_.death_room);
}

void OpeningEngineManager::select_pan_zoom_death_opening(
    BootBus& bus, std::uint8_t retry_room, GameplayVitalsManager& vitals) {
    state_.prg_bank_shadow = 5; bus.write(ram::prg_bank_shadow, 5);
    state_.frame_index = 3; bus.write(ram::frame_index, 3);
    vitals.clear_pan_zoom_death_fade(bus);
    state_.death_room = retry_room; bus.write(ram::death_room, retry_room);
}

std::uint16_t OpeningEngineManager::handler_address(BootBus& bus) const {
    const std::uint8_t offset = static_cast<std::uint8_t>(state_.frame_index << 1);
    const std::uint8_t low = bus.read(static_cast<std::uint16_t>(0x8061 + offset));
    const std::uint8_t high = bus.read(static_cast<std::uint16_t>(0x8062 + offset));
    bus.write(0x0000, low);
    bus.write(0x0001, high);
    return static_cast<std::uint16_t>(low | (high << 8));
}

bool OpeningEngineManager::supports_frame_dispatch(BootBus& bus) const {
    const auto offset=static_cast<std::uint8_t>(state_.frame_index<<1);
    const auto address=static_cast<std::uint16_t>(0x8061+offset);
    const auto target=static_cast<std::uint16_t>(bus.read(address) | (bus.read(address+1)<<8));
    return OpeningFrameDispatch::from_address(target).has_value();
}

bool OpeningEngineManager::apply_start_shortcut(BootBus& bus,
                                                std::uint8_t pressed_buttons) {
    const std::uint8_t index = state_.frame_index;
    const bool accepts_start = index == 0x61 || index == 0x64 ||
                               (index >= 0x05 && index < 0x25);
    if (!accepts_start || (pressed_buttons & 0x08) == 0)
        return false;
    state_.frame_index = 0x25;
    state_.mode = 0;
    bus.write(ram::frame_index, state_.frame_index);
    bus.write(ram::mode, state_.mode);
    return true;
}

void OpeningEngineManager::hide_sprites_for_handoff(BootBus& bus) {
    // $8971 starts X at zero and fills the entire $0200 page until X wraps.
    for (std::uint16_t offset = 0; offset < 256; ++offset) {
        state_.opening_oam[offset] = 0xF0;
        bus.write(static_cast<std::uint16_t>(0x0200 + offset), 0xF0);
    }
}

bool OpeningEngineManager::upload_scene_stream(BootBus& bus, std::uint16_t inline_pointer,
                                               std::uint8_t* outgoing_cpu_x) {
    // The inline word is mutable data, while the preceding JSR must still
    // invoke the translated parser. This includes the copied $051E stub.
    const auto call = static_cast<std::uint16_t>(inline_pointer - 3);
    if (bus.read(call) != 0x20 || bus.read(static_cast<std::uint16_t>(call + 1)) != 0 ||
        bus.read(static_cast<std::uint16_t>(call + 2)) != 0xC1) {
        import_legacy_state(bus);
        return false;
    }
    PpuCommandStreamParser stream;
    if (!stream.upload_unchecked(bus, inline_pointer, PpuStreamSourcePolicy::RejectStackRam)) {
        // The checked enclosing interrupt discards this prefix. Direct
        // callers can still snapshot the exact state at the failed upload.
        import_legacy_state(bus);
        return false;
    }
    if (outgoing_cpu_x) *outgoing_cpu_x = stream.state().cpu_x;
    return true;
}

bool OpeningEngineManager::initialize_scene_display(BootBus& bus) {
    // $9206 begins by blanking rendering and installing the opening's MMC1
    // control and CHR banks. These are serial mapper writes, not PRG changes.
    set_ppu_mask(bus, static_cast<std::uint8_t>(bus.read(0x00FE) & 0xE7));
    bus.write(0x00F8, 0x1C);
    bus.write(0x00F9, 0x0F);
    bus.write(0x00FA, 0x0E);
    write_mmc1_control(bus, 0x1C);
    write_mmc1_chr_bank_zero(bus, 0x0F);
    write_mmc1_chr_bank_one(bus, 0x0E);
    clear_transition_palette(bus); // $895B.
    hide_sprites_for_handoff(bus); // $8971.

    // $8944 fills nametable $2000 with 1024 bytes of $FF.
    bus.read(0x2002);
    bus.write(0x2006, 0x20);
    bus.write(0x2006, 0);
    for (unsigned i = 0; i < 1024; ++i)
        bus.write(0x2007, 0xFF);

    // $8F51 and $8FCA copy two short callable stubs into title RAM. The
    // first switches PRG bank for a room-specific PPU stream; the second
    // contains an inline stream pointer and a scroll restore jump.
    for (int i = 25; i >= 0; --i) {
        state_.banked_ppu_stub[static_cast<unsigned>(i)] = bus.read(
            static_cast<std::uint16_t>(0x8734 + i));
        bus.write(static_cast<std::uint16_t>(0x05B8 + i),
                  state_.banked_ppu_stub[static_cast<unsigned>(i)]);
    }
    for (int i = 7; i >= 0; --i) {
        state_.ppu_upload_stub[static_cast<unsigned>(i)] = bus.read(
            static_cast<std::uint16_t>(0x8FD6 + i));
        bus.write(static_cast<std::uint16_t>(0x051E + i),
                  state_.ppu_upload_stub[static_cast<unsigned>(i)]);
    }
    // $8737 maps PRG bank one without changing $FB, reads the stream word
    // at $800E/$800F, executes the copied $051E uploader, then restores $FB.
    write_mmc1_prg_bank(bus, 1);
    state_.ppu_upload_stub[3] = bus.read(0x800E);
    state_.ppu_upload_stub[4] = bus.read(0x800F);
    bus.write(0x0521, state_.ppu_upload_stub[3]);
    bus.write(0x0522, state_.ppu_upload_stub[4]);
    if (!upload_scene_stream(bus, 0x0521)) return false;
    restore_ppu_scroll(bus);
    write_mmc1_prg_bank(bus, bus.read(ram::prg_bank_shadow));

    clear_transition_palette(bus); // The second $895B in $9206.
    state_.transition_palette[0x11] = 0x27;
    state_.transition_palette[0x13] = 0x20;
    bus.write(0x0151, 0x27);
    bus.write(0x0153, 0x20);
    // $90B9 changes the PPU register shadows without hardware writes.
    bus.write(0x00FF, 0x30);
    bus.write(0x00FE, 0x06);
    bus.write(0x00FD, 0);
    bus.write(0x00FC, 0);
    state_.mapper_control_shadow = 0x1C;
    state_.chr_bank_zero_shadow = 0x0F;
    state_.chr_bank_one_shadow = 0x0E;
    return true;
}

bool OpeningEngineManager::initialize_title_transition(BootBus& bus) {
    if (!initialize_scene_display(bus)) return false; // $90C8 calls the shared $9206 routine.

    // $90C8's second PPU stream is inline after JSR $C100 at $90D3.
    bus.write(0x00FC, 0x08);
    bus.write(0x00FD, 0x10);
    if (!upload_scene_stream(bus, 0x90D6)) return false;

    // $C1A9 converts ($050F & $3F)+1 to decimal digits. Its final failed
    // subtraction leaves $03 one ten below the ones digit, even though
    // the displayed value is restored into $00.
    const std::uint8_t number = static_cast<std::uint8_t>(
        (state_.setup_variant & 0x3F) + 1);
    const std::uint8_t tens = static_cast<std::uint8_t>(number / 10);
    const std::uint8_t ones = static_cast<std::uint8_t>(number % 10);
    bus.write(0x0003, static_cast<std::uint8_t>(number - 1));
    bus.write(0x0003, number);
    bus.write(0x0004, 0);
    bus.write(0x0000, 0);
    bus.write(0x0001, 0);
    bus.write(0x0002, 0);
    // The bounded input is 1..64, so $C1A9's hundreds subtraction always
    // borrows once. Retain its intermediate scratch stores, not just digits.
    bus.write(0x0003, static_cast<std::uint8_t>(number - 100));
    bus.write(0x0004, 0xFF);
    bus.write(0x0002, 1);
    bus.write(0x0002, 0);
    bus.write(0x0003, number);
    bus.write(0x0004, 0);
    for (std::uint8_t digit = 0; digit <= tens; ++digit) {
        bus.write(0x0003, static_cast<std::uint8_t>(number - (digit + 1) * 10));
        bus.write(0x0001, static_cast<std::uint8_t>(digit + 1));
    }
    bus.write(0x0001, tens);
    bus.write(0x0000, ones);
    bus.read(0x2002);
    bus.write(0x2006, 0x22);
    bus.write(0x2006, 0xC8);
    if (tens != 0)
        bus.write(0x2007, static_cast<std::uint8_t>(tens + 0xA0));
    bus.write(0x2007, 0xFF);
    bus.write(0x2007, static_cast<std::uint8_t>(ones + 0xA0));

    // The four-byte OAM template at $911A precedes one last $895B clear.
    for (int i = 3; i >= 0; --i) {
        state_.opening_oam[static_cast<unsigned>(i)] = bus.read(
            static_cast<std::uint16_t>(0x911A + i));
        bus.write(static_cast<std::uint16_t>(0x0200 + i),
                  state_.opening_oam[static_cast<unsigned>(i)]);
    }
    clear_transition_palette(bus);
    return true;
}

bool OpeningEngineManager::advance_state_25(BootBus& bus,
                                            AudioSequenceManager& audio) {
    state_.frame_index = static_cast<std::uint8_t>(state_.frame_index + 1);
    bus.write(ram::frame_index, state_.frame_index);
    if (!initialize_title_transition(bus)) return false;
    import_legacy_state(bus);
    if (state_.work_flag == 0) {
        // $90C8 returns through $895B with X=$FF. $83B9 loads the zero flag
        // into A before tail-jumping to the fixed-bank sound queue helper.
        audio.import_legacy_state(bus);
        audio.queue_command(bus, 0, 0xFF);
    }
    import_legacy_state(bus);
    return true;
}

void OpeningEngineManager::advance_state_26(BootBus& bus,
                                            AudioSequenceManager& audio) {
    // $804F leaves X equal to twice the handler's original frame index.
    const std::uint8_t handler_x = static_cast<std::uint8_t>(state_.frame_index << 1);
    state_.frame_index = static_cast<std::uint8_t>(state_.frame_index + 1);
    state_.transition_wait = 0;
    state_.transition_kind = 7;
    bus.write(ram::frame_index, state_.frame_index);
    bus.write(ram::transition_wait, state_.transition_wait);
    bus.write(ram::transition_kind, state_.transition_kind);
    bus.write(0x00FE, static_cast<std::uint8_t>(bus.read(0x00FE) | 0x18)); // $8183.
    if (state_.work_flag == 0) {
        // $8241 initializes the two-byte opening work timer and queues the
        // transition sound through fixed-bank $C22C.
        state_.work_low = 0xE0;
        state_.work_high = 0x10;
        state_.work_flag = 1;
        bus.write(ram::work_low, state_.work_low);
        bus.write(ram::work_high, state_.work_high);
        bus.write(ram::work_flag, state_.work_flag);
        audio.import_legacy_state(bus);
        audio.queue_command(bus, 1, handler_x);
    }
}

void OpeningEngineManager::clear_transition_palette(BootBus& bus) {
    // $895B writes $0F from $015F down through $0140.
    for (int color = 31; color >= 0; --color) {
        state_.transition_palette[static_cast<unsigned>(color)] = 0x0F;
        bus.write(static_cast<std::uint16_t>(0x0140 + color), 0x0F);
    }
}

void OpeningEngineManager::clear_transition_display(BootBus& bus, bool rotate_work) {
    if (rotate_work) {
        // $8589 is a valid ROL $05 entry inside STA $0526's operand.
        // $8AE1's ASL preserves the raw kind's bit seven in carry; later
        // table-pointer loads do not alter it. High-bit kinds share a
        // handler word but need not produce the same rotated byte.
        auto work = OpeningTransitionScratch::read(bus);
        work.rotate_left((state_.transition_kind & 0x80) != 0);
        work.write(bus);
    }
    clear_transition_palette(bus); // $858B JSR $895B, returns X=$FF.
    hide_sprites_for_handoff(bus); // $858E JMP $8971, returns X=$00.
}

void OpeningEngineManager::finish_transition(BootBus& bus) {
    // $8B09 clears both bytes, without changing any palette entry.
    state_.transition_wait = 0;
    state_.transition_kind = 0;
    bus.write(ram::transition_wait, 0);
    bus.write(ram::transition_kind, 0);
}

void OpeningEngineManager::advance_state_27(
    BootBus& bus, AudioSequenceManager& audio) {
    advance_transition_dispatch(bus, audio);
    if (state_.transition_wait == 0) {
        state_.frame_index = static_cast<std::uint8_t>(state_.frame_index + 1);
        bus.write(ram::frame_index, state_.frame_index);
    }
    write_mmc1_chr_bank_one(bus, bus.read(0x00FA)); // $8462.
    advance_title_sprite_split(bus);
}

void OpeningEngineManager::advance_palette_wait_state(BootBus& bus,
    std::uint8_t countdown_on_finish, bool clear_visuals,
    AudioSequenceManager& audio) {
    // $81AC/$81CB/$822A: run $8AE1, then advance only after its handler
    // clears the wait counter. The first two states also seed the next timer.
    advance_transition_dispatch(bus, audio);
    if (state_.transition_wait == 0) {
        state_.frame_index = static_cast<std::uint8_t>(state_.frame_index + 1);
        bus.write(ram::frame_index, state_.frame_index);
        if (countdown_on_finish != 0) {
            state_.countdown = countdown_on_finish;
            bus.write(ram::countdown, state_.countdown);
        }
        if (clear_visuals) {
            clear_transition_palette(bus); // $895B.
            hide_sprites_for_handoff(bus); // $8971.
        }
    }
}

void OpeningEngineManager::advance_state_28(BootBus& bus) {
    write_mmc1_chr_bank_one(bus, bus.read(0x00FA)); // $8462.
    const bool second_start = (bus.read(0x010D) & 0x08) != 0;
    if (second_start) {
        // $814C masks off sprite/background display for the handoff.
        set_ppu_mask(bus, static_cast<std::uint8_t>(bus.read(0x00FE) & 0xE7));
        state_.prg_bank_shadow = 0;
        state_.gameplay_phase = 0;
        state_.handoff_timer = 0xC8;
        bus.write(ram::prg_bank_shadow, state_.prg_bank_shadow);
        bus.write(ram::gameplay_phase, state_.gameplay_phase);
        bus.write(ram::handoff_timer, state_.handoff_timer);
        hide_sprites_for_handoff(bus);
        import_legacy_state(bus);
    }
    if (second_start && state_.setup_variant != 0) {
        state_.handoff_flag = 1;
        state_.setup_selector = 3;
        bus.write(ram::handoff_flag, state_.handoff_flag);
        bus.write(ram::setup_selector, state_.setup_selector);
    } else {
        state_.handoff_flag = 0;
        state_.setup_selector = 0;
        bus.write(ram::handoff_flag, 0);
        bus.write(ram::setup_selector, 0);
        for (std::uint16_t i = 0; i < 4; ++i) {
            state_.pending_scene[i] = 0;
            bus.write(static_cast<std::uint16_t>(ram::pending_scene + i), 0);
        }
    }
    if ((state_.work_low | state_.work_high) == 0) {
        state_.frame_index = static_cast<std::uint8_t>(state_.frame_index + 1);
        state_.work_flag = 0;
        state_.transition_kind = 8;
        bus.write(ram::frame_index, state_.frame_index);
        bus.write(ram::work_flag, state_.work_flag);
        bus.write(ram::transition_kind, state_.transition_kind);
    }
    advance_title_sprite_split(bus);
}

void OpeningEngineManager::advance_countdown_state(BootBus& bus,
                                                   std::uint8_t transition_kind_on_finish) {
    // $819E/$81BD/$81E2/$821C/$82E0: decrement $0526 with eight-bit wrap.
    // Three of these handlers arm a fade when the countdown reaches zero.
    state_.countdown = static_cast<std::uint8_t>(state_.countdown - 1);
    bus.write(ram::countdown, state_.countdown);
    if (state_.countdown != 0)
        return;
    state_.frame_index = static_cast<std::uint8_t>(state_.frame_index + 1);
    bus.write(ram::frame_index, state_.frame_index);
    if (transition_kind_on_finish != 0) {
        state_.transition_kind = transition_kind_on_finish;
        bus.write(ram::transition_kind, state_.transition_kind);
    }
}

void OpeningEngineManager::advance_state_05(BootBus& bus,
                                             AudioSequenceManager& audio, std::uint8_t entry_cpu_x) {
    // $8176-$8189: the last countdown tick advances the live state, queues the
    // original command $0E, then enables both background and sprites in
    // the PPUMASK shadow. $804F supplies the live doubled-index X at entry.
    state_.countdown = static_cast<std::uint8_t>(state_.countdown - 1);
    bus.write(ram::countdown, state_.countdown);
    if (state_.countdown != 0)
        return;
    state_.frame_index = static_cast<std::uint8_t>(state_.frame_index + 1);
    bus.write(ram::frame_index, state_.frame_index);
    audio.import_legacy_state(bus);
    audio.queue_command(bus, 0x0E, entry_cpu_x);
    bus.write(0x00FE, static_cast<std::uint8_t>(bus.read(0x00FE) | 0x18));
}

bool OpeningEngineManager::advance_state_04(BootBus& bus) {
    // $816B/$8AAB: initialize the title screen before its $3C-frame wait.
    state_.frame_index = static_cast<std::uint8_t>(state_.frame_index + 1);
    state_.opening_section = 0;
    bus.write(ram::frame_index, state_.frame_index);
    bus.write(ram::opening_section, state_.opening_section);

    // $8FDE installs mapper control $1C and 4 KiB CHR banks $0C/$08.
    state_.mapper_control_shadow = 0x1C;
    state_.chr_bank_zero_shadow = 0x0C;
    state_.chr_bank_one_shadow = 0x08;
    bus.write(0x00F8, state_.mapper_control_shadow);
    bus.write(0x00F9, state_.chr_bank_zero_shadow);
    bus.write(0x00FA, state_.chr_bank_one_shadow);
    write_mmc1_control(bus, state_.mapper_control_shadow);
    write_mmc1_chr_bank_zero(bus, state_.chr_bank_zero_shadow);
    write_mmc1_chr_bank_one(bus, state_.chr_bank_one_shadow);

    // $8FCA copies the callable PPU uploader to RAM in descending order.
    for (int i = 7; i >= 0; --i) {
        state_.ppu_upload_stub[static_cast<unsigned>(i)] = bus.read(
            static_cast<std::uint16_t>(0x8FD6 + i));
        bus.write(static_cast<std::uint16_t>(0x051E + i),
                  state_.ppu_upload_stub[static_cast<unsigned>(i)]);
    }

    // $8944 fills the $2000 nametable with zero, then the inline PPU
    // command at $8AC1 fills its attribute region with $FF.
    bus.read(0x2002);
    bus.write(0x2006, 0x20);
    bus.write(0x2006, 0);
    for (unsigned i = 0; i < 1024; ++i)
        bus.write(0x2007, 0);
    if (!upload_scene_stream(bus, 0x8AC1)) return false;

    for (int i = 7; i >= 0; --i) {
        state_.transition_palette[0x10 + static_cast<unsigned>(i)] = bus.read(
            static_cast<std::uint16_t>(0x8AD4 + i));
        bus.write(static_cast<std::uint16_t>(0x0150 + i),
                  state_.transition_palette[0x10 + static_cast<unsigned>(i)]);
    }
    state_.countdown = 0x3C;
    bus.write(ram::countdown, state_.countdown);
    return true;
}

bool OpeningEngineManager::advance_state_06(BootBus& bus) {
    // $9237: choose one of twelve title animation PPU packets through the
    // copied $051E upload stub. The cursor wraps before the next frame.
    const std::uint8_t stream_offset = static_cast<std::uint8_t>(
        state_.ppu_stream_frame << 1);
    state_.ppu_upload_stub[3] = bus.read(static_cast<std::uint16_t>(
        0x9259 + stream_offset));
    state_.ppu_upload_stub[4] = bus.read(static_cast<std::uint16_t>(
        0x925A + stream_offset));
    bus.write(0x0521, state_.ppu_upload_stub[3]);
    bus.write(0x0522, state_.ppu_upload_stub[4]);
    if (!upload_scene_stream(bus, 0x0521)) return false;
    restore_ppu_scroll(bus); // $051E tail jumps to $C196.
    const std::uint8_t next_stream = static_cast<std::uint8_t>(
        state_.ppu_stream_frame + 1);
    state_.ppu_stream_frame = next_stream < 12 ? next_stream : 0;
    bus.write(ram::ppu_stream_frame, state_.ppu_stream_frame);

    // $92DB: clear OAM, use the old fourteen-step frame (paired by even
    // index), then advance its cursor for the following interrupt.
    hide_sprites_for_handoff(bus);
    const std::uint8_t frame = state_.sprite_frame;
    const std::uint8_t next_frame = static_cast<std::uint8_t>(frame + 1);
    state_.sprite_frame = next_frame < 14 ? next_frame : 0;
    bus.write(ram::sprite_frame, state_.sprite_frame);
    const std::uint8_t frame_offset = static_cast<std::uint8_t>(frame & 0xFE);
    const std::uint16_t record = static_cast<std::uint16_t>(
        bus.read(static_cast<std::uint16_t>(0x932F + frame_offset)) |
        (bus.read(static_cast<std::uint16_t>(0x9330 + frame_offset)) << 8));
    bus.write(0x0000, static_cast<std::uint8_t>(record));
    bus.write(0x0001, static_cast<std::uint8_t>(record >> 8));
    for (std::uint16_t sprite = 0; sprite < 64; ++sprite) {
        const std::uint16_t address = static_cast<std::uint16_t>(record + sprite * 2);
        const std::uint8_t position = bus.read(address);
        if (position == 0)
            break;
        const std::uint8_t layout = bus.read(static_cast<std::uint16_t>(address + 1));
        const std::uint16_t oam = static_cast<std::uint16_t>(sprite * 4);
        state_.opening_oam[oam] = static_cast<std::uint8_t>(
            ((position & 0xF0) >> 1) + 0x3F);
        state_.opening_oam[oam + 3] = static_cast<std::uint8_t>(
            ((position & 0x0F) << 3) + 0x40);
        state_.opening_oam[oam + 1] = static_cast<std::uint8_t>(
            (layout & 0x3E) + 0x40);
        state_.opening_oam[oam + 2] = static_cast<std::uint8_t>(layout & 0xC1);
        // $9306/$9312/$931D/$9324 store Y, X, tile, then attributes.
        // Preserve that order even though the final OAM image is identical.
        for (const std::uint16_t byte : {0, 3, 1, 2})
            bus.write(static_cast<std::uint16_t>(0x0200 + oam + byte),
                      state_.opening_oam[oam + byte]);
    }
    return true;
}

void OpeningEngineManager::advance_state_12(BootBus& bus) {
    // $8253-$825B decrements the wait with eight-bit wrap; $8183 then
    // enables both rendering bits on every call, even before completion.
    state_.countdown = static_cast<std::uint8_t>(state_.countdown - 1);
    bus.write(ram::countdown, state_.countdown);
    if (state_.countdown == 0) {
        state_.frame_index = static_cast<std::uint8_t>(state_.frame_index + 1);
        bus.write(ram::frame_index, state_.frame_index);
    }
    bus.write(0x00FE, static_cast<std::uint8_t>(bus.read(0x00FE) | 0x18));
}

void OpeningEngineManager::advance_scene_motion(BootBus& bus) {
    // $874E clears every sprite after the four-byte lead sprite. Each axis
    // is an eight-bit fraction with a wrapping high byte; only a borrow
    // from the fraction changes that high byte.
    for (std::uint16_t offset = 4; offset < state_.opening_oam.size(); ++offset) {
        state_.opening_oam[offset] = 0xF0;
        bus.write(static_cast<std::uint16_t>(0x0200 + offset), 0xF0);
    }
    auto subtract_step = [&bus](std::uint16_t& position, std::uint8_t step,
                                std::uint16_t address) {
        const std::uint8_t old_low = static_cast<std::uint8_t>(position);
        const std::uint8_t new_low = static_cast<std::uint8_t>(old_low - step);
        bus.write(static_cast<std::uint16_t>(address + 1), new_low);
        position = static_cast<std::uint16_t>(position - step);
        if (old_low < step)
            bus.write(address, static_cast<std::uint8_t>(position >> 8));
    };
    subtract_step(state_.scene_motion.horizontal_position,
                  state_.scene_motion.horizontal_step, ram::scene_motion_x);
    subtract_step(state_.scene_motion.vertical_position,
                  state_.scene_motion.vertical_step, ram::scene_motion_y);

    const std::uint8_t horizontal_page = static_cast<std::uint8_t>(
        state_.scene_motion.horizontal_position >> 8);
    const std::uint8_t vertical_page = static_cast<std::uint8_t>(
        state_.scene_motion.vertical_position >> 8);
    if ((horizontal_page != 0 && horizontal_page != 0xFF) ||
        (vertical_page != 0 && vertical_page != 0xFF))
        return;

    const std::uint8_t horizontal_fraction = static_cast<std::uint8_t>(
        state_.scene_motion.horizontal_position);
    const std::uint8_t vertical_fraction = static_cast<std::uint8_t>(
        state_.scene_motion.vertical_position);
    std::uint16_t oam = 4;
    // $8973 wraps X from $FF to zero while clearing OAM. $8806 then
    // advances it by three through the packed (Y, tile, X) records.
    for (std::uint16_t record = 0; record < 0x72; record += 3) {
        const std::uint16_t x_sum = static_cast<std::uint16_t>(
            bus.read(static_cast<std::uint16_t>(0x880E + record)) +
            horizontal_fraction);
        if ((x_sum >= 0x100) != (horizontal_page == 0xFF))
            continue;
        state_.opening_oam[oam + 3] = static_cast<std::uint8_t>(x_sum);
        bus.write(static_cast<std::uint16_t>(0x0200 + oam + 3),
                  state_.opening_oam[oam + 3]);

        const std::uint16_t y_sum = static_cast<std::uint16_t>(
            bus.read(static_cast<std::uint16_t>(0x880C + record)) +
            vertical_fraction);
        if ((y_sum >= 0x100) != (vertical_page == 0xFF) ||
            (vertical_page == 0 && y_sum >= 0xF0))
            continue;
        state_.opening_oam[oam] = static_cast<std::uint8_t>(y_sum);
        state_.opening_oam[oam + 1] = bus.read(static_cast<std::uint16_t>(
            0x880D + record));
        state_.opening_oam[oam + 2] = 0;
        for (std::uint16_t byte = 0; byte < 3; ++byte)
            bus.write(static_cast<std::uint16_t>(0x0200 + oam + byte),
                      state_.opening_oam[oam + byte]);
        oam = static_cast<std::uint16_t>(oam + 4);
    }
}

void OpeningEngineManager::advance_state_13(BootBus& bus) {
    // $825E increments the first PPU scroll shadow twice. Only the second
    // INC's zero result starts state $14; the motion tail always runs.
    const std::uint8_t first = static_cast<std::uint8_t>(bus.read(0x00FD) + 1);
    bus.write(0x00FD, first);
    const std::uint8_t second = static_cast<std::uint8_t>(first + 1);
    bus.write(0x00FD, second);
    if (second == 0) {
        state_.frame_index = static_cast<std::uint8_t>(state_.frame_index + 1);
        state_.countdown = 0x5A;
        state_.transition_kind = 9;
        bus.write(ram::frame_index, state_.frame_index);
        bus.write(0x00FF, 0x33);
        bus.write(ram::countdown, state_.countdown);
        bus.write(ram::transition_kind, state_.transition_kind);
        for (int index = 3; index >= 0; --index) {
            state_.opening_oam[static_cast<unsigned>(index)] = bus.read(
                static_cast<std::uint16_t>(0x8286 + index));
            bus.write(static_cast<std::uint16_t>(0x0200 + index),
                      state_.opening_oam[static_cast<unsigned>(index)]);
        }
    }
    restore_ppu_scroll(bus);
    advance_scene_motion(bus);
}

void OpeningEngineManager::refresh_scene_chr_one(BootBus& bus) {
    // $82E9 writes the temporary CHR1 bank without changing the $FA shadow.
    // BVS/BVC test PPUSTATUS bit six: sprite-zero clear, then hit,
    // after which $C580 restores the selected shadow bank.
    write_mmc1_chr_bank_one(bus, 0x0D);
    bus.wait_for_sprite_zero_hit();
    write_mmc1_chr_bank_one(bus, state_.chr_bank_one_shadow);
}

void OpeningEngineManager::advance_state_14(BootBus& bus,
    AudioSequenceManager& audio) {
    // $828A: kind-nine palette frames complete before the next countdown.
    advance_palette_wait_state(bus, 0x96, false, audio);
    refresh_scene_chr_one(bus);
}

void OpeningEngineManager::advance_state_15(BootBus& bus) {
    // $829D: the timer wraps as an eight-bit DEC. On zero the next scene
    // motion uses horizontal step two and vertical step zero, then selects
    // palette transition kind ten. CHR1 refresh runs on every frame.
    state_.countdown = static_cast<std::uint8_t>(state_.countdown - 1);
    bus.write(ram::countdown, state_.countdown);
    if (state_.countdown == 0) {
        state_.frame_index = static_cast<std::uint8_t>(state_.frame_index + 1);
        state_.scene_motion.horizontal_step = 2;
        state_.scene_motion.vertical_step = 0;
        state_.transition_kind = 10;
        bus.write(ram::frame_index, state_.frame_index);
        bus.write(static_cast<std::uint16_t>(ram::scene_motion_x + 2),
                  state_.scene_motion.horizontal_step);
        bus.write(static_cast<std::uint16_t>(ram::scene_motion_y + 2),
                  state_.scene_motion.vertical_step);
        bus.write(ram::transition_kind, state_.transition_kind);
    }
    refresh_scene_chr_one(bus);
}

void OpeningEngineManager::advance_state_16(BootBus& bus,
    AudioSequenceManager& audio) {
    // $82B7: kind-ten palette wait, followed by the same temporary CHR1
    // bank/sprite-zero-hit/shadow-bank sequence as states $14 and $15.
    advance_palette_wait_state(bus, 0, false, audio);
    refresh_scene_chr_one(bus);
}

void OpeningEngineManager::advance_state_17(BootBus& bus) {
    // $82C5 increments the first scroll shadow twice. Unlike state $13,
    // the wrap path exits through $814C before the sprite-motion tail.
    const std::uint8_t first = static_cast<std::uint8_t>(bus.read(0x00FD) + 1);
    bus.write(0x00FD, first);
    const std::uint8_t second = static_cast<std::uint8_t>(first + 1);
    bus.write(0x00FD, second);
    if (second == 0) {
        state_.frame_index = static_cast<std::uint8_t>(state_.frame_index + 1);
        state_.countdown = 0x3C;
        bus.write(ram::frame_index, state_.frame_index);
        bus.write(0x00FF, 0x30);
        bus.write(ram::countdown, state_.countdown);
        set_ppu_mask(bus, static_cast<std::uint8_t>(bus.read(0x00FE) & 0xE7));
        return;
    }
    restore_ppu_scroll(bus);
    advance_scene_motion(bus);
}

bool OpeningEngineManager::advance_state_19(BootBus& bus) {
    // $82FB: mark the third opening section, then tail-jump to $9206.
    state_.frame_index = static_cast<std::uint8_t>(state_.frame_index + 1);
    state_.opening_section = 3;
    bus.write(ram::frame_index, state_.frame_index);
    bus.write(ram::opening_section, state_.opening_section);
    if (!initialize_scene_display(bus)) return false;
    return true;
}

void OpeningEngineManager::advance_state_1a(BootBus& bus) {
    // $8306 enters palette kind five and turns rendering back on in the
    // PPUMASK shadow. $8183 does not write the hardware register yet.
    state_.frame_index = static_cast<std::uint8_t>(state_.frame_index + 1);
    state_.transition_kind = 5;
    bus.write(ram::frame_index, state_.frame_index);
    bus.write(ram::transition_kind, state_.transition_kind);
    bus.write(0x00FE, static_cast<std::uint8_t>(bus.read(0x00FE) | 0x18));
}

void OpeningEngineManager::advance_state_1b(BootBus& bus,
    AudioSequenceManager& audio) {
    // $8311 waits for $8AE1 to clear $052C, then seeds the next pause.
    advance_palette_wait_state(bus, 0x3C, false, audio);
}

void OpeningEngineManager::advance_state_1c(BootBus& bus) {
    // $8322 decrements with wrap. The final frame blanks only palette
    // entries one and two before entering the next scene animation.
    state_.countdown = static_cast<std::uint8_t>(state_.countdown - 1);
    bus.write(ram::countdown, state_.countdown);
    if (state_.countdown == 0) {
        state_.frame_index = static_cast<std::uint8_t>(state_.frame_index + 1);
        state_.transition_palette[1] = 0x0F;
        state_.transition_palette[2] = 0x0F;
        bus.write(ram::frame_index, state_.frame_index);
        bus.write(0x0141, state_.transition_palette[1]);
        bus.write(0x0142, state_.transition_palette[2]);
    }
}

void OpeningEngineManager::advance_scene_animation(BootBus& bus) {
    // $887E: erase OAM, then advance the 89-tick cycle. Only ticks $14-$38
    // draw sprites; the other ticks are intentional blank intervals.
    hide_sprites_for_handoff(bus);
    state_.scene_animation_frame = static_cast<std::uint8_t>(
        state_.scene_animation_frame + 1);
    if (state_.scene_animation_frame >= 0x59)
        state_.scene_animation_frame = 0;
    bus.write(ram::scene_animation_frame, state_.scene_animation_frame);
    if (state_.scene_animation_frame < 0x14 ||
        state_.scene_animation_frame >= 0x39)
        return;

    const std::uint8_t tick = static_cast<std::uint8_t>(
        state_.scene_animation_frame - 0x14);
    const std::uint8_t layout = bus.read(static_cast<std::uint16_t>(
        0x8919 + tick));
    std::uint8_t tile = bus.read(static_cast<std::uint16_t>(0x893E + layout));
    bus.write(0x0002, tile);
    const std::uint16_t table_offset = static_cast<std::uint16_t>(layout << 1);
    const std::uint16_t records = static_cast<std::uint16_t>(
        bus.read(static_cast<std::uint16_t>(0x88E3 + table_offset)) |
        (bus.read(static_cast<std::uint16_t>(0x88E4 + table_offset)) << 8));
    bus.write(0x0000, static_cast<std::uint8_t>(records));
    bus.write(0x0001, static_cast<std::uint8_t>(records >> 8));

    std::uint16_t oam = 0;
    for (std::uint16_t offset = 0; oam < 256; ++offset) {
        const std::uint8_t packed = bus.read(static_cast<std::uint16_t>(
            records + static_cast<std::uint8_t>(offset)));
        if (packed == 0)
            break;
        const std::uint8_t y = static_cast<std::uint8_t>(
            ((packed & 0xF0) >> 1) + 0x5F);
        const std::uint8_t x = static_cast<std::uint8_t>(
            ((packed & 0x0F) << 3) + 0x30);
        state_.opening_oam[oam] = y;
        state_.opening_oam[oam + 3] = x;
        state_.opening_oam[oam + 1] = tile;
        state_.opening_oam[oam + 2] = 0;
        bus.write(static_cast<std::uint16_t>(0x0200 + oam), y);
        bus.write(static_cast<std::uint16_t>(0x0203 + oam), x);
        ++tile; // $88CF/$88D1 are two separately observable INC stores.
        bus.write(0x0002, tile);
        ++tile;
        bus.write(0x0002, tile);
        bus.write(static_cast<std::uint16_t>(0x0201 + oam),
                  state_.opening_oam[oam + 1]);
        bus.write(static_cast<std::uint16_t>(0x0202 + oam), 0);
        oam = static_cast<std::uint16_t>(oam + 4);
    }
}

void OpeningEngineManager::advance_state_1d(BootBus& bus) {
    // $8333 checks $052B only after the $887E update. A zero means the
    // full cycle has wrapped and kind six can begin on the next frame.
    advance_scene_animation(bus);
    if (state_.scene_animation_frame == 0) {
        state_.frame_index = static_cast<std::uint8_t>(state_.frame_index + 1);
        state_.transition_kind = 6;
        bus.write(ram::frame_index, state_.frame_index);
        bus.write(ram::transition_kind, state_.transition_kind);
    }
}

void OpeningEngineManager::advance_state_1e(BootBus& bus,
    AudioSequenceManager& audio) {
    // $8344 runs palette kind six. Once $052C clears, $814C blanks the
    // display before the next 40-frame countdown is written.
    advance_transition_dispatch(bus, audio);
    if (state_.transition_wait == 0) {
        state_.frame_index = static_cast<std::uint8_t>(state_.frame_index + 1);
        bus.write(ram::frame_index, state_.frame_index);
        set_ppu_mask(bus, static_cast<std::uint8_t>(bus.read(0x00FE) & 0xE7));
        state_.countdown = 0x28;
        bus.write(ram::countdown, state_.countdown);
    }
}

void OpeningEngineManager::advance_state_20(BootBus& bus) {
    // $8361 marks section four, then enters the shared $903F setup.
    state_.frame_index = static_cast<std::uint8_t>(state_.frame_index + 1);
    state_.opening_section = 4;
    bus.write(ram::frame_index, state_.frame_index);
    bus.write(ram::opening_section, state_.opening_section);
    initialize_bank_one_scroll_scene(bus);
}

void OpeningEngineManager::initialize_bank_one_scroll_scene(BootBus& bus) {
    // $903F: clear both nametables before the bank-one scroll program.
    set_ppu_mask(bus, static_cast<std::uint8_t>(bus.read(0x00FE) & 0xE7));
    state_.mapper_control_shadow = 0x1F;
    state_.chr_bank_zero_shadow = 0x0F;
    state_.chr_bank_one_shadow = 0x0D;
    bus.write(0x00F8, state_.mapper_control_shadow);
    bus.write(0x00F9, state_.chr_bank_zero_shadow);
    bus.write(0x00FA, state_.chr_bank_one_shadow);
    write_mmc1_control(bus, state_.mapper_control_shadow);
    write_mmc1_chr_bank_zero(bus, state_.chr_bank_zero_shadow);
    write_mmc1_chr_bank_one(bus, state_.chr_bank_one_shadow);
    clear_transition_palette(bus);
    for (std::uint8_t high : {std::uint8_t{0x20}, std::uint8_t{0x2C}}) {
        bus.read(0x2002);
        bus.write(0x2006, high);
        bus.write(0x2006, 0);
        for (unsigned i = 0; i < 1024; ++i)
            bus.write(0x2007, 0xFF);
    }
    state_.transition_palette[15] = 0x20;
    bus.write(0x014F, state_.transition_palette[15]);
    bus.write(0x00FD, 0);
    bus.write(0x00FC, 0);
    state_.scene_stream_offset = 0;
    state_.scene_stream_selector = 0;
    state_.scene_upload_pending = 0;
    bus.write(ram::scene_stream_offset, 0);
    bus.write(ram::scene_stream_selector, 0);
    bus.write(ram::scene_upload_pending, 0);
}

void OpeningEngineManager::advance_state_21(BootBus& bus) {
    // $836C seeds the bank-one scroll step timer, copies the eleven-byte
    // $0513 mapper/scene stub from $8F46, then enables rendering in RAM.
    state_.frame_index = static_cast<std::uint8_t>(state_.frame_index + 1);
    state_.scene_scroll_delay = 0x3C;
    bus.write(ram::frame_index, state_.frame_index);
    bus.write(ram::scene_scroll_delay, state_.scene_scroll_delay);
    copy_scene_scroll_stub(bus);
    bus.write(0x00FE, static_cast<std::uint8_t>(bus.read(0x00FE) | 0x18));
}

void OpeningEngineManager::copy_scene_scroll_stub(BootBus& bus) {
    // $8F3A copies the eleven-byte mapper/scene stub in descending order.
    for (int i = 10; i >= 0; --i) {
        state_.scene_scroll_stub[static_cast<unsigned>(i)] = bus.read(
            static_cast<std::uint16_t>(0x8F46 + i));
        bus.write(static_cast<std::uint16_t>(0x0513 + i),
                  state_.scene_scroll_stub[static_cast<unsigned>(i)]);
    }
}

void OpeningEngineManager::advance_scene_scroll_program(BootBus& bus) {
    // Bank one $8600. A row prepared on an earlier step is uploaded before
    // this frame's delay is consumed. The PPU address is stored high first.
    if (state_.scene_upload_pending != 0) {
        bus.read(0x2002);
        bus.write(0x2006, static_cast<std::uint8_t>(state_.scene_upload_address >> 8));
        bus.write(0x2006, static_cast<std::uint8_t>(state_.scene_upload_address));
        state_.scene_upload_pending = 0;
        bus.write(ram::scene_upload_pending, 0);
        for (std::uint8_t tile : state_.scene_upload_tiles)
            bus.write(0x2007, tile);
        restore_ppu_scroll(bus);
    }

    state_.scene_scroll_delay = static_cast<std::uint8_t>(state_.scene_scroll_delay - 1);
    bus.write(ram::scene_scroll_delay, state_.scene_scroll_delay);
    if (state_.scene_scroll_delay != 0)
        return;
    state_.scene_scroll_delay = 3;
    bus.write(ram::scene_scroll_delay, 3);

    std::uint8_t scroll_y = static_cast<std::uint8_t>(bus.read(0x00FC) + 1);
    if (scroll_y >= 0xF0) {
        bus.write(0x00FF, static_cast<std::uint8_t>(bus.read(0x00FF) ^ 2));
        scroll_y = 0;
    }
    bus.write(0x00FC, scroll_y);
    if ((scroll_y & 7) != 0)
        return;

    // $863D-$865D: calculate the destination tile row and opposite
    // nametable from the vertical scroll and PPUCTRL shadow.
    std::uint8_t address_high = 0;
    bus.write(ram::scene_upload_address, 0);
    std::uint8_t address_low = scroll_y;
    for (unsigned bit = 0; bit < 2; ++bit) {
        const std::uint8_t carry = static_cast<std::uint8_t>(address_low >> 7);
        address_low = static_cast<std::uint8_t>(address_low << 1);
        address_high = static_cast<std::uint8_t>((address_high << 1) | carry);
        bus.write(ram::scene_upload_address, address_high);
    }
    bus.write(ram::scene_upload_address + 1, address_low);
    const std::uint8_t opposite_nametable = static_cast<std::uint8_t>(
        (bus.read(0x00FF) & 2) ^ 2);
    bus.write(0x0000, opposite_nametable);
    address_high = static_cast<std::uint8_t>(0x20 |
        (opposite_nametable << 2) | (opposite_nametable << 1) |
        address_high);
    bus.write(ram::scene_upload_address, address_high);
    state_.scene_upload_address = static_cast<std::uint16_t>(
        (address_high << 8) | address_low);

    state_.scene_upload_tiles.fill(0xFF);
    for (int index = 31; index >= 0; --index)
        bus.write(static_cast<std::uint16_t>(ram::scene_upload_tiles + index), 0xFF);

    // $86B7 selects a byte stream. Its high byte is advanced by $0544
    // when the $0543 cursor wraps, exactly as the 6502 indirect read does.
    const std::uint8_t selector_index = static_cast<std::uint8_t>(
        state_.scene_stream_selector << 1);
    const std::uint8_t stream_low = bus.read(static_cast<std::uint16_t>(
        0x86B7 + selector_index));
    bus.write(0x0000, stream_low);
    const std::uint8_t stream_high = static_cast<std::uint8_t>(
        bus.read(static_cast<std::uint16_t>(0x86B8 + selector_index)) +
        state_.scene_stream_page);
    bus.write(0x0001, stream_high);
    const std::uint16_t stream = static_cast<std::uint16_t>(
        (stream_high << 8) | stream_low);
    const std::uint8_t token = bus.read(static_cast<std::uint16_t>(
        stream + state_.scene_stream_offset));
    if (token == 0) {
        state_.scene_scroll_delay = 0;
        bus.write(ram::scene_scroll_delay, 0);
        return;
    }

    const std::uint8_t tile_index = static_cast<std::uint8_t>(token << 1);
    const std::uint8_t tile_low = bus.read(static_cast<std::uint16_t>(
        0x88EB + tile_index));
    bus.write(0x0000, tile_low);
    const std::uint8_t tile_high = bus.read(static_cast<std::uint16_t>(
        0x88EC + tile_index));
    bus.write(0x0001, tile_high);
    const std::uint16_t tile_stream = static_cast<std::uint16_t>(
        (tile_high << 8) | tile_low);
    std::uint8_t tile_offset = 0;
    std::uint8_t output = bus.read(tile_stream);
    ++tile_offset;
    // A tile record begins with the destination column; $FE ends a short
    // record, while a full record stops after output column $1F.
    do {
        const std::uint8_t tile = bus.read(static_cast<std::uint16_t>(
            tile_stream + tile_offset));
        if (tile == 0xFE)
            break;
        bus.write(static_cast<std::uint16_t>(ram::scene_upload_tiles + output), tile);
        if (output < state_.scene_upload_tiles.size())
            state_.scene_upload_tiles[output] = tile;
        ++tile_offset;
        ++output;
    } while (output < 0x20);

    ++state_.scene_stream_offset;
    bus.write(ram::scene_stream_offset, state_.scene_stream_offset);
    if (state_.scene_stream_offset == 0) {
        ++state_.scene_stream_page;
        bus.write(ram::scene_stream_page, state_.scene_stream_page);
    }
    ++state_.scene_upload_pending;
    bus.write(ram::scene_upload_pending, state_.scene_upload_pending);
}

void OpeningEngineManager::advance_state_22(BootBus& bus) {
    // $837A calls the $0513 RAM stub. It temporarily maps bank one without
    // changing $FB, runs $8600, then restores the PRG bank held in $FB.
    write_mmc1_prg_bank(bus, 1);
    advance_scene_scroll_program(bus);
    write_mmc1_prg_bank(bus, bus.read(ram::prg_bank_shadow));
    if (state_.scene_scroll_delay == 0) {
        ++state_.frame_index;
        bus.write(ram::frame_index, state_.frame_index);
    }
}

void OpeningEngineManager::advance_empty_state(BootBus& bus) {
    // $8386/$838A each contain only INC $0500 and RTS.
    state_.frame_index = static_cast<std::uint8_t>(state_.frame_index + 1);
    bus.write(ram::frame_index, state_.frame_index);
}

void OpeningEngineManager::reset_opening_work_area(BootBus& bus) {
    // $8966 clears $0510-$05FF. $050F is a separate setup variant and must
    // survive this reset; $0500 was set by the caller just before this loop.
    state_.countdown = 0;
    state_.cutscene_pose = 0;
    state_.cutscene_template_limit = 0;
    state_.tableau_step = 0;
    state_.work_low = 0;
    state_.work_high = 0;
    state_.work_flag = 0;
    state_.scene_animation_frame = 0;
    state_.transition_wait = 0;
    state_.transition_kind = 0;
    state_.scene_formation_stage = 0;
    state_.scene_formation_delay = 0;
    state_.scene_origin_x = 0;
    state_.scene_origin_y = 0;
    state_.scene_animation_tick = 0;
    state_.scene_scroll_previous = 0;
    state_.scene_scroll_current = 0;
    state_.scene_palette_cursor.fill(0);
    state_.scene_motion = {};
    state_.sprite_frame = 0;
    state_.ppu_stream_frame = 0;
    state_.scene_timer = 0;
    state_.scene_stream_offset = 0;
    state_.scene_stream_page = 0;
    state_.scene_stream_selector = 0;
    state_.scene_upload_pending = 0;
    state_.scene_scroll_delay = 0;
    state_.scene_upload_tiles.fill(0);
    state_.scene_scroll_stub.fill(0);
    state_.ppu_upload_stub.fill(0);
    state_.banked_ppu_stub.fill(0);
    state_.scene_ram_program.fill(0);
    for (std::uint16_t address = 0x0510; address < 0x0600; ++address)
        bus.write(address, 0);
}

void OpeningEngineManager::initialize_apu(BootBus& bus) {
    // Bank five $90A0-$90B2 is also reached by the out-of-table frame
    // index $72. It writes the hardware registers and returns by RTS.
    bus.write(0x4010, 0);
    bus.write(0x4011, 0);
    bus.write(0x4015, 0x0F);
    bus.write(0x4017, 0xC0);
}

void OpeningEngineManager::advance_initial_state(BootBus& bus, AudioSequenceManager& audio) {
    const auto slot=static_cast<std::uint8_t>(state_.frame_index&0x7F);
    const auto handler=slot==0 ? OpeningFrameHandler::StartOpening :
        slot==1 ? OpeningFrameHandler::StartSceneA :
        slot==2 ? OpeningFrameHandler::StartSceneB : OpeningFrameHandler::StartTitle;
    advance_initial_state(bus,audio,handler);
}

void OpeningEngineManager::advance_initial_state(BootBus& bus, AudioSequenceManager& audio,
                                                 OpeningFrameHandler handler) {
    // Each entry loads its own next state before the common $813B tail.
    // $815D tests $050F before the work page is cleared.
    const std::uint8_t next=handler==OpeningFrameHandler::StartOpening ? 0x04 :
        handler==OpeningFrameHandler::StartSceneA ? 0x2B :
        handler==OpeningFrameHandler::StartSceneB ? 0x3D :
        state_.setup_variant<0x33 ? 0x5F : 0x68;
    finish_initial_state(bus,audio,next);
}

void OpeningEngineManager::finish_initial_state(BootBus& bus,
    AudioSequenceManager& audio, std::uint8_t next_frame) {
    state_.frame_index = next_frame;
    bus.write(ram::frame_index, next_frame);
    reset_opening_work_area(bus);

    // $90B3 calls $895B/$8971, then establishes the PPU register shadows.
    clear_transition_palette(bus);
    hide_sprites_for_handoff(bus);
    bus.write(0x00FF, 0x30);
    bus.write(0x00FE, 0x06);
    bus.write(0x00FD, 0);
    bus.write(0x00FC, 0);

    // $90A0 initializes the APU directly before $C22C queues command zero.
    initialize_apu(bus);
    audio.import_legacy_state(bus);
    audio.queue_command(bus, 0, 0); // $8971 leaves X at zero.
    set_ppu_mask(bus, static_cast<std::uint8_t>(bus.read(0x00FE) & 0xE7));
}

void OpeningEngineManager::advance_state_2a(BootBus& bus) {
    // $8457: when its countdown reaches zero, return to the shared $00
    // initializer. A zero countdown wraps to $FF and does not transition.
    state_.countdown = static_cast<std::uint8_t>(state_.countdown - 1);
    bus.write(ram::countdown, state_.countdown);
    if (state_.countdown == 0) {
        state_.frame_index = 0;
        bus.write(ram::frame_index, 0);
    }
}

void OpeningEngineManager::advance_state_29(BootBus& bus,
                                            AudioSequenceManager& audio) {
    // $843C: palette kind eight is the normal title-repeat route. Retain
    // the actual selected handler's outgoing X for the $C22C sound queue.
    // A wrapped wait can be zero after drawing, not just after $8B09.
    const auto cpu_x = advance_transition_dispatch(bus, audio);
    if (state_.transition_wait == 0) {
        ++state_.frame_index;
        state_.countdown = 0x3C;
        bus.write(ram::frame_index, state_.frame_index);
        bus.write(ram::countdown, state_.countdown);
        audio.import_legacy_state(bus);
        audio.queue_command(bus, 0, cpu_x);
        return;
    }
    write_mmc1_chr_bank_one(bus, bus.read(0x00FA)); // $8462.
    advance_title_sprite_split(bus);
}

void OpeningEngineManager::advance_state_2b(BootBus& bus) {
    // $8488 starts a 60-tick wait with a blank palette and display.
    ++state_.frame_index;
    state_.countdown = 0x3C;
    bus.write(ram::frame_index, state_.frame_index);
    bus.write(ram::countdown, state_.countdown);
    clear_transition_palette(bus);
    set_ppu_mask(bus, static_cast<std::uint8_t>(bus.read(0x00FE) & 0xE7));
}

void OpeningEngineManager::draw_cutscene_pose(BootBus& bus) {
    // $9681/$997B: draw the final fourteen records of the $99AA template.
    // $997B clears OAM itself, even though $9785 already cleared it.
    state_.cutscene_template_limit = 0x78;
    bus.write(ram::cutscene_template_limit, state_.cutscene_template_limit);
    hide_sprites_for_handoff(bus);
    std::uint8_t template_cursor = 0x4E;
    unsigned oam = 0;
    auto write_sprite_byte = [&](std::uint8_t value) {
        state_.opening_oam[oam] = value;
        bus.write(static_cast<std::uint16_t>(0x0200 + oam), value);
        ++oam;
    };
    do {
        const std::uint8_t y = bus.read(static_cast<std::uint16_t>(
            0x99AA + template_cursor));
        write_sprite_byte(static_cast<std::uint8_t>(y + state_.bank_four_stage));
        ++template_cursor;
        write_sprite_byte(bus.read(static_cast<std::uint16_t>(
            0x99AA + template_cursor)));
        ++template_cursor;
        write_sprite_byte(0x20);
        const std::uint8_t x = bus.read(static_cast<std::uint16_t>(
            0x99AA + template_cursor));
        write_sprite_byte(static_cast<std::uint8_t>(x + state_.bank_four_scene));
        ++template_cursor;
    } while (template_cursor < state_.cutscene_template_limit);

    // $968B-$96AD: the pose's angle chooses one of sixteen vertical offsets.
    const std::uint8_t pose = state_.cutscene_pose;
    std::uint8_t offset = static_cast<std::uint8_t>((pose & 0x3C) >> 2);
    if ((pose & 0x40) != 0)
        offset = static_cast<std::uint8_t>((offset ^ 0x0F) + 1);
    std::uint8_t height = bus.read(static_cast<std::uint16_t>(0x975A + offset));
    if ((pose & 0x80) != 0)
        height = static_cast<std::uint8_t>(0 - height);
    const std::uint8_t base_y = static_cast<std::uint8_t>(height + 0x44);
    bus.write(0x0000, base_y);

    // Twenty-three packed $972C records supply Y/X nibbles and tile bytes.
    for (std::uint8_t record = 0; record < 0x2E; record += 2) {
        const std::uint8_t packed = bus.read(static_cast<std::uint16_t>(
            0x972C + record));
        write_sprite_byte(static_cast<std::uint8_t>(
            (packed & 0x30) + base_y));
        write_sprite_byte(bus.read(static_cast<std::uint16_t>(
            0x972D + record)));
        write_sprite_byte(1);
        write_sprite_byte(static_cast<std::uint8_t>((packed & 0x0F) << 3));
    }

    std::uint8_t x = (pose & 1) != 0 ? 0x30 : 0x08;
    bus.write(0x0001, x);
    for (unsigned sprite = 0; sprite < 5; ++sprite) {
        write_sprite_byte(base_y);
        write_sprite_byte(0xCE);
        write_sprite_byte(1);
        write_sprite_byte(x);
        x = static_cast<std::uint8_t>(x + 8);
        bus.write(0x0001, x);
    }

    std::uint8_t palette_index = static_cast<std::uint8_t>((pose >> 2) & 0x0F);
    if ((palette_index & 8) != 0)
        palette_index ^= 0x0F;
    state_.transition_palette[3] = bus.read(static_cast<std::uint16_t>(
        0x9724 + palette_index));
    bus.write(0x0143, state_.transition_palette[3]);
    ++state_.cutscene_pose;
    bus.write(ram::cutscene_pose, state_.cutscene_pose);
}

bool OpeningEngineManager::advance_state_2d(BootBus& bus,
                                            AudioSequenceManager& audio) {
    // $85BC increments the frame state, then tail-jumps to $9785. This
    // routine sets the title scene's mapper, nametable, palette and OAM.
    ++state_.frame_index;
    bus.write(ram::frame_index, state_.frame_index);
    bus.write(0x00FF, 0x30);
    set_ppu_mask(bus, 0x06);
    state_.mapper_control_shadow = 0x1D;
    state_.chr_bank_zero_shadow = 0x1A;
    state_.chr_bank_one_shadow = 0x0D;
    bus.write(0x00F8, state_.mapper_control_shadow);
    bus.write(0x00F9, state_.chr_bank_zero_shadow);
    bus.write(0x00FA, state_.chr_bank_one_shadow);
    write_mmc1_control(bus, state_.mapper_control_shadow);
    write_mmc1_chr_bank_zero(bus, state_.chr_bank_zero_shadow);
    write_mmc1_chr_bank_one(bus, state_.chr_bank_one_shadow);
    bus.read(0x2002);
    bus.write(0x2006, 0x20);
    bus.write(0x2006, 0);
    for (unsigned i = 0; i < 1024; ++i)
        bus.write(0x2007, 0xFF);
    for (int color = 31; color >= 0; --color) {
        state_.transition_palette[static_cast<unsigned>(color)] = 0x22;
        bus.write(static_cast<std::uint16_t>(0x0140 + color), 0x22);
    }
    hide_sprites_for_handoff(bus);
    if (!upload_scene_stream(bus, 0x97A9)) return false;
    state_.transition_palette[15] = 0x0F;
    bus.write(0x014F, 0x0F);
    for (int color = 7; color >= 0; --color) {
        const std::uint8_t value = bus.read(static_cast<std::uint16_t>(
            0x97D7 + color));
        state_.transition_palette[0x10 + static_cast<unsigned>(color)] = value;
        bus.write(static_cast<std::uint16_t>(0x0150 + color), value);
    }
    state_.countdown = 0x12;
    state_.bank_four_stage = 0xC0; // $0502 is reused as this scene's Y origin.
    state_.bank_four_scene = 0x28; // $0501 is reused as its X origin.
    state_.cutscene_pose = 0;
    bus.write(ram::countdown, state_.countdown);
    bus.write(0x0502, state_.bank_four_stage);
    bus.write(0x0501, state_.bank_four_scene);
    bus.write(ram::cutscene_pose, 0);
    draw_cutscene_pose(bus);
    audio.import_legacy_state(bus);
    audio.queue_command(bus, 0, 0); // $9681 finishes with X zero.
    return true;
}

void OpeningEngineManager::advance_state_2e(BootBus& bus,
                                            AudioSequenceManager& audio, std::uint8_t entry_cpu_x) {
    // $85C2: the last countdown tick advances the live state and queues $15.
    // $804F supplies the live table-index X, and this handler does not
    // change X before the $C22C sound queue tail.
    state_.countdown = static_cast<std::uint8_t>(state_.countdown - 1);
    bus.write(ram::countdown, state_.countdown);
    if (state_.countdown != 0)
        return;
    ++state_.frame_index;
    bus.write(ram::frame_index, state_.frame_index);
    audio.import_legacy_state(bus);
    audio.queue_command(bus, 0x15, entry_cpu_x);
}

void OpeningEngineManager::advance_state_2f(BootBus& bus) {
    // $85D0 redraws one pose between two CHR0 mappings. Its fixed delay
    // starts after the PPUSTATUS bit-six clear-then-hit wait (BVS/BVC).
    state_.chr_bank_zero_shadow = 0x1A;
    bus.write(0x00F9, state_.chr_bank_zero_shadow);
    write_mmc1_chr_bank_zero(bus, state_.chr_bank_zero_shadow);
    set_ppu_mask(bus, 0x1E);
    draw_cutscene_pose(bus);
    bus.wait_for_sprite_zero_hit();
    // LDX #4, LDY #1, then 1 + 3*256 DEY iterations. Branches stay on
    // the same page: 2+2 + 769*2 + (765*3+4*2) + 4*2 + (3*3+2).
    bus.elapse_cpu_cycles(3864);
    bus.present_background_band({0,SpriteRasterLayout::after_sprite_delay(state_.opening_oam[0],34),BackgroundSource::Scroll});
    state_.chr_bank_zero_shadow = 0x0F;
    bus.write(0x00F9, state_.chr_bank_zero_shadow);
    write_mmc1_chr_bank_zero(bus, state_.chr_bank_zero_shadow);
    if ((bus.read(0x010D) & 0x08) == 0)
        return;
    ++state_.frame_index;
    bus.write(ram::frame_index, state_.frame_index);
    set_ppu_mask(bus, static_cast<std::uint8_t>(bus.read(0x00FE) & 0xE7));
}

void OpeningEngineManager::advance_state_3a(BootBus& bus,
                                            AudioSequenceManager& audio, std::uint8_t entry_cpu_x) {
    // $84CA: only a newly pressed A button advances this cutscene gate.
    if ((bus.read(0x010D) & 1) == 0)
        return;
    bus.gameplay_event(GameplayEvent::Projectile);
    ++state_.frame_index;
    bus.write(ram::frame_index, state_.frame_index);
    audio.import_legacy_state(bus);
    audio.queue_command(bus, 0x0F, entry_cpu_x); // Preserve the dispatcher's entry X.
}

void OpeningEngineManager::advance_state_39(BootBus& bus) {
    // $84B0 -> $9974: compose 44 four-byte OAM records from the ROM's
    // three-byte template, offset by the scene's Y/X origins.
    state_.cutscene_template_limit = 0x84;
    bus.write(ram::cutscene_template_limit, state_.cutscene_template_limit);
    hide_sprites_for_handoff(bus);
    for (std::uint16_t source = 0, target = 0;
         source < state_.cutscene_template_limit; source += 3, target += 4) {
        const std::uint8_t y = static_cast<std::uint8_t>(
            bus.read(static_cast<std::uint16_t>(0x99AA + source)) +
            state_.bank_four_stage);
        const std::uint8_t tile = bus.read(static_cast<std::uint16_t>(
            0x99AB + source));
        const std::uint8_t x = static_cast<std::uint8_t>(
            bus.read(static_cast<std::uint16_t>(0x99AC + source)) +
            state_.bank_four_scene);
        state_.opening_oam[target] = y;
        state_.opening_oam[target + 1] = tile;
        state_.opening_oam[target + 2] = 0x20;
        state_.opening_oam[target + 3] = x;
        bus.write(static_cast<std::uint16_t>(0x0200 + target), y);
        bus.write(static_cast<std::uint16_t>(0x0201 + target), tile);
        bus.write(static_cast<std::uint16_t>(0x0202 + target), 0x20);
        bus.write(static_cast<std::uint16_t>(0x0203 + target), x);
    }

    // $9438: a zero entropy tick is skipped. $C2A3 increments the shared
    // 32-byte random cursor; its CMP leaves carry set except on wrap. That
    // carry participates in the following ADC before direction bits shift.
    state_.cutscene_random_tick = static_cast<std::uint8_t>(
        state_.cutscene_random_tick + 1);
    bus.write(ram::cutscene_random_tick, state_.cutscene_random_tick);
    if (state_.cutscene_random_tick == 0) {
        state_.cutscene_random_tick = 1;
        bus.write(ram::cutscene_random_tick, 1);
    }
    state_.random_index = static_cast<std::uint8_t>(state_.random_index + 1);
    bus.write(ram::random_index, state_.random_index);
    const bool random_wrapped = state_.random_index > 0x1F;
    if (random_wrapped) {
        state_.random_index = 0;
        bus.write(ram::random_index, 0);
    }
    const std::uint8_t random = bus.read(static_cast<std::uint16_t>(
        0xC2B9 + state_.random_index));
    const std::uint8_t directions = static_cast<std::uint8_t>(
        ((static_cast<std::uint8_t>(random + state_.cutscene_random_tick +
                                    (random_wrapped ? 0 : 1))) & 0xF0) |
        bus.read(0x010B));
    std::uint8_t x = state_.bank_four_stage;
    if ((directions & 0x80) != 0) {
        --state_.bank_four_scene;
        bus.write(0x0501, state_.bank_four_scene);
    }
    if ((directions & 0x40) != 0) {
        ++state_.bank_four_scene;
        bus.write(0x0501, state_.bank_four_scene);
    }
    if ((directions & 0x20) != 0 && x >= 0x48)
        --x;
    if ((directions & 0x10) != 0 && x != 0xFF)
        ++x;
    state_.bank_four_stage = x;
    bus.write(0x0502, state_.bank_four_stage);

    if ((bus.read(0x010D) & 2) != 0 &&
        x >= 0x6C && x < 0x74 &&
        state_.bank_four_scene >= 0x70 && state_.bank_four_scene < 0x78) {
        state_.countdown = 2;
        bus.write(ram::countdown, state_.countdown);
        hide_sprites_for_handoff(bus); // $9488 jumps to $8971.
    }
    if (state_.countdown == 0)
        return;
    ++state_.frame_index;
    bus.write(ram::frame_index, state_.frame_index);
    const std::uint8_t cursor = draw_script_sprites(bus, 0, 0);
    draw_script_sprites(bus, 1, cursor);
}

std::uint8_t OpeningEngineManager::draw_script_sprites(
    BootBus& bus, std::uint8_t list, std::uint8_t oam_cursor) {
    // $9895: the sixteen-word pointer table at $98D5 selects pairs of
    // packed position/tile bytes. A zero position ends each list.
    const std::uint8_t table_offset = static_cast<std::uint8_t>(list << 1);
    const std::uint8_t low = bus.read(static_cast<std::uint16_t>(
        0x98D5 + table_offset));
    const std::uint8_t high = bus.read(static_cast<std::uint16_t>(
        0x98D6 + table_offset));
    bus.write(0x0000, low);
    bus.write(0x0001, high);
    const std::uint16_t records = static_cast<std::uint16_t>((high << 8) | low);
    std::uint8_t cursor = 0;
    for (unsigned sprite = 0; sprite < 64; ++sprite) {
        const std::uint8_t packed = bus.read(static_cast<std::uint16_t>(
            records + cursor));
        if (packed == 0)
            break;
        const std::uint8_t detail = bus.read(static_cast<std::uint16_t>(
            records + static_cast<std::uint8_t>(cursor + 1)));
        const std::uint8_t y = static_cast<std::uint8_t>(
            ((packed & 0xF0) >> 1) + 0x57);
        const std::uint8_t x = static_cast<std::uint8_t>(
            ((packed & 0x0F) << 2) + 0x60);
        const std::uint8_t tile = static_cast<std::uint8_t>(
            ((detail & 0xFC) >> 1) | 0x80);
        const std::uint8_t attributes = static_cast<std::uint8_t>(
            (detail & 3) | 0x20);
        const unsigned index = oam_cursor;
        state_.opening_oam[index] = y;
        state_.opening_oam[index + 3] = x;
        state_.opening_oam[index + 1] = tile;
        state_.opening_oam[index + 2] = attributes;
        bus.write(static_cast<std::uint16_t>(0x0200 + index), y);
        bus.write(static_cast<std::uint16_t>(0x0203 + index), x);
        bus.write(static_cast<std::uint16_t>(0x0201 + index), tile);
        bus.write(static_cast<std::uint16_t>(0x0202 + index), attributes);
        cursor = static_cast<std::uint8_t>(cursor + 2);
        oam_cursor = static_cast<std::uint8_t>(oam_cursor + 4);
        if (oam_cursor == 0)
            break;
    }
    return oam_cursor;
}

void OpeningEngineManager::advance_state_3b(BootBus& bus,
                                            AudioSequenceManager& audio) {
    // $84DA/$986D: erase OAM, draw the common list, then choose one of
    // four follow-up lists from the upper bits of $0505.
    hide_sprites_for_handoff(bus);
    const std::uint8_t cursor = draw_script_sprites(bus, 0, 0);
    std::uint8_t list = static_cast<std::uint8_t>(
        state_.cutscene_script_tick >> 3);
    if (list == 0)
        list = 1;
    if (list >= 4)
        list = 4;
    draw_script_sprites(bus, list, cursor);
    state_.cutscene_script_tick = static_cast<std::uint8_t>(
        state_.cutscene_script_tick + 1);
    if ((state_.cutscene_script_tick & 0x80) != 0)
        state_.cutscene_script_tick = 0;
    bus.write(ram::cutscene_script_tick, state_.cutscene_script_tick);
    if (state_.cutscene_script_tick != 0)
        return;
    ++state_.frame_index;
    state_.countdown = 0x5A;
    bus.write(ram::frame_index, state_.frame_index);
    bus.write(ram::countdown, state_.countdown);
    clear_transition_palette(bus);
    audio.import_legacy_state(bus);
    audio.queue_command(bus, 0, 0xFF); // The later $895B palette clear leaves X=$FF.
}

void OpeningEngineManager::advance_state_3c(BootBus& bus) {
    // $84F3 hands pending room three to phase zero when the scene pause
    // expires. It changes the PRG shadow but does not write the mapper.
    state_.countdown = static_cast<std::uint8_t>(state_.countdown - 1);
    bus.write(ram::countdown, state_.countdown);
    if (state_.countdown != 0)
        return;
    state_.prg_bank_shadow = 0;
    state_.handoff_palette_hold = 0;
    state_.gameplay_phase = 0;
    state_.pending_scene[0] = 1;
    state_.scene_handoff_marker = 1;
    state_.pending_scene[1] = 3;
    state_.pending_scene[2] = 0x70;
    state_.pending_scene[3] = 0xAA;
    bus.write(ram::prg_bank_shadow, 0);
    bus.write(ram::handoff_palette_hold, 0);
    bus.write(ram::gameplay_phase, 0);
    bus.write(ram::pending_scene, 1);
    bus.write(ram::scene_handoff_marker, 1);
    bus.write(ram::pending_scene + 1, 3);
    bus.write(ram::pending_scene + 2, 0x70);
    bus.write(ram::pending_scene + 3, 0xAA);
}

void OpeningEngineManager::restart_script_wait(BootBus& bus,
    AudioSequenceManager& audio, std::uint8_t cpu_x) {
    // $8526-$8534: the 16-bit work timer is written low byte first.
    state_.work_low = 0x72;
    state_.work_high = 4;
    bus.write(ram::work_low, state_.work_low);
    bus.write(ram::work_high, state_.work_high);
    audio.import_legacy_state(bus);
    audio.queue_command(bus, 0x1E, cpu_x);
}

bool OpeningEngineManager::advance_state_46(BootBus& bus) {
    // $8513 calls the same $849F entry used by state $37, then clears OAM
    // and draws sprite list five through $8971/$9895.
    ++state_.frame_index;
    bus.write(ram::frame_index, state_.frame_index);
    if (!initialize_alternate_scripted_scene(bus)) return false;
    hide_sprites_for_handoff(bus);
    draw_script_sprites(bus, 5, 0);
    return true;
}

bool OpeningEngineManager::initialize_alternate_scripted_scene(BootBus& bus) {
    // $849F/$948C: overlay two filled nametables, then copy 32 colors.
    bus.write(0x00FF, 0x30);
    set_ppu_mask(bus, 0x06);
    state_.mapper_control_shadow = 0x1E;
    state_.chr_bank_zero_shadow = 0x0F;
    state_.chr_bank_one_shadow = 0x0D;
    bus.write(0x00F8, state_.mapper_control_shadow);
    bus.write(0x00F9, state_.chr_bank_zero_shadow);
    bus.write(0x00FA, state_.chr_bank_one_shadow);
    write_mmc1_control(bus, state_.mapper_control_shadow);
    write_mmc1_chr_bank_zero(bus, state_.chr_bank_zero_shadow);
    write_mmc1_chr_bank_one(bus, state_.chr_bank_one_shadow);
    for (const std::uint8_t high : {std::uint8_t{0x20},
                                    std::uint8_t{0x2C}}) {
        bus.read(0x2002);
        bus.write(0x2006, high);
        bus.write(0x2006, 0);
        for (unsigned i = 0; i < 1024; ++i)
            bus.write(0x2007, high == 0x20 ? 0xFE : 0xFF);
    }
    if (!upload_scene_stream(bus, 0x94AF)) return false;
    for (int color = 31; color >= 0; --color) {
        state_.transition_palette[static_cast<unsigned>(color)] =
            bus.read(static_cast<std::uint16_t>(0x94C7 + color));
        bus.write(static_cast<std::uint16_t>(0x0140 + color),
                  state_.transition_palette[static_cast<unsigned>(color)]);
    }
    state_.bank_four_scene = 0;
    state_.bank_four_stage = 0xD0;
    bus.write(0x0501, state_.bank_four_scene);
    bus.write(0x0502, state_.bank_four_stage);
    return true;
}

void OpeningEngineManager::advance_state_38(BootBus& bus,
                                             AudioSequenceManager& audio, std::uint8_t entry_cpu_x) {
    // $84A5/$8183: enable rendering in the shadow only and queue cue $15.
    ++state_.frame_index;
    bus.write(ram::frame_index, state_.frame_index);
    bus.write(0x00FE, static_cast<std::uint8_t>(bus.read(0x00FE) | 0x18));
    audio.import_legacy_state(bus);
    audio.queue_command(bus, 0x15, entry_cpu_x); // Preserve entry X.
}

void OpeningEngineManager::advance_state_47(BootBus& bus,
    AudioSequenceManager& audio, std::uint8_t entry_cpu_x) {
    // $8520: enable the rendering bits in the PPU mask shadow, then start
    // the shared wait. $8183 does not touch the live PPUMASK register.
    ++state_.frame_index;
    bus.write(ram::frame_index, state_.frame_index);
    bus.write(0x00FE, static_cast<std::uint8_t>(bus.read(0x00FE) | 0x18));
    restart_script_wait(bus, audio, entry_cpu_x); // Preserve entry X.
}

void OpeningEngineManager::advance_state_48(BootBus& bus,
    AudioSequenceManager& audio, std::uint8_t entry_cpu_x) {
    // $8535: B starts the next sprite list. Otherwise a spent work timer
    // restarts the same sound and wait without changing the frame state.
    if ((bus.read(0x010D) & 2) == 0) {
        if ((state_.work_low | state_.work_high) == 0)
            restart_script_wait(bus, audio, entry_cpu_x);
        return;
    }
    ++state_.frame_index;
    bus.write(ram::frame_index, state_.frame_index);
    const std::uint8_t oam_cursor = draw_script_sprites(bus, 6, 0);
    audio.import_legacy_state(bus);
    audio.queue_command(bus, 0x1D, oam_cursor);
}

void OpeningEngineManager::advance_state_49(BootBus& bus,
    AudioSequenceManager& audio, std::uint8_t entry_cpu_x) {
    // $976B: four ticks per entry of an eight-color ROM palette cycle.
    ++state_.script_palette_tick;
    bus.write(ram::script_palette_tick, state_.script_palette_tick);
    const std::uint8_t color_index = static_cast<std::uint8_t>(
        (state_.script_palette_tick >> 2) & 7);
    state_.transition_palette[0x19] = bus.read(static_cast<std::uint16_t>(
        0x977D + color_index));
    bus.write(0x0159, state_.transition_palette[0x19]);
    if ((bus.read(0x010D) & 1) != 0) {
        ++state_.frame_index;
        bus.write(ram::frame_index, state_.frame_index);
        audio.import_legacy_state(bus);
        audio.queue_command(bus, 0x0F, entry_cpu_x);
    } else if ((state_.work_low | state_.work_high) == 0) {
        restart_script_wait(bus, audio, entry_cpu_x);
    }
}

void OpeningEngineManager::advance_state_4a(BootBus& bus,
    AudioSequenceManager& audio) {
    // $8566/$9848: reuse the bank-five formation writer, then replace its
    // upper OAM slots with script list six or seven. The formation stage
    // remains the typed owner of $052E, including its $0F->0 completion.
    state_.scene_origin_x = 0x58;
    state_.scene_origin_y = 0x58;
    bus.write(ram::scene_origin_x, state_.scene_origin_x);
    bus.write(ram::scene_origin_y, state_.scene_origin_y);
    hide_sprites_for_handoff(bus);
    advance_scene_formation_records(bus, audio);
    for (unsigned offset = 0xC0; offset < 0x100; ++offset) {
        state_.opening_oam[offset] = 0xF0;
        bus.write(static_cast<std::uint16_t>(0x0200 + offset), 0xF0);
    }
    const std::uint8_t script_list = state_.scene_formation_stage < 6 ? 6 : 7;
    const auto oam_cursor = draw_script_sprites(bus, script_list, 0xC0);
    if (state_.scene_formation_stage != 0) {
        // $856C rejoins $854B after the renderer; X is its returned OAM
        // cursor when the expired work timer queues the next command.
        if ((state_.work_low | state_.work_high) == 0)
            restart_script_wait(bus, audio, oam_cursor);
        return;
    }

    // $856E: completion discards the just-drawn formation and presents
    // list seven alone while entering the $3C-frame pause.
    ++state_.frame_index;
    state_.countdown = 0x3C;
    bus.write(ram::frame_index, state_.frame_index);
    bus.write(ram::countdown, state_.countdown);
    hide_sprites_for_handoff(bus);
    draw_script_sprites(bus, 7, 0);
}

void OpeningEngineManager::advance_state_4b(BootBus& bus,
    AudioSequenceManager& audio, std::uint8_t entry_cpu_x) {
    // $857E: the last tick blanks the palette and OAM for the next pause.
    state_.countdown = static_cast<std::uint8_t>(state_.countdown - 1);
    bus.write(ram::countdown, state_.countdown);
    if (state_.countdown != 0) {
        // BNE $854B rejoins the work-timer check in state $48.
        if ((state_.work_low | state_.work_high) == 0)
            restart_script_wait(bus, audio, entry_cpu_x);
        return;
    }
    ++state_.frame_index;
    state_.countdown = 0xF0;
    bus.write(ram::frame_index, state_.frame_index);
    bus.write(ram::countdown, state_.countdown);
    clear_transition_palette(bus);
    hide_sprites_for_handoff(bus);
}

void OpeningEngineManager::advance_state_4c(BootBus& bus,
    AudioSequenceManager& audio, std::uint8_t entry_cpu_x) {
    // $8591: switch to the two-pass wait and set the palette control byte.
    state_.countdown = static_cast<std::uint8_t>(state_.countdown - 1);
    bus.write(ram::countdown, state_.countdown);
    if (state_.countdown != 0) {
        if ((state_.work_low | state_.work_high) == 0)
            restart_script_wait(bus, audio, entry_cpu_x);
        return;
    }
    ++state_.frame_index;
    state_.countdown = 2;
    state_.transition_palette[15] = 0x20;
    bus.write(ram::frame_index, state_.frame_index);
    bus.write(ram::countdown, state_.countdown);
    bus.write(0x00FF, 0x33);
    bus.write(0x014F, state_.transition_palette[15]);
}

void OpeningEngineManager::advance_state_4d(BootBus& bus,
    AudioSequenceManager& audio, std::uint8_t entry_cpu_x) {
    // $85A8: each expired work timer consumes one countdown pass. The
    // first pass restarts the $0472 wait; the second advances the live state.
    if ((state_.work_low | state_.work_high) != 0)
        return;
    state_.countdown = static_cast<std::uint8_t>(state_.countdown - 1);
    bus.write(ram::countdown, state_.countdown);
    if (state_.countdown == 0) {
        ++state_.frame_index;
        bus.write(ram::frame_index, state_.frame_index);
        return;
    }
    restart_script_wait(bus, audio, entry_cpu_x); // $8526 inherits entry X.
}

void OpeningEngineManager::advance_state_4f(BootBus& bus) {
    // $860E: reveal the tableau after $78 ticks, then wait another $78.
    state_.countdown = static_cast<std::uint8_t>(state_.countdown - 1);
    bus.write(ram::countdown, state_.countdown);
    if (state_.countdown != 0)
        return;
    ++state_.frame_index;
    bus.write(ram::frame_index, state_.frame_index);
    bus.write(0x00FE, static_cast<std::uint8_t>(bus.read(0x00FE) | 0x18));
    state_.countdown = 0x78;
    bus.write(ram::countdown, state_.countdown);
}

void OpeningEngineManager::advance_state_50(BootBus& bus) {
    // $861F: the second delay has no display or mapper side effects.
    state_.countdown = static_cast<std::uint8_t>(state_.countdown - 1);
    bus.write(ram::countdown, state_.countdown);
    if (state_.countdown != 0)
        return;
    ++state_.frame_index;
    state_.countdown = 0x78;
    bus.write(ram::frame_index, state_.frame_index);
    bus.write(ram::countdown, state_.countdown);
}

void OpeningEngineManager::advance_state_51(BootBus& bus) {
    // $862D: on the last tick switch CHR0 to $10 and reset the next
    // tableau's substate. $814C blanks rendering on every call.
    state_.countdown = static_cast<std::uint8_t>(state_.countdown - 1);
    bus.write(ram::countdown, state_.countdown);
    if (state_.countdown == 0) {
        ++state_.frame_index;
        bus.write(ram::frame_index, state_.frame_index);
        state_.mapper_control_shadow = 0x1C;
        state_.chr_bank_zero_shadow = 0x10;
        state_.chr_bank_one_shadow = 0x0D;
        bus.write(0x00F8, state_.mapper_control_shadow);
        bus.write(0x00F9, state_.chr_bank_zero_shadow);
        bus.write(0x00FA, state_.chr_bank_one_shadow);
        write_mmc1_control(bus, state_.mapper_control_shadow);
        write_mmc1_chr_bank_zero(bus, state_.chr_bank_zero_shadow);
        write_mmc1_chr_bank_one(bus, state_.chr_bank_one_shadow);
        state_.tableau_step = 0;
        bus.write(ram::tableau_step, state_.tableau_step);
    }
    set_ppu_mask(bus, static_cast<std::uint8_t>(bus.read(0x00FE) & 0xE7));
}

bool OpeningEngineManager::advance_state_52(BootBus& bus) {
    // $8646/$9A2E: a tableau record selects the room palette, two PPU
    // packets, sprite template masks, and the next CHR0 bank. $0512 is the
    // record index; $9CB8's negative terminator ends the tableau sequence.
    ++state_.frame_index;
    bus.write(ram::frame_index, state_.frame_index);
    set_ppu_mask(bus, static_cast<std::uint8_t>(bus.read(0x00FE) & 0xE7));
    clear_transition_palette(bus);
    hide_sprites_for_handoff(bus);
    for (int i = 7; i >= 0; --i) {
        state_.ppu_upload_stub[static_cast<unsigned>(i)] = bus.read(
            static_cast<std::uint16_t>(0x8FD6 + i));
        bus.write(static_cast<std::uint16_t>(0x051E + i),
                  state_.ppu_upload_stub[static_cast<unsigned>(i)]);
    }
    bus.read(0x2002);
    bus.write(0x2006, 0x20);
    bus.write(0x2006, 0);
    for (unsigned i = 0; i < 1024; ++i)
        bus.write(0x2007, 0xFF);

    const std::uint8_t room_id = bus.read(static_cast<std::uint16_t>(
        0x9CB8 + state_.tableau_step));
    if ((room_id & 0x80) != 0) {
        state_.tableau_step = 0;
        bus.write(ram::tableau_step, 0);
        return true;
    }
    bus.write(0x0017, room_id);
    // $C4EB is the same fixed-bank room palette loader used in gameplay.
    RoomManager palette_room;
    RoomState palette_room_state{};
    palette_room_state.active_room = room_id;
    palette_room.restore(palette_room_state);
    palette_room.load_palette(bus);
    for (unsigned color = 0; color < 16; ++color)
        state_.transition_palette[16 + color] = bus.read(
            static_cast<std::uint16_t>(0x0150 + color));
    for (int color = 15; color >= 0; --color) {
        state_.transition_palette[static_cast<unsigned>(color)] = 0x0F;
        bus.write(static_cast<std::uint16_t>(0x0140 + color), 0x0F);
    }
    state_.transition_palette[15] = 0x20;
    bus.write(0x014F, 0x20);
    if (!upload_scene_stream(bus, 0x9A62)) return false;

    const std::uint16_t index = static_cast<std::uint16_t>(
        state_.tableau_step * 2);
    state_.ppu_upload_stub[3] = bus.read(static_cast<std::uint16_t>(0x9AFB + index));
    state_.ppu_upload_stub[4] = bus.read(static_cast<std::uint16_t>(0x9AFC + index));
    bus.write(0x0521, state_.ppu_upload_stub[3]);
    bus.write(0x0522, state_.ppu_upload_stub[4]);
    if (!upload_scene_stream(bus, 0x0521)) return false;
    restore_ppu_scroll(bus); // Copied $051E tail-jumps to $C196.

    const std::uint8_t low = bus.read(static_cast<std::uint16_t>(0x9CF2 + index));
    const std::uint8_t high = bus.read(static_cast<std::uint16_t>(0x9CF3 + index));
    bus.write(0x0001, high);
    bus.write(0x0000, low); // $9A80 stores the high mask before $9A85's low mask.
    auto write_oam = [&](unsigned offset, std::uint8_t value) {
        state_.opening_oam[offset] = value;
        bus.write(static_cast<std::uint16_t>(0x0200 + offset), value);
    };
    if (low != 0) {
        const std::uint8_t left_x = (low & 1) != 0 ? 0x35 : 0x38;
        const std::uint8_t right_x = (low & 1) != 0 ? 0x44 : 0x40;
        bus.write(0x0002, left_x);
        bus.write(0x0003, right_x);
        const std::uint8_t tile_mask = static_cast<std::uint8_t>(low & 0xFE);
        bus.write(0x0000, tile_mask);
        for (int offset = 11; offset >= 0; --offset)
            write_oam(static_cast<unsigned>(offset), bus.read(
                static_cast<std::uint16_t>(0x9CC6 + offset)));
        write_oam(3, left_x);
        write_oam(7, right_x);
        for (unsigned offset = 1; offset <= 9; offset += 4)
            write_oam(offset, static_cast<std::uint8_t>(
                state_.opening_oam[offset] | tile_mask));
    }
    for (int offset = 31; offset >= 0; --offset)
        write_oam(static_cast<unsigned>(0x10 + offset), bus.read(
            static_cast<std::uint16_t>(0x9CD2 + offset)));
    const std::uint8_t second_mask = static_cast<std::uint8_t>(high & 0xF0);
    bus.write(0x0000, second_mask);
    for (unsigned offset = 0x11; offset <= 0x2D; offset += 4)
        write_oam(offset, static_cast<std::uint8_t>(
            state_.opening_oam[offset] | second_mask));

    ++state_.tableau_step;
    state_.countdown = 0x3C;
    bus.write(ram::tableau_step, state_.tableau_step);
    bus.write(ram::countdown, state_.countdown);
    state_.chr_bank_zero_shadow = static_cast<std::uint8_t>((high & 7) | 0x10);
    bus.write(0x00F9, state_.chr_bank_zero_shadow);
    write_mmc1_chr_bank_zero(bus, state_.chr_bank_zero_shadow);
    return true;
}

void OpeningEngineManager::advance_state_53(BootBus& bus) {
    // $864C: a zero tableau step skips this wait. Other steps use $0526;
    // the last tick enables rendering in the shadow before advancing.
    if (state_.tableau_step != 0) {
        state_.countdown = static_cast<std::uint8_t>(state_.countdown - 1);
        bus.write(ram::countdown, state_.countdown);
        if (state_.countdown != 0)
            return;
        bus.write(0x00FE, static_cast<std::uint8_t>(bus.read(0x00FE) | 0x18));
    }
    ++state_.frame_index;
    bus.write(ram::frame_index, state_.frame_index);
}

void OpeningEngineManager::advance_state_54(BootBus& bus) {
    // $865D: an unfinished tableau waits, then rewinds two frame states to
    // $52. Once $0512 clears, advance to the next scripted scene instead.
    if (state_.tableau_step == 0) {
        ++state_.frame_index;
        bus.write(ram::frame_index, state_.frame_index);
        return;
    }
    state_.countdown = static_cast<std::uint8_t>(state_.countdown - 1);
    bus.write(ram::countdown, state_.countdown);
    if (state_.countdown != 0)
        return;
    state_.frame_index = static_cast<std::uint8_t>(state_.frame_index - 1);
    bus.write(ram::frame_index, state_.frame_index);
    state_.frame_index = static_cast<std::uint8_t>(state_.frame_index - 1);
    bus.write(ram::frame_index, state_.frame_index);
}

bool OpeningEngineManager::advance_state_55(BootBus& bus) {
    // $8672 -> $9D88: clear the previous tableau, draw the next inline
    // PPU program, and reset the PPU shadows through $90B9.
    ++state_.frame_index;
    bus.write(ram::frame_index, state_.frame_index);
    set_ppu_mask(bus, static_cast<std::uint8_t>(bus.read(0x00FE) & 0xE7));
    state_.mapper_control_shadow = 0x1C;
    state_.chr_bank_zero_shadow = 0x1F;
    state_.chr_bank_one_shadow = 0x0D;
    bus.write(0x00F8, state_.mapper_control_shadow);
    bus.write(0x00F9, state_.chr_bank_zero_shadow);
    bus.write(0x00FA, state_.chr_bank_one_shadow);
    write_mmc1_control(bus, state_.mapper_control_shadow);
    write_mmc1_chr_bank_zero(bus, state_.chr_bank_zero_shadow);
    write_mmc1_chr_bank_one(bus, state_.chr_bank_one_shadow);
    clear_transition_palette(bus);
    hide_sprites_for_handoff(bus);
    bus.read(0x2002);
    bus.write(0x2006, 0x20);
    bus.write(0x2006, 0);
    for (unsigned i = 0; i < 1024; ++i)
        bus.write(0x2007, 0xFF);
    if (!upload_scene_stream(bus, 0x9DA4)) return false;
    state_.transition_palette[15] = 0x20;
    bus.write(0x014F, state_.transition_palette[15]);
    bus.write(0x00FF, 0x30);
    bus.write(0x00FE, 0x06);
    bus.write(0x00FD, 0);
    bus.write(0x00FC, 0);
    return true;
}

void OpeningEngineManager::advance_state_56(BootBus& bus) {
    // $8678: the $0507 marker decides whether the next pause is armed.
    state_.countdown = static_cast<std::uint8_t>(state_.countdown - 1);
    bus.write(ram::countdown, state_.countdown);
    if (state_.countdown != 0)
        return;
    if (state_.scene_handoff_marker != 0) {
        bus.write(0x00FE, static_cast<std::uint8_t>(bus.read(0x00FE) | 0x18));
        state_.countdown = 0x78;
        bus.write(ram::countdown, state_.countdown);
    }
    ++state_.frame_index;
    bus.write(ram::frame_index, state_.frame_index);
}

void OpeningEngineManager::advance_state_57(BootBus& bus) {
    // $868E: with no marker, skip the pause. Otherwise advance only when
    // the wrapped eight-bit countdown reaches zero.
    if (state_.scene_handoff_marker != 0) {
        state_.countdown = static_cast<std::uint8_t>(state_.countdown - 1);
        bus.write(ram::countdown, state_.countdown);
        if (state_.countdown != 0)
            return;
    }
    ++state_.frame_index;
    bus.write(ram::frame_index, state_.frame_index);
}

void OpeningEngineManager::advance_state_58(BootBus& bus) {
    // $869C increments the index and jumps into the same $903F display
    // initializer used by state $20, without changing the section byte.
    ++state_.frame_index;
    bus.write(ram::frame_index, state_.frame_index);
    initialize_bank_one_scroll_scene(bus);
}

void OpeningEngineManager::advance_state_59(BootBus& bus) {
    // $86A2 arms the bank-one scroll program only for a marked scene.
    if (state_.scene_handoff_marker != 0) {
        state_.scene_stream_selector = 1;
        state_.scene_scroll_delay = 0x3C;
        bus.write(ram::scene_stream_selector, state_.scene_stream_selector);
        bus.write(ram::scene_scroll_delay, state_.scene_scroll_delay);
        copy_scene_scroll_stub(bus);
        bus.write(0x00FE, static_cast<std::uint8_t>(bus.read(0x00FE) | 0x18));
    }
    ++state_.frame_index;
    bus.write(ram::frame_index, state_.frame_index);
}

void OpeningEngineManager::advance_state_5a(BootBus& bus) {
    // $86BB calls the $0513 RAM program while a marked scene is active.
    // State $22 runs that same mapped program and tests its delay afterward.
    if (state_.scene_handoff_marker != 0) {
        advance_state_22(bus);
        return;
    }
    ++state_.frame_index;
    bus.write(ram::frame_index, state_.frame_index);
}

bool OpeningEngineManager::advance_state_5b(BootBus& bus) {
    // $86CC -> $9D0C: set both 4 KiB CHR banks to $14, clear palette and
    // OAM, fill nametable $2000, then upload the inline stream at $9D2D.
    // State $68 points to this same handler. $9D2A jumps to $90B9, which
    // resets PPU shadows without writing the live hardware registers.
    ++state_.frame_index;
    bus.write(ram::frame_index, state_.frame_index);
    set_ppu_mask(bus, static_cast<std::uint8_t>(bus.read(0x00FE) & 0xE7));
    state_.mapper_control_shadow = 0x1C;
    state_.chr_bank_zero_shadow = 0x14;
    state_.chr_bank_one_shadow = 0x14;
    bus.write(0x00F8, state_.mapper_control_shadow);
    bus.write(0x00F9, state_.chr_bank_zero_shadow);
    bus.write(0x00FA, state_.chr_bank_one_shadow);
    write_mmc1_control(bus, state_.mapper_control_shadow);
    write_mmc1_chr_bank_zero(bus, state_.chr_bank_zero_shadow);
    write_mmc1_chr_bank_one(bus, state_.chr_bank_one_shadow);
    clear_transition_palette(bus);
    hide_sprites_for_handoff(bus);
    bus.read(0x2002);
    bus.write(0x2006, 0x20);
    bus.write(0x2006, 0);
    for (unsigned tile = 0; tile < 1024; ++tile)
        bus.write(0x2007, 0xFF);
    if (!upload_scene_stream(bus, 0x9D28)) return false; // Inline pointer to $9D2D.
    bus.write(0x00FF, 0x30);
    bus.write(0x00FE, 0x06);
    bus.write(0x00FD, 0);
    bus.write(0x00FC, 0);
    return true;
}

void OpeningEngineManager::advance_state_5c(BootBus& bus) {
    // $86D2: start palette transition kind one; $8183 updates only the
    // PPUMASK shadow. State $69 shares this exact ROM handler.
    ++state_.frame_index;
    state_.transition_kind = 1;
    bus.write(ram::frame_index, state_.frame_index);
    bus.write(ram::transition_kind, state_.transition_kind);
    bus.write(0x00FE, static_cast<std::uint8_t>(bus.read(0x00FE) | 0x18));
}

void OpeningEngineManager::advance_state_5d(BootBus& bus,
    AudioSequenceManager& audio) {
    // $86DD: advance $8AE1 and leave this state once the wait clears.
    // State $6A points to the same entry.
    advance_palette_wait_state(bus, 0, false, audio);
}

void OpeningEngineManager::advance_late_title_state(BootBus& bus) {
    // Compatibility helper for callers selecting one of the original states.
    switch (static_cast<std::uint8_t>(state_.frame_index&0x7F)) {
    case 0x5E: advance_late_title_state(bus,OpeningFrameHandler::Idle); return;
    case 0x60: advance_late_title_state(bus,OpeningFrameHandler::WaitTitleCountdown); return;
    case 0x61: advance_late_title_state(bus,OpeningFrameHandler::WaitTitleWork); return;
    case 0x62: advance_late_title_state(bus,OpeningFrameHandler::HideTitleA); return;
    case 0x63: advance_late_title_state(bus,OpeningFrameHandler::AdvanceTitleA); return;
    case 0x64: advance_late_title_state(bus,OpeningFrameHandler::AdvanceTitleB); return;
    case 0x65: advance_late_title_state(bus,OpeningFrameHandler::HideTitleB); return;
    case 0x66: advance_late_title_state(bus,OpeningFrameHandler::AdvanceTitleC); return;
    case 0x67: advance_late_title_state(bus,OpeningFrameHandler::ReturnToOpening); return;
    default: return;
    }
}

void OpeningEngineManager::advance_late_title_state(BootBus& bus, OpeningFrameHandler handler) {
    // $86E9 is an intentional idle state. $86F5-$872A are tiny handlers
    // in the bank-five dispatch table; the state byte stays typed here.
    // $804F ASL/TAX wraps in eight bits. Indices $80-$EB resolve to the
    // same handler pointers as $00-$6B; handlers still see the original
    // $0500 byte and retain its high bit until they write a new state.
    switch (handler) {
    case OpeningFrameHandler::Idle:
        return;
    case OpeningFrameHandler::WaitTitleCountdown:
        state_.countdown = static_cast<std::uint8_t>(state_.countdown - 1);
        bus.write(ram::countdown, state_.countdown);
        if (state_.countdown != 0)
            return;
        ++state_.frame_index;
        bus.write(ram::frame_index, state_.frame_index);
        // $8183 changes the PPUMASK shadow, not the hardware register.
        bus.write(0x00FE, static_cast<std::uint8_t>(bus.read(0x00FE) | 0x18));
        return;
    case OpeningFrameHandler::WaitTitleWork:
        if ((state_.work_low | state_.work_high) != 0)
            return;
        break;
    case OpeningFrameHandler::HideTitleA:
    case OpeningFrameHandler::HideTitleB:
        ++state_.frame_index;
        bus.write(ram::frame_index, state_.frame_index);
        // $814C writes the live mask and its shadow.
        set_ppu_mask(bus, static_cast<std::uint8_t>(bus.read(0x00FE) & 0xE7));
        return;
    case OpeningFrameHandler::AdvanceTitleA:
    case OpeningFrameHandler::AdvanceTitleB:
    case OpeningFrameHandler::AdvanceTitleC:
        break;
    case OpeningFrameHandler::ReturnToOpening:
        state_.frame_index = 0x25;
        bus.write(ram::frame_index, state_.frame_index);
        return;
    default:
        return;
    }
    ++state_.frame_index;
    bus.write(ram::frame_index, state_.frame_index);
}

void OpeningEngineManager::advance_state_0c(BootBus& bus,
                                             AudioSequenceManager& audio) {
    // $81EB/$8FED: the opening hands room $2E to the fixed-bank gameplay
    // setup while leaving bank five active for its RAM scene program.
    state_.frame_index = static_cast<std::uint8_t>(state_.frame_index + 1);
    state_.opening_section = 1;
    bus.write(ram::frame_index, state_.frame_index);
    bus.write(ram::opening_section, state_.opening_section);
    set_ppu_mask(bus, static_cast<std::uint8_t>(bus.read(0x00FE) & 0xE7));

    state_.mapper_control_shadow = 0x1F;
    state_.chr_bank_zero_shadow = 0x1A;
    state_.chr_bank_one_shadow = 0x08;
    bus.write(0x00F8, state_.mapper_control_shadow);
    bus.write(0x00F9, state_.chr_bank_zero_shadow);
    bus.write(0x00FA, state_.chr_bank_one_shadow);
    write_mmc1_control(bus, state_.mapper_control_shadow);
    write_mmc1_chr_bank_zero(bus, state_.chr_bank_zero_shadow);
    write_mmc1_chr_bank_one(bus, state_.chr_bank_one_shadow);

    state_.mode = 0x60;
    state_.gameplay_phase = 0;
    bus.write(ram::mode, state_.mode);
    bus.write(ram::gameplay_phase, state_.gameplay_phase);
    finish_scene_ram_program_handoff(bus, audio, 3);
}

void OpeningEngineManager::finish_scene_ram_program_handoff(
    BootBus& bus, AudioSequenceManager& audio,
    std::uint8_t setup_selector) {
    // Entry $9004 stores the caller's A in $0106. Ordinary $8FF4 enters
    // through $9002 (LDA #$03); an accidental $8AE1 pointer to $9004
    // instead arrives with A=$90 from the target word's high byte.
    state_.setup_selector = setup_selector;
    state_.pending_scene[0] = 1;
    state_.pending_scene[1] = 0x2E;
    state_.pending_scene[2] = 0;
    state_.pending_scene[3] = 0x64;
    bus.write(ram::setup_selector, state_.setup_selector);
    for (std::uint16_t i = 0; i < 4; ++i)
        bus.write(static_cast<std::uint16_t>(ram::pending_scene + i),
                  state_.pending_scene[i]);

    state_.scene_timer = 0x06B0;
    state_.scene_origin_y = 0x40;
    state_.scene_origin_x = 0xB0;
    state_.handoff_timer = 0xC8;
    bus.write(ram::scene_timer, 0xB0);
    bus.write(ram::scene_timer + 1, 0x06);
    bus.write(ram::scene_origin_y, state_.scene_origin_y);
    bus.write(ram::scene_origin_x, state_.scene_origin_x);
    bus.write(ram::handoff_timer, state_.handoff_timer);
    for (int i = 74; i >= 0; --i) {
        state_.scene_ram_program[static_cast<unsigned>(i)] = bus.read(
            static_cast<std::uint16_t>(0x8EEF + i));
        bus.write(static_cast<std::uint16_t>(0x0568 + i),
                  state_.scene_ram_program[static_cast<unsigned>(i)]);
    }
    // The descending copy leaves X=$FF when $903C tail-jumps to $C22C.
    audio.import_legacy_state(bus);
    audio.queue_command(bus, 0x15, 0xFF);
}

void OpeningEngineManager::advance_scene_formation(BootBus& bus) {
    // $8E22: hide the five preceding OAM slots, then place sixteen sprites
    // from the bank-five formation template relative to the scene origin.
    for (int offset = 0x13; offset >= 0; --offset) {
        state_.opening_oam[0x38 + static_cast<unsigned>(offset)] = 0xF0;
        bus.write(static_cast<std::uint16_t>(0x0238 + offset), 0xF0);
    }
    for (int offset = 0x3C; offset >= 0; offset -= 4) {
        const auto index = static_cast<unsigned>(0xC0 + offset);
        state_.opening_oam[index + 3] = static_cast<std::uint8_t>(
            bus.read(static_cast<std::uint16_t>(0x8EB2 + offset)) +
            state_.scene_origin_x);
        bus.write(static_cast<std::uint16_t>(0x0200 + index + 3),
                  state_.opening_oam[index + 3]);
        state_.opening_oam[index + 2] = bus.read(
            static_cast<std::uint16_t>(0x8EB1 + offset));
        bus.write(static_cast<std::uint16_t>(0x0200 + index + 2),
                  state_.opening_oam[index + 2]);
        state_.opening_oam[index + 1] = bus.read(
            static_cast<std::uint16_t>(0x8EB0 + offset));
        bus.write(static_cast<std::uint16_t>(0x0200 + index + 1),
                  state_.opening_oam[index + 1]);
        state_.opening_oam[index] = static_cast<std::uint8_t>(
            bus.read(static_cast<std::uint16_t>(0x8EAF + offset)) +
            state_.scene_origin_y);
        bus.write(static_cast<std::uint16_t>(0x0200 + index),
                  state_.opening_oam[index]);
    }
    state_.scene_animation_tick = static_cast<std::uint8_t>(
        state_.scene_animation_tick + 0x10);
    bus.write(ram::scene_animation_tick, state_.scene_animation_tick);
    for (int offset = 0x0C; offset >= 0; offset -= 4) {
        const auto index = static_cast<unsigned>(0xF3 + offset);
        state_.opening_oam[index] = static_cast<std::uint8_t>(
            state_.opening_oam[index] + (state_.scene_animation_tick & 0x20));
        bus.write(static_cast<std::uint16_t>(0x0200 + index),
                  state_.opening_oam[index]);
    }

    if (state_.scene_origin_x >= 0x20) {
        if (state_.scene_origin_x == 0xA0)
            return;
        if (state_.scene_origin_x > 0xA0) {
            // $8E9A: wrapped X coordinates hide their matching sprite.
            for (int offset = 0x3C; offset >= 0; offset -= 4) {
                const auto index = static_cast<unsigned>(0xC0 + offset);
                if ((state_.opening_oam[index + 3] & 0x80) != 0) {
                    state_.opening_oam[index] = 0xF0;
                    bus.write(static_cast<std::uint16_t>(0x0200 + index), 0xF0);
                }
            }
        } else {
            const std::uint8_t scroll = bus.read(0x00FD);
            if (scroll != state_.scene_scroll_previous) {
                state_.scene_scroll_previous = state_.scene_scroll_current;
                state_.scene_scroll_current = scroll;
                bus.write(ram::scene_scroll_previous,
                          state_.scene_scroll_previous);
                bus.write(ram::scene_scroll_current,
                          state_.scene_scroll_current);
                return;
            }
        }
    }
    if ((state_.scene_animation_tick & 0x10) != 0) {
        state_.scene_origin_x = static_cast<std::uint8_t>(state_.scene_origin_x + 1);
        bus.write(ram::scene_origin_x, state_.scene_origin_x);
    }
}

void OpeningEngineManager::advance_scene_palette(BootBus& bus) {
    // $8F5D/$8F91: two palette cursors advance independently. Once a
    // nonnegative cursor reaches $19 it wraps to its negative seed value.
    constexpr std::uint8_t seeds[2] = {0xC0, 0xA0};
    constexpr std::uint16_t targets[2] = {0x0156, 0x015B};
    for (std::uint16_t slot = 0; slot < 2; ++slot) {
        std::uint8_t cursor = static_cast<std::uint8_t>(
            state_.scene_palette_cursor[slot] + 1);
        if ((cursor & 0x80) == 0 && cursor >= 0x19)
            cursor = seeds[slot];
        state_.scene_palette_cursor[slot] = cursor;
        bus.write(static_cast<std::uint16_t>(ram::scene_palette_cursor + slot),
                  cursor);
    }
    // $8F5D advances both cursors before $8F6B starts either color lookup.
    for (std::uint16_t slot = 0; slot < 2; ++slot) {
        const auto cursor = state_.scene_palette_cursor[slot];
        std::uint8_t index = (cursor & 0x80) != 0 ? 0 :
            bus.read(static_cast<std::uint16_t>(0x8FB1 + cursor));
        if (slot == 1)
            index = static_cast<std::uint8_t>(index | 0x08);
        const std::uint8_t color = bus.read(static_cast<std::uint16_t>(
            0x8FA1 + index));
        state_.transition_palette[targets[slot] - 0x0140] = color;
        bus.write(targets[slot], color);
    }
}

void OpeningEngineManager::advance_state_0d(BootBus& bus,
                                             AudioSequenceManager& audio, std::uint8_t entry_cpu_x) {
    // $81F6: while the copied RAM program is active, keep this state and
    // animate the scene. Otherwise advance the live state and queue command $29.
    if (state_.mode != 0x60) {
        state_.frame_index = static_cast<std::uint8_t>(state_.frame_index + 1);
        bus.write(ram::frame_index, state_.frame_index);
        audio.import_legacy_state(bus);
        audio.queue_command(bus, 0x29, entry_cpu_x); // Preserve the dispatcher's entry X.
    }
    advance_scene_formation(bus);
    advance_scene_palette(bus);
}

void OpeningEngineManager::advance_scene_formation_records(
    BootBus& bus, AudioSequenceManager& audio) {
    // $8CC4 enters $8973 with X=$38, clearing OAM $0238-$02FF. The copy
    // loop then leaves X at zero for both the sound queue and record writer.
    for (std::uint16_t offset = 0x38; offset < 0x100; ++offset) {
        state_.opening_oam[offset] = 0xF0;
        bus.write(static_cast<std::uint16_t>(0x0200 + offset), 0xF0);
    }
    if (state_.scene_formation_stage == 0) {
        audio.import_legacy_state(bus);
        audio.queue_command(bus, 0x11, 0);
    }
    if (state_.scene_formation_stage >= 0x0F) {
        state_.scene_formation_stage = 0;
        bus.write(ram::scene_formation_stage, 0);
        return;
    }

    // Fifteen little-endian pointers at $8D3A select two-byte sprite
    // records. A zero first byte terminates a record list.
    const std::uint16_t entry = static_cast<std::uint16_t>(
        0x8D3A + state_.scene_formation_stage * 2);
    const std::uint16_t record_list = static_cast<std::uint16_t>(
        bus.read(entry) | (bus.read(static_cast<std::uint16_t>(entry + 1)) << 8));
    bus.write(0x0000, static_cast<std::uint8_t>(record_list));
    bus.write(0x0001, static_cast<std::uint8_t>(record_list >> 8));
    std::uint8_t cursor = 0;
    for (std::uint16_t sprite = 0; sprite < 32; ++sprite) {
        const std::uint8_t position = bus.read(static_cast<std::uint16_t>(
            record_list + cursor));
        if (position == 0)
            break;
        const auto oam = static_cast<unsigned>(0x50 + sprite * 4);
        state_.opening_oam[oam] = static_cast<std::uint8_t>(
            ((position & 0xF0) >> 1) + state_.scene_origin_y);
        bus.write(static_cast<std::uint16_t>(0x0200 + oam),
                  state_.opening_oam[oam]);
        state_.opening_oam[oam + 3] = static_cast<std::uint8_t>(
            ((position & 0x0F) << 3) + state_.scene_origin_x);
        bus.write(static_cast<std::uint16_t>(0x0200 + oam + 3),
                  state_.opening_oam[oam + 3]);
        cursor = static_cast<std::uint8_t>(cursor + 1);
        const std::uint8_t tile = bus.read(static_cast<std::uint16_t>(
            record_list + cursor));
        state_.opening_oam[oam + 1] = static_cast<std::uint8_t>(
            (tile & 0x0F) | 0xA0);
        bus.write(static_cast<std::uint16_t>(0x0200 + oam + 1),
                  state_.opening_oam[oam + 1]);
        state_.opening_oam[oam + 2] = static_cast<std::uint8_t>(
            (tile & 0xF0) | 0x23);
        bus.write(static_cast<std::uint16_t>(0x0200 + oam + 2),
                  state_.opening_oam[oam + 2]);
        cursor = static_cast<std::uint8_t>(cursor + 1);
    }
    state_.scene_formation_delay = static_cast<std::uint8_t>(
        state_.scene_formation_delay - 1);
    bus.write(ram::scene_formation_delay, state_.scene_formation_delay);
    if ((state_.scene_formation_delay & 0x80) != 0) {
        state_.scene_formation_delay = 7;
        state_.scene_formation_stage = static_cast<std::uint8_t>(
            state_.scene_formation_stage + 1);
        bus.write(ram::scene_formation_delay, state_.scene_formation_delay);
        bus.write(ram::scene_formation_stage, state_.scene_formation_stage);
    }
    if (state_.scene_formation_stage < 6)
        advance_scene_formation(bus);
}

void OpeningEngineManager::advance_state_0e(BootBus& bus,
                                             AudioSequenceManager& audio) {
    advance_scene_formation_records(bus, audio);
    if (state_.scene_formation_stage == 0) {
        state_.frame_index = static_cast<std::uint8_t>(state_.frame_index + 1);
        state_.countdown = 0x3C;
        bus.write(ram::frame_index, state_.frame_index);
        bus.write(ram::countdown, state_.countdown);
    }
}

bool OpeningEngineManager::advance_state_11(BootBus& bus,
                                             AudioSequenceManager& audio) {
    // $8236/$897C: leave the first formation, prepare the next title scene,
    // and install its independent two-axis trajectory.
    state_.frame_index = static_cast<std::uint8_t>(state_.frame_index + 1);
    state_.opening_section = 2;
    bus.write(ram::frame_index, state_.frame_index);
    bus.write(ram::opening_section, state_.opening_section);
    set_ppu_mask(bus, static_cast<std::uint8_t>(bus.read(0x00FE) & 0xE7));
    state_.mapper_control_shadow = 0x1E;
    state_.chr_bank_zero_shadow = 0x0F;
    state_.chr_bank_one_shadow = 0x0E;
    bus.write(0x00F8, state_.mapper_control_shadow);
    bus.write(0x00F9, state_.chr_bank_zero_shadow);
    bus.write(0x00FA, state_.chr_bank_one_shadow);
    write_mmc1_control(bus, state_.mapper_control_shadow);
    write_mmc1_chr_bank_zero(bus, state_.chr_bank_zero_shadow);
    write_mmc1_chr_bank_one(bus, state_.chr_bank_one_shadow);

    // $8944 fills both $2000 and $2C00 nametables with $FF.
    for (std::uint8_t high : {0x20, 0x2C}) {
        bus.read(0x2002);
        bus.write(0x2006, high);
        bus.write(0x2006, 0);
        for (unsigned i = 0; i < 1024; ++i)
            bus.write(0x2007, 0xFF);
    }
    hide_sprites_for_handoff(bus);
    // The two bytes following JSR $C100 at $8997 are the inline pointer
    // $89D9, not executable instructions.
    if (!upload_scene_stream(bus, 0x899A)) return false;
    for (int index = 3; index >= 1; --index) {
        state_.transition_palette[static_cast<unsigned>(index)] = bus.read(
            static_cast<std::uint16_t>(0x89D2 + index));
        bus.write(static_cast<std::uint16_t>(0x0140 + index),
                  state_.transition_palette[static_cast<unsigned>(index)]);
        state_.transition_palette[static_cast<unsigned>(0x10 + index)] = bus.read(
            static_cast<std::uint16_t>(0x89D5 + index));
        bus.write(static_cast<std::uint16_t>(0x0150 + index),
                  state_.transition_palette[static_cast<unsigned>(0x10 + index)]);
    }
    state_.scene_motion = {0x0180, 3, 0x0080, 1};
    bus.write(ram::scene_motion_x, 1);
    bus.write(ram::scene_motion_x + 1, 0x80);
    bus.write(ram::scene_motion_x + 2, 3);
    bus.write(ram::scene_motion_y, 0);
    bus.write(ram::scene_motion_y + 1, 0x80);
    bus.write(ram::scene_motion_y + 2, 1);
    state_.countdown = 0x1E;
    bus.write(ram::countdown, state_.countdown);
    // $90B9 updates PPU shadows without touching their hardware registers.
    bus.write(0x00FF, 0x30);
    bus.write(0x00FE, 0x06);
    bus.write(0x00FD, 0);
    bus.write(0x00FC, 0);

    state_.work_low = 0xE0;
    state_.work_high = 0x10;
    state_.work_flag = 1;
    bus.write(ram::work_low, state_.work_low);
    bus.write(ram::work_high, state_.work_high);
    bus.write(ram::work_flag, state_.work_flag);
    audio.import_legacy_state(bus);
    audio.queue_command(bus, 1, 0); // The $899C palette loop leaves X=0.
    return true;
}

void OpeningEngineManager::advance_title_sprite_split(BootBus& bus) {
    // $8467 returns immediately unless a PRG bank is selected and both
    // rendering bits remain enabled. BVS/BVC poll PPUSTATUS bit six for
    // sprite-zero clear then hit; they do not test the bit-seven vblank flag.
    if (state_.prg_bank_shadow == 0 ||
        (bus.read(0x00FE) & 0x18) != 0x18)
        return;
    bus.wait_for_sprite_zero_hit();
    // LDX #$C8 plus 200 DEX/BNE iterations: 2 + 200*2 + 199*3 + 2.
    bus.elapse_cpu_cycles(1001);
    // The 8x16 title marker (CHR0 $0F, tiles $F6/$F7) is transparent until
    // row 14. With OAM Y=$8A it hits on row 153, not the sprite's top row
    // 139. Keep the portrait through row 161 before selecting the text bank.
    bus.present_background_band({0,SpriteRasterLayout::after_sprite_delay(state_.opening_oam[0],9,14),BackgroundSource::Scroll});
    // $8482 jumps into the MMC1 CHR1 serial helper with A=$0D. It does not
    // update the game's $FA bank shadow.
    write_mmc1_chr_bank_one(bus, 0x0D);
}

bool OpeningEngineManager::advance_audio_tail(BootBus& bus,
                                               AudioSequenceManager& audio) {
    // $9082: decrement the low byte first, and borrow only when it becomes
    // zero. A zero low byte with a nonzero high byte wraps to $FF.
    if ((state_.work_low | state_.work_high) != 0) {
        state_.work_low = static_cast<std::uint8_t>(state_.work_low - 1);
        bus.write(ram::work_low, state_.work_low);
        if (state_.work_low == 0) {
            state_.work_high = static_cast<std::uint8_t>(state_.work_high - 1);
            bus.write(ram::work_high, state_.work_high);
        }
    }
    const std::uint8_t previous_bank = bus.read(ram::prg_bank_shadow);
    state_.prg_bank_shadow = 5;
    bus.write(ram::prg_bank_shadow, 5);

    audio.import_legacy_state(bus);
    const auto result=audio.advance_mapped_tick(bus,5);
    state_.prg_bank_shadow = previous_bank;
    bus.write(ram::prg_bank_shadow, previous_bank);
    return result==AudioTickResult::Complete;
}

std::optional<std::uint8_t> OpeningEngineManager::advance_interrupt(BootBus& bus, OpeningCall& calls,
                                             AudioSequenceManager& audio,
                                             InputSource* input, SceneProgramExecutor* program) {
    if (state_.mode==0x60 && program==nullptr) return std::nullopt;
    // $8010-$804E: PPU register writes are kept in the hardware helpers.
    bus.read(0x2002);
    set_ppu_control(bus, static_cast<std::uint8_t>(bus.read(0x00FF) & 0x7F));
    if (state_.mode == 0x60) {
        const auto result=advance_scene_ram_program(bus,*program);
        if (!result) return std::nullopt;
        if (result->route==SceneProgramReturn::Interrupt) return result->cpu_x;
    } else {
        transfer_sprites_to_oam(bus);
        upload_palette(bus);
        bus.write(0x2001, bus.read(0x00FE));
        restore_ppu_scroll(bus);
    }
    // $872B leaves through the reset vector when its countdown reaches zero.
    // Select that exit from the target before the handler clears RAM.
    const auto offset=static_cast<std::uint8_t>(state_.frame_index<<1);
    const auto target_address=static_cast<std::uint16_t>(0x8061+offset);
    const auto target=static_cast<std::uint16_t>(bus.read(target_address) | (bus.read(target_address+1)<<8));
    const bool resets_after_dispatch=target==0x872B && state_.countdown==1;
    if (advance_state(bus,audio)!=OpeningFrameResult::Complete) return std::nullopt;
    if (resets_after_dispatch)
        return 8; // Reset's $C02D-$C031 RAM-clear loop exits with X eight.
    restore_ppu_scroll(bus);
    if (input == nullptr) {
        poll_controllers(bus);
    } else {
        const InputFrame frame = input->sample();
        bus.write(0x010B, frame.player_one_held);
        bus.write(0x010C, frame.player_two_held);
        bus.write(0x010D, frame.player_one_pressed);
    }
    apply_start_shortcut(bus, bus.read(0x010D));
    if (!advance_audio_tail(bus,audio)) return std::nullopt;
    bus.read(0x2002);
    set_ppu_control(bus, static_cast<std::uint8_t>(bus.read(0x00FF) | 0x80));
    import_legacy_state(bus);
    return 0x10; // $A3C7 audio scan; the remaining epilogue preserves X.
}

} // namespace golgo13::decomp
