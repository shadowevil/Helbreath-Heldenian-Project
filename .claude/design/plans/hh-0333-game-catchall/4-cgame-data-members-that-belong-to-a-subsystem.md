## 4. CGame data members that belong to a subsystem

Moving a member out edits every use. Function counts are measured by identifier match across game.cpp only; users in other files are not counted here (est: name-matching in other files is in the ext column of section 2). A group moves as a unit with the functions that touch it; a user that stays (K) needs an accessor or a pointer to the new state object.

### Client (one row per data member, measured user lists)

| member | group | target (proposed) | v | functions using it in game.cpp (n; K=stays) | ext files (est) |
|---|---|---|---|---|---|
| m_Camera | game core | stays in CGame | keep | 2: set_camera_shaking_effect, init_data_response_handler | 13 |
| m_Renderer | game core | stays in CGame | keep | 12: CGame (K), on_start (K), on_run (K), on_uninitialize (K), draw_cursor, on_render (K), release_unused_sprites, chat_msg_handler, draw_object_on_move_for_menu, load_ui_kits (K), save_screen_shot, draw_version | 27 |
| m_accnt_day | login session | login_session (new) | move | 0:  | 2 |
| m_accnt_month | login session | login_session (new) | move | 0:  | 2 |
| m_accnt_year | login session | login_session (new) | move | 0:  | 2 |
| m_account_name | login session | login_session (new) | move | 1: connection_establish_handler | 6 |
| m_account_password | login session | login_session (new) | move | 1: connection_establish_handler | 6 |
| m_active_overlay | cursor, kits, ui | cursor_art, panel_kit, screenshot (new), window_state (new), dialog files | move | 0:  | 0 |
| m_active_screen | game core | stays in CGame | keep | 0:  | 1 |
| m_agent_bridge | game core | stays in CGame | keep | 4: on_start (K), on_uninitialize (K), on_update (K), on_render (K) | 0 |
| m_agent_bridge_config | game core | stays in CGame | keep | 1: on_start (K) | 1 |
| m_alt_enter_latched | cursor, kits, ui | cursor_art, panel_kit, screenshot (new), window_state (new), dialog files | move | 2: on_text_input (K), update_alt_enter (K) | 0 |
| m_amount_string | cursor, kits, ui | cursor_art, panel_kit, screenshot (new), window_state (new), dialog files | move | 1: command_processor | 2 |
| m_arrow_pressed | cursor, kits, ui | cursor_art, panel_kit, screenshot (new), window_state (new), dialog files | move | 0:  | 7 |
| m_attribute_types_loaded | config sync | config_sync (new) | move | 2: cache_process_attribute_types, game_recv_msg_handler (K) | 0 |
| m_backup_chat_msg | chat | chat_manager (existing) | move | 0:  | 2 |
| m_base_stat_value | config sync | config_sync (new) | move | 0:  | 3 |
| m_body_rect | motion and combat | action/action_controller, entity_updates (new), player | move | 0:  | 4 |
| m_build_window_offset | login session | login_session (new) | move | 1: retry_login_with_server_window | 2 |
| m_casting_magic_type | magic | client_magic (new) / magic_casting_system (existing) | move | 1: execute_cast | 1 |
| m_char_list | login session | login_session (new) | move | 0:  | 5 |
| m_chat_msg | chat | chat_manager (existing) | move | 0:  | 5 |
| m_check_chat_time | game core | stays in CGame | keep | 1: on_timer (K) | 1 |
| m_check_conn_time | game core | stays in CGame | keep | 1: on_timer (K) | 1 |
| m_check_connection_time | game core | stays in CGame | keep | 1: on_timer (K) | 1 |
| m_check_spr_time | game core | stays in CGame | keep | 1: on_timer (K) | 1 |
| m_clock_skew_retried | login session | login_session (new) | move | 2: retry_login_with_server_window, log_response_handler | 0 |
| m_color_palette | config sync | config_sync (new) | move | 2: cache_process_color_palette, draw_object_on_move_for_menu | 9 |
| m_color_palette_loaded | config sync | config_sync (new) | move | 2: cache_process_color_palette, game_recv_msg_handler (K) | 0 |
| m_comm_object_id | motion and combat | action/action_controller, entity_updates (new), player | move | 6: CGame (K), process_left_click, process_right_click, execute_step, execute_swing, execute_dash | 2 |
| m_config_request_time | config sync | config_sync (new) | move | 2: game_recv_msg_handler (K), ensure_config_loaded | 1 |
| m_config_retry | config sync | config_sync (new) | move | 2: game_recv_msg_handler (K), ensure_config_loaded | 1 |
| m_configs_ready | config sync | config_sync (new) | move | 3: game_recv_msg_handler (K), check_configs_ready_and_enter_game, init_data_response_handler | 1 |
| m_construct_map_name | map and world | map_data (existing), sprite_residency (new), map_names (new) | move (m_map_data, m_sprite, m_effect_manager are shared by many users: keep as owned objects, pass by reference) | 0:  | 1 |
| m_contribution_price | crusade | network_messages_crusade / dialog_box_commander | move | 0:  | 3 |
| m_copyright_notice | cursor, kits, ui | cursor_art, panel_kit, screenshot (new), window_state (new), dialog files | move | 2: on_uninitialize (K), get_copyright_notice (K) | 0 |
| m_creation_stat_points | config sync | config_sync (new) | move | 0:  | 2 |
| m_cur_focus | cursor, kits, ui | cursor_art, panel_kit, screenshot (new), window_state (new), dialog files | move | 0:  | 3 |
| m_cur_location | map and world | map_data (existing), sprite_residency (new), map_names (new) | move (m_map_data, m_sprite, m_effect_manager are shared by many users: keep as owned objects, pass by reference) | 2: start_bgm, init_data_response_handler | 1 |
| m_cur_time | game core | stays in CGame | keep | 6: chat_msg_handler, draw_object_on_move_for_menu, process_motion_commands, react_to_cast, react_to_dying, react_to_hit | 25 |
| m_cursor_art | cursor, kits, ui | cursor_art, panel_kit, screenshot (new), window_state (new), dialog files | move | 2: on_uninitialize (K), draw_cursor | 0 |
| m_cursor_art_tried | cursor, kits, ui | cursor_art, panel_kit, screenshot (new), window_state (new), dialog files | move | 1: draw_cursor | 0 |
| m_damaged_time | motion and combat | action/action_controller, entity_updates (new), player | move | 1: motion_response_handler | 2 |
| m_discount | items | client_items (new) and inventory_manager (existing) | move | 1: init_data_response_handler | 1 |
| m_effect_manager | map and world | map_data (existing), sprite_residency (new), map_names (new) | move (m_map_data, m_sprite, m_effect_manager are shared by many users: keep as owned objects, pass by reference) | 4: CGame (K), common_event_handler, init_data_response_handler, apply_entity_event | 5 |
| m_effect_sprites | map and world | map_data (existing), sprite_residency (new), map_names (new) | move (m_map_data, m_sprite, m_effect_manager are shared by many users: keep as owned objects, pass by reference) | 4: on_uninitialize (K), release_unused_sprites, check_active_aura, check_active_aura2 | 13 |
| m_enter_game_type | login session | login_session (new) | move | 1: CGame (K) | 4 |
| m_entity_state | motion and combat | action/action_controller, entity_updates (new), player | move | 3: draw_object_on_move_for_menu, check_active_aura, check_active_aura2 | 8 |
| m_entity_test | motion and combat | action/action_controller, entity_updates (new), player | move | 4: init_data_response_handler, entity_updates_handler, entity_test_pump, entity_test_release_all | 1 |
| m_equip_sprites | items | client_items (new) and inventory_manager (existing) | move | 1: draw_object_on_move_for_menu | 6 |
| m_event_x | motion and combat | action/action_controller, entity_updates (new), player | move | 0:  | 2 |
| m_event_y | motion and combat | action/action_controller, entity_updates (new), player | move | 0:  | 2 |
| m_ex_id | chat | chat_manager (existing) | move | 1: check_ex_id | 0 |
| m_force_disconn | network state | net_service (existing, net_link.h) | move (needs ruling with net_transport) | 7: on_event (K), motion_response_handler, execute_step, execute_swing, execute_dash, execute_get_item, execute_cast | 5 |
| m_formula_engine | config sync | config_sync (new) | move | 3: cache_process_balance_config, game_recv_msg_handler (K), get_level_exp | 3 |
| m_fps_time | network state | net_service (existing, net_link.h) | move (needs ruling with net_transport) | 0:  | 1 |
| m_game_msg_list | cursor, kits, ui | cursor_art, panel_kit, screenshot (new), window_state (new), dialog files | move | 6: load_game_msg_text_contents, meteor_strike_coming, cannot_construct, crusade_contribution_result, crusade_war_result, grand_magic_result | 5 |
| m_game_server_name | login session | login_session (new) | move | 0:  | 1 |
| m_game_server_port | login session | login_session (new) | move | 2: on_initialize (K), connect_to_game_server (K) | 1 |
| m_game_timer | game core | stays in CGame | keep | 1: on_update (K) | 0 |
| m_gate_map_name | map and world | map_data (existing), sprite_residency (new), map_names (new) | move (m_map_data, m_sprite, m_effect_manager are shared by many users: keep as owned objects, pass by reference) | 0:  | 1 |
| m_hide_local_cursor | cursor, kits, ui | cursor_art, panel_kit, screenshot (new), window_state (new), dialog files | move | 2: on_initialize (K), draw_cursor | 0 |
| m_holiday_tiles_active | map and world | map_data (existing), sprite_residency (new), map_names (new) | move (m_map_data, m_sprite, m_effect_manager are shared by many users: keep as owned objects, pass by reference) | 1: update_holiday_tiles | 0 |
| m_hud_kit | cursor, kits, ui | cursor_art, panel_kit, screenshot (new), window_state (new), dialog files | move | 3: on_uninitialize (K), load_ui_kits (K), get_hud_kit (K) | 0 |
| m_icon_resource_id | game core | stays in CGame | keep | 1: on_initialize (K) | 0 |
| m_illusion_mvt | motion and combat | action/action_controller, entity_updates (new), player | move | 5: process_motion_commands, execute_step, execute_swing, execute_dash, init_data_response_handler | 1 |
| m_init_data_ready | config sync | config_sync (new) | move | 3: game_recv_msg_handler (K), check_configs_ready_and_enter_game, init_data_response_handler | 1 |
| m_ip_day | login session | login_session (new) | move | 0:  | 1 |
| m_ip_month | login session | login_session (new) | move | 0:  | 1 |
| m_ip_year | login session | login_session (new) | move | 0:  | 2 |
| m_is_item_equipped | items | client_items (new) and inventory_manager (existing) | move | 3: init_item_list, is_item_on_hand, retrieve_item_handler | 6 |
| m_is_server_changing | motion and combat | action/action_controller, entity_updates (new), player | move | 1: init_data_response_handler | 2 |
| m_item_config_list | items | client_items (new) and inventory_manager (existing) | move | 8: on_initialize (K), cache_process_item_config, game_recv_msg_handler (K), get_item_config, ensure_config_loaded, check_configs_ready_and_enter_game, find_item_id_by_name, process_left_click | 3 |
| m_item_drop | items | client_items (new) and inventory_manager (existing) | move | 2: CGame (K), item_drop_history | 1 |
| m_item_drop_cnt | items | client_items (new) and inventory_manager (existing) | move | 2: CGame (K), item_drop_history | 0 |
| m_item_drop_id | items | client_items (new) and inventory_manager (existing) | move | 2: CGame (K), item_drop_history | 0 |
| m_item_equipment_status | items | client_items (new) and inventory_manager (existing) | move | 1: init_item_list | 4 |
| m_item_order | items | client_items (new) and inventory_manager (existing) | move | 2: init_item_list, retrieve_item_handler | 3 |
| m_item_sprites | items | client_items (new) and inventory_manager (existing) | move | 1: get_item_draw | 1 |
| m_last_attack_target_id | motion and combat | action/action_controller, entity_updates (new), player | move | 3: CGame (K), execute_swing, execute_dash | 0 |
| m_last_net_msg_id | network state | net_service (existing, net_link.h) | move (needs ruling with net_transport) | 1: game_recv_msg_handler (K) | 1 |
| m_last_net_msg_size | network state | net_service (existing, net_link.h) | move (needs ruling with net_transport) | 1: game_recv_msg_handler (K) | 1 |
| m_last_net_msg_time | network state | net_service (existing, net_link.h) | move (needs ruling with net_transport) | 1: game_recv_msg_handler (K) | 1 |
| m_last_net_recv_time | network state | net_service (existing, net_link.h) | move (needs ruling with net_transport) | 2: dispatch_link_events (K), game_recv_msg_handler (K) | 1 |
| m_last_npc_event_time | motion and combat | action/action_controller, entity_updates (new), player | move | 1: apply_entity_event | 1 |
| m_latency_ms | network state | net_service (existing, net_link.h) | move (needs ruling with net_transport) | 2: on_render (K), game_recv_msg_handler (K) | 2 |
| m_loading | cursor, kits, ui | cursor_art, panel_kit, screenshot (new), window_state (new), dialog files | move | 1: CGame (K) | 0 |
| m_location | map and world | map_data (existing), sprite_residency (new), map_names (new) | move (m_map_data, m_sprite, m_effect_manager are shared by many users: keep as owned objects, pass by reference) | 1: civil_right_admission_handler | 2 |
| m_log_server_addr | login session | login_session (new) | move | 3: on_initialize (K), retry_login_with_server_window, connect_to_game_server (K) | 9 |
| m_log_server_port | login session | login_session (new) | move | 1: on_initialize (K) | 8 |
| m_login_port | login session | login_session (new) | move | 1: retry_login_with_server_window | 0 |
| m_login_resign | login session | login_session (new) | move | 1: retry_login_with_server_window | 0 |
| m_magic_cfg_list | magic | client_magic (new) / magic_casting_system (existing) | move | 7: cache_process_magic_config, game_recv_msg_handler (K), ensure_config_loaded, check_configs_ready_and_enter_game, execute_cast, magic_config, use_shortcut | 4 |
| m_magic_short_cut | magic | client_magic (new) / magic_casting_system (existing) | move | 2: read_settings (K), write_settings (K) | 2 |
| m_map_configs_received | npc config | client_npc_config (new) / map_names (new) | move | 1: cache_process_map_config | 0 |
| m_map_data | map and world | map_data (existing), sprite_residency (new), map_names (new) | move (m_map_data, m_sprite, m_effect_manager are shared by many users: keep as owned objects, pass by reference) | 26: on_initialize (K), common_event_handler, read_map_data, pin_map_tile_sprites, chat_msg_handler, draw_object_on_move_for_menu, dynamic_object_handler, set_ilusion_effect, motion_response_handler, command_processor, apply_intent, process_left_click, process_right_click, send_step, process_motion_commands, execute_step, execute_swing, execute_dash, execute_get_item, execute_cast, init_data_response_handler, apply_entity_event, react_to_cast, react_to_dying, react_to_hit, entity_updates_handler | 16 |
| m_map_display_names | map and world | map_data (existing), sprite_residency (new), map_names (new) | move (m_map_data, m_sprite, m_effect_manager are shared by many users: keep as owned objects, pass by reference) | 5: cache_process_map_config, game_recv_msg_handler (K), ensure_config_loaded, check_configs_ready_and_enter_game, get_official_map_name | 1 |
| m_map_index | map and world | map_data (existing), sprite_residency (new), map_names (new) | move (m_map_data, m_sprite, m_effect_manager are shared by many users: keep as owned objects, pass by reference) | 1: init_data_response_handler | 3 |
| m_map_message | map and world | map_data (existing), sprite_residency (new), map_names (new) | move (m_map_data, m_sprite, m_effect_manager are shared by many users: keep as owned objects, pass by reference) | 1: init_data_response_handler | 1 |
| m_map_name | map and world | map_data (existing), sprite_residency (new), map_names (new) | move (m_map_data, m_sprite, m_effect_manager are shared by many users: keep as owned objects, pass by reference) | 2: save_screen_shot, init_data_response_handler | 14 |
| m_map_tile_sprite_pins | map and world | map_data (existing), sprite_residency (new), map_names (new) | move (m_map_data, m_sprite, m_effect_manager are shared by many users: keep as owned objects, pass by reference) | 4: change_game_mode (K), release_unused_sprites, pin_map_tile_sprites, init_data_response_handler | 0 |
| m_max_bank_items | config sync | config_sync (new) | move | 1: CGame (K) | 4 |
| m_max_creation_stat_value | config sync | config_sync (new) | move | 0:  | 2 |
| m_max_focus | cursor, kits, ui | cursor_art, panel_kit, screenshot (new), window_state (new), dialog files | move | 0:  | 1 |
| m_max_level | config sync | config_sync (new) | move | 1: CGame (K) | 2 |
| m_max_stats | config sync | config_sync (new) | move | 1: CGame (K) | 2 |
| m_mc_name | map and world | map_data (existing), sprite_residency (new), map_names (new) | move (m_map_data, m_sprite, m_effect_manager are shared by many users: keep as owned objects, pass by reference) | 4: point_command_handler, command_processor, process_left_click, process_right_click | 1 |
| m_mcx | motion and combat | action/action_controller, entity_updates (new), player | move | 3: attack_target, process_left_click, process_right_click | 4 |
| m_mcy | motion and combat | action/action_controller, entity_updates (new), player | move | 3: attack_target, process_left_click, process_right_click | 3 |
| m_menu_dir | cursor, kits, ui | cursor_art, panel_kit, screenshot (new), window_state (new), dialog files | move | 1: on_initialize (K) | 4 |
| m_menu_dir_cnt | cursor, kits, ui | cursor_art, panel_kit, screenshot (new), window_state (new), dialog files | move | 1: on_initialize (K) | 4 |
| m_menu_frame | cursor, kits, ui | cursor_art, panel_kit, screenshot (new), window_state (new), dialog files | move | 1: on_initialize (K) | 4 |
| m_monster_event_time | motion and combat | action/action_controller, entity_updates (new), player | move | 1: init_data_response_handler | 2 |
| m_monster_id | motion and combat | action/action_controller, entity_updates (new), player | move | 1: init_data_response_handler | 2 |
| m_mouse_initialized | cursor, kits, ui | cursor_art, panel_kit, screenshot (new), window_state (new), dialog files | move | 1: draw_cursor | 0 |
| m_msg | cursor, kits, ui | cursor_art, panel_kit, screenshot (new), window_state (new), dialog files | move | 2: CGame (K), init_player_response_handler | 12 |
| m_name_ie | cursor, kits, ui | cursor_art, panel_kit, screenshot (new), window_state (new), dialog files | move | 0:  | 0 |
| m_native_instance | game core | stays in CGame | keep | 1: on_initialize (K) | 0 |
| m_net | network state | net_service (existing, net_link.h) | move (needs ruling with net_transport) | 1: on_uninitialize (K) | 0 |
| m_net_lag_count | network state | net_service (existing, net_link.h) | move (needs ruling with net_transport) | 1: on_timer (K) | 1 |
| m_new_char | login session | login_session (new) | move | 0:  | 1 |
| m_npc_config_list | npc config | client_npc_config (new) / map_names (new) | move | 6: cache_process_npc_config, get_npc_config_name_by_id, resolve_npc_type, game_recv_msg_handler (K), ensure_config_loaded, check_configs_ready_and_enter_game | 0 |
| m_npc_configs_received | npc config | client_npc_config (new) / map_names (new) | move | 2: cache_process_npc_config, game_recv_msg_handler (K) | 0 |
| m_overlay_context | cursor, kits, ui | cursor_art, panel_kit, screenshot (new), window_state (new), dialog files | move | 0:  | 0 |
| m_overlay_message | cursor, kits, ui | cursor_art, panel_kit, screenshot (new), window_state (new), dialog files | move | 0:  | 0 |
| m_overlay_start_time | cursor, kits, ui | cursor_art, panel_kit, screenshot (new), window_state (new), dialog files | move | 0:  | 0 |
| m_panel_kit | cursor, kits, ui | cursor_art, panel_kit, screenshot (new), window_state (new), dialog files | move | 3: on_uninitialize (K), load_ui_kits (K), get_panel_kit (K) | 0 |
| m_pending_login_packet | login session | login_session (new) | move | 3: set_pending_login_packet_impl, connection_establish_handler, retry_login_with_server_window | 2 |
| m_player | game core | stays in CGame | keep | 35: cache_process_skill_config, on_timer (K), init_item_list, cannot_construct, crusade_war_result, civil_right_admission_handler, has_item_with_sub_type, is_item_on_hand, check_ex_id, set_ilusion_effect, retrieve_item_handler, clear_skill_using_status, point_command_handler, motion_response_handler, command_processor, apply_intent, walk_to, attack_target, process_left_click, process_right_click, send_motion, send_step, process_motion_commands, execute_step, execute_swing, execute_dash, execute_get_item, execute_cast, request_teleport_and_wait_data, init_data_response_handler, apply_entity_event, react_to_hit, react_to_swing, grand_magic_result, use_shortcut | 32 |
| m_player_rect | motion and combat | action/action_controller, entity_updates (new), player | move | 0:  | 1 |
| m_prefix_multiplier | config sync | config_sync (new) | move | 3: CGame (K), on_initialize (K), cache_process_attribute_types | 4 |
| m_recent_short_cut | magic | client_magic (new) / magic_casting_system (existing) | move | 2: read_settings (K), use_shortcut | 2 |
| m_repair_all | items | client_items (new) and inventory_manager (existing) | move | 0:  | 2 |
| m_restart_count | game core | stays in CGame | keep | 1: init_data_response_handler | 3 |
| m_restart_count_time | game core | stays in CGame | keep | 1: init_data_response_handler | 3 |
| m_screenshot_pending | cursor, kits, ui | cursor_art, panel_kit, screenshot (new), window_state (new), dialog files | move | 2: on_render (K), create_screen_shot | 0 |
| m_secondary_multiplier | config sync | config_sync (new) | move | 3: CGame (K), on_initialize (K), cache_process_attribute_types | 3 |
| m_selected_char_level | login session | login_session (new) | move | 0:  | 2 |
| m_selected_char_name | login session | login_session (new) | move | 1: connection_establish_handler | 3 |
| m_server_clock | network state | net_service (existing, net_link.h) | move (needs ruling with net_transport) | 3: game_recv_msg_handler (K), connection_establish_handler, on_timer (K) | 1 |
| m_short_cut | magic | client_magic (new) / magic_casting_system (existing) | move | 3: read_settings (K), write_settings (K), use_shortcut | 1 |
| m_skill_cfg_list | skills | client_skills (new) | move | 5: cache_process_skill_config, game_recv_msg_handler (K), init_item_list, ensure_config_loaded, check_configs_ready_and_enter_game | 2 |
| m_sprite | map and world | map_data (existing), sprite_residency (new), map_names (new) | move (m_map_data, m_sprite, m_effect_manager are shared by many users: keep as owned objects, pass by reference) | 4: on_uninitialize (K), release_unused_sprites, draw_object_on_move_for_menu, draw_new_dialog_box | 17 |
| m_sprite_factory | game core | stays in CGame | keep | 2: on_start (K), on_uninitialize (K) | 0 |
| m_status_map_name | map and world | map_data (existing), sprite_residency (new), map_names (new) | move (m_map_data, m_sprite, m_effect_manager are shared by many users: keep as owned objects, pass by reference) | 0:  | 4 |
| m_tile_spr | map and world | map_data (existing), sprite_residency (new), map_names (new) | move (m_map_data, m_sprite, m_effect_manager are shared by many users: keep as owned objects, pass by reference) | 4: on_uninitialize (K), update_holiday_tiles, release_unused_sprites, pin_map_tile_sprites | 2 |
| m_time | game core | stays in CGame | keep | 2: on_initialize (K), dispatch_link_events (K) | 7 |
| m_time_left_sec_account | login session | login_session (new) | move | 1: CGame (K) | 1 |
| m_time_left_sec_ip | login session | login_session (new) | move | 1: CGame (K) | 1 |
| m_total_char | login session | login_session (new) | move | 0:  | 3 |
| m_vdl_x | motion and combat | action/action_controller, entity_updates (new), player | move | 2: CGame (K), read_map_data | 1 |
| m_vdl_y | motion and combat | action/action_controller, entity_updates (new), player | move | 2: CGame (K), read_map_data | 1 |
| m_world_server_name | login session | login_session (new) | move | 1: on_initialize (K) | 4 |
| totalItemRepair | items | client_items (new) and inventory_manager (existing) | move | 0:  | 2 |
| totalPrice | items | client_items (new) and inventory_manager (existing) | move | 0:  | 2 |
| this | game core | stays in CGame | keep | 15: CGame (K), on_initialize (K), on_update (K), game_recv_msg_handler (K), log_recv_msg_handler, release_unused_sprites, pin_map_tile_sprites, try_replay_cache_for_config, retrieve_item_handler, process_left_click, process_right_click, process_motion_commands, apply_entity_event, on_entity_updates_refused, has_hero_set | 0 |

