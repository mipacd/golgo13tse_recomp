#pragma once
#include <cstdint>

// Fixed-width diagnostic ABI for serial output and read-only emulator RAM
// captures. Keep field order/version stable; this is not game save data.
struct NativeConsoleProbe {
    std::uint32_t magic=0x474E4331,version=19,loops=0,updates=0;
    std::uint32_t core_us=0,core_peak_us=0,present_us=0,buttons=0;
    std::uint32_t route=0,phase=0,room=0,life=0,bullets=0;
    std::uint32_t audio_samples=0,audio_underflows=0,audio_overflows=0;
    std::uint32_t status=0,paused=0,rumble_attached=0;
    std::uint32_t logic_us=0,display_us=0,audio_us=0;
    std::uint32_t input_loads=0,input_saves=0,input_a_kind=0,input_a_code=0;
    std::uint32_t autofire_kind=0,autofire_code=0,menu_open=0,menu_capturing=0,menu_selected=0;
    std::uint32_t game_saves=0,game_loads=0,save_bytes=0;
    std::uint32_t autosave_mode=0,stage_events=0,autosaves=0;
    std::uint32_t act_starts=0,selected_act=0;
    std::uint32_t decensor_available=0,decensor_enabled=0,content_atlas_updates=0;
    std::uint32_t health_protection=0,ammunition_protection=0,passive_health_disabled=0,challenge=0;
    std::uint32_t difficulty=1;
    std::uint32_t vibration_enabled=0,vibration_commands=0,vibration_stops=0;
    std::uint32_t gameplay_events[4]{};
    std::uint32_t audio_channels=1,stereo_frames=0;
    std::uint32_t maze_turn_audio=0,suppressed_pulse_restarts=0;
    std::uint32_t health_bar=0,health_bar_rectangles=0;
    std::uint32_t remember_maze_walls=1,destroyed_maze_walls=0;
    std::uint32_t maze_x=0,maze_y=0,maze_facing=0,maze_frame=0,maze_wall_stage=255;
    std::uint32_t maze_map_display=1,maze_map_open=0,maze_map_rectangles=0;
    std::uint32_t maze_map_cells=0,maze_map_opens=0;
    std::uint32_t overworld_map_enabled=1,overworld_map_open=0,overworld_map_rooms=0,overworld_map_cells=0;
    // Odd during a game update, even after its timing/result/audio commit.
    // Read-only emulator sampling can now remain coherent across save loads.
    std::uint32_t frame_sequence=0,frame_input=0,maze_frame_before=0;
    std::uint32_t maze_x_before=0,maze_y_before=0,maze_facing_before=0;
    std::uint32_t frame_epoch=0;
    std::uint32_t generated_active=0,generated_seed=0,generated_frames_low=0,generated_frames_high=0;
    std::uint32_t generated_entered=0,generated_finished=0,generated_won=0,generated_pending_portal=0,generated_selector=0;
    std::uint32_t maze_run_active=0,maze_run_stock=0,maze_run_seed=0,maze_run_difficulty=0,maze_run_challenge=0;
    std::uint32_t maze_run_frames_low=0,maze_run_frames_high=0,maze_run_finished=0,maze_run_won=0,maze_run_rectangles=0;
    std::uint32_t maze_run_starts=0,manual_resets=0;
};
