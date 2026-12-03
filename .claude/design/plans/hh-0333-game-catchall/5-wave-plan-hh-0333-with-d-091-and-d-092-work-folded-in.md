## 5. Wave plan (HH-0333, with d-091 and d-092 work folded in)

Rules used: a wave is one subsystem; waves with no data-member or CGame-call dependency come first; files touched = game.cpp + game.h + target pair (2) + build files (client vcxproj+filters, client CMake globs; server vcxproj+filters+CMakeLists lists sources) + caller files that name the function (estimated, over-counted). Over 9 files means split the wave by function subset or take Mode 2. No forwarding stubs (d-049: cut over completely, callers edited). Every wave builds on its own is UNVERIFIED (no builds run). Logic must not change: moves only; the d-091 splits are a second step inside the same file after the move, not in the same cycle as the move.

Folded d-091 columns list the wave functions that carry a 40+ line switch or are 80+ lines (counted from section 6 and 7), plus the long functions and switches already in an existing target file (that debt is separate from the moved code).

### Client waves

| wave | subsystem | functions | lines | target files | data members / external CGame calls | est files touched | risk | folded d-091 work |
|---|---|---|---|---|---|---|---|---|
| C1 | journal | 1 | 15 | agent_journal.cpp (existing, declared agent_journal.h:474) | 0 members, 0 calls | 5 | low | - |
| C2 | player_stats | 1 | 4 | player.cpp (existing) | 1 members, 0 calls | 6 | medium | player.cpp has 1 long fn, 0 switch |
| C3 | camera | 1 | 14 | camera.cpp (existing) | 1 members, 0 calls | 6 | medium | - |
| C4 | teleport | 1 | 14 | teleport_manager.cpp (existing) | 1 members, 0 calls | 4 | medium | teleport_manager.cpp has 0 long fn, 1 switch |
| C5 | hotkeys | 2 | 17 | hotkey_manager.cpp (existing) | 0 members, 1 calls | 7 | medium | - |
| C6 | net_handlers_events | 1 | 34 | network_messages_events.cpp (existing) | 2 members, 0 calls | 5 | medium | - |
| C7 | audio | 1 | 53 | audio_manager.cpp (existing) | 1 members, 1 calls | 8 | medium | audio_manager.cpp has 1 long fn, 0 switch |
| C8 | text_content | 3 | 81 | dialog_text_content.h/.cpp (new) | 1 members, 1 calls | 8 | medium | - |
| C9 | net_handlers_combat | 1 | 10 | network_messages_combat.cpp (existing) | 2 members, 1 calls | 5 | medium | - |
| C10 | inventory | 2 | 34 | inventory_manager.cpp (existing) | 2 members, 1 calls | 6 | medium | inventory_manager.cpp has 1 long fn, 0 switch |
| C11 | aura | 3 | 63 | player_renderer.cpp (existing) | 3 members, 1 calls | 7 | medium | player_renderer.cpp has 2 long fn, 0 switch |
| C12 | net_handlers_quest | 1 | 161 | network_messages_quest.cpp (existing) | 0 members, 4 calls | 5 | medium | npc_talk_handler: 1 switch |
| C13 | cursor | 1 | 46 | cursor_art.cpp (existing) | 5 members, 0 calls | 4 | medium | - |
| C14 | screenshot | 2 | 52 | screenshot.h/.cpp (new) | 3 members, 2 calls | 8 | medium | - |
| C15 | skills | 2 | 68 | client_skills.h/.cpp (new) | 2 members, 3 calls | 7 | medium | - |
| C16 | net_handlers_player | 2 | 86 | network_messages_player.cpp (existing) | 3 members, 4 calls | 5 | medium | civil_right_admission_handler: 1 switch |
| C17 | menu_char | 2 | 153 | menu_character_draw.h/.cpp (new) | 7 members, 1 calls | 8 | medium | draw_object_on_move_for_menu: long (122) |
| C18 | sprite_residency | 3 | 134 | sprite_residency.h/.cpp (new) | 8 members, 1 calls | 6 | medium | - |
| C19 | net_handlers_system | 2 | 53 | network_messages_system.cpp (existing) | 5 members, 5 calls | 5 | medium | - |
| C20 | chat | 4 | 144 | chat_command_manager.cpp (existing); chat_manager.cpp (existing) | 5 members, 5 calls | 9 | medium | chat_msg_handler: long (110) |
| C21 | login | 4 | 98 | login_session.h/.cpp (new) | 7 members, 6 calls | 6 | high | - |
| C22 | player_commands | 8 | 654 | action/intent_resolver.cpp (existing); player_controller.cpp (existing) | 9 members, 11 calls | 8 | high | command_processor: 1 switch; process_left_click: 1 switch; process_right_click: long (84) |
| C23 | config_sync | 7 | 236 | config_sync.h/.cpp (new) | 16 members, 7 calls | 6 | high | - |
| C24 | net_handlers_map | 4 | 360 | network_messages_map.cpp (existing) | 21 members, 9 calls | 6 | high | read_map_data: long (126); init_data_response_handler: long (188) |
| C25 | event_list | 1 | 4 | event_list_manager.cpp (existing) | 0 members, 0 calls | 45 (over 9: split by function subset or Mode 2) | high | - |
| C26 | top_msg | 1 | 7 | dialog_box_noticement.cpp (existing) | 0 members, 1 calls | 13 (over 9: split by function subset or Mode 2) | high | - |
| C27 | npc_config | 3 | 59 | client_npc_config.h/.cpp (new) | 2 members, 0 calls | 11 (over 9: split by function subset or Mode 2) | medium | - |
| C28 | map_names | 3 | 422 | map_names.h/.cpp (new) | 2 members, 0 calls | 12 (over 9: split by function subset or Mode 2) | medium | get_hardcoded_map_index: long (371) |
| C29 | ui_kit | 5 | 47 | copyright_notice.cpp (existing); panel_kit.cpp (existing) | 2 members, 1 calls | 55 (over 9: split by function subset or Mode 2) | high | panel_kit.cpp has 1 long fn, 0 switch |
| C30 | magic | 4 | 138 | client_magic.h/.cpp (new); magic_casting_system.cpp (existing) | 4 members, 2 calls | 10 (over 9: split by function subset or Mode 2) | medium | - |
| C31 | crusade | 6 | 439 | dialog_box_constructor.cpp (existing); network_messages_crusade.cpp (existing) | 2 members, 4 calls | 10 (over 9: split by function subset or Mode 2) | medium | crusade_war_result: long (118); grand_magic_result: long (212) | dialog_box_constructor.cpp has 2 long fn, 3 switch |
| C32 | entity_updates | 10 | 356 | entity_updates.h/.cpp (new); entity_updates.h/.cpp (new, retype event_fn in action/action_handlers.h); entity_updates.h/.cpp (new, test build only) | 7 members, 7 calls | 12 (over 9: split by function subset or Mode 2) | high | apply_entity_event: long (88); entity_updates_handler: long (154) |
| C33 | items | 7 | 383 | client_items.h/.cpp (new); network_messages_items.cpp (existing) | 11 members, 3 calls | 33 (over 9: split by function subset or Mode 2) | high | cache_process_item_config: long (82); init_item_list: long (120) |
| C34 | motion | 13 | 578 | action/action_controller.cpp (existing); action/action_handlers.cpp (existing); action/action_handlers.cpp (existing, retype execute_fn); action/reconcile.cpp (existing) | 11 members, 7 calls | 12 (over 9: split by function subset or Mode 2) | high | motion_response_handler: 1 switch |

