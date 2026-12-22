// Frozen version-1 prefix. Version 2 appends enemy damage history separately;
// do not insert new native fields into this prefix.
// Explicit named fields only; no object padding, platform handles or pointers.
template<class A> void fields(A&, golgo13::decomp::ActionHitbox&);
template<class A> void fields(A&, golgo13::decomp::AudioSnapshot&);
template<class A> void fields(A&, golgo13::decomp::AudioSnapshot::InlineDispatch&);
template<class A> void fields(A&, golgo13::decomp::CinematicState&);
template<class A> void fields(A&, golgo13::decomp::EncounterDrawingState&);
template<class A> void fields(A&, golgo13::decomp::EncounterObjectState&);
template<class A> void fields(A&, golgo13::decomp::EncounterState&);
template<class A> void fields(A&, golgo13::decomp::GameplayVitalsState&);
template<class A> void fields(A&, golgo13::decomp::HudState&);
template<class A> void fields(A&, golgo13::decomp::InputFrame&);
template<class A> void fields(A&, golgo13::decomp::MazeMapViewState&);
template<class A> void fields(A&, golgo13::decomp::MazeObjectRecord&);
template<class A> void fields(A&, golgo13::decomp::MazePageHitState&);
template<class A> void fields(A&, golgo13::decomp::MazePpuUploadStub&);
template<class A> void fields(A&, golgo13::decomp::MazeRoomState&);
template<class A> void fields(A&, golgo13::decomp::MazeSpriteRecord&);
template<class A> void fields(A&, golgo13::decomp::NativeControllerPortState&);
template<class A> void fields(A&, golgo13::decomp::NativeControllerPortsState&);
template<class A> void fields(A&, golgo13::decomp::NativeExecutionState&);
template<class A> void fields(A&, golgo13::decomp::NativeMapperState&);
template<class A> void fields(A&, golgo13::decomp::NativeMemoryState&);
template<class A> void fields(A&, golgo13::decomp::NativePpuMemoryState&);
template<class A> void fields(A&, golgo13::decomp::NativePpuRegisterState&);
template<class A> void fields(A&, golgo13::decomp::NativeSessionSnapshot&);
template<class A> void fields(A&, golgo13::decomp::OpeningMotionState&);
template<class A> void fields(A&, golgo13::decomp::OpeningState&);
template<class A> void fields(A&, golgo13::decomp::OverlayTransitionState&);
template<class A> void fields(A&, golgo13::decomp::PanZoomObject&);
template<class A> void fields(A&, golgo13::decomp::PanZoomState&);
template<class A> void fields(A&, golgo13::decomp::PanZoomState::Camera&);
template<class A> void fields(A&, golgo13::decomp::PanZoomState::HitBox&);
template<class A> void fields(A&, golgo13::decomp::PanZoomState::Shot&);
template<class A> void fields(A&, golgo13::decomp::PauseOverlayState&);
template<class A> void fields(A&, golgo13::decomp::PauseVideoState&);
template<class A> void fields(A&, golgo13::decomp::PhaseState&);
template<class A> void fields(A&, golgo13::decomp::RoomCodeZeroActionState&);
template<class A> void fields(A&, golgo13::decomp::RoomPaletteState&);
template<class A> void fields(A&, golgo13::decomp::RoomParameterBlock&);
template<class A> void fields(A&, golgo13::decomp::RoomRecord&);
template<class A> void fields(A&, golgo13::decomp::RoomState&);
template<class A> void fields(A&, golgo13::decomp::RoomTileLookupState&);
template<class A> void fields(A&, golgo13::decomp::SceneEffectState&);
template<class A> void fields(A&, golgo13::decomp::SceneSnapshot&);
template<class A> void fields(A&, golgo13::decomp::SetupMenuState&);
template<class A> void fields(A&, golgo13::decomp::SpecialTransitionState&);
template<class A> void fields(A&, golgo13::decomp::SpriteMotionState&);
template<class A> void fields(A&, golgo13::decomp::SpriteRecord&);
template<class A> void fields(A&, golgo13::decomp::VoiceState&);
template<class A> void fields(A&, golgo13::native::FrameCheckpoint&);
template<class A> void fields(A&, golgo13::native::FrameDeviceState&);
template<class A> void fields(A&, golgo13::native::PsgEnvelope&);
template<class A> void fields(A&, golgo13::native::PsgFilterHistory&);
template<class A> void fields(A&, golgo13::native::PsgNoise&);
template<class A> void fields(A&, golgo13::native::PsgPulse&);
template<class A> void fields(A&, golgo13::native::PsgState&);
template<class A> void fields(A&, golgo13::native::PsgTriangle&);
template<class A> void fields(A& archive, golgo13::decomp::ActionHitbox& value) {
    archive(value.contact_bit);
    archive(value.y);
    archive(value.x);
    archive(value.packed_extent);
}
template<class A> void fields(A& archive, golgo13::decomp::AudioSnapshot& value) {
    archive(value.inline_dispatch);
    archive(value.return_prg_bank);
    archive(value.queue_count);
    archive(value.queue_slots);
    archive(value.saved_cpu_x);
    archive(value.queue_cursor);
    archive(value.descriptor_cursor);
    archive(value.voice_pointer_scratch);
    archive(value.descriptor_pointer_scratch);
    archive(value.priority_voice_pointer);
    archive(value.current_voice);
    archive(value.enabled_channels);
    archive(value.temporary_f6);
    archive(value.temporary_f7);
    archive(value.channel_shadow_offset);
    archive(value.apu_shadows);
    archive(value.voices);
    archive(value.call_stack);
    archive(value.stack_spill);
}
template<class A> void fields(A& archive, golgo13::decomp::AudioSnapshot::InlineDispatch& value) {
    archive(value.return_address);
    archive(value.handler);
}
template<class A> void fields(A& archive, golgo13::decomp::CinematicState& value) {
    archive(value.sequence_frame);
    archive(value.screen_position);
    archive(value.palette_step);
    archive(value.color_selector);
    archive(value.opening_oam_tiles);
}
template<class A> void fields(A& archive, golgo13::decomp::EncounterDrawingState& value) {
    archive(value.leading_cursor);
    archive(value.trailing_cursor);
    archive(value.strip_packet);
    archive(value.border_attributes);
    archive(value.retained);
}
template<class A> void fields(A& archive, golgo13::decomp::EncounterObjectState& value) {
    archive(value.address);
    archive(value.sprites);
    archive(value.retained);
}
template<class A> void fields(A& archive, golgo13::decomp::EncounterState& value) {
    archive(value.active_object_count);
    archive(value.encounter_id);
    archive(value.route);
    archive(value.return_prg_bank);
    archive(value.prg_bank_shadow);
    archive(value.frame_stage);
    archive(value.ppu_transition_state);
    archive(value.transition_event);
    archive(value.character_setup_state);
    archive(value.encounter_pending);
    archive(value.scene_step);
    archive(value.scene_selector);
    archive(value.scene_visual_sprites);
    archive(value.room_dispatch_output);
    archive(value.object_address);
    archive(value.object);
    archive(value.program_list_base);
    archive(value.current_record);
    archive(value.program_pointer);
    archive(value.stream_pointer_a);
    archive(value.stream_pointer_b);
    archive(value.visual_block_pointer);
    archive(value.first_scroll_shadow);
    archive(value.stage_countdown);
    archive(value.queued_tile);
    archive(value.capture_column);
    archive(value.saved_scroll);
    archive(value.capture_half_step);
    archive(value.draw_count_a);
    archive(value.draw_count_b);
    archive(value.drawing);
    archive(value.script_state);
    archive(value.queued_tile_value);
    archive(value.text_tile_offset);
    archive(value.program_offset);
    archive(value.clearing_step);
    archive(value.program_delay);
    archive(value.marker_delay);
    archive(value.end_of_list_accepts);
    archive(value.animation_timer_a);
    archive(value.animation_index_a);
    archive(value.animation_timer_b);
    archive(value.animation_index_b);
    archive(value.palette_fade_colors);
    archive(value.palette_fade_spill);
    archive(value.transition_text_delay);
    archive(value.transition_text_offset);
    archive(value.transition_text_tile);
    archive(value.ppu_cursor);
    archive(value.ppu_cursor_high);
    archive(value.transition_text_ready);
    archive(value.ppu_cursor_base);
    archive(value.ppu_attribute_index);
    archive(value.transition_tiles);
    archive(value.transition_attributes);
    archive(value.transition_capture_spill);
    archive(value.restore_tile_offset);
    archive(value.restore_saved_index);
    archive(value.restore_tile_step);
    archive(value.restore_saved_step);
    archive(value.restore_run_remaining);
}
template<class A> void fields(A& archive, golgo13::decomp::GameplayVitalsState& value) {
    archive(value.health);
    archive(value.fade_step);
    archive(value.alert_active);
}
template<class A> void fields(A& archive, golgo13::decomp::HudState& value) {
    archive(value.primary_count);
    archive(value.sprites);
}
template<class A> void fields(A& archive, golgo13::decomp::InputFrame& value) {
    archive(value.player_one_held);
    archive(value.player_two_held);
    archive(value.player_one_pressed);
}
template<class A> void fields(A& archive, golgo13::decomp::MazeMapViewState& value) {
    archive(value.forward_step);
    archive(value.side_step);
    archive(value.field_selectors);
    archive(value.cell_bytes);
    archive(value.near_fields);
    archive(value.far_fields);
}
template<class A> void fields(A& archive, golgo13::decomp::MazeObjectRecord& value) {
    archive(value.type);
    archive(value.y);
    archive(value.x);
    archive(value.oam_offset);
    archive(value.sprite_count);
    archive(value.graphic_index);
    archive(value.byte_06);
    archive(value.byte_07);
    archive(value.stage);
    archive(value.action_flags);
    archive(value.movement_block_flags);
    archive(value.timer);
    archive(value.work_0c);
    archive(value.work_0d);
    archive(value.work_0e);
    archive(value.packed_extent);
}
template<class A> void fields(A& archive, golgo13::decomp::MazePageHitState& value) {
    archive(value.oam_offset);
    archive(value.sprite_count);
    archive(value.graphic_index);
    archive(value.timer);
    archive(value.recoil_step);
    archive(value.remaining_hits);
    archive(value.byte_06);
    archive(value.byte_07);
    archive(value.work_0c);
    archive(value.packed_extent);
}
template<class A> void fields(A& archive, golgo13::decomp::MazePpuUploadStub& value) {
    archive(value.call_opcode);
    archive(value.uploader);
    archive(value.stream);
    archive(value.return_opcode);
}
template<class A> void fields(A& archive, golgo13::decomp::MazeRoomState& value) {
    archive(value.frame_state);
    archive(value.selector);
    archive(value.stage);
    archive(value.setup_flag);
    archive(value.entry_work_04);
    archive(value.grid_x);
    archive(value.grid_y);
    archive(value.facing);
    archive(value.map_address);
    archive(value.width);
    archive(value.height);
    archive(value.remaining_grenade_charges);
    archive(value.collected_ammo_pickups);
    archive(value.collected_health_pickups);
    archive(value.opponent_variant_a);
    archive(value.opponent_variant_b);
    archive(value.opponent_completion_a);
    archive(value.opponent_completion_b);
    archive(value.map_view);
    archive(value.draw_palette_index);
    archive(value.draw_work);
    archive(value.ppu_work_stream);
    archive(value.tile_strip_countdown);
    archive(value.health_failure_countdown);
    archive(value.drawing_cpu_x);
    archive(value.view_audio_cpu_x);
    archive(value.attack_setup_oam);
    archive(value.split_marker_sprite);
    archive(value.auxiliary_sprite);
    archive(value.facing_marker_sprites);
    archive(value.view_sprites);
    archive(value.active_object_count);
    archive(value.object_page_header);
    archive(value.object_page_action_flags);
    archive(value.object_page_stage);
    archive(value.object_page_movement_flags);
    archive(value.page_hit);
    archive(value.objects);
    archive(value.object_update_record);
    archive(value.object_update_word);
    archive(value.object_update_word_written);
    archive(value.object_remove_source);
    archive(value.object_remove_source_written);
    archive(value.object_block_flags);
    archive(value.animation_busy);
    archive(value.attack_object_offset);
    archive(value.forward_path_selector);
    archive(value.movement_kind);
    archive(value.movement_history);
    archive(value.redraw_requested);
    archive(value.movement_animation);
    archive(value.enemy_random_phase);
    archive(value.spawn_saved_cpu_x);
    archive(value.enemy_flash_step);
    archive(value.enemy_shake_step);
    archive(value.enemy_scroll_first);
    archive(value.enemy_scroll_second);
    archive(value.facing_transition_remaining);
    archive(value.health_alert_latch);
    archive(value.split_ppu_address_high);
    archive(value.interaction_flags);
    archive(value.interaction_kind);
    archive(value.interaction_index);
    archive(value.route_gate_a);
    archive(value.view_overlay_gate_0a);
    archive(value.route_gate_b);
    archive(value.route_gate_c);
    archive(value.ppu_upload_stub);
    archive(value.view_plan);
    archive(value.object_cursor);
    archive(value.ppu_inline_return_address);
    archive(value.view_bank_program);
    archive(value.view_bank_program_written);
    archive(value.event_cell_list);
    archive(value.event_facing_list);
    archive(value.event_payload_list);
    archive(value.event_cell_key);
    archive(value.view_overlay_cursor);
    archive(value.event_action);
    archive(value.view_offset_x);
    archive(value.view_offset_y);
    archive(value.indirect_handler);
}
template<class A> void fields(A& archive, golgo13::decomp::MazeSpriteRecord& value) {
    archive(value.y);
    archive(value.tile);
    archive(value.attributes);
    archive(value.x);
}
template<class A> void fields(A& archive, golgo13::decomp::NativeControllerPortState& value) {
    archive(value.held_buttons);
    archive(value.shift_register);
}
template<class A> void fields(A& archive, golgo13::decomp::NativeControllerPortsState& value) {
    archive(value.pads);
    archive(value.strobe);
}
template<class A> void fields(A& archive, golgo13::decomp::NativeExecutionState& value) {
    archive(value.initialized);
    archive(value.cpu_x);
    archive(value.completed_interrupts);
    archive(value.faulted);
}
template<class A> void fields(A& archive, golgo13::decomp::NativeMapperState& value) {
    archive(value.control);
    archive(value.chr_zero);
    archive(value.chr_one);
    archive(value.program);
    archive(value.serial_shift);
}
template<class A> void fields(A& archive, golgo13::decomp::NativeMemoryState& value) {
    archive(value.cpu_ram);
    archive(value.cartridge_ram);
    archive(value.mapper);
    archive(value.open_bus);
    archive(value.stack_pointer);
    archive(value.interrupts_enabled);
}
template<class A> void fields(A& archive, golgo13::decomp::NativePpuMemoryState& value) {
    archive(value.nametables);
    archive(value.palette);
    archive(value.oam);
}
template<class A> void fields(A& archive, golgo13::decomp::NativePpuRegisterState& value) {
    archive(value.control);
    archive(value.mask);
    archive(value.status);
    archive(value.oam_address);
    archive(value.address);
    archive(value.temporary_address);
    archive(value.fine_x);
    archive(value.read_buffer);
    archive(value.io_latch);
    archive(value.second_write);
}
template<class A> void fields(A& archive, golgo13::decomp::NativeSessionSnapshot& value) {
    archive(value.execution);
    archive(value.scene);
}
template<class A> void fields(A& archive, golgo13::decomp::OpeningMotionState& value) {
    archive(value.horizontal_position);
    archive(value.horizontal_step);
    archive(value.vertical_position);
    archive(value.vertical_step);
}
template<class A> void fields(A& archive, golgo13::decomp::OpeningState& value) {
    archive(value.frame_index);
    archive(value.bank_four_scene);
    archive(value.bank_four_stage);
    archive(value.cutscene_random_tick);
    archive(value.scene_handoff_marker);
    archive(value.cutscene_script_tick);
    archive(value.script_palette_tick);
    archive(value.cutscene_pose);
    archive(value.cutscene_template_limit);
    archive(value.tableau_step);
    archive(value.countdown);
    archive(value.work_low);
    archive(value.work_high);
    archive(value.work_flag);
    archive(value.scene_animation_frame);
    archive(value.transition_wait);
    archive(value.transition_kind);
    archive(value.scene_formation_stage);
    archive(value.scene_formation_delay);
    archive(value.sprite_frame);
    archive(value.ppu_stream_frame);
    archive(value.setup_variant);
    archive(value.mode);
    archive(value.opening_section);
    archive(value.random_index);
    archive(value.handoff_flag);
    archive(value.death_room);
    archive(value.setup_selector);
    archive(value.gameplay_phase);
    archive(value.prg_bank_shadow);
    archive(value.mapper_control_shadow);
    archive(value.chr_bank_zero_shadow);
    archive(value.chr_bank_one_shadow);
    archive(value.handoff_timer);
    archive(value.handoff_palette_hold);
    archive(value.scene_origin_x);
    archive(value.scene_origin_y);
    archive(value.scene_animation_tick);
    archive(value.scene_scroll_previous);
    archive(value.scene_scroll_current);
    archive(value.scene_palette_cursor);
    archive(value.scene_motion);
    archive(value.scene_timer);
    archive(value.scene_stream_offset);
    archive(value.scene_stream_page);
    archive(value.scene_stream_selector);
    archive(value.scene_upload_pending);
    archive(value.scene_scroll_delay);
    archive(value.scene_upload_address);
    archive(value.scene_upload_tiles);
    archive(value.pending_scene);
    archive(value.transition_palette);
    archive(value.opening_oam);
    archive(value.ppu_upload_stub);
    archive(value.scene_scroll_stub);
    archive(value.banked_ppu_stub);
    archive(value.scene_ram_program);
}
template<class A> void fields(A& archive, golgo13::decomp::OverlayTransitionState& value) {
    archive(value.countdown);
    archive(value.saved_y);
    archive(value.saved_x);
    archive(value.scene_flag);
}
template<class A> void fields(A& archive, golgo13::decomp::PanZoomObject& value) {
    archive(value.type);
    archive(value.screen_y);
    archive(value.screen_x);
    archive(value.oam_offset);
    archive(value.sprite_count_flags);
    archive(value.graphic_index);
    archive(value.hits_remaining);
    archive(value.action_state);
    archive(value.animation_wait);
    archive(value.world_x_page_flags);
    archive(value.world_x_offset);
    archive(value.world_y);
    archive(value.work_0c_0d);
    archive(value.state_byte_0e);
    archive(value.packed_extent);
}
template<class A> void fields(A& archive, golgo13::decomp::PanZoomState& value) {
    archive(value.room);
    archive(value.phase);
    archive(value.background_stream);
    archive(value.palette_high);
    archive(value.palette_low);
    archive(value.chr_bank_zero);
    archive(value.chr_bank_one);
    archive(value.sprites);
    archive(value.objects);
    archive(value.overflow_record);
    archive(value.retained_scene_work);
    archive(value.reserved_49f);
    archive(value.target_counter_spill);
    archive(value.object_count);
    archive(value.render_class);
    archive(value.object_dispatch_cursor);
    archive(value.object_handler);
    archive(value.object_list_work);
    archive(value.object_header_work);
    archive(value.impact_active);
    archive(value.palette);
    archive(value.exit_stage);
    archive(value.exit_frame);
    archive(value.special_variant);
    archive(value.special_work_ab);
    archive(value.special_work_ac);
    archive(value.countdown_frame);
    archive(value.countdown_digits);
    archive(value.countdown_remaining);
    archive(value.failure_status);
    archive(value.work_ad);
    archive(value.health_warning_latch);
    archive(value.target_hud_request);
    archive(value.failure_frame);
    archive(value.failure_work_499);
    archive(value.shot);
    archive(value.hit_box);
    archive(value.saved_ammunition);
    archive(value.target_codes);
    archive(value.hud_tiles);
    archive(value.source);
    archive(value.destination);
    archive(value.literal);
    archive(value.records_remaining);
    archive(value.packed_coordinate);
    archive(value.camera);
    archive(value.scroll_cache);
    archive(value.cpu_x_known);
    archive(value.cpu_x_after_interrupt);
}
template<class A> void fields(A& archive, golgo13::decomp::PanZoomState::Camera& value) {
    archive(value.pending_upload);
    archive(value.coarse);
    archive(value.fine);
    archive(value.vertical);
    archive(value.slow);
    archive(value.delta_y);
    archive(value.delta_x);
    archive(value.ppu_vertical_shadow);
}
template<class A> void fields(A& archive, golgo13::decomp::PanZoomState::HitBox& value) {
    archive(value.mask);
    archive(value.y);
    archive(value.x);
    archive(value.packed_extent);
    archive(value.end_y);
    archive(value.end_x);
}
template<class A> void fields(A& archive, golgo13::decomp::PanZoomState::Shot& value) {
    archive(value.state);
    archive(value.stage);
    archive(value.duration);
}
template<class A> void fields(A& archive, golgo13::decomp::PauseOverlayState& value) {
    archive(value.frame_index);
    archive(value.saved_video);
    archive(value.remaining_ticks);
    archive(value.auxiliary_edge_count);
    archive(value.previous_port_sample);
    archive(value.inactive_text_delay);
    archive(value.inactive_text_upload_pending);
    archive(value.inactive_text_step);
}
template<class A> void fields(A& archive, golgo13::decomp::PauseVideoState& value) {
    archive(value.mapper_control);
    archive(value.chr_bank_zero);
    archive(value.chr_bank_one);
    archive(value.prg_bank);
    archive(value.vertical_scroll);
    archive(value.horizontal_scroll);
    archive(value.ppu_mask);
    archive(value.ppu_control);
}
template<class A> void fields(A& archive, golgo13::decomp::PhaseState& value) {
    archive(value.phase);
    archive(value.setup_selector);
    archive(value.transition_countdown);
    archive(value.setup_choice);
    archive(value.sound_variant);
}
template<class A> void fields(A& archive, golgo13::decomp::RoomCodeZeroActionState& value) {
    archive(value.cpu_x_after_object);
    archive(value.active_object_count);
    archive(value.spawn_left_cursor);
    archive(value.spawn_right_cursor);
    archive(value.oam_allocation_cursor);
    archive(value.object_dispatch_cursor);
    archive(value.object_dispatch_pointer_low);
    archive(value.object_oam_offsets);
    archive(value.object_contact_flags);
    archive(value.indexed_overflow_contact_flag);
    archive(value.allocation_overflow_prefix);
    archive(value.allocation_overflow_suffix);
    archive(value.retained_bank_six_work);
    archive(value.object_damage_bytes);
    archive(value.object_template_indices);
    archive(value.object_byte_07);
    archive(value.object_byte_08);
    archive(value.object_byte_09);
    archive(value.object_byte_0a);
    archive(value.object_byte_0c);
    archive(value.object_byte_0d);
    archive(value.object_byte_0e);
    archive(value.object_type_codes);
    archive(value.object_y);
    archive(value.object_x);
    archive(value.object_packed_extent);
    archive(value.object_byte_0b);
    archive(value.player_hitboxes);
    archive(value.first_hitbox_oam_offset);
    archive(value.second_hitbox_oam_offset);
    archive(value.hit_flash_timer);
    archive(value.attack_cooldown);
    archive(value.base_palette_color);
    archive(value.current_palette_color);
    archive(value.player_health_counter);
    archive(value.scene_selector);
    archive(value.scene_end_work_34);
    archive(value.special_hit_marker);
}
template<class A> void fields(A& archive, golgo13::decomp::RoomPaletteState& value) {
    archive(value.cpu_x_known);
    archive(value.cpu_x_after);
    archive(value.pending_tile_upload);
    archive(value.row_address_low);
    archive(value.row_address_high);
    archive(value.attribute_address_low);
    archive(value.attribute_address_high);
    archive(value.row_a);
    archive(value.row_b);
    archive(value.attributes);
    archive(value.tile_lookup);
}
template<class A> void fields(A& archive, golgo13::decomp::RoomParameterBlock& value) {
    archive(value.bytes);
}
template<class A> void fields(A& archive, golgo13::decomp::RoomRecord& value) {
    archive(value.parameter_address);
    archive(value.dispatch_code);
    archive(value.parameter_words);
    archive(value.option_high);
    archive(value.option_low);
    archive(value.chr_bank_zero);
    archive(value.chr_bank_one);
}
template<class A> void fields(A& archive, golgo13::decomp::RoomState& value) {
    archive(value.transition_active);
    archive(value.pending_room);
    archive(value.active_room);
    archive(value.event_class);
    archive(value.packed_initial_scroll);
    archive(value.spawn_coordinate);
    archive(value.input_gate_mask);
    archive(value.sampled_ppu_tile);
    archive(value.sample_ppu_address);
    archive(value.coarse_scroll);
    archive(value.fine_scroll);
    archive(value.vertical_scroll);
    archive(value.transition_latch);
    archive(value.palette_hold);
    archive(value.record_address);
    archive(value.prepared_record);
    archive(value.parameters);
    archive(value.has_prepared_record);
    archive(value.dispatch_code);
    archive(value.palette_option_high);
    archive(value.palette_option_low);
    archive(value.chr_bank_zero);
    archive(value.chr_bank_one);
}
template<class A> void fields(A& archive, golgo13::decomp::RoomTileLookupState& value) {
    archive(value.packed_row_offsets);
    archive(value.descriptor_table_addresses);
    archive(value.row_descriptors);
    archive(value.tile_lookup_addresses);
}
template<class A> void fields(A& archive, golgo13::decomp::SceneEffectState& value) {
    archive(value.effect_id);
    archive(value.stage);
    archive(value.schedule_offset);
    archive(value.delay);
}
template<class A> void fields(A& archive, golgo13::decomp::SceneSnapshot& value) {
    archive(value.phase_state);
    archive(value.frame_counter);
    archive(value.second_counter);
    archive(value.minute_counter);
    archive(value.room);
    archive(value.input);
    archive(value.encounter);
    archive(value.opening);
    archive(value.audio);
    archive(value.sprites);
    archive(value.hud);
    archive(value.cinematic);
    archive(value.overlay);
    archive(value.special_transition);
    archive(value.setup_menu);
    archive(value.room_palette);
    archive(value.room_code_zero_action);
    archive(value.vitals);
    archive(value.maze);
    archive(value.pan_zoom);
    archive(value.pause);
    archive(value.effects);
}
template<class A> void fields(A& archive, golgo13::decomp::SetupMenuState& value) {
    archive(value.cursors);
}
template<class A> void fields(A& archive, golgo13::decomp::SpecialTransitionState& value) {
    archive(value.visual_sprites);
    archive(value.background_palette);
    archive(value.template_address);
    archive(value.base_y);
    archive(value.base_x);
    archive(value.work_00);
    archive(value.exit_sprite_latch);
}
template<class A> void fields(A& archive, golgo13::decomp::SpriteMotionState& value) {
    archive(value.sprites);
    archive(value.room_code);
    archive(value.scene_step);
    archive(value.work_31);
    archive(value.horizontal_side);
    archive(value.scene_end_work_33);
    archive(value.scene_end_work_34);
    archive(value.scene_selector);
    archive(value.animation_state);
    archive(value.ammo_low);
    archive(value.ammo_high);
    archive(value.weapon_mode);
    archive(value.random_index);
}
template<class A> void fields(A& archive, golgo13::decomp::SpriteRecord& value) {
    archive(value.y);
    archive(value.tile);
    archive(value.attributes);
    archive(value.x);
}
template<class A> void fields(A& archive, golgo13::decomp::VoiceState& value) {
    archive(value.active);
    archive(value.duration);
    archive(value.duration_reload);
    archive(value.stream_pointer);
    archive(value.envelope_pointer);
    archive(value.envelope_offset);
    archive(value.undecoded_08);
    archive(value.repeat_address);
    archive(value.call_stack_pointer);
    archive(value.attenuation);
    archive(value.envelope_countdown);
    archive(value.channel_control);
    archive(value.sweep);
    archive(value.timer_low);
    archive(value.timer_high);
    archive(value.repeat_count);
    archive(value.note_pitch_delta);
    archive(value.note_pitch_progress);
    archive(value.undecoded_16_17);
}
template<class A> void fields(A& archive, golgo13::native::FrameCheckpoint& value) {
    archive(value.memory);
    archive(value.session);
    archive(value.devices);
}
template<class A> void fields(A& archive, golgo13::native::FrameDeviceState& value) {
    archive(value.video);
    archive(value.registers);
    archive(value.controllers);
    archive(value.sound);
    archive(value.audio_fraction);
}
template<class A> void fields(A& archive, golgo13::native::PsgEnvelope& value) {
    archive(value.divider);
    archive(value.level);
    archive(value.restart);
}
template<class A> void fields(A& archive, golgo13::native::PsgFilterHistory& value) {
    archive(value.high90_input);
    archive(value.high90_output);
    archive(value.high440_input);
    archive(value.high440_output);
    archive(value.low_output);
}
template<class A> void fields(A& archive, golgo13::native::PsgNoise& value) {
    archive(value.remaining);
    archive(value.shift);
    archive(value.envelope);
}
template<class A> void fields(A& archive, golgo13::native::PsgPulse& value) {
    archive(value.period);
    archive(value.remaining);
    archive(value.phase);
    archive(value.sweep_divider);
    archive(value.sweep_reload);
    archive(value.envelope);
}
template<class A> void fields(A& archive, golgo13::native::PsgState& value) {
    archive(value.sample_rate);
    archive(value.registers);
    archive(value.lengths);
    archive(value.pulses);
    archive(value.triangle);
    archive(value.noise);
    archive(value.enabled);
    archive(value.direct_dac);
    archive(value.sequence_event);
    archive(value.sequence_position);
    archive(value.sample_fraction);
    archive(value.five_step);
    archive(value.irq_inhibit);
    archive(value.frame_irq);
    archive(value.filter);
    archive(value.samples);
    archive(value.oscillator_ticks);
    archive(value.event_iterations);
}
template<class A> void fields(A& archive, golgo13::native::PsgTriangle& value) {
    archive(value.period);
    archive(value.remaining);
    archive(value.phase);
    archive(value.linear);
    archive(value.held_level);
    archive(value.reload);
}
