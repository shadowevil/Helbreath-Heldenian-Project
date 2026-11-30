## 7. Functions of about 80 lines or more (d-091 refined)

Measured: 268 functions of 80+ lines (plus both on_timer) in client, server, shared, sfml_engine, ccontrols, 48440 lines in total; ccontrols 4, client 122, dependencies 6, server 128, sfml_engine 8. Notes tagged `read` were read line by line (the two on_timer), `inferred` come from structure and names (not read), `auto` rows only carry counts and need a read before the split is final. Ranking is by line count. Coverage (measured): 3 read, 44 inferred notes, 221 auto rows without a job note, so about 265 functions need a read before their split is final (more investigation needed).

### By file (top 40 by lines)

| file | functions 80+ | their lines | switches 40+ |
|---|---|---|---|
| server/game.cpp | 33 | 7948 | 17 |
| server/item_manager.cpp | 21 | 4406 | 18 |
| client/game.cpp | 19 | 3052 | 8 |
| server/entity_manager.cpp | 13 | 2266 | 12 |
| server/combat_manager.cpp | 10 | 2068 | 11 |
| client/animation/legacy_frame_table.cpp | 2 | 1553 | 0 |
| server/magic_manager.cpp | 7 | 1357 | 6 |
| client/agent_bridge.cpp | 12 | 1313 | 0 |
| client/map_data.cpp | 3 | 1282 | 4 |
| client/screen_on_game.cpp | 5 | 1068 | 2 |
| client/effect_add.cpp | 1 | 1014 | 1 |
| client/effect_update.cpp | 1 | 976 | 1 |
| client/dialog_box_manufacture.cpp | 9 | 862 | 5 |
| client/effect_draw.cpp | 1 | 816 | 1 |
| client/screen_on_game_draw_objects.cpp | 3 | 807 | 3 |
| server/db/player_store.cpp | 3 | 681 | 0 |
| client/dialog_box_commander.cpp | 2 | 680 | 3 |
| server/war_manager.cpp | 6 | 653 | 1 |
| server/db/world_model.cpp | 1 | 622 | 0 |
| client/npc_renderer.cpp | 5 | 614 | 2 |
| server/login_server.cpp | 3 | 510 | 1 |
| server/crafting_manager.cpp | 2 | 475 | 0 |
| client/dialog_box_item_creator.cpp | 2 | 424 | 2 |
| server/skill_manager.cpp | 3 | 417 | 3 |
| dependencies/shared/game/formula_engine.cpp | 2 | 399 | 1 |
| sfml_engine/sfml_sprite.cpp | 2 | 376 | 0 |
| client/dialog_box_constructor.cpp | 2 | 348 | 3 |
| sfml_engine/sfml_window.cpp | 3 | 348 | 2 |
| server/dynamic_object_manager.cpp | 1 | 323 | 4 |
| client/dialog_box_npc_action_query.cpp | 1 | 320 | 4 |
| client/dialog_box_party.cpp | 2 | 318 | 2 |
| client/dialog_box_inventory.cpp | 2 | 315 | 0 |
| client/screen_create_new_character.cpp | 3 | 305 | 0 |
| client/dialog_box_command_hall_menu.cpp | 2 | 301 | 2 |
| client/network_messages_skills.cpp | 3 | 287 | 2 |
| client/performance_monitor.cpp | 2 | 282 | 0 |
| client/screen_on_game_hotkeys.cpp | 2 | 278 | 1 |
| ccontrols/control_collection.cpp | 3 | 277 | 0 |
| client/dialog_box_city_hall_menu.cpp | 3 | 269 | 0 |
| server/client.cpp | 1 | 266 | 0 |

### Full list