### Server waves

| wave | subsystem | functions | lines | target files | data members / external CGame calls | est files touched | risk | folded d-091 work |
|---|---|---|---|---|---|---|---|---|
| S1 | items | 2 | 23 | item_manager.cpp (existing); item_manager.cpp (existing, static member of CGame) | 0 members, 0 calls | 7 | low | item_manager.cpp has 21 long fn, 18 switch |
| S2 | client_common | 1 | 43 | client_common_handler.h/.cpp (new) | 0 members, 0 calls | 7 | low | - |
| S3 | notify | 6 | 87 | notify_sender.h/.cpp (new) | 1 members, 1 calls | 9 | medium | - |
| S4 | packet_guard | 5 | 102 | packet_guard.h/.cpp (new) | 2 members, 1 calls | 9 | medium | - |
| S5 | player_modes | 5 | 130 | player_modes.h/.cpp (new) | 2 members, 2 calls | 7 | medium | - |
| S6 | party | 13 | 620 | party_manager.cpp (existing) | 3 members, 1 calls | 5 | medium | join_party_handler: 1 switch; party_operation_result_handler: 1 switch; party_operation_result_create: 1 switch; party_operation_result_dismiss: 1 switch; request_accept_join_party_handler: 1 switch; party_operation: 1 switch |
| S7 | shop | 1 | 60 | shop_handler.h/.cpp (new) | 5 members, 0 calls | 7 | medium | - |
| S8 | world_clock | 2 | 63 | world_clock.h/.cpp (new) | 4 members, 2 calls | 7 | medium | - |
| S9 | chat | 2 | 264 | chat_handler.h/.cpp (new) | 3 members, 3 calls | 7 | medium | chat_msg_handler: 2 switch |
| S10 | map_data_compose | 5 | 418 | map_data_compose.h/.cpp (new) | 6 members, 0 calls | 8 | medium | compose_init_map_data: long (162); compose_move_map_data: long (173) |
| S11 | items_special | 2 | 135 | item_manager.cpp (existing) | 3 members, 5 calls | 5 | medium | get_angel_handler: long (96) | item_manager.cpp has 21 long fn, 18 switch |
| S12 | special_event | 4 | 179 | special_event.h/.cpp (new) | 5 members, 3 calls | 8 | medium | get_special_ability: 1 switch |
| S13 | notice | 3 | 130 | notice_manager.h/.cpp (new) | 7 members, 2 calls | 7 | medium | - |
| S14 | player_session | 4 | 140 | player_session.h/.cpp (new) | 3 members, 6 calls | 7 | medium | - |
| S15 | map | 10 | 274 | map.cpp (existing) | 9 members, 2 calls | 7 | medium | map.cpp has 2 long fn, 0 switch |
| S16 | config_reload | 7 | 116 | config_reload.h/.cpp (new) | 10 members, 6 calls | 8 | high | - |
| S17 | login | 16 | 467 | login_server.cpp (existing); login_server.cpp (existing, LoginClient type moves too) | 10 members, 6 calls | 8 | high | accept_from_async: long (134); request_init_player_handler: long (131) | login_server.cpp has 3 long fn, 1 switch |
| S18 | force_recall | 3 | 150 | force_recall.h/.cpp (new) | 14 members, 3 calls | 7 | high | - |
| S19 | server_config | 6 | 271 | formula_files.cpp (existing); server_config.cpp (existing) | 12 members, 5 calls | 7 | high | server_config.cpp has 3 long fn, 0 switch |
| S20 | client_motion | 4 | 492 | action/action_handlers.cpp (existing, the attack row); action/action_pipeline.cpp (existing) | 12 members, 6 calls | 7 | high | client_motion_move_handler: long (183); client_motion_attack_handler: long (209) |
| S21 | connection_monitor | 2 | 393 | connection_monitor.h/.cpp (new) | 13 members, 10 calls | 7 | high | check_client_response_time: long (323) |
| S22 | init_data | 1 | 436 | init_data.h/.cpp (new) | 22 members, 20 calls | 7 | high | request_init_data_handler: long (436) |
| S23 | util | 1 | 11 | random_util.h/.cpp (new) | 0 members, 0 calls | 22 (over 9: split by function subset or Mode 2) | high | - |
| S24 | event_broadcast | 8 | 218 | entity_stream.cpp (existing); event_broadcast.h/.cpp (new) | 3 members, 0 calls | 27 (over 9: split by function subset or Mode 2) | high | - |
| S25 | npc | 8 | 349 | entity_manager.cpp (existing) | 5 members, 1 calls | 11 (over 9: split by function subset or Mode 2) | medium | init_npc_attr: 1 switch | entity_manager.cpp has 13 long fn, 12 switch |
| S26 | player_stats | 8 | 444 | player_stats.h/.cpp (new) | 7 members, 1 calls | 17 (over 9: split by function subset or Mode 2) | high | restore_player_characteristics: long (338) |
| S27 | admin | 8 | 166 | server_command.cpp (existing) | 8 members, 6 calls | 11 (over 9: split by function subset or Mode 2) | high | gm_teleport_to: long (90) |
| S28 | progression | 10 | 424 | player_progression.h/.cpp (new) | 11 members, 7 calls | 14 (over 9: split by function subset or Mode 2) | high | state_change_handler: long (80); level_up_settings_handler: long (94) |
| S29 | config_distribution | 12 | 806 | config_distribution.h/.cpp (new) | 18 members, 1 calls | 11 (over 9: split by function subset or Mode 2) | high | compute_config_hashes: long (315); send_client_attribute_types: long (83) |
| S30 | player_persistence | 7 | 666 | player_persistence.h/.cpp (new) | 10 members, 12 calls | 11 (over 9: split by function subset or Mode 2) | high | load_player_data_from_db: long (364); init_player_data: long (124); check_character_data: long (115) |
| S31 | teleport | 3 | 632 | teleport_handler.h/.cpp (new) | 17 members, 14 calls | 13 (over 9: split by function subset or Mode 2) | high | request_teleport_handler: 1 switch; request_teleport_auth_handler: long (110) |

