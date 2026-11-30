## 8. Unnamed namespaces (d-092, HH-0347)

Measured: pm/anon_ns.txt lists 105 unnamed namespaces in 80 files; the scan at snapshot time finds 86 in 63 of those files (conversion is already landing: sfml_text_renderer.cpp and action_pipeline.cpp now use named inline namespaces, so their rows below are marked converted). Targets are proposals. Enclosing = the last column-0 `namespace X` above the block (estimated by text search).

### game.cpp, client and server (helper by helper, line numbers at the snapshot)

| file:line | helpers | target namespace | target file |
|---|---|---|---|
| client/game.cpp:1873 | map_data_fits | hb::client (network_messages_map) | network_messages_map.cpp, used by read_map_data and the map handlers |
| client/game.cpp:2861 | baked_button, baked_frame_count, baked_buttons, baked_button_of | hb::client::panel_kit namespace | panel_kit.cpp, the text-button table serves draw_text_button*, can be a constexpr in panel_kit |
| client/game.cpp:4496 | action_timing, motion_reply_kind, journal_reconcile, play_bump_sound | hb::client::action | player_controller.cpp (or action/reconcile.cpp for journal_reconcile) |
| client/game.cpp:4992 | act alias, wants_run, apply_intent, walk_to, attack_target | hb::client::action | player_controller.cpp, apply_intent, walk_to, attack_target take CGame& so they follow process_left_click |
| client/game.cpp:6070 | action_of, on_entity_updates_refused | hb::client::entity_updates | entity_updates.h/.cpp (new) |
| server/game.cpp:1168 | within_view | hb::server::packet_guard | packet_guard.h/.cpp (new), with find_give_target |
| server/game.cpp:1474 | init_player_refusal_log, init_data_refusal_log, pre_init_data_refusal_log, allowed_before_init_data | hb::server::login | login_server.cpp, the three refusal limiters are namespace state of the login-handoff code |
| server/game.cpp:1632 | lowercase_copy, game_entry_hash_key, hash_entry_password, digests_equal, entry_expired | hb::server::game_entry | login_server.cpp or a game_entry.h/.cpp pair with admit_game_entry, consume_game_entry and pending_game_entry |
| server/game.cpp:5119 | claim_teleport_approval | hb::server::teleport | teleport_handler.h/.cpp (new) |
| server/game.cpp:5420 | claim_spell_release | hb::server::client_common | client_common_handler.h/.cpp (new) |

### The other files with two or more (the ten-file cut falls inside a tie of one-namespace files, so nine files are listed in all)

