## 2. Every function defined in game.cpp

Columns: lines are the span including its `///` docs (measured); data members and CGame calls are identifier matches in the body (measured, strict); ext caller files est.

### Client

| lines (span, n) | function | subsystem | target | v | data members | CGame calls | ext caller files (est) |
|---|---|---|---|---|---|---|---|
| 143-166 (24) | read_settings | settings | config_manager.cpp (existing) | R | 3 | 0 | 0 |
| 168-188 (21) | write_settings | settings | config_manager.cpp (existing) | R | 2 | 0 | 1 |
| 190-236 (47) | CGame | app | game.cpp | K | 20 | 1 | 0 |
| 240-309 (70) | on_initialize | app | game.cpp | K | 16 | 1 | 45 |
| 311-381 (71) | on_start | app | game.cpp | K | 4 | 0 | 0 |
| 383-400 (18) | on_run | app | game.cpp | K | 1 | 2 | 0 |
| 402-432 (31) | on_uninitialize | app | game.cpp | K | 11 | 2 | 22 |
| 434-481 (48) | on_event | app | game.cpp | K | 1 | 2 | 0 |
| 483-507 (25) | on_key_event | app | game.cpp | K | 0 | 2 | 0 |
| 509-541 (33) | on_native_message | app | game.cpp | K | 0 | 0 | 0 |
| 543-563 (21) | on_text_input | app | game.cpp | K | 1 | 0 | 4 |
| 565-610 (46) | draw_cursor | cursor | cursor_art.cpp (existing) | M | 5 | 0 | 0 |
| 614-649 (36) | on_update | app | game.cpp | K | 3 | 6 | 61 |
| 651-707 (57) | update_alt_enter | window | window_state.h/.cpp (new) | R | 1 | 1 | 0 |
| 709-723 (15) | update_holiday_tiles | sprite_residency | sprite_residency.h/.cpp (new) | M | 2 | 0 | 0 |
| 725-794 (70) | on_render | app | game.cpp | K | 4 | 2 | 45 |
| 797-800 (4) | on_game_socket_event | net_transport | net_link.cpp (existing, net_service) | R | 0 | 1 | 0 |
| 802-805 (4) | on_log_socket_event | net_transport | net_link.cpp (existing, net_service) | R | 0 | 1 | 0 |
| 807-865 (59) | dispatch_link_events | net_transport | net_link.cpp (existing, net_service) | R | 2 | 6 | 0 |
| 868-884 (17) | check_send_result | net_transport | net_link.cpp (existing, net_service) | R | 0 | 2 | 0 |
| 887-901 (15) | journal_note_packet | journal | agent_journal.cpp (existing, declared agent_journal.h:474) | M | 0 | 0 | 1 |
| 904-913 (10) | send_game_packet_impl | net_transport | packet_send_helpers.h / net_link.cpp (existing) | R | 0 | 2 | 3 |
| 915-924 (10) | send_game_packet_raw | net_transport | packet_send_helpers.h / net_link.cpp (existing) | R | 0 | 2 | 2 |
| 926-947 (22) | send_chat_message | chat | chat_manager.cpp (existing) | M | 0 | 2 | 2 |
| 949-953 (5) | set_pending_login_packet_impl | login | login_session.h/.cpp (new) | M | 1 | 1 | 0 |
| 956-1037 (82) | cache_process_item_config | items | client_items.h/.cpp (new) | M | 1 | 0 | 0 |
| 1039-1098 (60) | cache_process_magic_config | magic | client_magic.h/.cpp (new) | M | 1 | 0 | 0 |
| 1100-1154 (55) | cache_process_skill_config | skills | client_skills.h/.cpp (new) | M | 2 | 0 | 0 |
| 1156-1201 (46) | cache_process_npc_config | npc_config | client_npc_config.h/.cpp (new) | M | 2 | 0 | 0 |
| 1203-1209 (7) | get_npc_config_name_by_id | npc_config | client_npc_config.h/.cpp (new) | M | 1 | 0 | 5 |
| 1211-1216 (6) | resolve_npc_type | npc_config | client_npc_config.h/.cpp (new) | M | 1 | 0 | 0 |
| 1218-1256 (39) | cache_process_map_config | map_names | map_names.h/.cpp (new) | M | 2 | 0 | 0 |
| 1258-1280 (23) | cache_process_balance_config | config_sync | config_sync.h/.cpp (new) | M | 1 | 0 | 0 |
| 1282-1317 (36) | cache_process_color_palette | config_sync | config_sync.h/.cpp (new) | M | 2 | 0 | 0 |
| 1319-1367 (49) | cache_process_attribute_types | config_sync | config_sync.h/.cpp (new) | M | 3 | 0 | 0 |
| 1369-1684 (316) | game_recv_msg_handler | net_dispatch | network_message_manager.cpp (existing) | R | 20 | 13 | 0 |
| 1686-1715 (30) | connection_establish_handler | net_handlers_system | network_messages_system.cpp (existing) | M | 5 | 3 | 0 |
| 1717-1752 (36) | init_player_response_handler | net_handlers_player | network_messages_player.cpp (existing) | M | 1 | 2 | 0 |
| 1754-1825 (72) | on_timer | app | game.cpp | K | 7 | 7 | 0 |
| 1827-1860 (34) | common_event_handler | net_handlers_events | network_messages_events.cpp (existing) | M | 2 | 0 | 1 |
| 1863-1866 (4) | on_game | app | game.cpp (accessor) | K | 0 | 0 | 38 |
| 1868-1871 (4) | add_event_list | event_list | event_list_manager.cpp (existing) | M | 0 | 0 | 41 |
| 1875-1902 (28) | map_data_fits | net_handlers_map | network_messages_map.cpp (existing) | M | 0 | 0 | 0 |
| 1905-2030 (126) | read_map_data | net_handlers_map | network_messages_map.cpp (existing) | M | 3 | 2 | 0 |
| 2032-2048 (17) | retry_login_with_server_window | login | login_session.h/.cpp (new) | M | 6 | 2 | 0 |
| 2050-2087 (38) | log_response_handler | login | login_session.h/.cpp (new) | M | 1 | 3 | 0 |
| 2089-2126 (38) | log_recv_msg_handler | login | login_session.h/.cpp (new) | M | 1 | 4 | 0 |
| 2128-2243 (116) | change_game_mode | game_mode | game_mode_manager.cpp (existing) | R | 1 | 0 | 18 |
| 2245-2300 (56) | release_unused_sprites | sprite_residency | sprite_residency.h/.cpp (new) | M | 6 | 0 | 0 |
| 2302-2364 (63) | pin_map_tile_sprites | sprite_residency | sprite_residency.h/.cpp (new) | M | 4 | 1 | 0 |
| 2366-2477 (112) | chat_msg_handler | chat | chat_manager.cpp (existing) | M | 3 | 5 | 1 |
| 2486-2513 (28) | CalcHumanEquipment | menu_char | menu_character_draw.h/.cpp (new) | M | 0 | 0 | 0 |
| 2515-2639 (125) | draw_object_on_move_for_menu | menu_char | menu_character_draw.h/.cpp (new) | M | 7 | 1 | 2 |
| 2641-2763 (123) | init_item_list | items | network_messages_items.cpp (existing) | M | 5 | 1 | 1 |
| 2766-2788 (23) | load_text_dlg_contents | text_content | dialog_text_content.h/.cpp (new) | M | 0 | 1 | 1 |
| 2790-2813 (24) | load_text_dlg_contents2 | text_content | dialog_text_content.h/.cpp (new) | M | 0 | 1 | 1 |
| 2815-2848 (34) | load_game_msg_text_contents | text_content | dialog_text_content.h/.cpp (new) | M | 1 | 0 | 0 |
| 2850-2859 (10) | request_map_status | crusade | network_messages_crusade.cpp (existing) | M | 0 | 1 | 4 |
| 2909-2914 (6) | baked_button_of | ui_kit | panel_kit.cpp (existing) | M | 0 | 0 | 0 |
| 2917-2935 (19) | load_ui_kits | ui_kit | game.cpp (CGame owns the kits) | R | 3 | 0 | 1 |
| 2937-2942 (6) | get_copyright_notice | app | game.cpp (accessor) | K | 1 | 0 | 1 |
| 2944-2949 (6) | get_panel_kit | app | game.cpp (accessor) | K | 1 | 0 | 20 |
| 2951-2956 (6) | get_hud_kit | app | game.cpp (accessor) | K | 1 | 0 | 1 |
| 2958-2965 (8) | draw_text_button | ui_kit | panel_kit.cpp (existing) | M | 0 | 1 | 31 |
| 2967-2977 (11) | draw_text_button_in | ui_kit | panel_kit.cpp (existing) | M | 0 | 1 | 2 |
| 2979-2989 (11) | draw_new_dialog_box | ui_kit | panel_kit.cpp (existing) | M | 1 | 0 | 10 |
| 2991-3004 (14) | set_camera_shaking_effect | camera | camera.cpp (existing) | M | 1 | 0 | 2 |
| 3006-3022 (17) | meteor_strike_coming | crusade | network_messages_crusade.cpp (existing) | M | 1 | 1 | 1 |
| 3024-3030 (7) | set_top_msg | top_msg | dialog_box_noticement.cpp (existing) | M | 0 | 1 | 9 |
| 3032-3053 (22) | cannot_construct | crusade | dialog_box_constructor.cpp (existing) | M | 2 | 1 | 1 |
| 3055-3059 (5) | get_dialog_box_manager | app | game.cpp (accessor) | K | 0 | 0 | 52 |
| 3061-3065 (5) | get_floating_text | app | game.cpp (accessor) | K | 0 | 0 | 8 |
| 3067-3070 (4) | connect_to_game_server | net_transport | net_link.cpp (existing) | R | 2 | 1 | 1 |
| 3072-3088 (17) | format_comma_number | text_util | number_format.h/.cpp (new, misc.h is itself a catch-all) | R | 0 | 0 | 4 |
| 3091-3148 (58) | crusade_contribution_result | crusade | network_messages_crusade.cpp (existing) | M | 1 | 2 | 1 |
| 3150-3267 (118) | crusade_war_result | crusade | network_messages_crusade.cpp (existing) | M | 2 | 2 | 1 |
| 3270-3319 (50) | civil_right_admission_handler | net_handlers_player | network_messages_player.cpp (existing) | M | 2 | 2 | 1 |
| 3322-3331 (10) | has_item_with_sub_type | inventory | inventory_manager.cpp (existing) | M | 1 | 1 | 0 |
| 3333-3347 (15) | dynamic_object_handler | net_handlers_map | network_messages_map.cpp (existing) | M | 1 | 0 | 1 |
| 3349-3372 (24) | is_item_on_hand | inventory | inventory_manager.cpp (existing) | M | 2 | 1 | 2 |
| 3374-3377 (4) | get_level_exp | player_stats | player.cpp (existing) | M | 1 | 0 | 2 |
| 3379-3384 (6) | check_ex_id | chat | chat_manager.cpp (existing) | M | 2 | 0 | 0 |
| 3386-3427 (42) | item_drop_history | items | client_items.h/.cpp (new) | M | 3 | 0 | 1 |
| 3429-3433 (5) | get_item_config | items | client_items.h/.cpp (new) | M | 1 | 0 | 22 |
| 3435-3484 (50) | get_item_draw | items | client_items.h/.cpp (new) | M | 1 | 0 | 12 |
| 3486-3542 (57) | ensure_config_loaded | config_sync | config_sync.h/.cpp (new) | M | 7 | 3 | 0 |
| 3544-3579 (36) | try_replay_cache_for_config | config_sync | config_sync.h/.cpp (new) | M | 1 | 5 | 0 |
| 3581-3595 (15) | request_configs_from_server | config_sync | config_sync.h/.cpp (new) | M | 0 | 1 | 0 |
| 3597-3616 (20) | check_configs_ready_and_enter_game | config_sync | config_sync.h/.cpp (new) | M | 7 | 0 | 0 |
| 3618-3628 (11) | find_item_id_by_name | items | client_items.h/.cpp (new) | M | 1 | 0 | 1 |
| 3630-3652 (23) | noticement_handler | net_handlers_system | network_messages_system.cpp (existing) | M | 0 | 2 | 1 |
| 3654-3663 (10) | set_ilusion_effect | net_handlers_combat | network_messages_combat.cpp (existing) | M | 2 | 1 | 1 |
| 3665-3671 (7) | create_screen_shot | screenshot | screenshot.h/.cpp (new) | M | 1 | 0 | 2 |
| 3673-3717 (45) | save_screen_shot | screenshot | screenshot.h/.cpp (new) | M | 2 | 2 | 0 |
| 3720-3724 (5) | handle_key_up | hotkeys | hotkey_manager.cpp (existing) | M | 0 | 0 | 3 |
| 3726-3737 (12) | handle_key_down | hotkeys | hotkey_manager.cpp (existing) | M | 0 | 1 | 2 |
| 3740-3809 (70) | retrieve_item_handler | items | network_messages_items.cpp (existing) | M | 4 | 4 | 1 |
| 3811-3821 (11) | draw_version | ui_kit | copyright_notice.cpp (existing) | M | 1 | 0 | 18 |
| 3823-3834 (12) | get_official_map_name | map_names | map_names.h/.cpp (new) | M | 1 | 1 | 6 |
| 3836-4206 (371) | get_hardcoded_map_index | map_names | map_names.h/.cpp (new) | M | 0 | 0 | 0 |
| 4208-4211 (4) | check_local_chat_command | chat | chat_command_manager.cpp (existing) | M | 0 | 0 | 0 |
| 4213-4225 (13) | clear_skill_using_status | skills | client_skills.h/.cpp (new) | M | 1 | 3 | 1 |
| 4227-4387 (161) | npc_talk_handler | net_handlers_quest | network_messages_quest.cpp (existing) | M | 0 | 4 | 1 |
| 4389-4439 (51) | point_command_handler | player_commands | player_controller.cpp (existing) | M | 2 | 6 | 1 |
| 4442-4494 (53) | start_bgm | audio | audio_manager.cpp (existing) | M | 1 | 1 | 4 |
| 4498-4507 (10) | action_timing | motion | action/reconcile.cpp (existing) | M | 0 | 0 | 0 |
| 4510-4520 (11) | motion_reply_kind | motion | action/reconcile.cpp (existing) | M | 0 | 0 | 0 |
| 4522-4538 (17) | journal_reconcile | motion | action/reconcile.cpp (existing) | M | 0 | 0 | 0 |
| 4541-4557 (17) | play_bump_sound | motion | action/reconcile.cpp (existing) | M | 0 | 0 | 0 |
| 4561-4731 (171) | motion_response_handler | motion | action/reconcile.cpp (existing) | M | 4 | 3 | 1 |
| 4733-4990 (258) | command_processor | player_commands | player_controller.cpp (existing) | M | 4 | 7 | 1 |
| 4996-4999 (4) | wants_run | player_commands | action/intent_resolver.cpp (existing) | M | 0 | 0 | 0 |
| 5001-5033 (33) | apply_intent | player_commands | action/intent_resolver.cpp (existing) | M | 2 | 0 | 0 |
| 5035-5041 (7) | walk_to | player_commands | action/intent_resolver.cpp (existing) | M | 1 | 0 | 0 |
| 5043-5062 (20) | attack_target | player_commands | action/intent_resolver.cpp (existing) | M | 3 | 0 | 0 |
| 5065-5259 (195) | process_left_click | player_commands | player_controller.cpp (existing) | M | 8 | 4 | 0 |
| 5261-5346 (86) | process_right_click | player_commands | player_controller.cpp (existing) | M | 7 | 4 | 0 |
| 5348-5386 (39) | send_motion | motion | action/action_controller.cpp (existing) | M | 1 | 1 | 1 |
| 5388-5392 (5) | send_cast_magic | magic | magic_casting_system.cpp (existing) | M | 0 | 1 | 1 |
| 5394-5405 (12) | send_step | motion | action/action_controller.cpp (existing) | M | 2 | 1 | 1 |
| 5407-5480 (74) | process_motion_commands | motion | action/action_handlers.cpp (existing) | M | 5 | 3 | 0 |
| 5482-5557 (76) | execute_step | motion | action/action_handlers.cpp (existing, retype execute_fn) | M | 5 | 5 | 0 |
| 5559-5600 (42) | execute_swing | motion | action/action_handlers.cpp (existing, retype execute_fn) | M | 6 | 4 | 0 |
| 5602-5663 (62) | execute_dash | motion | action/action_handlers.cpp (existing, retype execute_fn) | M | 6 | 3 | 0 |
| 5665-5682 (18) | execute_get_item | motion | action/action_handlers.cpp (existing, retype execute_fn) | M | 3 | 3 | 0 |
| 5684-5712 (29) | execute_cast | motion | action/action_handlers.cpp (existing, retype execute_fn) | M | 5 | 4 | 0 |
| 5714-5727 (14) | request_teleport_and_wait_data | teleport | teleport_manager.cpp (existing) | M | 1 | 0 | 0 |
| 5729-5919 (191) | init_data_response_handler | net_handlers_map | network_messages_map.cpp (existing) | M | 19 | 9 | 1 |
| 5921-6011 (91) | apply_entity_event | entity_updates | entity_updates.h/.cpp (new) | M | 5 | 2 | 0 |
| 6013-6022 (10) | react_to_cast | entity_updates | entity_updates.h/.cpp (new, retype event_fn in action/action_handlers.h) | M | 2 | 2 | 0 |
| 6024-6029 (6) | react_to_dying | entity_updates | entity_updates.h/.cpp (new, retype event_fn in action/action_handlers.h) | M | 2 | 1 | 0 |
| 6031-6051 (21) | react_to_hit | entity_updates | entity_updates.h/.cpp (new, retype event_fn in action/action_handlers.h) | M | 3 | 3 | 0 |
| 6053-6062 (10) | react_to_swing | entity_updates | entity_updates.h/.cpp (new, retype event_fn in action/action_handlers.h) | M | 1 | 2 | 0 |
| 6064-6068 (5) | magic_config | magic | client_magic.h/.cpp (new) | M | 1 | 0 | 0 |
| 6072-6078 (7) | action_of | entity_updates | entity_updates.h/.cpp (new) | M | 0 | 0 | 0 |
| 6080-6095 (16) | on_entity_updates_refused | entity_updates | entity_updates.h/.cpp (new) | M | 1 | 0 | 0 |
| 6098-6254 (157) | entity_updates_handler | entity_updates | entity_updates.h/.cpp (new) | M | 2 | 3 | 2 |
| 6257-6286 (30) | entity_test_pump | entity_updates | entity_updates.h/.cpp (new, test build only) | M | 1 | 2 | 0 |
| 6288-6295 (8) | entity_test_release_all | entity_updates | entity_updates.h/.cpp (new, test build only) | M | 1 | 1 | 1 |
| 6298-6511 (214) | grand_magic_result | crusade | network_messages_crusade.cpp (existing) | M | 2 | 2 | 1 |
| 6513-6580 (68) | use_shortcut | magic | magic_casting_system.cpp (existing) | M | 4 | 1 | 1 |
| 6582-6616 (35) | check_active_aura | aura | player_renderer.cpp (existing) | M | 2 | 0 | 2 |
| 6618-6624 (7) | check_active_aura2 | aura | player_renderer.cpp (existing) | M | 2 | 0 | 2 |
| 6626-6646 (21) | has_hero_set | aura | player_renderer.cpp (existing) | M | 1 | 1 | 1 |