### Needs ruling (not in any wave until decided)

Client:

| function | lines | recommended default | why borderline |
|---|---|---|---|
| game_recv_msg_handler | 316 | network_message_manager.cpp (existing) | dispatch table belongs with NetworkMessageManager; needs access to the CGame it dispatches on |
| change_game_mode | 116 | game_mode_manager.cpp (existing) | mode switch belongs to GameModeManager but touches many CGame members |
| dispatch_link_events | 59 | net_link.cpp (existing, net_service) | CGame owns the wire (send_game_packet); moving needs net_service to take the socket calls |
| update_alt_enter | 57 | window_state.h/.cpp (new) | window and app state, borderline app job |
| read_settings | 24 | config_manager.cpp (existing) | reads and writes CGame members; config_manager already owns the file |
| write_settings | 21 | config_manager.cpp (existing) | reads and writes CGame members; config_manager already owns the file |
| load_ui_kits | 19 | game.cpp (CGame owns the kits) | CGame owns the kits, loading may stay |
| check_send_result | 17 | net_link.cpp (existing, net_service) | CGame owns the wire (send_game_packet); moving needs net_service to take the socket calls |
| format_comma_number | 17 | number_format.h/.cpp (new, misc.h is itself a catch-all) | misc.h is itself a catch-all, needs its own string or number helper file |
| send_game_packet_impl | 10 | packet_send_helpers.h / net_link.cpp (existing) | CGame owns the wire (send_game_packet); moving needs net_service to take the socket calls |
| send_game_packet_raw | 10 | packet_send_helpers.h / net_link.cpp (existing) | CGame owns the wire (send_game_packet); moving needs net_service to take the socket calls |
| on_game_socket_event | 4 | net_link.cpp (existing, net_service) | CGame owns the wire (send_game_packet); moving needs net_service to take the socket calls |
| on_log_socket_event | 4 | net_link.cpp (existing, net_service) | CGame owns the wire (send_game_packet); moving needs net_service to take the socket calls |
| connect_to_game_server | 4 | net_link.cpp (existing) | CGame owns the wire (send_game_packet); moving needs net_service to take the socket calls |