### Server

| member | group | target (proposed) | v | functions using it in game.cpp (n; K=stays) | ext files (est) |
|---|---|---|---|---|---|
| _lclients | connections and login | login_server (existing), msg_dispatch (new) | move | 8: CGame (K), ~CGame (K), accept_login_from_async, check_client_response_time, msg_process (K), on_login_client_socket_event, on_client_login_read, delete_login_client | 2 |
| m_admin_count | admin and commands | server_command (existing) | move | 3: init (K), find_admin_by_account, find_admin_by_char_name | 2 |
| m_admin_list | admin and commands | server_command (existing) | move | 3: request_init_player_handler, find_admin_by_account, find_admin_by_char_name | 2 |
| m_allow_100_all_skill | server config tunables | server_config (existing, a config struct read by subsystems) | move | 0:  | 0 |
| m_apocalypse_guid | war and crusade state | war_manager (existing) | move | 0:  | 1 |
| m_apocalypse_schedule_end | war and crusade state | war_manager (existing) | move | 2: init (K), apply_server_config (K) | 1 |
| m_apocalypse_schedule_start | war and crusade state | war_manager (existing) | move | 2: init (K), apply_server_config (K) | 0 |
| m_aresden_mana | war and crusade state | war_manager (existing) | move | 1: init (K) | 2 |
| m_aresden_map_index | war and crusade state | war_manager (existing) | move | 2: init (K), register_map | 1 |
| m_aresden_occupy_tiles | war and crusade state | war_manager (existing) | move | 2: CGame (K), init (K) | 0 |
| m_attribute_prefix_types | config distribution | config_distribution (new) and world_loaders (existing) | move | 5: init (K), build_multiplier_lookup, compute_attribute_types_hash, send_client_attribute_types, reload_attribute_types | 0 |
| m_attribute_secondary_types | config distribution | config_distribution (new) and world_loaders (existing) | move | 5: init (K), build_multiplier_lookup, compute_attribute_types_hash, send_client_attribute_types, reload_attribute_types | 0 |
| m_auto_rebooting_count | connections and login | login_server (existing), msg_dispatch (new) | move | 2: CGame (K), on_timer (K) | 0 |
| m_autosave_interval | server config tunables | server_config (existing, a config struct read by subsystems) | move | 3: CGame (K), check_client_response_time, apply_server_config (K) | 0 |
| m_banned_list | connections and login | login_server (existing), msg_dispatch (new) | move | 3: accept_from_async, init (K), check_character_data | 1 |
| m_base_stat_total | server config tunables | server_config (existing, a config struct read by subsystems) | move | 10: CGame (K), request_init_data_handler, client_common_handler (K), state_change_handler, level_up_settings_handler, restore_player_characteristics, apply_server_config (K), enforce_max_level, enforce_base_stat_value, reprocess_online_player | 1 |
| m_base_stat_value | server config tunables | server_config (existing, a config struct read by subsystems) | move | 9: CGame (K), client_common_handler (K), state_change_handler, restore_player_characteristics, apply_server_config (K), enforce_max_level, enforce_base_stat_value, reload_server_config (K), send_server_config_update | 1 |
| m_bt_field_map_index | war and crusade state | war_manager (existing) | move | 3: init (K), check_client_response_time, register_map | 2 |
| m_build_item_list | clients, npcs, maps | stays as the world tables (owned), force_recall_time to force_recall (new) | keep (m_force_recall_time moves) | 3: CGame (K), init (K), quit (K) | 2 |
| m_char_point_limit | server config tunables | server_config (existing, a config struct read by subsystems) | move | 1: CGame (K) | 0 |
| m_city_status | war and crusade state | war_manager (existing) | move | 2: CGame (K), init (K) | 3 |
| m_client_list | clients, npcs, maps | stays as the world tables (owned), force_recall_time to force_recall (new) | keep (m_force_recall_time moves) | 112: build_broadcast_appearance, CGame (K), accept_from_async, init (K), refuse_short_packet, log_target_refusal, find_request_npc, find_give_target, client_motion_handler, client_motion_move_handler, request_init_player_handler, request_init_data_handler, send_client_npc_configs, send_client_map_configs, send_client_balance_config, send_client_color_palette, send_client_attribute_types, fill_player_map_object, compose_init_map_data, delete_client (K), compose_move_map_data, check_client_response_time, load_player_data_from_db, init_player_data, broadcast_server_message, is_blocked_by, chat_msg_handler, client_motion_attack_handler, msg_process (K), client_common_handler (K), send_event_to_near_client_type_b, send_magic_effect_event, send_event_to_near_client_type_b, send_ground_item_event, send_dynamic_object_event, client_motion_stop_handler, send_item_attribute_change, send_gizon_item_change, send_exchange_item_notify, send_crusade_state, send_crusade_result, send_crusade_contribution, send_notify_msg (K), toggle_combat_mode_handler, request_teleport_handler, quit (K), check_level_up, state_change_handler, request_teleport_auth_handler, level_up_settings_handler, check_limited_user, request_civil_right_handler, calc_max_load, calc_total_weight, restore_player_characteristics, check_day_or_night_mode, notice_handler, response_save_player_data_reply_handler, calc_exp_stock, restore_player_rating, weather_processor, force_player_disconnect, save_all_players, toggle_safe_attack_mode_handler, force_disconnect_account, get_max_hp, get_max_mp, get_max_sp, check_special_event, request_noticement_handler, request_check_account_password_handler, request_restart_handler, request_shop_contents_handler, join_party_handler, activate_special_ability_handler, check_connection_handler, request_change_play_mode, is_client_admin, find_client_by_name, gm_teleport_to, get_exp, set_playing_status, force_change_play_mode, request_resurrect_player, on_timer (K), set_force_recall_time, check_force_recall_time, show_client_msg, send_config_reload_notification, push_config_reload_to_clients, request_create_party_handler, party_operation_result_handler, party_operation_result_create, party_operation_result_join, party_operation_result_dismiss, party_operation_result_delete, request_dismiss_party_handler, get_party_info_handler, party_operation_result_info, request_delete_party_handler, request_accept_join_party_handler, check_character_data, force_recall_process, is_enemy_zone, lotery_handler, get_angel_handler, enforce_max_level, enforce_max_stat_value, enforce_base_stat_value, reprocess_online_player, send_server_config_update, reload_formulas | 44 |
| m_client_shortcut | clients, npcs, maps | stays as the world tables (owned), force_recall_time to force_recall (new) | keep (m_force_recall_time moves) | 8: init (K), send_event_to_near_client_type_b, send_magic_effect_event, send_event_to_near_client_type_b, send_ground_item_event, send_dynamic_object_event, add_client_short_cut, remove_client_short_cut | 2 |
| m_client_timeout | server config tunables | server_config (existing, a config struct read by subsystems) | move | 4: CGame (K), check_client_response_time, check_connection_handler, apply_server_config (K) | 0 |
| m_collected_mana | war and crusade state | war_manager (existing) | move | 1: init (K) | 2 |
| m_color_palette | config distribution | config_distribution (new) and world_loaders (existing) | move | 4: init (K), compute_color_palette_hash, send_client_color_palette, reload_color_palette | 1 |
| m_combat_manager | managers | stays (composition root) | keep | 7: CGame (K), ~CGame (K), fill_player_map_object, delete_client (K), client_motion_attack_handler, request_teleport_handler, gm_teleport_to | 10 |
| m_command_permissions | admin and commands | server_command (existing) | move | 2: init (K), get_command_required_level | 3 |
| m_config_hash | config distribution | config_distribution (new) and world_loaders (existing) | move | 5: request_init_data_handler, compute_config_hashes, compute_balance_hash, compute_color_palette_hash, compute_attribute_types_hash | 0 |
| m_crafting_manager | managers | stays (composition root) | keep | 4: CGame (K), ~CGame (K), init (K), client_common_handler (K) | 1 |
| m_creation_items | config distribution | config_distribution (new) and world_loaders (existing) | move | 1: init (K) | 1 |
| m_creation_stat_points | server config tunables | server_config (existing, a config struct read by subsystems) | move | 3: CGame (K), apply_server_config (K), send_server_config_update | 1 |
| m_crusade_count | war and crusade state | war_manager (existing) | move | 1: init (K) | 0 |
| m_crusade_guid | war and crusade state | war_manager (existing) | move | 4: init (K), request_init_data_handler, load_player_data_from_db, request_teleport_handler | 4 |
| m_crusade_structures | war and crusade state | war_manager (existing) | move | 1: init (K) | 2 |
| m_crusade_war_schedule | war and crusade state | war_manager (existing) | move | 2: init (K), apply_server_config (K) | 1 |
| m_crusade_winner_side | war and crusade state | war_manager (existing) | move | 1: init (K) | 1 |
| m_cur_msgs | connections and login | login_server (existing), msg_dispatch (new) | move | 3: CGame (K), init (K), msg_process (K) | 0 |
| m_day_or_night | world clock | world_clock (new), game loop timers stay | move (game loop timers keep) | 5: init (K), request_init_data_handler, request_teleport_handler, check_day_or_night_mode, gm_teleport_to | 1 |
| m_delay_event_manager | managers | stays (composition root) | keep | 6: CGame (K), ~CGame (K), delete_client (K), msg_process (K), on_timer (K), force_recall_process | 7 |
| m_drop_tables | config distribution | config_distribution (new) and world_loaders (existing) | move | 2: CGame (K), init (K) | 2 |
| m_dynamic_object_manager | managers | stays (composition root) | keep | 4: CGame (K), ~CGame (K), client_motion_attack_handler, on_timer (K) | 5 |
| m_elvine_mana | war and crusade state | war_manager (existing) | move | 1: init (K) | 2 |
| m_elvine_map_index | war and crusade state | war_manager (existing) | move | 2: init (K), register_map | 1 |
| m_elvine_occupy_tiles | war and crusade state | war_manager (existing) | move | 2: CGame (K), init (K) | 0 |
| m_enemy_kill_adjust | war and crusade state | war_manager (existing) | move | 2: CGame (K), apply_server_config (K) | 1 |
| m_enemy_kill_mode | war and crusade state | war_manager (existing) | move | 2: CGame (K), apply_server_config (K) | 1 |
| m_entity_batch_dirty | clients, npcs, maps | stays as the world tables (owned), force_recall_time to force_recall (new) | keep (m_force_recall_time moves) | 0:  | 1 |
| m_entity_manager | managers | stays (composition root) | keep | 9: CGame (K), ~CGame (K), init (K), fill_npc_map_object, delete_client (K), create_new_npc, npc_process, request_teleport_handler, on_timer (K) | 6 |
| m_equip_validation_time | world clock | world_clock (new), game loop timers stay | move (game loop timers keep) | 2: init (K), on_timer (K) | 0 |
| m_exit_process_time | notice, shutdown, special events | notice_manager (new), special_event (new), shutdown stays in game loop | move (shutdown fields keep) | 1: on_timer (K) | 1 |
| m_final_shutdown_count | notice, shutdown, special events | notice_manager (new), special_event (new), shutdown stays in game loop | move (shutdown fields keep) | 2: init (K), on_timer (K) | 0 |
| m_fishing_manager | managers | stays (composition root) | keep | 6: CGame (K), ~CGame (K), init (K), delete_client (K), client_common_handler (K), on_timer (K) | 3 |
| m_force_recall_time | clients, npcs, maps | stays as the world tables (owned), force_recall_time to force_recall (new) | keep (m_force_recall_time moves) | 3: CGame (K), set_force_recall_time, check_force_recall_time | 0 |
| m_formula_engine | server config tunables | server_config (existing, a config struct read by subsystems) | move | 9: init (K), compute_balance_hash, send_client_balance_config, get_level_exp, calc_max_load, get_max_hp, get_max_mp, get_max_sp, reload_formulas | 2 |
| m_game_listen_ip | connections and login | login_server (existing), msg_dispatch (new) | move | 1: apply_server_config (K) | 2 |
| m_game_listen_port | connections and login | login_server (existing), msg_dispatch (new) | move | 1: apply_server_config (K) | 2 |
| m_game_time_1 | world clock | world_clock (new), game loop timers stay | move (game loop timers keep) | 1: init (K) | 0 |
| m_game_time_2 | world clock | world_clock (new), game loop timers stay | move (game loop timers keep) | 3: init (K), msg_process (K), on_timer (K) | 0 |
| m_game_time_3 | world clock | world_clock (new), game loop timers stay | move (game loop timers keep) | 2: init (K), on_timer (K) | 0 |
| m_game_time_4 | world clock | world_clock (new), game loop timers stay | move (game loop timers keep) | 2: init (K), on_timer (K) | 0 |
| m_game_time_5 | world clock | world_clock (new), game loop timers stay | move (game loop timers keep) | 2: init (K), on_timer (K) | 0 |
| m_game_time_6 | world clock | world_clock (new), game loop timers stay | move (game loop timers keep) | 2: init (K), on_timer (K) | 0 |
| m_godh_map_index | war and crusade state | war_manager (existing) | move | 2: init (K), register_map | 1 |
| m_gold_drop_rate | server config tunables | server_config (existing, a config struct read by subsystems) | move | 2: CGame (K), apply_server_config (K) | 1 |
| m_grand_magic_mana_consumption | server config tunables | server_config (existing, a config struct read by subsystems) | move | 2: CGame (K), apply_server_config (K) | 0 |
| m_guild_manager | managers | stays (composition root) | keep | 2: CGame (K), ~CGame (K) | 0 |
| m_health_regen_interval | server config tunables | server_config (existing, a config struct read by subsystems) | move | 2: CGame (K), apply_server_config (K) | 1 |
| m_heldenian_aresden_dead | war and crusade state | war_manager (existing) | move | 1: init (K) | 2 |
| m_heldenian_aresden_left_tower | war and crusade state | war_manager (existing) | move | 1: init (K) | 2 |
| m_heldenian_elvine_dead | war and crusade state | war_manager (existing) | move | 1: init (K) | 2 |
| m_heldenian_elvine_left_tower | war and crusade state | war_manager (existing) | move | 1: init (K) | 2 |
| m_heldenian_finish_time | war and crusade state | war_manager (existing) | move | 0:  | 1 |
| m_heldenian_guid | war and crusade state | war_manager (existing) | move | 2: request_init_data_handler, request_teleport_handler | 3 |
| m_heldenian_initiated | war and crusade state | war_manager (existing) | move | 4: init (K), request_init_data_handler, client_motion_attack_handler, request_teleport_handler | 2 |
| m_heldenian_mode_type | war and crusade state | war_manager (existing) | move | 1: init (K) | 2 |
| m_heldenian_running | war and crusade state | war_manager (existing) | move | 2: init (K), on_timer (K) | 1 |
| m_heldenian_start_hour | war and crusade state | war_manager (existing) | move | 0:  | 1 |
| m_heldenian_start_minute | war and crusade state | war_manager (existing) | move | 0:  | 1 |
| m_heldenian_start_time | war and crusade state | war_manager (existing) | move | 0:  | 1 |
| m_heldenian_type | war and crusade state | war_manager (existing) | move | 1: init (K) | 1 |
| m_heldenian_victory_type | war and crusade state | war_manager (existing) | move | 0:  | 1 |
| m_hunger_consume_interval | server config tunables | server_config (existing, a config struct read by subsystems) | move | 2: CGame (K), apply_server_config (K) | 1 |
| m_is_apocalypse_mode | war and crusade state | war_manager (existing) | move | 5: init (K), request_init_data_handler, check_client_response_time, request_teleport_handler, request_teleport_auth_handler | 2 |
| m_is_apocalypse_mode_legacy | war and crusade state | war_manager (existing) | move | 0:  | 0 |
| m_is_apocalypse_starter | war and crusade state | war_manager (existing) | move | 1: init (K) | 1 |
| m_is_build_item_available | config distribution | config_distribution (new) and world_loaders (existing) | move | 1: init (K) | 0 |
| m_is_crusade_mode | war and crusade state | war_manager (existing) | move | 9: init (K), request_init_data_handler, delete_client (K), check_client_response_time, chat_msg_handler, request_teleport_handler, request_teleport_auth_handler, request_restart_handler, force_recall_process | 8 |
| m_is_crusade_war_starter | war and crusade state | war_manager (existing) | move | 1: init (K) | 1 |
| m_is_drop_table_available | config distribution | config_distribution (new) and world_loaders (existing) | move | 2: CGame (K), init (K) | 0 |
| m_is_game_started | world clock | world_clock (new), game loop timers stay | move (game loop timers keep) | 5: CGame (K), accept_login_from_async, accept_from_async, init (K), on_timer (K) | 0 |
| m_is_heldenian_mode | war and crusade state | war_manager (existing) | move | 5: init (K), request_init_data_handler, check_client_response_time, request_teleport_handler, on_timer (K) | 4 |
| m_is_heldenian_teleport | war and crusade state | war_manager (existing) | move | 0:  | 0 |
| m_is_item_available | config distribution | config_distribution (new) and world_loaders (existing) | move | 1: init (K) | 0 |
| m_is_magic_available | config distribution | config_distribution (new) and world_loaders (existing) | move | 1: init (K) | 0 |
| m_is_npc_available | config distribution | config_distribution (new) and world_loaders (existing) | move | 1: init (K) | 0 |
| m_is_portion_available | config distribution | config_distribution (new) and world_loaders (existing) | move | 1: init (K) | 0 |
| m_is_quest_available | config distribution | config_distribution (new) and world_loaders (existing) | move | 1: init (K) | 0 |
| m_is_server_shutdown | notice, shutdown, special events | notice_manager (new), special_event (new), shutdown stays in game loop | move (shutdown fields keep) | 4: CGame (K), init (K), on_close (K), on_timer (K) | 0 |
| m_is_shop_data_available | config distribution | config_distribution (new) and world_loaders (existing) | move | 3: init (K), request_shop_contents_handler, reload_shop_configs | 2 |
| m_is_skill_available | config distribution | config_distribution (new) and world_loaders (existing) | move | 1: init (K) | 0 |
| m_is_special_event_time | notice, shutdown, special events | notice_manager (new), special_event (new), shutdown stays in game loop | move (shutdown fields keep) | 2: init (K), special_event_handler | 1 |
| m_is_teleport_available | config distribution | config_distribution (new) and world_loaders (existing) | move | 0:  | 0 |
| m_item_config_list | config distribution | config_distribution (new) and world_loaders (existing) | move | 7: build_broadcast_appearance, CGame (K), init (K), build_magic_manual_index, compute_config_hashes, client_common_handler (K), quit (K) | 7 |
| m_item_manager | managers | stays (composition root) | keep | 20: CGame (K), ~CGame (K), request_init_data_handler, delete_client (K), check_client_response_time, load_player_data_from_db, init_player_data, msg_process (K), client_common_handler (K), request_teleport_handler, check_level_up, level_up_settings_handler, calc_total_weight, calc_exp_stock, check_special_event, on_timer (K), push_config_reload_to_clients, lotery_handler, get_angel_handler, reprocess_online_player | 18 |
| m_lag_protection_interval | server config tunables | server_config (existing, a config struct read by subsystems) | move | 2: CGame (K), apply_server_config (K) | 1 |
| m_last_connection_id | connections and login | login_server (existing), msg_dispatch (new) | move | 2: accept_login_from_async, accept_from_async | 0 |
| m_last_crusade_date | war and crusade state | war_manager (existing) | move | 1: init (K) | 0 |
| m_last_crusade_winner | war and crusade state | war_manager (existing) | move | 1: init (K) | 1 |
| m_last_heldenian_winner | war and crusade state | war_manager (existing) | move | 1: init (K) | 2 |
| m_latest_crusade_date | war and crusade state | war_manager (existing) | move | 1: init (K) | 1 |
| m_level_exp_table | progression tables | player_progression (new) | move | 5: init (K), init_player_data, client_common_handler (K), check_level_up, get_exp_level | 1 |
| m_levelup_stat_gain | server config tunables | server_config (existing, a config struct read by subsystems) | move | 12: CGame (K), request_init_data_handler, client_common_handler (K), check_level_up, state_change_handler, level_up_settings_handler, restore_player_characteristics, on_start_game_signal (K), apply_server_config (K), enforce_max_level, enforce_base_stat_value, reprocess_online_player | 0 |
| m_loaded_server_config | server config tunables | server_config (existing, a config struct read by subsystems) | move | 6: init (K), notice_handler, request_noticement_handler, request_shop_contents_handler, adopt_server_config (K), reload_server_config (K) | 2 |
| m_login_listen_ip | connections and login | login_server (existing), msg_dispatch (new) | move | 2: send_notify_msg (K), apply_server_config (K) | 1 |
| m_login_listen_port | connections and login | login_server (existing), msg_dispatch (new) | move | 2: send_notify_msg (K), apply_server_config (K) | 1 |
| m_loot_manager | managers | stays (composition root) | keep | 3: CGame (K), ~CGame (K), client_common_handler (K) | 1 |
| m_magic_config_list | config distribution | config_distribution (new) and world_loaders (existing) | move | 5: CGame (K), init (K), compute_config_hashes, client_common_handler (K), quit (K) | 5 |
| m_magic_manager | managers | stays (composition root) | keep | 6: CGame (K), ~CGame (K), request_init_data_handler, msg_process (K), client_common_handler (K), push_config_reload_to_clients | 4 |
| m_magic_to_manual_item | config distribution | config_distribution (new) and world_loaders (existing) | move | 1: build_magic_manual_index | 0 |
| m_mana_regen_interval | server config tunables | server_config (existing, a config struct read by subsystems) | move | 2: CGame (K), apply_server_config (K) | 1 |
| m_manual_time | world clock | world_clock (new), game loop timers stay | move (game loop timers keep) | 0:  | 0 |
| m_map_list | clients, npcs, maps | stays as the world tables (owned), force_recall_time to force_recall (new) | keep (m_force_recall_time moves) | 38: CGame (K), init (K), client_motion_move_handler, request_init_data_handler, send_client_map_configs, compute_config_hashes, compose_init_map_data, delete_client (K), compose_move_map_data, check_client_response_time, load_player_data_from_db, spawn_map_npcs_from_database, chat_msg_handler, client_motion_attack_handler, get_next_move_dir, get_empty_position, client_common_handler (K), client_motion_stop_handler, request_teleport_handler, quit (K), request_teleport_auth_handler, request_civil_right_handler, get_player_number_on_spot, check_day_or_night_mode, calc_exp_stock, calc_player_num, weather_processor, get_map_index, get_map_initial_point, update_map_sector_info, aging_map_sector_info, gm_teleport_to, get_exp, set_playing_status, register_map, force_recall_process, is_enemy_zone, lotery_handler | 18 |
| m_map_sector_info_time | world clock | world_clock (new), game loop timers stay | move (game loop timers keep) | 2: init (K), on_timer (K) | 0 |
| m_map_sector_info_update_count | world clock | world_clock (new), game loop timers stay | move (game loop timers keep) | 2: init (K), on_timer (K) | 0 |
| m_max_bank_items | server config tunables | server_config (existing, a config struct read by subsystems) | move | 4: CGame (K), request_init_data_handler, apply_server_config (K), send_server_config_update | 1 |
| m_max_bots | connections and login | login_server (existing), msg_dispatch (new) | move | 0:  | 0 |
| m_max_clients | connections and login | login_server (existing), msg_dispatch (new) | move | 3: CGame (K), accept_from_async, init (K) | 0 |
| m_max_construction_points | server config tunables | server_config (existing, a config struct read by subsystems) | move | 2: CGame (K), apply_server_config (K) | 2 |
| m_max_creation_stat_value | server config tunables | server_config (existing, a config struct read by subsystems) | move | 3: CGame (K), apply_server_config (K), send_server_config_update | 1 |
| m_max_level | server config tunables | server_config (existing, a config struct read by subsystems) | move | 11: CGame (K), request_init_data_handler, client_common_handler (K), check_level_up, state_change_handler, on_start_game_signal (K), check_character_data, force_recall_process, apply_server_config (K), reload_server_config (K), send_server_config_update | 5 |
| m_max_msgs | connections and login | login_server (existing), msg_dispatch (new) | move | 3: CGame (K), init (K), msg_process (K) | 0 |
| m_max_stat_value | server config tunables | server_config (existing, a config struct read by subsystems) | move | 7: CGame (K), request_init_data_handler, init_player_data, on_start_game_signal (K), apply_server_config (K), reload_server_config (K), send_server_config_update | 1 |
| m_max_summon_points | server config tunables | server_config (existing, a config struct read by subsystems) | move | 4: CGame (K), request_init_data_handler, request_teleport_handler, apply_server_config (K) | 0 |
| m_max_user_sys_time | connections and login | login_server (existing), msg_dispatch (new) | move | 2: CGame (K), init (K) | 0 |
| m_max_war_contribution | server config tunables | server_config (existing, a config struct read by subsystems) | move | 2: CGame (K), apply_server_config (K) | 3 |
| m_maximum_hit_ratio | server config tunables | server_config (existing, a config struct read by subsystems) | move | 2: CGame (K), apply_server_config (K) | 1 |
| m_meteor_strike_result | war and crusade state | war_manager (existing) | move | 0:  | 1 |
| m_middle_crusade_structure_info | war and crusade state | war_manager (existing) | move | 1: init (K) | 1 |
| m_middleland_map_index | war and crusade state | war_manager (existing) | move | 3: CGame (K), init (K), register_map | 2 |
| m_minimum_hit_ratio | server config tunables | server_config (existing, a config struct read by subsystems) | move | 2: CGame (K), apply_server_config (K) | 1 |
| m_mining_manager | managers | stays (composition root) | keep | 4: CGame (K), ~CGame (K), client_motion_attack_handler, on_timer (K) | 0 |
| m_msgQueue | connections and login | login_server (existing), msg_dispatch (new) | move | 2: put_msg_queue (K), get_msg_queue (K) | 0 |
| m_msg_buffer | connections and login | login_server (existing), msg_dispatch (new) | move | 1: msg_process (K) | 0 |
| m_next_npc_process_time | world clock | world_clock (new), game loop timers stay | move (game loop timers keep) | 1: npc_process | 0 |
| m_nighttime_duration | server config tunables | server_config (existing, a config struct read by subsystems) | move | 4: CGame (K), init (K), check_day_or_night_mode, apply_server_config (K) | 0 |
| m_notice_data | notice, shutdown, special events | notice_manager (new), special_event (new), shutdown stays in game loop | move (shutdown fields keep) | 2: init (K), quit (K) | 0 |
| m_notice_data_size | notice, shutdown, special events | notice_manager (new), special_event (new), shutdown stays in game loop | move (shutdown fields keep) | 1: init (K) | 0 |
| m_notice_msg_list | notice, shutdown, special events | notice_manager (new), special_event (new), shutdown stays in game loop | move (shutdown fields keep) | 4: CGame (K), init (K), read_notify_msg_list_file, notice_handler | 0 |
| m_notice_time | notice, shutdown, special events | notice_manager (new), special_event (new), shutdown stays in game loop | move (shutdown fields keep) | 2: init (K), notice_handler | 0 |
| m_npc_config_list | config distribution | config_distribution (new) and world_loaders (existing) | move | 9: CGame (K), init (K), send_client_npc_configs, compute_config_hashes, spawn_map_npcs_from_database, find_npc_config_id, init_npc_attr, quit (K), reload_npc_configs | 3 |
| m_npc_construction_point | war and crusade state | war_manager (existing) | move | 1: init (K) | 1 |
| m_npc_list | clients, npcs, maps | stays as the world tables (owned), force_recall_time to force_recall (new) | keep (m_force_recall_time moves) | 11: CGame (K), init (K), find_request_npc, fill_npc_map_object, compose_init_map_data, delete_client (K), compose_move_map_data, client_motion_attack_handler, request_teleport_handler, release_follow_mode, get_follower_number | 16 |
| m_npc_shop_mappings | config distribution | config_distribution (new) and world_loaders (existing) | move | 2: request_shop_contents_handler, reload_shop_configs | 2 |
| m_on_exit_process | notice, shutdown, special events | notice_manager (new), special_event (new), shutdown stays in game loop | move (shutdown fields keep) | 2: init (K), on_timer (K) | 2 |
| m_oversize_announcement_warned | server config tunables | server_config (existing, a config struct read by subsystems) | move | 1: request_noticement_handler | 0 |
| m_party_info | party | party_manager (existing) | move | 8: CGame (K), delete_client (K), get_exp, party_operation_result_handler, party_operation_result_create, party_operation_result_join, party_operation_result_dismiss, party_operation_result_delete | 0 |
| m_party_manager | managers | stays (composition root) | keep | 3: CGame (K), ~CGame (K), party_operation | 0 |
| m_pending_game_entries | connections and login | login_server (existing), msg_dispatch (new) | move | 2: admit_game_entry, consume_game_entry | 0 |
| m_poison_damage_interval | server config tunables | server_config (existing, a config struct read by subsystems) | move | 2: CGame (K), apply_server_config (K) | 1 |
| m_prefix_max_value | config distribution | config_distribution (new) and world_loaders (existing) | move | 1: build_multiplier_lookup | 1 |
| m_prefix_min_value | config distribution | config_distribution (new) and world_loaders (existing) | move | 1: build_multiplier_lookup | 1 |
| m_prefix_multiplier | config distribution | config_distribution (new) and world_loaders (existing) | move | 2: build_multiplier_lookup, client_motion_attack_handler | 3 |
| m_prev_send_notice_msg | notice, shutdown, special events | notice_manager (new), special_event (new), shutdown stays in game loop | move (shutdown fields keep) | 1: notice_handler | 0 |
| m_primary_drop_rate | server config tunables | server_config (existing, a config struct read by subsystems) | move | 2: CGame (K), apply_server_config (K) | 1 |
| m_quest_manager | managers | stays (composition root) | keep | 8: CGame (K), ~CGame (K), init (K), client_motion_move_handler, request_init_data_handler, init_player_data, client_common_handler (K), request_teleport_handler | 2 |
| m_raid_time_friday | war and crusade state | war_manager (existing) | move | 4: CGame (K), set_force_recall_time, check_force_recall_time, apply_server_config (K) | 0 |
| m_raid_time_monday | war and crusade state | war_manager (existing) | move | 4: CGame (K), set_force_recall_time, check_force_recall_time, apply_server_config (K) | 0 |
| m_raid_time_saturday | war and crusade state | war_manager (existing) | move | 4: CGame (K), set_force_recall_time, check_force_recall_time, apply_server_config (K) | 0 |
| m_raid_time_sunday | war and crusade state | war_manager (existing) | move | 4: CGame (K), set_force_recall_time, check_force_recall_time, apply_server_config (K) | 0 |
| m_raid_time_thursday | war and crusade state | war_manager (existing) | move | 4: CGame (K), set_force_recall_time, check_force_recall_time, apply_server_config (K) | 0 |
| m_raid_time_tuesday | war and crusade state | war_manager (existing) | move | 4: CGame (K), set_force_recall_time, check_force_recall_time, apply_server_config (K) | 0 |
| m_raid_time_wednesday | war and crusade state | war_manager (existing) | move | 4: CGame (K), set_force_recall_time, check_force_recall_time, apply_server_config (K) | 0 |
| m_realm_name | connections and login | login_server (existing), msg_dispatch (new) | move | 2: on_close (K), apply_server_config (K) | 1 |
| m_received_item_list | war and crusade state | war_manager (existing) | move | 1: CGame (K) | 0 |
| m_regen_manager | managers | stays (composition root) | keep | 2: CGame (K), check_client_response_time | 0 |
| m_rep_drop_modifier | server config tunables | server_config (existing, a config struct read by subsystems) | move | 1: apply_server_config (K) | 1 |
| m_secondary_drop_rate | server config tunables | server_config (existing, a config struct read by subsystems) | move | 2: CGame (K), apply_server_config (K) | 1 |
| m_secondary_max_value | config distribution | config_distribution (new) and world_loaders (existing) | move | 1: build_multiplier_lookup | 0 |
| m_secondary_min_value | config distribution | config_distribution (new) and world_loaders (existing) | move | 1: build_multiplier_lookup | 0 |
| m_secondary_multiplier | config distribution | config_distribution (new) and world_loaders (existing) | move | 1: build_multiplier_lookup | 1 |
| m_server_config_fresh | server config tunables | server_config (existing, a config struct read by subsystems) | move | 2: init (K), adopt_server_config (K) | 0 |
| m_shop_data | config distribution | config_distribution (new) and world_loaders (existing) | move | 2: request_shop_contents_handler, reload_shop_configs | 2 |
| m_shutdown_code | notice, shutdown, special events | notice_manager (new), special_event (new), shutdown stays in game loop | move (shutdown fields keep) | 3: CGame (K), init (K), on_timer (K) | 0 |
| m_shutdown_delay_ms | notice, shutdown, special events | notice_manager (new), special_event (new), shutdown stays in game loop | move (shutdown fields keep) | 2: init (K), on_timer (K) | 1 |
| m_shutdown_message | notice, shutdown, special events | notice_manager (new), special_event (new), shutdown stays in game loop | move (shutdown fields keep) | 2: init (K), on_timer (K) | 1 |
| m_shutdown_milestones | notice, shutdown, special events | notice_manager (new), special_event (new), shutdown stays in game loop | move (shutdown fields keep) | 1: on_timer (K) | 1 |
| m_shutdown_next_milestone | notice, shutdown, special events | notice_manager (new), special_event (new), shutdown stays in game loop | move (shutdown fields keep) | 2: init (K), on_timer (K) | 1 |
| m_shutdown_start_time | notice, shutdown, special events | notice_manager (new), special_event (new), shutdown stays in game loop | move (shutdown fields keep) | 2: init (K), on_timer (K) | 1 |
| m_skill_config_list | config distribution | config_distribution (new) and world_loaders (existing) | move | 5: CGame (K), init (K), compute_config_hashes, client_common_handler (K), quit (K) | 3 |
| m_skill_manager | managers | stays (composition root) | keep | 10: CGame (K), ~CGame (K), init (K), client_motion_move_handler, request_init_data_handler, client_motion_attack_handler, msg_process (K), client_common_handler (K), client_motion_stop_handler, push_config_reload_to_clients | 7 |
| m_skill_progress_threshold | progression tables | player_progression (new) | move | 1: init (K) | 2 |
| m_slate_success_rate | server config tunables | server_config (existing, a config struct read by subsystems) | move | 2: CGame (K), apply_server_config (K) | 1 |
| m_special_event_time | notice, shutdown, special events | notice_manager (new), special_event (new), shutdown stays in game loop | move (shutdown fields keep) | 2: init (K), special_event_handler | 0 |
| m_special_event_type | notice, shutdown, special events | notice_manager (new), special_event (new), shutdown stays in game loop | move (shutdown fields keep) | 1: special_event_handler | 1 |
| m_stamina_regen_interval | server config tunables | server_config (existing, a config struct read by subsystems) | move | 2: CGame (K), apply_server_config (K) | 1 |
| m_status_effect_manager | managers | stays (composition root) | keep | 5: CGame (K), ~CGame (K), check_client_response_time, client_motion_attack_handler, force_recall_process | 7 |
| m_strategic_status | war and crusade state | war_manager (existing) | move | 1: init (K) | 0 |
| m_summon_creature_duration | server config tunables | server_config (existing, a config struct read by subsystems) | move | 2: CGame (K), apply_server_config (K) | 0 |
| m_summon_thresholds | config distribution | config_distribution (new) and world_loaders (existing) | move | 1: init (K) | 2 |
| m_teleport_list_manager | managers | stays (composition root) | keep | 2: init (K), msg_process (K) | 0 |
| m_temp_npc_item | clients, npcs, maps | stays as the world tables (owned), force_recall_time to force_recall (new) | keep (m_force_recall_time moves) | 0:  | 0 |
| m_total_bots | connections and login | login_server (existing), msg_dispatch (new) | move | 0:  | 0 |
| m_total_clients | connections and login | login_server (existing), msg_dispatch (new) | move | 4: CGame (K), accept_from_async, init (K), delete_client (K) | 0 |
| m_total_game_server_bots | connections and login | login_server (existing), msg_dispatch (new) | move | 0:  | 0 |
| m_total_game_server_clients | connections and login | login_server (existing), msg_dispatch (new) | move | 2: CGame (K), init (K) | 1 |
| m_total_game_server_max_bots | connections and login | login_server (existing), msg_dispatch (new) | move | 0:  | 0 |
| m_total_game_server_max_clients | connections and login | login_server (existing), msg_dispatch (new) | move | 2: CGame (K), init (K) | 0 |
| m_total_maps | clients, npcs, maps | stays as the world tables (owned), force_recall_time to force_recall (new) | keep (m_force_recall_time moves) | 3: CGame (K), init (K), register_map | 0 |
| m_total_middle_crusade_structures | war and crusade state | war_manager (existing) | move | 1: init (K) | 1 |
| m_total_notice_msg | notice, shutdown, special events | notice_manager (new), special_event (new), shutdown stays in game loop | move (shutdown fields keep) | 2: read_notify_msg_list_file, notice_handler | 0 |
| m_war_manager | managers | stays (composition root) | keep | 9: CGame (K), ~CGame (K), request_init_data_handler, check_client_response_time, msg_process (K), client_common_handler (K), request_teleport_handler, on_timer (K), on_start_game_signal (K) | 6 |
| m_weather_time | world clock | world_clock (new), game loop timers stay | move (game loop timers keep) | 2: init (K), on_timer (K) | 0 |
| var_88C | war and crusade state | war_manager (existing) | move | 0:  | 1 |
| var_89C | war and crusade state | war_manager (existing) | move | 0:  | 0 |
| var_8A0 | war and crusade state | war_manager (existing) | move | 0:  | 0 |
| var_A38 | war and crusade state | war_manager (existing) | move | 0:  | 0 |
| this | core | stays in CGame | keep | 24: CGame (K), accept_from_async, init (K), client_motion_handler, client_motion_move_handler, request_init_player_handler, request_init_data_handler, send_event_to_near_client_type_a, flush_entity_batches, load_player_data_from_db, client_common_handler (K), request_teleport_handler, state_change_handler, request_teleport_auth_handler, request_restart_handler, gm_teleport_to, request_resurrect_player, on_start_game_signal (K), register_map, local_update_configs, reload_npc_configs, reload_shop_configs, reprocess_online_player, reload_formulas | 0 |