| rank | lines | function | file:line | tag | distinct jobs (one line) | proposed split |
|---|---|---|---|---|---|---|
| 1 | 1137 | CGame::send_notify_msg | server/game.cpp:6511 | inferred | server notify: one case per Notify type, 119 cases | handler table Notify -> function in notify_sender.cpp, one function per case, grouped by family files |
| 2 | 1014 | effect_manager::add_effect_impl | client/effect_add.cpp:18 | inferred | 144 EffectType cases | one add_<effect>() per case or a table type -> function |
| 3 | 976 | effect_manager::update_effects_impl | client/effect_update.cpp:13 | inferred | 144 EffectType cases | one update_<effect>() per case or a table |
| 4 | 834 | CEntityManager::process_random_spawns | server/entity_manager.cpp:2918 | inferred | switch on map generator level, 21 cases, then result switch | spawn table per level as data, or one function per level |
| 5 | 816 | effect_manager::draw_effects_impl | client/effect_draw.cpp:14 | inferred | 129 EffectType cases | one draw_<effect>() per case or a table |
| 6 | 802 | legacy_frame_events | client/animation/legacy_frame_table.cpp:773 | auto | 0 switch, 0 for, 0 if (not read) | split by job once read |
| 7 | 751 | fill_legacy_frame_table | client/animation/legacy_frame_table.cpp:21 | auto | 0 switch, 3 for, 0 if (not read) | split by job once read |
| 8 | 741 | CMapData::set_owner | client/map_data.cpp:519 | inferred | 740 lines: clear old, build owner by type, motion state, side effects | clear_owner(), build_player(), build_npc(), apply_motion(), apply_status() |
| 9 | 737 | ItemManager::request_item_upgrade_handler | server/item_manager.cpp:5370 | inferred | 5 switches: upgrade routes and item ids, 229-line route 1 | one function per upgrade route and per upgrade item id |
| 10 | 698 | CGame::client_common_handler | server/game.cpp:5476 | inferred | two switches: CommonType command (49 cases, 223-line TesterAction) and action_id | table CommonType -> handler in client_common_handler.cpp, TesterAction in its own function or file |
| 11 | 622 | build | server/db/world_model.cpp:18 | auto | 0 switch, 0 for, 0 if (not read) | split by job once read |
| 12 | 605 | Screen_OnGame::draw_objects | client/screen_on_game_draw_objects.cpp:77 | inferred | draw passes: dead, objects, dynamic objects, focus overlay | draw_dead_pass(), draw_object_pass(), draw_dynamic_pass(), draw_focus_overlay() |
| 13 | 533 | ItemManager::use_item_handler | server/item_manager.cpp:1798 | inferred | item effect switch, 13 cases, 128-line case | one use_<effect>() per ItemEffectType |
| 14 | 508 | ItemManager::calc_total_item_effect | server/item_manager.cpp:2945 | inferred | per-effect accumulation switch | one accumulate_<effect>() per effect |
| 15 | 501 | CGame::init | server/game.cpp:619 | inferred | boot: load configs, build managers, load maps, start listeners (35 loops) | init_config(), init_managers(), init_maps(), init_npcs(), init_listeners(), init_timers() |
| 16 | 492 | CGame::request_teleport_handler | server/game.cpp:7862 | inferred | teleport validation, map change, position, notify (491 lines) | validate_request(), resolve_destination(), leave_map(), enter_map(), notify_arrival() |
| 17 | 489 | CombatManager::effect_damage_spot | server/combat_manager.cpp:330 | inferred | target-type and attacker switches (player, npc) | damage_player(), damage_npc(), shared pre and post steps |
| 18 | 478 | MagicManager::player_magic_ice_linear | server/magic_manager.cpp:998 | auto | 0 switch, 3 for, 113 if (not read) | split by job once read |
| 19 | 471 | save_character_snapshot | server/db/player_store.cpp:1105 | auto | 0 switch, 8 for, 32 if (not read) | one function per loop job |
| 20 | 439 | CombatManager::effect_damage_spot_damage_move | server/combat_manager.cpp:820 | auto | 3 switch, 0 for, 95 if (not read) | split by switch case first, then the surrounding steps |
| 21 | 436 | CGame::request_init_data_handler | server/game.cpp:1721 | inferred | compose init data: player, stats, items, magic, skills, config hashes | compose_player_block(), compose_item_block(), compose_magic_block(), send_config_hashes() |
| 22 | 391 | DialogBox_Commander::on_draw | client/dialog_box_commander.cpp:38 | inferred | per-mode draw switch | one draw_<mode>() per mode |
| 23 | 375 | MagicManager::player_magic_damage_linear_sp_down | server/magic_manager.cpp:1563 | auto | 0 switch, 3 for, 78 if (not read) | split by job once read |
| 24 | 371 | CGame::get_hardcoded_map_index | client/game.cpp:3836 | inferred | map-name to index data, 370 lines | constexpr table in map_names.cpp and a lookup function of about 10 lines |
| 25 | 364 | CGame::load_player_data_from_db | server/game.cpp:3908 | inferred | read character row, items, bank, mastery, then validate | load_row(), load_items(), load_bank(), load_mastery(), validate_loaded() |
| 26 | 338 | CGame::restore_player_characteristics | server/game.cpp:8875 | inferred | recompute derived stats from equipment and level, 337 lines | recompute_hp_mp_sp(), recompute_resists(), recompute_hit_rates(), recompute_weight_limits() |
| 27 | 328 | CMapData::object_frame_counter | client/map_data.cpp:1266 | auto | 1 switch, 2 for, 50 if (not read) | split by switch case first, then the surrounding steps |
| 28 | 323 | DynamicObjectManager::dynamic_object_effect_processor | server/dynamic_object_manager.cpp:144 | auto | 4 switch, 7 for, 46 if (not read) | split by switch case first, then the surrounding steps |
| 29 | 323 | CGame::check_client_response_time | server/game.cpp:3550 | inferred | per-client sweep: timeouts, regen, poison, hunger, equipment checks | check_timeout(), tick_poison(), tick_hunger(), tick_regen(), tick_equipment() |
| 30 | 323 | LoginServer::response_character | server/login_server.cpp:362 | auto | 0 switch, 7 for, 18 if (not read) | one function per loop job |
| 31 | 320 | DialogBox_NpcActionQuery::on_click | client/dialog_box_npc_action_query.cpp:192 | inferred | per-mode click switch | one click_<mode>() per mode |
| 32 | 316 | CGame::game_recv_msg_handler | client/game.cpp:1369 | read | dispatch of 14 message ids, with a 193-line CONFIGCACHESTATUS case | handler table id -> function in network_message_manager.cpp, one function per case, CONFIGCACHESTATUS case becomes config_sync::on_cache_status split per config type |
| 33 | 315 | CGame::compute_config_hashes | server/game.cpp:2318 | inferred | hash each config table in turn (10 loops) | one compute_<table>_hash() per table |
| 34 | 293 | CraftingManager::req_create_crafting_handler | server/crafting_manager.cpp:234 | auto | 0 switch, 14 for, 46 if (not read) | one function per loop job |
| 35 | 290 | Screen_OnGame::on_update | client/screen_on_game.cpp:278 | auto | 1 switch, 0 for, 37 if (not read) | split by switch case first, then the surrounding steps |
| 36 | 289 | DialogBox_Commander::on_click | client/dialog_box_commander.cpp:430 | auto | 1 switch, 0 for, 49 if (not read) | split by switch case first, then the surrounding steps |
| 37 | 282 | CombatManager::attack_attacker | server/combat_manager.cpp:2230 | auto | 1 switch, 0 for, 54 if (not read) | split by switch case first, then the surrounding steps |
| 38 | 280 | SFMLSprite::DrawInternal | sfml_engine/sfml_sprite.cpp:290 | auto | 0 switch, 0 for, 25 if (not read) | split by job once read |
| 39 | 266 | CClient::CClient | server/client.cpp:13 | auto | 0 switch, 11 for, 0 if (not read) | one function per loop job |
| 40 | 259 | MiningManager::check_mining_action | server/mining_manager.cpp:118 | auto | 4 switch, 0 for, 22 if (not read) | split by switch case first, then the surrounding steps |
| 41 | 258 | CGame::msg_process | server/game.cpp:5151 | inferred | two switches: queue source and msg id (24 cases) | table MsgId -> handler in msg_dispatch.cpp, source split into client_message() and login_message() |
| 42 | 257 | CGame::chat_msg_handler | server/game.cpp:4571 | inferred | chat packet parse, block and mute checks, command dispatch, range broadcast, logging | parse_chat(), check_chat_permissions(), dispatch_chat_command(), broadcast_chat() |
| 43 | 255 | CGame::command_processor | client/game.cpp:4736 | inferred | cursor-status switch: drag, click, motion commands | one function per CursorStatus in player_controller.cpp |
| 44 | 247 | Screen_OnGame::render_item_tooltip | client/screen_on_game.cpp:793 | auto | 0 switch, 2 for, 46 if (not read) | split by job once read |
| 45 | 242 | ItemManager::equip_item_handler | server/item_manager.cpp:631 | auto | 1 switch, 0 for, 49 if (not read) | split by switch case first, then the surrounding steps |
| 46 | 230 | agent_bridge::run_motion_test | client/agent_bridge.cpp:3720 | auto | 0 switch, 2 for, 29 if (not read) | split by job once read |
| 47 | 229 | DialogBox_ItemCreator::draw_configure_page | client/dialog_box_item_creator.cpp:333 | auto | 1 switch, 7 for, 15 if (not read) | split by switch case first, then the surrounding steps |
| 48 | 223 | DialogBox_Constructor::on_draw | client/dialog_box_constructor.cpp:38 | auto | 2 switch, 1 for, 38 if (not read) | split by switch case first, then the surrounding steps |
| 49 | 223 | Screen_OnGame::on_render | client/screen_on_game.cpp:569 | auto | 0 switch, 4 for, 15 if (not read) | split by job once read |
| 50 | 219 | NetworkMessageManager::process_message | client/network_message_manager.cpp:208 | auto | 1 switch, 0 for, 2 if (not read) | split by switch case first, then the surrounding steps |
| 51 | 219 | SkillManager::set_skill_all | server/skill_manager.cpp:641 | auto | 0 switch, 0 for, 41 if (not read) | split by job once read |
| 52 | 218 | DialogBox_Inventory::on_double_click | client/dialog_box_inventory.cpp:207 | auto | 0 switch, 0 for, 33 if (not read) | split by job once read |
| 53 | 216 | formula_engine::validate | dependencies/shared/game/formula_engine.cpp:565 | auto | 0 switch, 10 for, 26 if (not read) | one function per loop job |
| 54 | 216 | main | server/wmain.cpp:132 | auto | 0 switch, 3 for, 10 if (not read) | split by job once read |
| 55 | 215 | config_manager::load | client/config_manager.cpp:121 | auto | 0 switch, 1 for, 45 if (not read) | split by job once read |
| 56 | 215 | ItemManager::give_item_handler | server/item_manager.cpp:1112 | auto | 0 switch, 0 for, 24 if (not read) | split by job once read |
| 57 | 213 | CMapData::fire_frame_event | client/map_data.cpp:1650 | auto | 1 switch, 5 for, 16 if (not read) | split by switch case first, then the surrounding steps |
| 58 | 212 | CGame::grand_magic_result | client/game.cpp:6300 | inferred | crusade result dialog build: loops over casualties and points, text assembly | compute_result_lines(), show_result_dialog(), apply_score_state() in network_messages_crusade.cpp |
| 59 | 209 | CGame::client_motion_attack_handler | server/game.cpp:4829 | inferred | validate, range check, damage, notify | validate_attack(), resolve_target(), apply_attack() |
| 60 | 208 | ItemManager::req_sell_item_confirm_handler | server/item_manager.cpp:2622 | auto | 0 switch, 0 for, 27 if (not read) | split by job once read |
| 61 | 205 | DialogBox_Party::on_draw | client/dialog_box_party.cpp:21 | auto | 1 switch, 1 for, 20 if (not read) | split by switch case first, then the surrounding steps |
| 62 | 202 | CombatManager::client_killed_handler | server/combat_manager.cpp:127 | auto | 0 switch, 4 for, 36 if (not read) | split by job once read |
| 63 | 201 | ItemManager::build_item_handler | server/item_manager.cpp:4118 | auto | 0 switch, 9 for, 27 if (not read) | one function per loop job |
| 64 | 200 | panel_kit::load | client/panel_kit.cpp:480 | auto | 0 switch, 12 for, 16 if (not read) | one function per loop job |
| 65 | 198 | CEntityManager::create_entity | server/entity_manager.cpp:126 | auto | 0 switch, 6 for, 22 if (not read) | one function per loop job |
| 66 | 198 | CGame::delete_client | server/game.cpp:3167 | inferred | save, party and guild exit, map exit, notify others, free | save_on_exit(), leave_party(), leave_map(), notify_departure(), release_slot() |
| 67 | 195 | DialogBox_ItemCreator::on_click_configure | client/dialog_box_item_creator.cpp:628 | auto | 0 switch, 0 for, 19 if (not read) | split by job once read |
| 68 | 193 | Screen_OnGame::on_key_down | client/screen_on_game_hotkeys.cpp:125 | auto | 1 switch, 0 for, 24 if (not read) | extract per-case functions, keep a thin dispatcher |
| 69 | 192 | CGame::process_left_click | client/game.cpp:5068 | inferred | click classified by object type: item, npc, player, ground, dialog | one click function per object type in player_controller.cpp |
| 70 | 188 | CGame::init_data_response_handler | client/game.cpp:5732 | inferred | init-data packet decode: player stats, map, equipment, config readiness | decode_player(), decode_map(), decode_equipment(), finish_init() in network_messages_map.cpp |
| 71 | 183 | formula_engine::evaluate_node | dependencies/shared/game/formula_engine.cpp:326 | auto | 1 switch, 1 for, 35 if (not read) | extract per-case functions, keep a thin dispatcher |
| 72 | 183 | CGame::client_motion_move_handler | server/game.cpp:1290 | auto | 0 switch, 0 for, 32 if (not read) | split by job once read |
| 73 | 182 | CraftingManager::req_create_portion_handler | server/crafting_manager.cpp:51 | auto | 0 switch, 12 for, 31 if (not read) | one function per loop job |
| 74 | 178 | CEntityManager::try_magic_attack | server/entity_manager.cpp:573 | auto | 1 switch, 0 for, 49 if (not read) | extract per-case functions, keep a thin dispatcher |
| 75 | 178 | ItemManager::req_sell_item_handler | server/item_manager.cpp:2443 | auto | 1 switch, 0 for, 25 if (not read) | extract per-case functions, keep a thin dispatcher |
| 76 | 175 | DialogBox_Magic::on_draw | client/dialog_box_magic.cpp:43 | auto | 0 switch, 2 for, 22 if (not read) | split by job once read |
| 77 | 173 | Screen_OnGame::item_drop_external_screen | client/screen_on_game.cpp:1199 | auto | 1 switch, 0 for, 16 if (not read) | extract per-case functions, keep a thin dispatcher |
| 78 | 173 | CGame::compose_move_map_data | server/game.cpp:3376 | auto | 0 switch, 0 for, 27 if (not read) | split by job once read |
| 79 | 171 | ItemManager::confirm_exchange_item | server/item_manager.cpp:3836 | auto | 0 switch, 6 for, 16 if (not read) | one function per loop job |
| 80 | 168 | effect_manager::draw_effect_lights_impl | client/effect_lights.cpp:12 | auto | 1 switch, 1 for, 11 if (not read) | extract per-case functions, keep a thin dispatcher |
| 81 | 168 | CGame::motion_response_handler | client/game.cpp:4564 | inferred | reply kinds: confirm, reject, stop, damage reconcile | one handler per reply kind plus the shared journal helper |
| 82 | 167 | CNpcRenderer::draw_dead | client/npc_renderer.cpp:782 | auto | 1 switch, 0 for, 9 if (not read) | extract per-case functions, keep a thin dispatcher |
| 83 | 165 | CombatManager::attack_target | server/combat_manager.cpp:2515 | auto | 1 switch, 0 for, 28 if (not read) | extract per-case functions, keep a thin dispatcher |
| 84 | 165 | CGame::CGame | server/game.cpp:232 | auto | 0 switch, 11 for, 0 if (not read) | one function per loop job |
| 85 | 163 | ItemManager::generate_item_attributes | server/item_manager.cpp:4382 | auto | 0 switch, 5 for, 17 if (not read) | one function per loop job |
| 86 | 162 | CGame::compose_init_map_data | server/game.cpp:3004 | auto | 0 switch, 2 for, 25 if (not read) | split by job once read |
| 87 | 161 | CGame::npc_talk_handler | client/game.cpp:4227 | inferred | per-npc-type talk dialog setup (switch on npc_type) | table npc_type -> dialog setup function |
| 88 | 160 | agent_bridge::run_entity_test | client/agent_bridge.cpp:3973 | auto | 0 switch, 2 for, 20 if (not read) | split by job once read |
| 89 | 160 | build | server/db/player_schema.cpp:54 | auto | 0 switch, 0 for, 0 if (not read) | split by job once read |
| 90 | 159 | DialogBox_Soldier::on_draw | client/dialog_box_soldier.cpp:37 | auto | 2 switch, 1 for, 23 if (not read) | extract per-case functions, keep a thin dispatcher |
| 91 | 159 | CMap::CMap | server/map.cpp:9 | auto | 0 switch, 19 for, 0 if (not read) | one function per loop job |
| 92 | 158 | CGame::on_timer | server/game.cpp:10784 | read | server tick: 1 s checks and game-start signal, delay events and shutdown countdown, dynamic objects and notices and war, spawns, fish and war, srand, weather, equipment validation, shutdown schedule, exit process, sector info | run_second_tasks(), run_delay_events(), run_world_events(), run_spawn_tick(), run_fishing_war_tick(), run_weather_tick(), validate_equipment_tick(), run_shutdown_schedule(), finish_exit_process(), update_sector_info_tick(); one helper due(timer, ms) replaces the repeated catch-up lines |
| 93 | 158 | MagicManager::player_magic_handler | server/magic_manager.cpp:196 | auto | 1 switch, 0 for, 25 if (not read) | extract per-case functions, keep a thin dispatcher |
| 94 | 157 | CEntityManager::npc_behavior_attack | server/entity_manager.cpp:1391 | auto | 0 switch, 0 for, 22 if (not read) | split by job once read |
| 95 | 157 | CGame::init_npc_attr | server/game.cpp:7673 | auto | 1 switch, 0 for, 7 if (not read) | extract per-case functions, keep a thin dispatcher |
| 96 | 154 | CGame::entity_updates_handler | client/game.cpp:6101 | inferred | frame decode, per-entry event build, apply | decode_frame() and build_event(), apply stays in apply_entity_event |
| 97 | 153 | ItemManager::request_purchase_item_handler | server/item_manager.cpp:918 | auto | 0 switch, 1 for, 19 if (not read) | split by job once read |
| 98 | 152 | DialogBox_CommandHallMenu::on_click | client/dialog_box_command_hall_menu.cpp:177 | auto | 1 switch, 1 for, 17 if (not read) | extract per-case functions, keep a thin dispatcher |
| 99 | 151 | DelayEventManager::run_event | server/delay_event_manager.cpp:51 | auto | 2 switch, 0 for, 21 if (not read) | extract per-case functions, keep a thin dispatcher |
| 100 | 151 | SFMLWindow::process_messages | sfml_engine/sfml_window.cpp:515 | auto | 0 switch, 0 for, 36 if (not read) | split by job once read |
| 101 | 149 | DialogBox_CommandHallMenu::on_draw | client/dialog_box_command_hall_menu.cpp:27 | auto | 1 switch, 1 for, 24 if (not read) | extract per-case functions, keep a thin dispatcher |
| 102 | 149 | SpellAoE::calculate_tiles | client/spell_aoe.cpp:68 | auto | 1 switch, 2 for, 6 if (not read) | extract per-case functions, keep a thin dispatcher |
| 103 | 148 | performance_monitor::render_hover_panel | client/performance_monitor.cpp:412 | auto | 0 switch, 3 for, 6 if (not read) | split by job once read |
| 104 | 147 | agent_bridge::run_dialog_test | client/agent_bridge.cpp:3504 | auto | 0 switch, 1 for, 19 if (not read) | split by job once read |
| 105 | 143 | CPlayerRenderer::draw_attack_move | client/player_renderer.cpp:269 | auto | 0 switch, 0 for, 13 if (not read) | split by job once read |
| 106 | 142 | ItemManager::req_create_slate_handler | server/item_manager.cpp:4903 | auto | 0 switch, 4 for, 21 if (not read) | split by job once read |
| 107 | 140 | CNpcRenderer::draw_dying | client/npc_renderer.cpp:641 | auto | 0 switch, 0 for, 25 if (not read) | split by job once read |
| 108 | 138 | ItemManager::request_retrieve_item_handler | server/item_manager.cpp:1467 | auto | 0 switch, 4 for, 12 if (not read) | split by job once read |
| 109 | 137 | WarManager::local_start_heldenian_mode | server/war_manager.cpp:1183 | auto | 0 switch, 6 for, 31 if (not read) | one function per loop job |
| 110 | 135 | Screen_OnGame::on_initialize | client/screen_on_game.cpp:100 | auto | 0 switch, 3 for, 2 if (not read) | split by job once read |
| 111 | 135 | CEntityManager::try_ranged_attack | server/entity_manager.cpp:752 | auto | 1 switch, 0 for, 20 if (not read) | extract per-case functions, keep a thin dispatcher |
| 112 | 134 | performance_monitor::render | client/performance_monitor.cpp:277 | auto | 0 switch, 3 for, 15 if (not read) | split by job once read |
| 113 | 134 | CGame::accept_from_async | server/game.cpp:484 | auto | 0 switch, 4 for, 15 if (not read) | split by job once read |
| 114 | 131 | CGame::request_init_player_handler | server/game.cpp:1500 | inferred | login handoff: verify entry, load, init client slot | verify_entry(), load_character(), init_slot() |
| 115 | 131 | WarManager::request_summon_war_unit_handler | server/war_manager.cpp:1016 | auto | 0 switch, 3 for, 19 if (not read) | split by job once read |
| 116 | 130 | CmdSetAdmin::execute | server/cmd_set_admin.cpp:26 | auto | 0 switch, 3 for, 13 if (not read) | split by job once read |
| 117 | 129 | Screen_CreateNewCharacter::on_initialize | client/screen_create_new_character.cpp:145 | auto | 0 switch, 2 for, 7 if (not read) | split by job once read |
| 118 | 126 | floating_text_manager::draw_message | client/floating_text_manager.cpp:230 | auto | 0 switch, 1 for, 15 if (not read) | split by job once read |
| 119 | 126 | CGame::read_map_data | client/game.cpp:1905 | inferred | map data block parse: per entry owner, item, dynamic parts | parse_entry(), apply_owner(), apply_item(), apply_dynamic() |
| 120 | 125 | DialogBox_Constructor::on_click | client/dialog_box_constructor.cpp:262 | auto | 1 switch, 0 for, 18 if (not read) | extract per-case functions, keep a thin dispatcher |
| 121 | 125 | item_name_formatter::format | client/item_name_formatter.cpp:79 | auto | 0 switch, 0 for, 11 if (not read) | split by job once read |
| 122 | 124 | inventory_manager::equip_item | client/inventory_manager.cpp:185 | auto | 0 switch, 0 for, 18 if (not read) | split by job once read |
| 123 | 124 | CGame::init_player_data | server/game.cpp:4273 | auto | 0 switch, 2 for, 11 if (not read) | split by job once read |
| 124 | 122 | CGame::draw_object_on_move_for_menu | client/game.cpp:2518 | inferred | menu character preview draw: equipment, body, hair, shadow | calc_equipment(), draw_body(), draw_equipment() |
| 125 | 120 | DialogBox_SellOrRepair::on_draw | client/dialog_box_sell_or_repair.cpp:26 | auto | 1 switch, 0 for, 9 if (not read) | extract per-case functions, keep a thin dispatcher |
| 126 | 120 | CGame::init_item_list | client/game.cpp:2644 | inferred | item list packet decode: bag, equipped, bank | decode_bag(), decode_equipped(), decode_bank() |
| 127 | 120 | ItemManager::check_good_item | server/item_manager.cpp:4730 | auto | 1 switch, 0 for, 5 if (not read) | extract per-case functions, keep a thin dispatcher |
| 128 | 119 | DialogBox_ItemUpgrade::on_click | client/dialog_box_item_upgrade.cpp:408 | auto | 1 switch, 1 for, 15 if (not read) | extract per-case functions, keep a thin dispatcher |
| 129 | 118 | CGame::crusade_war_result | client/game.cpp:3150 | inferred | result text assembly for win, loss, draw per side | build_result_text() and show_result() in network_messages_crusade.cpp |
| 130 | 117 | DialogBox_Quest::on_draw | client/dialog_box_quest.cpp:17 | auto | 2 switch, 0 for, 7 if (not read) | extract per-case functions, keep a thin dispatcher |
| 131 | 116 | CEntityManager::npc_behavior_move | server/entity_manager.cpp:1171 | auto | 0 switch, 0 for, 19 if (not read) | split by job once read |
| 132 | 115 | CGame::check_character_data | server/game.cpp:12086 | auto | 0 switch, 1 for, 15 if (not read) | split by job once read |
| 133 | 115 | ItemManager::calculate_ssn_item_index | server/item_manager.cpp:1641 | auto | 1 switch, 0 for, 19 if (not read) | extract per-case functions, keep a thin dispatcher |
| 134 | 115 | ItemManager::get_hero_mantle_handler | server/item_manager.cpp:3557 | auto | 0 switch, 1 for, 12 if (not read) | split by job once read |
| 135 | 115 | WarManager::check_energy_sphere_destination | server/war_manager.cpp:1782 | auto | 0 switch, 4 for, 19 if (not read) | split by job once read |
| 136 | 114 | CombatManager::attack_hit_chance | server/combat_manager.cpp:2683 | auto | 0 switch, 0 for, 24 if (not read) | split by job once read |
| 137 | 113 | DialogBox_Party::on_click | client/dialog_box_party.cpp:227 | auto | 1 switch, 0 for, 14 if (not read) | extract per-case functions, keep a thin dispatcher |
| 138 | 113 | CGame::change_game_mode | client/game.cpp:2131 | inferred | mode switch: leave old screen, set new screen, per-mode setup | one enter function per mode in game_mode_manager.cpp |
| 139 | 113 | SFMLRenderer::watch_vsync | sfml_engine/sfml_renderer.cpp:458 | auto | 0 switch, 0 for, 13 if (not read) | split by job once read |
| 140 | 113 | bleed_transparent_rgb | sfml_engine/sfml_texture.cpp:9 | auto | 0 switch, 14 for, 6 if (not read) | one function per loop job |
| 141 | 112 | CNpcRenderer::draw_attack_move | client/npc_renderer.cpp:353 | auto | 0 switch, 0 for, 7 if (not read) | split by job once read |
| 142 | 112 | SkillManager::calculate_ssn_skill_index | server/skill_manager.cpp:166 | auto | 1 switch, 0 for, 18 if (not read) | extract per-case functions, keep a thin dispatcher |
| 143 | 110 | CGame::chat_msg_handler | client/game.cpp:2368 | inferred | chat packet decode, colour and type choice, history and floating text add | decode_chat(), pick_chat_style(), add_to_history() |
| 144 | 110 | CNpcRenderer::draw_move | client/npc_renderer.cpp:136 | auto | 0 switch, 0 for, 7 if (not read) | split by job once read |
| 145 | 110 | CGame::request_teleport_auth_handler | server/game.cpp:8550 | auto | 0 switch, 2 for, 18 if (not read) | split by job once read |
| 146 | 108 | DialogBox_Manufacture::draw_manufacture_waiting | client/dialog_box_manufacture.cpp:349 | auto | 0 switch, 2 for, 20 if (not read) | split by job once read |
| 147 | 108 | DialogBox_Manufacture::on_click | client/dialog_box_manufacture.cpp:746 | auto | 1 switch, 1 for, 11 if (not read) | extract per-case functions, keep a thin dispatcher |
| 148 | 108 | insert_character_state | server/db/player_store.cpp:583 | auto | 0 switch, 0 for, 3 if (not read) | split by job once read |
| 149 | 108 | ItemManager::send_client_item_configs | server/item_manager.cpp:97 | auto | 0 switch, 2 for, 4 if (not read) | split by job once read |
| 150 | 107 | DialogBox_Manufacture::draw_manufacture_in_progress | client/dialog_box_manufacture.cpp:458 | auto | 0 switch, 2 for, 18 if (not read) | split by job once read |
| 151 | 106 | Screen_CreateAccount::on_initialize | client/screen_create_account.cpp:80 | auto | 0 switch, 2 for, 3 if (not read) | split by job once read |
| 152 | 106 | CombatManager::calculate_durability_decrement | server/combat_manager.cpp:2045 | auto | 0 switch, 0 for, 24 if (not read) | split by job once read |
| 153 | 106 | CGame::party_operation_result_handler | server/game.cpp:11352 | inferred | switch on op type routing to the result functions | handler table op -> the existing party_operation_result_* functions |
| 154 | 103 | audio_manager::play_game_sound | client/audio_manager.cpp:267 | auto | 0 switch, 3 for, 18 if (not read) | split by job once read |
| 155 | 103 | CEntityManager::process_entities | server/entity_manager.cpp:1038 | auto | 0 switch, 1 for, 19 if (not read) | split by job once read |
| 156 | 103 | SFMLWindow::SfmlKeyToKeyCode | sfml_engine/sfml_window.cpp:822 | auto | 1 switch, 0 for, 0 if (not read) | extract per-case functions, keep a thin dispatcher |
| 157 | 102 | CmdGiveItem::execute | server/cmd_give_item.cpp:14 | auto | 0 switch, 1 for, 11 if (not read) | split by job once read |
| 158 | 102 | load_character_state | server/db/player_store.cpp:164 | auto | 0 switch, 0 for, 3 if (not read) | split by job once read |
| 159 | 102 | CEntityManager::target_search | server/entity_manager.cpp:1288 | auto | 0 switch, 2 for, 18 if (not read) | split by job once read |
| 160 | 102 | ItemManager::deplete_dest_type_item_use_effect | server/item_manager.cpp:3454 | auto | 1 switch, 0 for, 14 if (not read) | extract per-case functions, keep a thin dispatcher |
| 161 | 101 | DialogBox_Help::on_click | client/dialog_box_help.cpp:61 | auto | 0 switch, 0 for, 15 if (not read) | split by job once read |
| 162 | 101 | Screen_OnGame::draw_npc_name | client/screen_on_game_draw_objects.cpp:766 | auto | 0 switch, 0 for, 9 if (not read) | split by job once read |
| 163 | 101 | Screen_OnGame::draw_object_name | client/screen_on_game_draw_objects.cpp:868 | auto | 0 switch, 0 for, 19 if (not read) | split by job once read |
| 164 | 100 | control_collection::handle_toggle_keys | ccontrols/control_collection.cpp:307 | auto | 0 switch, 0 for, 16 if (not read) | split by job once read |
| 165 | 100 | DialogBox_CityHallMenu::on_click_mode7 | client/dialog_box_city_hall_menu.cpp:556 | auto | 0 switch, 0 for, 33 if (not read) | split by job once read |
| 166 | 100 | Screen_CreateAccount::on_render | client/screen_create_account.cpp:334 | auto | 1 switch, 1 for, 8 if (not read) | extract per-case functions, keep a thin dispatcher |
| 167 | 100 | FishingManager::fish_generator | server/fishing_manager.cpp:293 | auto | 2 switch, 1 for, 4 if (not read) | extract per-case functions, keep a thin dispatcher |
| 168 | 100 | LootManager::enemy_kill_reward_handler | server/loot_manager.cpp:113 | auto | 0 switch, 0 for, 24 if (not read) | split by job once read |
| 169 | 99 | ASIOSocket::Poll | dependencies/shared/net/asio_socket.cpp:126 | auto | 0 switch, 0 for, 17 if (not read) | split by job once read |
| 170 | 99 | SFMLTextRenderer::load_pixel_face | sfml_engine/sfml_text_renderer.cpp:518 | auto | 0 switch, 8 for, 12 if (not read) | one function per loop job |
| 171 | 98 | agent_bridge::dispatch_line | client/agent_bridge.cpp:524 | auto | 0 switch, 2 for, 11 if (not read) | split by job once read |
| 172 | 98 | CEntityManager::on_entity_killed | server/entity_manager.cpp:935 | auto | 0 switch, 0 for, 13 if (not read) | split by job once read |
| 173 | 98 | WarManager::meteor_strike_handler | server/war_manager.cpp:587 | auto | 0 switch, 6 for, 10 if (not read) | one function per loop job |
| 174 | 97 | DialogBox_Character::on_draw | client/dialog_box_character.cpp:290 | auto | 0 switch, 0 for, 5 if (not read) | split by job once read |
| 175 | 97 | DialogBox_Inventory::on_item_drop | client/dialog_box_inventory.cpp:493 | auto | 0 switch, 1 for, 15 if (not read) | split by job once read |
| 176 | 97 | DialogBox_SellList::draw_item_list | client/dialog_box_sell_list.cpp:49 | auto | 0 switch, 1 for, 15 if (not read) | split by job once read |
| 177 | 97 | HandleMagicEffectOn | client/network_messages_skills.cpp:136 | auto | 1 switch, 0 for, 1 if (not read) | extract per-case functions, keep a thin dispatcher |
| 178 | 97 | HandleSpecialAbilityStatus | client/network_messages_skills.cpp:365 | auto | 0 switch, 0 for, 11 if (not read) | split by job once read |
| 179 | 97 | weather_manager::update | client/weather_manager.cpp:155 | auto | 1 switch, 2 for, 14 if (not read) | extract per-case functions, keep a thin dispatcher |
| 180 | 97 | draw_text | dependencies/shared/render/text_lib.cpp:195 | auto | 0 switch, 0 for, 5 if (not read) | split by job once read |
| 181 | 97 | CombatManager::armor_life_decrement | server/combat_manager.cpp:1901 | auto | 0 switch, 0 for, 22 if (not read) | split by job once read |
| 182 | 96 | DialogBox_Manufacture::on_item_drop | client/dialog_box_manufacture.cpp:997 | auto | 1 switch, 0 for, 29 if (not read) | extract per-case functions, keep a thin dispatcher |
| 183 | 96 | DialogBox_Shop::draw_armor_stats | client/dialog_box_shop.cpp:261 | auto | 1 switch, 0 for, 10 if (not read) | extract per-case functions, keep a thin dispatcher |
| 184 | 96 | Screen_SelectCharacter::on_initialize | client/screen_select_character.cpp:126 | auto | 0 switch, 1 for, 6 if (not read) | split by job once read |
| 185 | 96 | DrawTextAlignedSingleLine | dependencies/shared/render/text_lib.cpp:392 | auto | 0 switch, 0 for, 9 if (not read) | split by job once read |
| 186 | 96 | CGame::get_angel_handler | server/game.cpp:12440 | auto | 0 switch, 0 for, 10 if (not read) | split by job once read |
| 187 | 96 | GameCmdGiveItem::execute | server/game_cmd_give_item.cpp:11 | auto | 0 switch, 0 for, 12 if (not read) | split by job once read |
| 188 | 96 | ServerConsole::poll_input | server/server_console.cpp:320 | auto | 0 switch, 1 for, 15 if (not read) | split by job once read |
| 189 | 96 | SFMLSprite::DrawShifted | sfml_engine/sfml_sprite.cpp:638 | auto | 0 switch, 0 for, 13 if (not read) | split by job once read |
| 190 | 95 | DialogBox_Manufacture::on_draw | client/dialog_box_manufacture.cpp:35 | auto | 1 switch, 0 for, 5 if (not read) | extract per-case functions, keep a thin dispatcher |
| 191 | 95 | Screen_CreateNewCharacter::on_render | client/screen_create_new_character.cpp:489 | auto | 0 switch, 2 for, 4 if (not read) | split by job once read |
| 192 | 95 | npc_retaliate | server/action/reactions.cpp:95 | auto | 0 switch, 0 for, 12 if (not read) | split by job once read |
| 193 | 94 | hud_kit::load | client/hud_kit.cpp:124 | auto | 0 switch, 1 for, 4 if (not read) | split by job once read |
| 194 | 94 | CGame::level_up_settings_handler | server/game.cpp:8662 | auto | 0 switch, 0 for, 16 if (not read) | split by job once read |
| 195 | 94 | LoginServer::AccountLogIn | server/login_server.cpp:267 | auto | 1 switch, 2 for, 8 if (not read) | extract per-case functions, keep a thin dispatcher |
| 196 | 94 | SFMLWindow::create_native_window | sfml_engine/sfml_window.cpp:251 | auto | 1 switch, 1 for, 8 if (not read) | extract per-case functions, keep a thin dispatcher |
| 197 | 93 | control_collection::handle_text_input_keys | ccontrols/control_collection.cpp:408 | auto | 0 switch, 1 for, 19 if (not read) | split by job once read |
| 198 | 93 | HandleMagicEffectOff | client/network_messages_skills.cpp:234 | auto | 1 switch, 0 for, 1 if (not read) | extract per-case functions, keep a thin dispatcher |
| 199 | 93 | LoginServer::request_enter_game | server/login_server.cpp:999 | auto | 0 switch, 1 for, 8 if (not read) | split by job once read |
| 200 | 93 | QuestManager::talk_to_npc_result_cityhall | server/quest_manager.cpp:125 | auto | 0 switch, 0 for, 13 if (not read) | split by job once read |
| 201 | 92 | focus_manager::update | ccontrols/focus_manager.cpp:57 | auto | 0 switch, 2 for, 21 if (not read) | split by job once read |
| 202 | 92 | agent_bridge::run_wait_for | client/agent_bridge.cpp:1948 | auto | 0 switch, 1 for, 11 if (not read) | split by job once read |
| 203 | 92 | DialogBox_Manufacture::draw_crafting_in_progress | client/dialog_box_manufacture.cpp:653 | auto | 0 switch, 0 for, 20 if (not read) | split by job once read |
| 204 | 92 | CPlayer::reset | client/player.cpp:19 | auto | 0 switch, 2 for, 0 if (not read) | split by job once read |
| 205 | 92 | CEntityManager::npc_magic_damage_linear | server/entity_manager.cpp:1972 | auto | 0 switch, 3 for, 22 if (not read) | split by job once read |
| 206 | 92 | MagicManager::player_magic_damage_linear | server/magic_manager.cpp:903 | auto | 0 switch, 3 for, 22 if (not read) | split by job once read |
| 207 | 92 | server_keys | server/server_config.cpp:90 | auto | 0 switch, 1 for, 0 if (not read) | split by job once read |
| 208 | 92 | WarManager::set_occupy_flag | server/war_manager.cpp:2007 | auto | 0 switch, 4 for, 20 if (not read) | split by job once read |
| 209 | 91 | load_portion_configs | server/db/world_loaders.cpp:732 | auto | 0 switch, 4 for, 7 if (not read) | split by job once read |
| 210 | 90 | DialogBox_LevelUpSetting::handle_stat_click | client/dialog_box_level_up_setting.cpp:109 | auto | 0 switch, 0 for, 16 if (not read) | split by job once read |
| 211 | 90 | handle_motion | server/action/action_pipeline.cpp:157 | auto | 0 switch, 0 for, 12 if (not read) | split by job once read |
| 212 | 90 | CGame::gm_teleport_to | server/game.cpp:10482 | auto | 0 switch, 1 for, 7 if (not read) | split by job once read |
| 213 | 90 | ItemManager::drop_item_handler | server/item_manager.cpp:361 | auto | 0 switch, 0 for, 16 if (not read) | split by job once read |
| 214 | 89 | weather_manager::draw | client/weather_manager.cpp:65 | auto | 1 switch, 3 for, 10 if (not read) | extract per-case functions, keep a thin dispatcher |
| 215 | 89 | CGame::get_special_ability | server/game.cpp:9727 | inferred | ability kind to effect, 82-line switch | table kind -> ability record |
| 216 | 88 | DialogBox_Manufacture::on_enable | client/dialog_box_manufacture.cpp:1133 | auto | 1 switch, 0 for, 4 if (not read) | extract per-case functions, keep a thin dispatcher |
| 217 | 88 | CGame::apply_entity_event | client/game.cpp:5924 | inferred | event kinds: motion, appear, leave, each with side effects | apply_motion(), apply_appear(), apply_leave() |
| 218 | 88 | CombatManager::attack_absorb_player | server/combat_manager.cpp:2944 | auto | 1 switch, 0 for, 19 if (not read) | extract per-case functions, keep a thin dispatcher |
| 219 | 88 | CEntityManager::apply_crusade_contribution | server/entity_manager.cpp:484 | auto | 1 switch, 2 for, 11 if (not read) | extract per-case functions, keep a thin dispatcher |
| 220 | 88 | CGame::join_party_handler | server/game.cpp:10067 | auto | 1 switch, 1 for, 9 if (not read) | extract per-case functions, keep a thin dispatcher |
| 221 | 87 | frame_trace_summary | client/agent_bridge.cpp:3127 | auto | 0 switch, 2 for, 4 if (not read) | split by job once read |
| 222 | 87 | agent_bridge::run_anim_tune | client/agent_bridge.cpp:3303 | auto | 0 switch, 0 for, 12 if (not read) | split by job once read |
| 223 | 87 | Overlay_ChangePassword::on_initialize | client/overlay_change_password.cpp:26 | auto | 0 switch, 0 for, 0 if (not read) | split by job once read |
| 224 | 87 | CmdReload::execute | server/cmd_reload.cpp:11 | auto | 0 switch, 0 for, 24 if (not read) | split by job once read |
| 225 | 87 | MagicManager::player_magic_gate | server/magic_manager.cpp:448 | auto | 0 switch, 0 for, 17 if (not read) | split by job once read |
| 226 | 87 | CMap::decode_map_data_file_contents | server/map.cpp:399 | auto | 0 switch, 3 for, 10 if (not read) | split by job once read |
| 227 | 86 | agent_bridge::settle_waits | client/agent_bridge.cpp:2082 | auto | 0 switch, 5 for, 8 if (not read) | one function per loop job |
| 228 | 86 | DialogBox_CityHallMenu::DrawMode0_MainMenu | client/dialog_box_city_hall_menu.cpp:48 | auto | 0 switch, 0 for, 17 if (not read) | split by job once read |
| 229 | 86 | DialogBox_Manufacture::draw_manufacture_list | client/dialog_box_manufacture.cpp:262 | auto | 0 switch, 1 for, 12 if (not read) | split by job once read |
| 230 | 86 | CombatManager::check_attack_type | server/combat_manager.cpp:1710 | auto | 1 switch, 0 for, 18 if (not read) | extract per-case functions, keep a thin dispatcher |
| 231 | 86 | ItemManager::plant_seed_bag | server/item_manager.cpp:6169 | auto | 0 switch, 0 for, 8 if (not read) | split by job once read |
| 232 | 86 | MagicManager::send_client_magic_configs | server/magic_manager.cpp:49 | auto | 0 switch, 2 for, 4 if (not read) | split by job once read |
| 233 | 86 | ServerConsole::poll_input | server/server_console.cpp:231 | auto | 0 switch, 1 for, 20 if (not read) | split by job once read |
| 234 | 86 | SkillManager::use_skill_handler | server/skill_manager.cpp:391 | auto | 2 switch, 0 for, 11 if (not read) | extract per-case functions, keep a thin dispatcher |
| 235 | 85 | CNpcRenderer::draw_damage | client/npc_renderer.cpp:476 | auto | 0 switch, 0 for, 28 if (not read) | split by job once read |
| 236 | 85 | Screen_OnGame::register_hotkeys | client/screen_on_game_hotkeys.cpp:29 | auto | 0 switch, 0 for, 11 if (not read) | split by job once read |
| 237 | 84 | control_collection::update | ccontrols/control_collection.cpp:97 | auto | 0 switch, 0 for, 11 if (not read) | split by job once read |
| 238 | 84 | agent_bridge::advance_input | client/agent_bridge.cpp:1221 | auto | 0 switch, 1 for, 10 if (not read) | split by job once read |
| 239 | 84 | CGame::process_right_click | client/game.cpp:5263 | auto | 0 switch, 0 for, 15 if (not read) | split by job once read |
| 240 | 84 | key_table::check_value | server/config/key_table.cpp:266 | auto | 1 switch, 3 for, 14 if (not read) | extract per-case functions, keep a thin dispatcher |
| 241 | 84 | CEntityManager::npc_dead_item_generator | server/entity_manager.cpp:2631 | auto | 0 switch, 0 for, 23 if (not read) | split by job once read |
| 242 | 84 | CGame::request_accept_join_party_handler | server/game.cpp:11711 | auto | 1 switch, 0 for, 15 if (not read) | extract per-case functions, keep a thin dispatcher |
| 243 | 84 | import_legacy | server/server_config.cpp:410 | auto | 0 switch, 4 for, 7 if (not read) | split by job once read |
| 244 | 83 | DialogBox_CityHallMenu::DrawMode7_HeroItems | client/dialog_box_city_hall_menu.cpp:214 | auto | 0 switch, 0 for, 14 if (not read) | split by job once read |
| 245 | 83 | CGame::send_client_attribute_types | server/game.cpp:2879 | auto | 0 switch, 2 for, 4 if (not read) | split by job once read |
| 246 | 82 | agent_bridge::run_send_packet | client/agent_bridge.cpp:3030 | auto | 0 switch, 1 for, 11 if (not read) | split by job once read |
| 247 | 82 | DialogBox_Manufacture::on_press | client/dialog_box_manufacture.cpp:889 | auto | 1 switch, 3 for, 3 if (not read) | extract per-case functions, keep a thin dispatcher |
| 248 | 82 | DialogBox_Shop::on_click_item_details | client/dialog_box_shop.cpp:464 | auto | 0 switch, 0 for, 19 if (not read) | split by job once read |
| 249 | 82 | DialogBox_Skill::on_draw | client/dialog_box_skill.cpp:22 | auto | 1 switch, 2 for, 14 if (not read) | extract per-case functions, keep a thin dispatcher |
| 250 | 82 | CGame::cache_process_item_config | client/game.cpp:956 | inferred | cache blob decode into the item table | decode_item_entry() per entry plus table commit in client_items.cpp |
| 251 | 82 | parchment_kit::load | client/parchment_kit.cpp:101 | auto | 0 switch, 1 for, 7 if (not read) | split by job once read |
| 252 | 82 | load_build_item_configs | server/db/world_loaders.cpp:824 | auto | 0 switch, 3 for, 5 if (not read) | split by job once read |
| 253 | 82 | to_values | server/server_config.cpp:276 | auto | 0 switch, 4 for, 0 if (not read) | split by job once read |
| 254 | 81 | DialogBox_Text::on_draw | client/dialog_box_text.cpp:29 | auto | 0 switch, 1 for, 11 if (not read) | split by job once read |
| 255 | 81 | CPlayerRenderer::draw_attack | client/player_renderer.cpp:187 | auto | 0 switch, 0 for, 11 if (not read) | split by job once read |
| 256 | 81 | Screen_CreateNewCharacter::render_help_text | client/screen_create_new_character.cpp:585 | auto | 0 switch, 2 for, 10 if (not read) | split by job once read |
| 257 | 81 | write_queue | server/db/logistics_log.cpp:121 | auto | 0 switch, 3 for, 5 if (not read) | split by job once read |
| 258 | 81 | CEntityManager::process_spot_spawns | server/entity_manager.cpp:3753 | auto | 0 switch, 2 for, 9 if (not read) | split by job once read |
| 259 | 81 | ItemManager::calculate_use_skill_item_effect | server/item_manager.cpp:2361 | auto | 1 switch, 0 for, 14 if (not read) | extract per-case functions, keep a thin dispatcher |
| 260 | 81 | MagicManager::player_magic_summon | server/magic_manager.cpp:1956 | auto | 0 switch, 2 for, 11 if (not read) | split by job once read |
| 261 | 80 | agent_bridge::run_walk_to | client/agent_bridge.cpp:2690 | auto | 0 switch, 0 for, 10 if (not read) | split by job once read |
| 262 | 80 | agent_bridge::run_close_window | client/agent_bridge.cpp:2842 | auto | 0 switch, 3 for, 11 if (not read) | split by job once read |
| 263 | 80 | DialogBox_ChangeStatsMajestic::on_click | client/dialog_box_change_stats_majestic.cpp:120 | auto | 0 switch, 1 for, 7 if (not read) | split by job once read |
| 264 | 80 | Screen_SelectCharacter::render_account_info | client/screen_select_character.cpp:616 | auto | 0 switch, 1 for, 8 if (not read) | split by job once read |
| 265 | 80 | is_special_item | dependencies/shared/item/item_enums.h:366 | auto | 1 switch, 0 for, 2 if (not read) | extract per-case functions, keep a thin dispatcher |
| 266 | 80 | CGame::state_change_handler | server/game.cpp:8467 | auto | 0 switch, 0 for, 14 if (not read) | split by job once read |
| 267 | 80 | WarManager::request_heldenian_teleport | server/war_manager.cpp:1464 | auto | 0 switch, 0 for, 11 if (not read) | split by job once read |
| 268 | 72 | CGame::on_timer | client/game.cpp:1754 | read | checks: sprite release (30 s), link keepalive packet (1 s), server clock request, crusade-job prompt, floating-text expiry and lag watchdog | on_timer calls release_idle_sprites(time), send_check_connection(time), request_server_time(time), prompt_crusade_job(time), run_lag_watchdog(time) |