| file | namespaces (line span) | helpers | target namespace | target file |
|---|---|---|---|---|
| client/agent_bridge.cpp | 9 (52-196, 933-1128, 1130-1149, 2173-2226, 2449-2494, 2958-3021, 3113-3214, 3475-3491, 3652-3691) | max_line_bytes, max_read_per_poll, max_outbound_bytes, max_deferred, max_screenshot_name, screenshot_folder_cap, screenshot_deadline, temp_prefix, max_json_depth, path_utf8(), is_temp_name(), resolve_screenshot_dir(), is_ascii_alnum(), is_reserved_device_name(), valid_screenshot_name(), read_png_size(), screen_id_or_null(), input_surface(), screen_owner(), in_world(), utf8_length(), max_jobs, max_text_bytes, chars_per_step, max_coordinate, default_job_timeout_ms, default_wait_timeout_ms, max_timeout_ms, max_waits, max_wait_conditions, max_wheel_notches, wheel_delta_per_notch, text_char_message, key_name, named_keys, key_from_name(), decode_text(), read_bool(), read_int(), read_button(), read_point(), min_coalesced_run, read_string_list(), read_optional_u64(), read_event_max(), world_tile_size, world_pick_bias, default_walk_timeout_ms, walk_stall_ms, default_entity_max, max_dialog_id, is_permanent_dialog(), floor_div(), chebyshev(), is_friendly_npc(), send_packet_reply_bytes, read_wide(), decode_hex(), encode_hex(), round_ms(), to_mb(), frame_trace_summary(), dialog_test_held, g_dialog_test_held, has_item(), motion_test_max_burst, motion_test_burst_cooldown, motion_test_max_forge, g_motion_test_last_burst, in_map_window(), path_occupied() | hb::client::agent_bridge_support (new), or private statics of agent_bridge | agent_bridge_args.h/.cpp (argument readers, decode_text, hex), agent_bridge_screenshot.h/.cpp (name, dir, png size), agent_bridge_motion_test.h/.cpp (motion-test constants and path helpers). Test build only (DEF_CLAUDE_TESTING) |
| server/war_manager.cpp | 3 (52-124, 364-377, 1458-1462) | war_npc_kind, war_npc_kinds, kit_npc_types, is_war_side(), is_summonable_war_npc(), war_npc_config_id(), commander_construction_points, heldenian_teleport_refusal_log | hb::server::war_manager (war_npc_kind, is_war_side, war_npc_config_id), crusade_duty is already named | war_manager.cpp stays the home: join the named namespace, the refusal limiter becomes a named namespace-scope object |
| client/map_data.cpp | 3 (40-145, 497-517, 1595-1628) | corpse_linger_time_ms, carried_slide, later(), carry_of(), slide_duration(), start_tile_slide(), owner_outcome, frame_event_catch_up_ms, slide_offset(), hit_sound_index() | hb::client::map_data (carried_slide, slide_duration, start_tile_slide, slide_offset, hit_sound_index, owner_outcome) | entity_motion.h/.cpp for slide and carry helpers (they take EntityMotion), map_data.cpp for owner_outcome and hit_sound_index |
| client/dialog_box.cpp | 3 (17-66, 163-195, 242-260) | intersect_clip(), apply_clip(), same_clip(), text_width(), clip_restore, tall_title, tall_titles, find_title(), stat_box_layout, stat_boxes | hb::client::dialog_clip (clip helpers, clip_restore), hb::client::dialog_titles (tall_titles, stat_boxes) | dialog_clip.h/.cpp (new, d-082 clipping), title tables stay in dialog_box.cpp under a named namespace |
| sfml_engine/sfml_text_renderer.cpp | 0 | already converted at scan time | | |
| server/db/player_database.cpp | 2 (15-20, 210-218) | g_path, g_db, logged() | hb::server::db | same file: g_path and g_db become named namespace state (or members of player_database), logged() joins hb::server::db |
| server/action/action_pipeline.cpp | 0 | already converted at scan time | | |

### Remaining files: per-file target namespace only (helpers not read)