Server:

| function | lines | recommended default | why borderline |
|---|---|---|---|
| send_notify_msg | 1137 | notify_sender.h/.cpp (new) | send_notify_msg is a 1136-line dispatch, split by Notify family first |
| client_common_handler | 701 | client_common_handler.h/.cpp (new) | 697-line dispatch, per-command functions |
| init | 501 | game.cpp (split into per-subsystem init calls, see ruling list) |  |
| msg_process | 258 | msg_dispatch.h/.cpp (new) | message queue and dispatch: game loop job or its own class |
| delete_client | 198 | player_session.h/.cpp (new) | delete_client wires every subsystem, probably stays a thin coordinator |
| apply_server_config | 79 | server_config.cpp (existing) | apply and adopt write most tunables on CGame |
| reload_server_config | 32 | server_config.cpp (existing) | apply and adopt write most tunables on CGame |
| get_is_string_is_number | 8 | string_util.h/.cpp (new, misc.h is itself a catch-all) | misc.h is itself a catch-all, needs its own string or number helper file |
| adopt_server_config | 5 | server_config.cpp (existing) | apply and adopt write most tunables on CGame |
| put_msg_queue | 4 | msg_dispatch.h/.cpp (new) | message queue and dispatch: game loop job or its own class |
| get_msg_queue | 4 | msg_dispatch.h/.cpp (new) | message queue and dispatch: game loop job or its own class |