### Server

| lines (span, n) | function | subsystem | target | v | data members | CGame calls | ext caller files (est) |
|---|---|---|---|---|---|---|---|
| 99-155 (57) | build_broadcast_appearance | map_data_compose | map_data_compose.h/.cpp (new) | M | 2 | 0 | 1 |
| 161-226 (66) | BuildMoveLocTables | init | game.cpp (init helper) | K | 0 | 0 | 0 |
| 232-396 (165) | CGame | core | game.cpp | K | 87 | 0 | 0 |
| 398-460 (63) | ~CGame | core | game.cpp | K | 17 | 0 | 0 |
| 462-482 (21) | accept_login_from_async | login | login_server.cpp (existing) | M | 3 | 0 | 1 |
| 484-617 (134) | accept_from_async | login | login_server.cpp (existing) | M | 7 | 3 | 1 |
| 619-1119 (501) | init | core | game.cpp (split into per-subsystem init calls, see ruling list) | R | 113 | 7 | 6 |
| 1121-1149 (29) | refuse_short_packet | packet_guard | packet_guard.h/.cpp (new) | M | 1 | 1 | 0 |
| 1151-1166 (16) | log_target_refusal | packet_guard | packet_guard.h/.cpp (new) | M | 1 | 0 | 2 |
| 1170-1175 (6) | within_view | packet_guard | packet_guard.h/.cpp (new) | M | 0 | 0 | 0 |
| 1178-1200 (23) | find_request_npc | packet_guard | packet_guard.h/.cpp (new) | M | 2 | 1 | 2 |
| 1202-1229 (28) | find_give_target | packet_guard | packet_guard.h/.cpp (new) | M | 1 | 2 | 1 |
| 1231-1288 (58) | client_motion_handler | client_motion | action/action_pipeline.cpp (existing) | M | 2 | 0 | 0 |
| 1290-1472 (183) | client_motion_move_handler | client_motion | action/action_pipeline.cpp (existing) | M | 5 | 4 | 1 |
| 1484-1497 (14) | allowed_before_init_data | login | login_server.cpp (existing) | M | 0 | 0 | 0 |
| 1500-1630 (131) | request_init_player_handler | login | login_server.cpp (existing) | M | 3 | 4 | 0 |
| 1634-1640 (7) | lowercase_copy | login | login_server.cpp (existing) | M | 0 | 0 | 0 |
| 1644-1654 (11) | game_entry_hash_key | login | login_server.cpp (existing) | M | 0 | 0 | 0 |
| 1656-1660 (5) | hash_entry_password | login | login_server.cpp (existing) | M | 0 | 0 | 0 |
| 1663-1669 (7) | digests_equal | login | login_server.cpp (existing) | M | 0 | 0 | 0 |
| 1671-1674 (4) | entry_expired | login | login_server.cpp (existing) | M | 0 | 0 | 0 |
| 1677-1697 (21) | admit_game_entry | login | login_server.cpp (existing) | M | 1 | 0 | 1 |
| 1699-1719 (21) | consume_game_entry | login | login_server.cpp (existing) | M | 1 | 0 | 0 |
| 1721-2156 (436) | request_init_data_handler | init_data | init_data.h/.cpp (new) | M | 22 | 20 | 0 |
| 2158-2235 (78) | send_client_npc_configs | config_distribution | config_distribution.h/.cpp (new) | M | 2 | 1 | 0 |
| 2237-2302 (66) | send_client_map_configs | config_distribution | config_distribution.h/.cpp (new) | M | 2 | 1 | 0 |
| 2304-2316 (13) | build_magic_manual_index | config_distribution | config_distribution.h/.cpp (new) | M | 2 | 0 | 1 |
| 2318-2632 (315) | compute_config_hashes | config_distribution | config_distribution.h/.cpp (new) | M | 6 | 3 | 3 |
| 2634-2645 (12) | compute_balance_hash | config_distribution | config_distribution.h/.cpp (new) | M | 2 | 0 | 0 |
| 2647-2662 (16) | send_client_balance_config | config_distribution | config_distribution.h/.cpp (new) | M | 2 | 0 | 0 |
| 2664-2712 (49) | compute_color_palette_hash | config_distribution | config_distribution.h/.cpp (new) | M | 2 | 0 | 0 |
| 2714-2771 (58) | send_client_color_palette | config_distribution | config_distribution.h/.cpp (new) | M | 2 | 1 | 0 |
| 2773-2814 (42) | build_multiplier_lookup | config_distribution | config_distribution.h/.cpp (new) | M | 8 | 0 | 0 |
| 2816-2877 (62) | compute_attribute_types_hash | config_distribution | config_distribution.h/.cpp (new) | M | 3 | 0 | 0 |
| 2879-2961 (83) | send_client_attribute_types | config_distribution | config_distribution.h/.cpp (new) | M | 3 | 1 | 0 |
| 2963-2974 (12) | reload_attribute_types | config_distribution | config_distribution.h/.cpp (new) | M | 2 | 2 | 1 |
| 2976-2990 (15) | fill_player_map_object | map_data_compose | map_data_compose.h/.cpp (new) | M | 2 | 1 | 0 |
| 2992-3002 (11) | fill_npc_map_object | map_data_compose | map_data_compose.h/.cpp (new) | M | 2 | 0 | 0 |
| 3004-3165 (162) | compose_init_map_data | map_data_compose | map_data_compose.h/.cpp (new) | M | 3 | 2 | 0 |
| 3167-3364 (198) | delete_client | player_session | player_session.h/.cpp (new) | R | 11 | 5 | 12 |
| 3366-3369 (4) | send_event_to_near_client_type_a | event_broadcast | entity_stream.cpp (existing) | M | 1 | 0 | 13 |
| 3371-3374 (4) | flush_entity_batches | event_broadcast | entity_stream.cpp (existing) | M | 1 | 0 | 1 |
| 3376-3548 (173) | compose_move_map_data | map_data_compose | map_data_compose.h/.cpp (new) | M | 3 | 2 | 0 |
| 3550-3872 (323) | check_client_response_time | connection_monitor | connection_monitor.h/.cpp (new) | M | 13 | 10 | 0 |
| 3874-3890 (17) | restore_merien_upgrade_durability | player_persistence | player_persistence.h/.cpp (new) | M | 0 | 0 | 0 |
| 3892-3906 (15) | restore_loaded_item_durability | player_persistence | player_persistence.h/.cpp (new) | M | 0 | 0 | 0 |
| 3908-4271 (364) | load_player_data_from_db | player_persistence | player_persistence.h/.cpp (new) | M | 5 | 0 | 0 |
| 4273-4396 (124) | init_player_data | player_persistence | player_persistence.h/.cpp (new) | M | 5 | 10 | 0 |
| 4398-4403 (6) | game_process | core | game.cpp | K | 0 | 3 | 1 |
| 4405-4415 (11) | NormalizeItemName | items | item_manager.cpp (existing) | M | 0 | 0 | 1 |
| 4417-4424 (8) | get_is_string_is_number | text_util | string_util.h/.cpp (new, misc.h is itself a catch-all) | R | 0 | 0 | 0 |
| 4426-4435 (10) | create_new_npc | npc | entity_manager.cpp (existing) | M | 1 | 0 | 5 |
| 4437-4509 (73) | spawn_map_npcs_from_database | npc | entity_manager.cpp (existing) | M | 2 | 1 | 0 |
| 4511-4528 (18) | npc_process | npc | entity_manager.cpp (existing) | M | 2 | 0 | 0 |
| 4530-4561 (32) | broadcast_server_message | event_broadcast | event_broadcast.h/.cpp (new) | M | 1 | 0 | 1 |
| 4563-4569 (7) | is_blocked_by | chat | chat_handler.h/.cpp (new) | M | 1 | 0 | 0 |
| 4571-4827 (257) | chat_msg_handler | chat | chat_handler.h/.cpp (new) | M | 3 | 4 | 0 |
| 4829-5037 (209) | client_motion_attack_handler | client_motion | action/action_handlers.cpp (existing, the attack row) | M | 10 | 4 | 1 |
| 5039-5077 (39) | get_next_move_dir | npc | entity_manager.cpp (existing) | M | 1 | 0 | 3 |
| 5082-5117 (36) | get_empty_position | map | map.cpp (existing) | M | 1 | 1 | 1 |
| 5121-5148 (28) | claim_teleport_approval | teleport | teleport_handler.h/.cpp (new) | M | 0 | 0 | 0 |
| 5151-5408 (258) | msg_process | msg_dispatch | msg_dispatch.h/.cpp (new) | R | 12 | 24 | 0 |
| 5410-5413 (4) | put_msg_queue | msg_dispatch | msg_dispatch.h/.cpp (new) | R | 1 | 0 | 0 |
| 5415-5418 (4) | get_msg_queue | msg_dispatch | msg_dispatch.h/.cpp (new) | R | 1 | 0 | 0 |
| 5428-5470 (43) | claim_spell_release | client_common | client_common_handler.h/.cpp (new) | M | 0 | 0 | 0 |
| 5473-6173 (701) | client_common_handler | client_common | client_common_handler.h/.cpp (new) | R | 19 | 14 | 0 |
| 6177-6231 (55) | send_event_to_near_client_type_b | event_broadcast | entity_stream.cpp (existing) | M | 2 | 0 | 0 |
| 6233-6256 (24) | send_magic_effect_event | event_broadcast | entity_stream.cpp (existing) | M | 2 | 0 | 2 |
| 6258-6291 (34) | send_event_to_near_client_type_b | event_broadcast | entity_stream.cpp (existing) | M | 2 | 0 | 0 |
| 6293-6336 (44) | send_ground_item_event | event_broadcast | entity_stream.cpp (existing) | M | 2 | 0 | 8 |
| 6339-6359 (21) | send_dynamic_object_event | event_broadcast | entity_stream.cpp (existing) | M | 2 | 0 | 4 |
| 6361-6402 (42) | client_motion_stop_handler | client_motion | action/action_pipeline.cpp (existing) | M | 3 | 1 | 1 |
| 6404-6426 (23) | send_item_attribute_change | notify | notify_sender.h/.cpp (new) | M | 1 | 0 | 1 |
| 6428-6446 (19) | send_gizon_item_change | notify | notify_sender.h/.cpp (new) | M | 1 | 0 | 1 |
| 6448-6459 (12) | item_instance_of | items | item_manager.cpp (existing, static member of CGame) | M | 0 | 0 | 1 |
| 6461-6477 (17) | send_exchange_item_notify | notify | notify_sender.h/.cpp (new) | M | 1 | 1 | 1 |
| 6479-6488 (10) | send_crusade_state | notify | notify_sender.h/.cpp (new) | M | 1 | 0 | 1 |
| 6490-6498 (9) | send_crusade_result | notify | notify_sender.h/.cpp (new) | M | 1 | 0 | 1 |
| 6500-6508 (9) | send_crusade_contribution | notify | notify_sender.h/.cpp (new) | M | 1 | 0 | 1 |
| 6511-7647 (1137) | send_notify_msg | notify | notify_sender.h/.cpp (new) | R | 3 | 0 | 32 |
| 7649-7671 (23) | find_npc_config_id | npc | entity_manager.cpp (existing) | M | 1 | 0 | 3 |
| 7673-7829 (157) | init_npc_attr | npc | entity_manager.cpp (existing) | M | 1 | 1 | 1 |
| 7831-7841 (11) | dice | util | random_util.h/.cpp (new) | M | 0 | 0 | 15 |
| 7843-7859 (17) | toggle_combat_mode_handler | player_modes | player_modes.h/.cpp (new) | M | 1 | 1 | 0 |
| 7862-8353 (492) | request_teleport_handler | teleport | teleport_handler.h/.cpp (new) | M | 17 | 14 | 6 |
| 8355-8368 (14) | release_follow_mode | npc | entity_manager.cpp (existing) | M | 1 | 0 | 2 |
| 8370-8404 (35) | quit | core | game.cpp | K | 8 | 0 | 1 |
| 8406-8409 (4) | get_level_exp | progression | player_progression.h/.cpp (new) | M | 1 | 0 | 0 |
| 8411-8466 (56) | check_level_up | progression | player_progression.h/.cpp (new) | M | 5 | 2 | 1 |
| 8467-8546 (80) | state_change_handler | progression | player_progression.h/.cpp (new) | M | 6 | 4 | 0 |
| 8548-8659 (112) | request_teleport_auth_handler | teleport | teleport_handler.h/.cpp (new) | M | 5 | 2 | 0 |
| 8662-8755 (94) | level_up_settings_handler | progression | player_progression.h/.cpp (new) | M | 4 | 1 | 0 |
| 8757-8771 (15) | check_limited_user | progression | player_progression.h/.cpp (new) | M | 1 | 1 | 1 |
| 8773-8813 (41) | request_civil_right_handler | progression | player_progression.h/.cpp (new) | M | 2 | 2 | 0 |
| 8817-8826 (10) | calc_max_load | player_stats | player_stats.h/.cpp (new) | M | 2 | 0 | 2 |
| 8828-8842 (15) | get_follower_number | npc | entity_manager.cpp (existing) | M | 1 | 0 | 1 |
| 8844-8873 (30) | calc_total_weight | player_stats | player_stats.h/.cpp (new) | M | 2 | 0 | 6 |
| 8875-9212 (338) | restore_player_characteristics | player_stats | player_stats.h/.cpp (new) | M | 4 | 1 | 0 |
| 9214-9228 (15) | get_player_number_on_spot | map | map.cpp (existing) | M | 1 | 0 | 1 |
| 9230-9255 (26) | check_day_or_night_mode | world_clock | world_clock.h/.cpp (new) | M | 4 | 1 | 0 |
| 9257-9309 (53) | read_notify_msg_list_file | notice | notice_manager.h/.cpp (new) | M | 2 | 0 | 0 |
| 9311-9339 (29) | notice_handler | notice | notice_manager.h/.cpp (new) | M | 6 | 2 | 0 |
| 9341-9358 (18) | response_save_player_data_reply_handler | player_persistence | player_persistence.h/.cpp (new) | M | 1 | 1 | 0 |
| 9360-9403 (44) | calc_exp_stock | progression | player_progression.h/.cpp (new) | M | 3 | 3 | 0 |
| 9405-9411 (7) | restore_player_rating | progression | player_progression.h/.cpp (new) | M | 1 | 0 | 0 |
| 9413-9421 (9) | get_exp_level | progression | player_progression.h/.cpp (new) | M | 1 | 0 | 1 |
| 9423-9445 (23) | calc_player_num | map | map.cpp (existing) | M | 1 | 0 | 1 |
| 9447-9483 (37) | weather_processor | world_clock | world_clock.h/.cpp (new) | M | 2 | 2 | 0 |
| 9485-9501 (17) | get_map_index | map | map.cpp (existing) | M | 1 | 0 | 1 |
| 9503-9518 (16) | force_player_disconnect | player_session | player_session.h/.cpp (new) | M | 1 | 1 | 0 |
| 9520-9532 (13) | save_all_players | player_persistence | player_persistence.h/.cpp (new) | M | 1 | 0 | 4 |
| 9534-9549 (16) | special_event_handler | special_event | special_event.h/.cpp (new) | M | 3 | 1 | 0 |
| 9551-9562 (12) | toggle_safe_attack_mode_handler | player_modes | player_modes.h/.cpp (new) | M | 1 | 1 | 0 |
| 9564-9575 (12) | force_disconnect_account | player_session | player_session.h/.cpp (new) | M | 1 | 1 | 0 |
| 9577-9591 (15) | on_close | core | game.cpp | K | 2 | 0 | 0 |
| 9596-9610 (15) | get_max_hp | player_stats | player_stats.h/.cpp (new) | M | 2 | 0 | 5 |
| 9612-9622 (11) | get_max_mp | player_stats | player_stats.h/.cpp (new) | M | 2 | 0 | 6 |
| 9624-9632 (9) | get_max_sp | player_stats | player_stats.h/.cpp (new) | M | 2 | 0 | 3 |
| 9634-9655 (22) | get_map_initial_point | map | map.cpp (existing) | M | 1 | 1 | 0 |
| 9657-9693 (37) | on_login_client_socket_event | login | login_server.cpp (existing) | M | 1 | 2 | 1 |
| 9696-9700 (5) | ~LoginClient | login | login_server.cpp (existing, LoginClient type moves too) | M | 0 | 0 | 0 |
| 9702-9714 (13) | on_client_login_read | login | login_server.cpp (existing) | M | 1 | 1 | 0 |
| 9716-9725 (10) | delete_login_client | login | login_server.cpp (existing) | M | 1 | 0 | 1 |
| 9727-9815 (89) | get_special_ability | special_event | special_event.h/.cpp (new) | M | 0 | 1 | 1 |
| 9817-9856 (40) | check_special_event | special_event | special_event.h/.cpp (new) | M | 2 | 0 | 0 |
| 9858-9905 (48) | request_noticement_handler | notice | notice_manager.h/.cpp (new) | M | 3 | 0 | 0 |
| 9907-9932 (26) | request_check_account_password_handler | login | login_server.cpp (existing) | M | 1 | 1 | 0 |
| 9934-10004 (71) | request_restart_handler | player_session | player_session.h/.cpp (new) | M | 3 | 2 | 0 |
| 10006-10065 (60) | request_shop_contents_handler | shop | shop_handler.h/.cpp (new) | M | 5 | 0 | 0 |
| 10067-10154 (88) | join_party_handler | party | party_manager.cpp (existing) | M | 1 | 3 | 0 |
| 10156-10189 (34) | activate_special_ability_handler | special_event | special_event.h/.cpp (new) | M | 1 | 2 | 0 |
| 10191-10244 (54) | update_map_sector_info | map | map.cpp (existing) | M | 1 | 0 | 0 |
| 10246-10265 (20) | aging_map_sector_info | map | map.cpp (existing) | M | 1 | 0 | 0 |
| 10268-10337 (70) | check_connection_handler | connection_monitor | connection_monitor.h/.cpp (new) | M | 2 | 2 | 0 |
| 10339-10353 (15) | add_client_short_cut | player_stats | player_stats.h/.cpp (new) | M | 1 | 0 | 0 |
| 10355-10370 (16) | remove_client_short_cut | player_stats | player_stats.h/.cpp (new) | M | 1 | 0 | 0 |
| 10372-10402 (31) | get_map_location_side | map | map.cpp (existing) | M | 0 | 0 | 0 |
| 10405-10430 (26) | request_change_play_mode | player_modes | player_modes.h/.cpp (new) | M | 1 | 2 | 0 |
| 10432-10440 (9) | find_admin_by_account | admin | server_command.cpp (existing) | M | 2 | 0 | 1 |
| 10442-10450 (9) | find_admin_by_char_name | admin | server_command.cpp (existing) | M | 2 | 0 | 1 |
| 10452-10457 (6) | is_client_admin | admin | server_command.cpp (existing) | M | 1 | 0 | 0 |
| 10459-10466 (8) | get_command_required_level | admin | server_command.cpp (existing) | M | 1 | 0 | 1 |
| 10468-10480 (13) | find_client_by_name | admin | server_command.cpp (existing) | M | 1 | 0 | 4 |
| 10482-10571 (90) | gm_teleport_to | admin | server_command.cpp (existing) | M | 5 | 6 | 2 |
| 10574-10647 (74) | get_exp | progression | player_progression.h/.cpp (new) | M | 3 | 0 | 6 |
| 10651-10708 (58) | set_playing_status | player_modes | player_modes.h/.cpp (new) | M | 2 | 0 | 0 |
| 10710-10726 (17) | force_change_play_mode | player_modes | player_modes.h/.cpp (new) | M | 1 | 2 | 0 |
| 10728-10740 (13) | show_version | admin | server_command.cpp (existing) | M | 0 | 1 | 0 |
| 10742-10782 (41) | request_resurrect_player | player_session | player_session.h/.cpp (new) | M | 2 | 6 | 0 |
| 10784-10941 (158) | on_timer | core | game.cpp | K | 31 | 12 | 1 |
| 10943-10970 (28) | on_start_game_signal | core | game.cpp | K | 5 | 0 | 0 |
| 10975-11025 (51) | set_force_recall_time | force_recall | force_recall.h/.cpp (new) | M | 9 | 0 | 0 |
| 11027-11074 (48) | check_force_recall_time | force_recall | force_recall.h/.cpp (new) | M | 9 | 0 | 0 |
| 11106-11148 (43) | register_map | map | map.cpp (existing) | M | 8 | 1 | 1 |
| 11151-11168 (18) | show_client_msg | admin | server_command.cpp (existing) | M | 1 | 0 | 1 |
| 11184-11187 (4) | global_update_configs | config_reload | config_reload.h/.cpp (new) | M | 0 | 1 | 0 |
| 11189-11201 (13) | local_update_configs | config_reload | config_reload.h/.cpp (new) | M | 1 | 0 | 0 |
| 11203-11229 (27) | reload_npc_configs | config_reload | config_reload.h/.cpp (new) | M | 2 | 1 | 1 |
| 11231-11254 (24) | reload_shop_configs | config_reload | config_reload.h/.cpp (new) | M | 4 | 0 | 1 |
| 11256-11274 (19) | send_config_reload_notification | config_reload | config_reload.h/.cpp (new) | M | 1 | 0 | 1 |
| 11276-11295 (20) | push_config_reload_to_clients | config_reload | config_reload.h/.cpp (new) | M | 4 | 4 | 1 |
| 11297-11305 (9) | reload_color_palette | config_reload | config_reload.h/.cpp (new) | M | 1 | 1 | 1 |
| 11328-11350 (23) | request_create_party_handler | party | party_manager.cpp (existing) | M | 1 | 1 | 0 |
| 11352-11457 (106) | party_operation_result_handler | party | party_manager.cpp (existing) | M | 2 | 6 | 1 |
| 11459-11508 (50) | party_operation_result_create | party | party_manager.cpp (existing) | M | 2 | 2 | 0 |
| 11510-11555 (46) | party_operation_result_join | party | party_manager.cpp (existing) | M | 2 | 1 | 0 |
| 11557-11629 (73) | party_operation_result_dismiss | party | party_manager.cpp (existing) | M | 2 | 1 | 0 |
| 11631-11649 (19) | party_operation_result_delete | party | party_manager.cpp (existing) | M | 2 | 1 | 0 |
| 11651-11667 (17) | request_dismiss_party_handler | party | party_manager.cpp (existing) | M | 1 | 1 | 0 |
| 11669-11683 (15) | get_party_info_handler | party | party_manager.cpp (existing) | M | 1 | 1 | 0 |
| 11685-11692 (8) | party_operation_result_info | party | party_manager.cpp (existing) | M | 1 | 1 | 0 |
| 11694-11709 (16) | request_delete_party_handler | party | party_manager.cpp (existing) | M | 1 | 1 | 0 |
| 11711-11794 (84) | request_accept_join_party_handler | party | party_manager.cpp (existing) | M | 1 | 3 | 0 |
| 11796-11870 (75) | party_operation | party | party_manager.cpp (existing) | M | 1 | 1 | 0 |
| 12086-12200 (115) | check_character_data | player_persistence | player_persistence.h/.cpp (new) | M | 3 | 3 | 0 |
| 12202-12252 (51) | force_recall_process | force_recall | force_recall.h/.cpp (new) | M | 6 | 3 | 0 |
| 12255-12267 (13) | is_enemy_zone | map | map.cpp (existing) | M | 2 | 0 | 0 |
| 12269-12307 (39) | lotery_handler | items_special | item_manager.cpp (existing) | M | 3 | 2 | 1 |
| 12440-12535 (96) | get_angel_handler | items_special | item_manager.cpp (existing) | M | 2 | 3 | 0 |
| 12538-12616 (79) | apply_server_config | server_config | server_config.cpp (existing) | R | 46 | 0 | 0 |
| 12618-12622 (5) | adopt_server_config | server_config | server_config.cpp (existing) | R | 2 | 0 | 1 |
| 12624-12678 (55) | enforce_max_level | server_config | server_config.cpp (existing) | M | 4 | 1 | 0 |
| 12680-12744 (65) | enforce_max_stat_value | server_config | server_config.cpp (existing) | M | 1 | 1 | 0 |
| 12746-12797 (52) | enforce_base_stat_value | server_config | server_config.cpp (existing) | M | 4 | 1 | 0 |
| 12799-12826 (28) | reprocess_online_player | server_config | server_config.cpp (existing) | M | 5 | 4 | 0 |
| 12828-12859 (32) | reload_server_config | server_config | server_config.cpp (existing) | R | 4 | 5 | 1 |
| 12861-12883 (23) | send_server_config_update | server_config | server_config.cpp (existing) | M | 7 | 0 | 0 |
| 12885-12932 (48) | reload_formulas | server_config | formula_files.cpp (existing) | M | 3 | 4 | 1 |