| file | span | items (est) | enclosing named ns | target namespace |
|---|---|---|---|---|
| sfml_engine/sfml_renderer.cpp | 432-452 | 2 | - | hb::shared::render (check) |
| server/teleport_list_manager.cpp | 22-77 | 7 | hb::server | hb::server |
| server/server_config.cpp | 18-501 | 31 | hb::server::config | hb::server::config |
| server/quest_manager.cpp | 37-59 | 1 | - | hb::server::quest_manager |
| server/operator_store.cpp | 13-35 | 2 | - | hb::server::operator_store |
| server/login_server.cpp | 43-131 | 7 | - | hb::server::login_server |
| server/item_manager.cpp | 5146-5159 | 1 | - | hb::server::item_manager |
| server/formula_files.cpp | 19-121 | 4 | hb::server | hb::server |
| server/entity_stream.cpp | 49-451 | 28 | hb::server::entity_stream | hb::server::entity_stream |
| server/db/world_model.cpp | 15-640 | 1 | hb::server::db | hb::server::db |
| server/db/world_content.cpp | 9-23 | 2 | hb::server::db | hb::server::db |
| server/db/war_state.cpp | 14-28 | 2 | hb::server::db | hb::server::db |
| server/db/player_store.cpp | 18-51 | 2 | - | hb::server::db |
| server/db/player_schema.cpp | 17-214 | 4 | hb::server::db | hb::server::db |
| server/db/logistics_schema.cpp | 18-69 | 2 | hb::server::db | hb::server::db |
| server/db/logistics_log.cpp | 18-238 | 20 | hb::server::db | hb::server::db |
| server/db/gamedata_schema.cpp | 25-175 | 5 | hb::server::db | hb::server::db |
| server/config/key_table.cpp | 14-112 | 12 | hb::server::config::settings | hb::server::config::settings |
| server/combat_manager.cpp | 1683-1705 | 3 | - | hb::server::combat_manager |
| client/small_caps_label.cpp | 12-25 | 2 | - | hb::client::small_caps_label |
| client/server_clock.cpp | 9-13 | 2 | hb::client | hb::client |
| client/screen_splash.cpp | 19-30 | 4 | - | hb::client::screen_splash |
| client/screen_select_character.cpp | 36-118 | 48 | - | hb::client::screen_select_character |
| client/screen_quit.cpp | 19-53 | 14 | - | hb::client::screen_quit |
| client/screen_main_menu.cpp | 16-70 | 19 | - | hb::client::screen_main_menu |
| client/screen_login.cpp | 31-112 | 44 | - | hb::client::screen_login |
| client/screen_loading.cpp | 24-30 | 2 | - | hb::client::screen_loading |
| client/screen_create_new_character.cpp | 39-135 | 54 | - | hb::client::screen_create_new_character |
| client/screen_create_account.cpp | 26-73 | 34 | - | hb::client::screen_create_account |
| client/performance_monitor.cpp | 15-74 | 6 | - | hb::client::performance_monitor |
| client/parchment_kit.cpp | 18-77 | 6 | hb::client | hb::client |
| client/panel_kit.cpp | 32-99 | 8 | hb::client | hb::client |
| client/net_link.cpp | 19-38 | 9 | hb::client | hb::client |
| client/minimap.cpp | 13-33 | 4 | hb::client | hb::client |
| client/menu_tab_kit.cpp | 8-12 | 1 | - | hb::client::menu_tab_kit |
| client/input_state_helper.cpp | 27-30 | 1 | hb::client | hb::client |
| client/hud_kit.cpp | 19-56 | 6 | hb::client | hb::client |
| client/dialog_box_sys_menu.cpp | 33-207 | 47 | - | hb::client::dialog_box_sys_menu |
| client/dialog_box_map.cpp | 12-18 | 2 | - | hb::client::dialog_box_map |
| client/dialog_box_manager.cpp | 562-580 | 1 | - | hb::client::dialog_box_manager |
| client/dialog_box_magic.cpp | 19-26 | 2 | - | hb::client::dialog_box_magic |
| client/dialog_box_item_upgrade.cpp | 22-30 | 1 | - | hb::client::dialog_box_item_upgrade |
| client/dialog_box_hud_panel.cpp | 23-55 | 4 | - | hb::client::dialog_box_hud_panel |
| client/dialog_box_guide_map.cpp | 16-21 | 3 | - | hb::client::dialog_box_guide_map |
| client/dialog_box_exchange.cpp | 28-57 | 12 | - | hb::client::dialog_box_exchange |
| client/dialog_box_debug_menu.cpp | 26-100 | 18 | - | hb::client::dialog_box_debug_menu |
| client/dialog_box_crusade_job.cpp | 16-21 | 2 | - | hb::client::dialog_box_crusade_job |
| client/dialog_box_chat_history.cpp | 14-17 | 1 | - | hb::client::dialog_box_chat_history |
| client/dialog_box_character.cpp | 174-233 | 12 | - | hb::client::dialog_box_character |
| client/cursor_target.cpp | 11-50 | 21 | - | hb::client::cursor_target |
| client/copyright_notice.cpp | 9-27 | 8 | - | hb::client::copyright_notice |
| client/animation/animation_data.cpp | 18-263 | 20 | hb::client::animation | hb::client::animation |
| client/action/reconcile.cpp | 12-17 | 1 | hb::client::action | hb::client::action |
| client/action/intent_resolver.cpp | 8-88 | 5 | hb::client::action | hb::client::action |
| client/action/action_handlers.cpp | 10-131 | 27 | hb::client::action | hb::client::action |
| client/action/action_controller.cpp | 14-56 | 4 | hb::client::action | hb::client::action |