Item placement pattern (user guidance 2026-11-29): shared types live next to the type, client-only or server-only code in a companion pair. Proposed names, snake_case, checked free of collisions with the files listed in the architecture doc and the directory listing: client `client_items.h/.cpp` namespace `hb::client::items`: cache_process_item_config, get_item_config, get_item_draw, find_item_id_by_name, item_drop_history, with item_draw_ref, m_item_config_list and the m_item_drop* members. `network_messages_items.cpp` (existing) takes init_item_list and retrieve_item_handler. `inventory_manager.cpp` (existing) takes is_item_on_hand and has_item_with_sub_type and the equip-state members (m_is_item_equipped, m_item_order, m_item_equipment_status); repair-all (m_repair_all, totalItemRepair, totalPrice) goes with dialog_box_sell_or_repair or a repair_all.h/.cpp next to dialog_box_repair_all. Shared `item/` keeps what both sides use; it has no .cpp today, so a first shared `item.cpp` is only warranted if a function is genuinely shared. Server: `item_manager` (existing) already is the server companion; `item_instance_of`, NormalizeItemName, lotery_handler, get_angel_handler go there. Same split for magic (`client_magic`, server `magic_manager`), skills (`client_skills`, server `skill_manager`), npc config (`client_npc_config`, server `entity_manager`).

