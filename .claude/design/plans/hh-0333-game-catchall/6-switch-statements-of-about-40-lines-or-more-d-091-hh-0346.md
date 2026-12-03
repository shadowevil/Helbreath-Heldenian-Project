## 6. Switch statements of about 40 lines or more (d-091, HH-0346)

Measured by a brace-aware scan of first-party client, server, shared, sfml_engine and ccontrols (vendor, ASIO, json.hpp, external excluded): 162 switches of 40+ lines (nested switches counted each). Cases counts every case or default label at the switch body top level. Check: client game_recv_msg_handler comes out at 299 lines from the switch keyword, 14 cases, longest 193 (the CONFIGCACHESTATUS case), matching the brief. Splits are proposals.

Totals by directory (measured): client 76, dependencies 2, server 82, sfml_engine 2; switch lines in total 21164.

| function | file:line | lines | cases | longest case | switches over | proposed split |
|---|---|---|---|---|---|---|
| CGame::send_notify_msg | server/game.cpp:6517 | 1122 | 119 | 49 (case Notify::Party) | msg_type | handler table id -> function, one named function per case in the subsystem files (d-090), cases over 15 lines first |
| effect_manager::add_effect_impl | client/effect_add.cpp:59 | 968 | 144 | 23 (case EffectType::TREMOR) | type | one named function per case of 15+ lines, short cases stay as table rows or inline |
| effect_manager::update_effects_impl | client/effect_update.cpp:32 | 953 | 144 | 50 (case EffectType::ICE_STORM) | m_effect_list[i]->m_type | one named function per case of 15+ lines, short cases stay as table rows or inline |
| effect_manager::draw_effects_impl | client/effect_draw.cpp:22 | 806 | 129 | 31 (case EffectType::LIGHTNING_ARR) | m_effect_list[i]->m_type | one named function per case of 15+ lines, short cases stay as table rows or inline |
| ItemManager::request_item_upgrade_handler | server/item_manager.cpp:5411 | 695 | 8 | 229 (case 1) | upgrade_route | handler table id -> function, one named function per case in the subsystem files (d-090), cases over 15 lines first |
| CGame::client_common_handler | server/game.cpp:5492 | 681 | 49 | 223 (case CommonType::TesterAction) | command | handler table id -> function, one named function per case in the subsystem files (d-090), cases over 15 lines first |
| CEntityManager::process_random_spawns | server/entity_manager.cpp:2950 | 550 | 21 | 39 (case 3) | m_map_list[i]->m_random_mob_generator_le | leave, or one function per long case (low value) |
| ItemManager::use_item_handler | server/item_manager.cpp:1833 | 398 | 13 | 128 (case ItemEffectType::ChangeAtt) | m_game->m_client_list[client_h]->m_item_ | handler table id -> function, one named function per case in the subsystem files (d-090), cases over 15 lines first |
| CombatManager::effect_damage_spot | server/combat_manager.cpp:435 | 383 | 2 | 197 (case hb::shared::owner_class::) | target_type | extract the 197-line case into a named function, rest stays |
| ItemManager::calc_total_item_effect | server/item_manager.cpp:3048 | 375 | 10 | 136 (case ItemEffectType::Attack) | m_game->m_client_list[client_h]->m_item_ | extract the 136-line case into a named function, rest stays |
| CombatManager::effect_damage_spot_damage_move | server/combat_manager.cpp:897 | 361 | 2 | 221 (case hb::shared::owner_class::) | target_type | extract the 221-line case into a named function, rest stays |
| DynamicObjectManager::dynamic_object_effect_processor | server/dynamic_object_manager.cpp:154 | 311 | 4 | 116 (case dynamic_object::IceStorm) | m_dynamic_object_list[i]->m_type | extract the 116-line case into a named function, rest stays |
| DialogBox_NpcActionQuery::on_click | client/dialog_box_npc_action_query.cpp:205 | 304 | 7 | 80 (case mode::shop_with_sell) | m_mode | per-mode functions draw_<mode>() / click_<mode>() in the same dialog file, on_draw/on_click only dispatch |
| CGame::game_recv_msg_handler | client/game.cpp:1385 | 299 | 14 | 193 (case MSGID_RESPONSE_CONFIGCACH) | header->msg_id | handler table id -> function, one named function per case in the subsystem files (d-090), cases over 15 lines first |
| CombatManager::attack_attacker | server/combat_manager.cpp:2232 | 278 | 2 | 239 (case hb::shared::owner_class::) | c.attacker_type | extract the 239-line case into a named function, rest stays |
| DialogBox_Commander::on_click | client/dialog_box_commander.cpp:442 | 274 | 5 | 142 (case mode::summon) | m_mode | per-mode functions draw_<mode>() / click_<mode>() in the same dialog file, on_draw/on_click only dispatch |
| DialogBox_Commander::on_draw | client/dialog_box_commander.cpp:51 | 260 | 5 | 154 (case mode::summon) | m_mode | per-mode functions draw_<mode>() / click_<mode>() in the same dialog file, on_draw/on_click only dispatch |
| MiningManager::check_mining_action | server/mining_manager.cpp:137 | 239 | 3 | 234 (case dynamic_object::Mineral2) | type | extract the 234-line case into a named function, rest stays |
| CGame::msg_process | server/game.cpp:5168 | 238 | 2 | 194 (case Source::Client) | cFrom | handler table id -> function, one named function per case in the subsystem files (d-090), cases over 15 lines first |
| ItemManager::request_item_upgrade_handler | server/item_manager.cpp:5499 | 226 | 8 | 171 (case 745) | m_game->m_client_list[client_h]->m_item_ | handler table id -> function, one named function per case in the subsystem files (d-090), cases over 15 lines first |
| CGame::client_common_handler | server/game.cpp:5788 | 210 | 10 | 60 (case 7) | action_id | handler table id -> function, one named function per case in the subsystem files (d-090), cases over 15 lines first |
| NetworkMessageManager::process_message | client/network_message_manager.cpp:215 | 207 | 146 | 4 (case Notify::ToBeRecalled) | header->msg_type | handler table id -> function, one named function per case in the subsystem files (d-090), cases over 15 lines first |
| DialogBox_Party::on_draw | client/dialog_box_party.cpp:29 | 196 | 12 | 51 (case mode::main_menu) | m_mode | per-mode functions draw_<mode>() / click_<mode>() in the same dialog file, on_draw/on_click only dispatch |
| MiningManager::check_mining_action | server/mining_manager.cpp:157 | 193 | 6 | 52 (case 4) | m_mineral[m_game->m_dynamic_object_manag | extract the 52-line case into a named function, rest stays |
| ItemManager::request_item_upgrade_handler | server/item_manager.cpp:5838 | 183 | 6 | 145 (case 746) | m_game->m_client_list[client_h]->m_item_ | handler table id -> function, one named function per case in the subsystem files (d-090), cases over 15 lines first |
| CMapData::fire_frame_event | client/map_data.cpp:1682 | 180 | 26 | 15 (case kind::attack_release) | event.kind | table (constexpr array or lookup function), cases are short so no per-case functions |
| formula_engine::evaluate_node | dependencies/shared/game/formula_engine.cpp:332 | 174 | 5 | 137 (case ast_type::func_call) | node->type | extract the 137-line case into a named function, rest stays |
| CGame::command_processor | client/game.cpp:4748 | 163 | 4 | 66 (case CursorStatus::Dragging) | CursorTarget::GetCursorStatus() | extract the 66-line case into a named function, rest stays |
| CombatManager::attack_target | server/combat_manager.cpp:2517 | 161 | 2 | 104 (case hb::shared::owner_class::) | c.target_type | extract the 104-line case into a named function, rest stays |
| effect_manager::draw_effect_lights_impl | client/effect_lights.cpp:19 | 159 | 33 | 12 (case EffectType::MASS_CHILL_WI) | m_effect_list[i]->m_type | table (constexpr array or lookup function), cases are short so no per-case functions |
| CGame::request_teleport_handler | server/game.cpp:7987 | 150 | 3 | 57 (case) | data[0] | handler table id -> function, one named function per case in the subsystem files (d-090), cases over 15 lines first |
| CGame::msg_process | server/game.cpp:5214 | 146 | 24 | 18 (case MsgId::RequestInitData) | header->msg_id | handler table id -> function, one named function per case in the subsystem files (d-090), cases over 15 lines first |
| DelayEventManager::run_event | server/delay_event_manager.cpp:56 | 145 | 7 | 92 (case sdelay::Type::MagicReleas) | ev.m_delay_type | one named function per case of 15+ lines, short cases stay as table rows or inline |
| DialogBox_CommandHallMenu::on_click | client/dialog_box_command_hall_menu.cpp:185 | 142 | 5 | 50 (case mode::tutelary_angel) | m_mode | per-mode functions draw_<mode>() / click_<mode>() in the same dialog file, on_draw/on_click only dispatch |
| ItemManager::req_sell_item_handler | server/item_manager.cpp:2478 | 141 | 3 | 136 (case 24) | sell_to_whom | handler table id -> function, one named function per case in the subsystem files (d-090), cases over 15 lines first |
| DialogBox_CommandHallMenu::on_draw | client/dialog_box_command_hall_menu.cpp:38 | 137 | 5 | 58 (case mode::hire_soldier) | m_mode | per-mode functions draw_<mode>() / click_<mode>() in the same dialog file, on_draw/on_click only dispatch |
| SpellAoE::calculate_tiles | client/spell_aoe.cpp:77 | 137 | 32 | 36 (case hb::shared::magic::Create) | params.m_magic_type | one named function per case of 15+ lines, short cases stay as table rows or inline |
| CGame::motion_response_handler | client/game.cpp:4598 | 133 | 3 | 85 (case Confirm::MotionReject) | response | handler table id -> function, one named function per case in the subsystem files (d-090), cases over 15 lines first |
| CGame::process_left_click | client/game.cpp:5115 | 132 | 13 | 15 (case hb::shared::owner::Tom) | object_type | one named function per case of 15+ lines, short cases stay as table rows or inline |
| Screen_OnGame::on_key_down | client/screen_on_game_hotkeys.cpp:160 | 127 | 26 | 27 (case KeyCode::F4) | key | leave, or one function per long case (low value) |
| ItemManager::use_item_handler | server/item_manager.cpp:2103 | 124 | 4 | 89 (case 4) | m_game->m_client_list[client_h]->m_item_ | handler table id -> function, one named function per case in the subsystem files (d-090), cases over 15 lines first |
| MagicManager::player_magic_handler | server/magic_manager.cpp:222 | 124 | 31 | 5 (case hb::shared::magic::Create) | m_game->m_magic_config_list[c.type]->m_t | handler table id -> function, one named function per case in the subsystem files (d-090), cases over 15 lines first |
| CMapData::object_frame_counter | client/map_data.cpp:1327 | 122 | 12 | 46 (case dynamic_object::Fish) | m_data[dX][dY].m_dynamic_object_type | one named function per case of 15+ lines, short cases stay as table rows or inline |
| DialogBox_Constructor::on_click | client/dialog_box_constructor.cpp:268 | 117 | 3 | 59 (case mode::select_building) | m_mode | per-mode functions draw_<mode>() / click_<mode>() in the same dialog file, on_draw/on_click only dispatch |
| DialogBox_Commander::on_draw | client/dialog_box_commander.cpp:312 | 116 | 4 | 111 (case mode::set_construct) | m_mode | per-mode functions draw_<mode>() / click_<mode>() in the same dialog file, on_draw/on_click only dispatch |
| ItemManager::check_good_item | server/item_manager.cpp:4739 | 110 | 91 | 4 (default) | item->m_id_num | table (constexpr array or lookup function), cases are short so no per-case functions |
| CEntityManager::try_magic_attack | server/entity_manager.cpp:580 | 109 | 13 | 15 (case 6) | m_npc_list[npc_h]->m_magic_level | leave, or one function per long case (low value) |
| DialogBox_ItemUpgrade::on_click | client/dialog_box_item_upgrade.cpp:416 | 108 | 10 | 50 (case mode::select_upgrade_type) | m_mode | per-mode functions draw_<mode>() / click_<mode>() in the same dialog file, on_draw/on_click only dispatch |
| DialogBox_Party::on_click | client/dialog_box_party.cpp:229 | 108 | 12 | 34 (case mode::main_menu) | m_mode | per-mode functions draw_<mode>() / click_<mode>() in the same dialog file, on_draw/on_click only dispatch |
| DialogBox_SellOrRepair::on_draw | client/dialog_box_sell_or_repair.cpp:39 | 106 | 4 | 47 (case mode::sell) | m_mode | per-mode functions draw_<mode>() / click_<mode>() in the same dialog file, on_draw/on_click only dispatch |
| DialogBox_Constructor::on_draw | client/dialog_box_constructor.cpp:52 | 105 | 3 | 47 (case mode::select_building) | m_mode | per-mode functions draw_<mode>() / click_<mode>() in the same dialog file, on_draw/on_click only dispatch |
| ItemManager::calc_total_item_effect | server/item_manager.cpp:3195 | 105 | 20 | 14 (case 30) | m_game->m_client_list[client_h]->m_item_ | table (constexpr array or lookup function), cases are short so no per-case functions |
| DialogBox_Constructor::on_draw | client/dialog_box_constructor.cpp:158 | 102 | 3 | 97 (case mode::teleport) | m_mode | per-mode functions draw_<mode>() / click_<mode>() in the same dialog file, on_draw/on_click only dispatch |
| DialogBox_Quest::on_draw | client/dialog_box_quest.cpp:28 | 100 | 2 | 95 (case mode::details) | m_mode | per-mode functions draw_<mode>() / click_<mode>() in the same dialog file, on_draw/on_click only dispatch |
| CGame::npc_talk_handler | client/game.cpp:4262 | 100 | 3 | 38 (case hb::shared::owner::Slime) | npc_type | handler table id -> function, one named function per case in the subsystem files (d-090), cases over 15 lines first |
| SFMLWindow::SfmlKeyToKeyCode | sfml_engine/sfml_window.cpp:824 | 100 | 87 | 2 (case sf::Keyboard::Key::Z) | key | table (constexpr array or lookup function), cases are short so no per-case functions |
| CGame::party_operation_result_handler | server/game.cpp:11359 | 98 | 6 | 34 (case 3) | opType | handler table id -> function, one named function per case in the subsystem files (d-090), cases over 15 lines first |
| CNpcRenderer::draw_dead | client/npc_renderer.cpp:793 | 95 | 52 | 6 (case hb::shared::owner::FireWy) | state.m_owner_type | table (constexpr array or lookup function), cases are short so no per-case functions |
| DialogBox_Manufacture::on_click | client/dialog_box_manufacture.cpp:757 | 94 | 5 | 35 (case mode::manufacture_waiting) | m_mode | per-mode functions draw_<mode>() / click_<mode>() in the same dialog file, on_draw/on_click only dispatch |
| DialogBox_Quest::on_draw | client/dialog_box_quest.cpp:30 | 92 | 3 | 46 (case 1) | m_game->on_game()->m_quest.quest_type | extract the 46-line case into a named function, rest stays |
| ItemManager::deplete_dest_type_item_use_effect | server/item_manager.cpp:3462 | 91 | 7 | 21 (case ItemEffectType::Dye) | m_game->m_client_list[client_h]->m_item_ | leave, or one function per long case (low value) |
| DelayEventManager::run_event | server/delay_event_manager.cpp:109 | 90 | 2 | 49 (case hb::shared::owner_class::) | ev.m_target_type | extract the 49-line case into a named function, rest stays |
| DialogBox_Soldier::on_draw | client/dialog_box_soldier.cpp:107 | 88 | 2 | 85 (case mode::teleport) | m_mode | per-mode functions draw_<mode>() / click_<mode>() in the same dialog file, on_draw/on_click only dispatch |
| HandleMagicEffectOn | client/network_messages_skills.cpp:144 | 88 | 8 | 23 (case hb::shared::magic::Confus) | magic_type | one named function per case of 15+ lines, short cases stay as table rows or inline |
| CEntityManager::try_ranged_attack | server/entity_manager.cpp:779 | 88 | 7 | 38 (case 79) | m_npc_list[npc_h]->m_type | one named function per case of 15+ lines, short cases stay as table rows or inline |
| Screen_OnGame::on_update | client/screen_on_game.cpp:341 | 87 | 13 | 17 (case 1000) | m_game->get_dialog_box_manager().get_dia | leave, or one function per long case (low value) |
| DynamicObjectManager::dynamic_object_effect_processor | server/dynamic_object_manager.cpp:252 | 86 | 2 | 46 (case hb::shared::owner_class::) | owner_type | extract the 46-line case into a named function, rest stays |
| HandleMagicEffectOff | client/network_messages_skills.cpp:241 | 85 | 8 | 20 (case hb::shared::magic::Confus) | magic_type | one named function per case of 15+ lines, short cases stay as table rows or inline |
| weather_manager::update | client/weather_manager.cpp:166 | 85 | 6 | 44 (case 6) | m_effect_type | one named function per case of 15+ lines, short cases stay as table rows or inline |
| DialogBox_Manufacture::on_enable | client/dialog_box_manufacture.cpp:1135 | 84 | 6 | 24 (case DialogBoxId::Magic) | type | one named function per case of 15+ lines, short cases stay as table rows or inline |
| CombatManager::effect_damage_spot | server/combat_manager.cpp:352 | 82 | 2 | 75 (case hb::shared::owner_class::) | attacker_type | extract the 75-line case into a named function, rest stays |
| CGame::get_special_ability | server/game.cpp:9731 | 82 | 9 | 12 (case 8) | kind_sa | one named function per case of 15+ lines, short cases stay as table rows or inline |
| DialogBox_Manufacture::on_draw | client/dialog_box_manufacture.cpp:48 | 81 | 8 | 14 (case mode::crafting_waiting) | m_mode | per-mode functions draw_<mode>() / click_<mode>() in the same dialog file, on_draw/on_click only dispatch |
| CGame::join_party_handler | server/game.cpp:10073 | 81 | 3 | 46 (case 1) | v1 | handler table id -> function, one named function per case in the subsystem files (d-090), cases over 15 lines first |
| DynamicObjectManager::dynamic_object_effect_processor | server/dynamic_object_manager.cpp:162 | 80 | 2 | 39 (case hb::shared::owner_class::) | owner_type | leave, or one function per long case (low value) |
| is_special_item | dependencies/shared/item/item_enums.h:368 | 77 | 70 | 5 (default) | i_dnum | table (constexpr array or lookup function), cases are short so no per-case functions |
| weather_manager::draw | client/weather_manager.cpp:77 | 76 | 6 | 45 (case 6) | m_effect_type | one named function per case of 15+ lines, short cases stay as table rows or inline |
| key_table::check_value | server/config/key_table.cpp:273 | 76 | 5 | 39 (case value_kind::record_list) | spec.kind | leave, or one function per long case (low value) |
| CGame::request_accept_join_party_handler | server/game.cpp:11718 | 76 | 2 | 47 (case 1) | result | handler table id -> function, one named function per case in the subsystem files (d-090), cases over 15 lines first |
| ItemManager::request_item_upgrade_handler | server/item_manager.cpp:6024 | 76 | 3 | 72 (case 401) | m_game->m_client_list[client_h]->m_item_ | handler table id -> function, one named function per case in the subsystem files (d-090), cases over 15 lines first |
| CGame::chat_msg_handler | server/game.cpp:4613 | 75 | 6 | 17 (case) | *cp | handler table id -> function, one named function per case in the subsystem files (d-090), cases over 15 lines first |
| Screen_OnGame::item_drop_external_screen | client/screen_on_game.cpp:1251 | 73 | 11 | 21 (default) | owner_type | one named function per case of 15+ lines, short cases stay as table rows or inline |
| ItemManager::use_item_handler | server/item_manager.cpp:2022 | 73 | 5 | 42 (case 4) | m_game->m_client_list[client_h]->m_item_ | handler table id -> function, one named function per case in the subsystem files (d-090), cases over 15 lines first |
| Screen_OnGame::draw_objects | client/screen_on_game_draw_objects.cpp:470 | 72 | 13 | 10 (case dynamic_object::Fish) | dynamic_object | leave, or one function per long case (low value) |
| CombatManager::check_attack_type | server/combat_manager.cpp:1723 | 72 | 14 | 18 (default) | *spType | leave, or one function per long case (low value) |
| CGame::init_npc_attr | server/game.cpp:7749 | 71 | 8 | 17 (case 4) | npc->m_special_ability | leave, or one function per long case (low value) |
| MagicManager::player_magic_confuse | server/magic_manager.cpp:2412 | 70 | 4 | 25 (case 3) | m_game->m_magic_config_list[c.type]->m_v | leave, or one function per long case (low value) |
| CGame::party_operation_result_dismiss | server/game.cpp:11561 | 68 | 2 | 63 (case 1) | result | extract the 63-line case into a named function, rest stays |
| ItemManager::calculate_ssn_item_index | server/item_manager.cpp:1665 | 68 | 22 | 8 (case 3) | skill_index | table (constexpr array or lookup function), cases are short so no per-case functions |
| ItemManager::request_item_upgrade_handler | server/item_manager.cpp:5428 | 68 | 5 | 59 (case 19) | m_game->m_client_list[client_h]->m_item_ | handler table id -> function, one named function per case in the subsystem files (d-090), cases over 15 lines first |
| SkillManager::calculate_ssn_skill_index | server/skill_manager.cpp:186 | 68 | 22 | 8 (case 3) | skill_index | table (constexpr array or lookup function), cases are short so no per-case functions |
| DialogBox_Skill::on_click | client/dialog_box_skill.cpp:113 | 67 | 2 | 63 (case 0) | m_mode | per-mode functions draw_<mode>() / click_<mode>() in the same dialog file, on_draw/on_click only dispatch |
| DialogBox_Slates::on_draw | client/dialog_box_slates.cpp:40 | 67 | 2 | 37 (case mode::casting) | m_mode | per-mode functions draw_<mode>() / click_<mode>() in the same dialog file, on_draw/on_click only dispatch |
| Screen_OnGame::on_game_msg | client/screen_on_game_network.cpp:24 | 66 | 16 | 5 (case MsgId::Notify) | msg_id | handler table id -> function, one named function per case in the subsystem files (d-090), cases over 15 lines first |
| DynamicObjectManager::dynamic_object_effect_processor | server/dynamic_object_manager.cpp:375 | 66 | 2 | 37 (case hb::shared::owner_class::) | owner_type | leave, or one function per long case (low value) |
| FishingManager::fish_generator | server/fishing_manager.cpp:315 | 66 | 9 | 56 (case 9) | m_game->dice(1, 9) | extract the 56-line case into a named function, rest stays |
| MagicManager::player_magic_invisibility | server/magic_manager.cpp:2203 | 66 | 2 | 34 (case 1) | m_game->m_magic_config_list[c.type]->m_v | leave, or one function per long case (low value) |
| CGame::change_game_mode | client/game.cpp:2178 | 65 | 19 | 5 (case GameMode::Null) | mode | leave, or one function per long case (low value) |
| DialogBox_Manufacture::on_item_drop | client/dialog_box_manufacture.cpp:1026 | 64 | 3 | 29 (case mode::alchemy_waiting) | m_mode | per-mode functions draw_<mode>() / click_<mode>() in the same dialog file, on_draw/on_click only dispatch |
| DialogBox_Shop::draw_armor_stats | client/dialog_box_shop.cpp:271 | 64 | 7 | 10 (case 15) | shop_manager::get().get_item_list()[item | leave, or one function per long case (low value) |
| Screen_OnGame::draw_objects | client/screen_on_game_draw_objects.cpp:594 | 64 | 57 | 3 (default) | focusOwnerType | table (constexpr array or lookup function), cases are short so no per-case functions |
| MagicManager::player_magic_create_dynamic | server/magic_manager.cpp:2284 | 64 | 5 | 51 (case dynamic_object::Spike) | m_game->m_magic_config_list[c.type]->m_v | extract the 51-line case into a named function, rest stays |
| Screen_CreateAccount::on_render | client/screen_create_account.cpp:367 | 63 | 7 | 39 (case BTN_CREATE) | focused | leave, or one function per long case (low value) |
| CEntityManager::npc_magic_invisibility | server/entity_manager.cpp:1872 | 63 | 2 | 31 (case 2) | m_game->m_magic_config_list[c.type]->m_v | leave, or one function per long case (low value) |
| DialogBox_Manufacture::on_press | client/dialog_box_manufacture.cpp:906 | 62 | 3 | 22 (case mode::manufacture_waiting) | m_mode | per-mode functions draw_<mode>() / click_<mode>() in the same dialog file, on_draw/on_click only dispatch |
| CGame::party_operation | server/game.cpp:11809 | 61 | 7 | 15 (case 4) | request_type | one named function per case of 15+ lines, short cases stay as table rows or inline |
| DialogBox_Exchange::on_draw | client/dialog_box_exchange.cpp:76 | 60 | 2 | 41 (case mode::pending) | m_mode | per-mode functions draw_<mode>() / click_<mode>() in the same dialog file, on_draw/on_click only dispatch |
| Screen_SelectCharacter::on_net_response | client/screen_select_character.cpp:403 | 59 | 6 | 31 (case LogResMsg::CharacterDelet) | response_type | one named function per case of 15+ lines, short cases stay as table rows or inline |
| DialogBox_Skill::on_draw | client/dialog_box_skill.cpp:47 | 56 | 1 | 54 (case 0) | m_mode | per-mode functions draw_<mode>() / click_<mode>() in the same dialog file, on_draw/on_click only dispatch |
| CMapData::shift_map_data | client/map_data.cpp:372 | 56 | 9 | 7 (case direction::southwest) | dir | leave, or one function per long case (low value) |
| CEntityManager::process_random_spawns | server/entity_manager.cpp:3666 | 55 | 48 | 4 (case 32) | result | table (constexpr array or lookup function), cases are short so no per-case functions |
| ItemManager::item_log | server/item_manager.cpp:4624 | 55 | 13 | 5 (case ItemLogAction::Give) | action | leave, or one function per long case (low value) |
| DialogBox_NpcActionQuery::on_click | client/dialog_box_npc_action_query.cpp:215 | 54 | 5 | 20 (case 11) | m_item_index | leave, or one function per long case (low value) |
| DialogBox_NpcActionQuery::on_click | client/dialog_box_npc_action_query.cpp:435 | 54 | 5 | 20 (case 11) | m_item_index | leave, or one function per long case (low value) |
| DialogBox_Soldier::on_draw | client/dialog_box_soldier.cpp:52 | 54 | 2 | 27 (case mode::overview) | m_mode | per-mode functions draw_<mode>() / click_<mode>() in the same dialog file, on_draw/on_click only dispatch |
| ShouldKeepFullFrames | client/npc_renderer.cpp:80 | 54 | 50 | 2 (default) | owner_type | table (constexpr array or lookup function), cases are short so no per-case functions |
| FishingManager::fish_generator | server/fishing_manager.cpp:325 | 54 | 13 | 5 (case 90) | m_game->dice(1, 150) | leave, or one function per long case (low value) |
| CombatManager::effect_damage_spot | server/combat_manager.cpp:641 | 53 | 3 | 47 (case 4) | m_game->m_npc_list[target_h]->m_action_l | extract the 47-line case into a named function, rest stays |
| CEntityManager::calc_next_waypoint_destination | server/entity_manager.cpp:1705 | 53 | 5 | 26 (case MoveType::Random) | m_npc_list[npc_h]->m_move_type | leave, or one function per long case (low value) |
| CEntityManager::apply_crusade_contribution | server/entity_manager.cpp:518 | 52 | 2 | 29 (case hb::shared::owner_class::) | attacker_type | leave, or one function per long case (low value) |
| LoginServer::AccountLogIn | server/login_server.cpp:301 | 52 | 11 | 6 (case EquipPos::Leggings) | config->get_equip_pos() | leave, or one function per long case (low value) |
| DialogBox_CrusadeJob::on_click | client/dialog_box_crusade_job.cpp:111 | 51 | 2 | 29 (case mode::select_job) | m_mode | per-mode functions draw_<mode>() / click_<mode>() in the same dialog file, on_draw/on_click only dispatch |
| CEntityManager::process_random_spawns | server/entity_manager.cpp:3507 | 51 | 2 | 32 (case 1) | m_game->m_special_event_type | leave, or one function per long case (low value) |
| SkillManager::use_skill_handler | server/skill_manager.cpp:423 | 51 | 1 | 49 (case EffectType::Pretend) | m_game->m_skill_config_list[v1]->m_type | handler table id -> function, one named function per case in the subsystem files (d-090), cases over 15 lines first |
| HandlePartyMember | client/network_messages_party.cpp:77 | 50 | 2 | 25 (case party_event::member_joine) | pkt->event | leave, or one function per long case (low value) |
| Overlay_LogResMsg::render_message | client/overlay_log_res_msg.cpp:165 | 50 | 11 | 6 (case) | m_cMsgCode | leave, or one function per long case (low value) |
| teleport_manager::update | client/teleport_manager.cpp:93 | 50 | 5 | 20 (case teleport_state::fading_ou) | m_state | leave, or one function per long case (low value) |
| CombatManager::effect_damage_spot_damage_move | server/combat_manager.cpp:846 | 50 | 2 | 45 (case hb::shared::owner_class::) | attacker_type | extract the 45-line case into a named function, rest stays |
| CEntityManager::find_spawn_position | server/entity_manager.cpp:332 | 50 | 5 | 27 (case MoveType::Random) | move_type | leave, or one function per long case (low value) |
| Screen_Login::on_net_response | client/screen_login.cpp:283 | 49 | 3 | 37 (case LogResMsg::Confirm) | response_type | leave, or one function per long case (low value) |
| CombatManager::attack_absorb_player | server/combat_manager.cpp:2954 | 49 | 4 | 14 (case 2) | c.hit_point | leave, or one function per long case (low value) |
| MiningManager::check_mining_action | server/mining_manager.cpp:236 | 49 | 6 | 31 (case 6) | m_game->dice(1, 6) | leave, or one function per long case (low value) |
| Screen_OnGame::draw_objects | client/screen_on_game_draw_objects.cpp:370 | 47 | 7 | 13 (case 223) | obj_spr | leave, or one function per long case (low value) |
| CGame::chat_msg_handler | server/game.cpp:4750 | 47 | 6 | 19 (case 0) | send_mode | handler table id -> function, one named function per case in the subsystem files (d-090), cases over 15 lines first |
| MagicManager::player_magic_create_dynamic | server/magic_manager.cpp:2290 | 47 | 2 | 29 (case 1) | m_game->m_magic_config_list[c.type]->m_v | leave, or one function per long case (low value) |
| DialogBox_Slates::on_item_drop | client/dialog_box_slates.cpp:151 | 46 | 1 | 44 (case mode::waiting) | m_mode | per-mode functions draw_<mode>() / click_<mode>() in the same dialog file, on_draw/on_click only dispatch |
| DialogBox_Soldier::on_click | client/dialog_box_soldier.cpp:201 | 46 | 2 | 25 (case mode::overview) | m_mode | per-mode functions draw_<mode>() / click_<mode>() in the same dialog file, on_draw/on_click only dispatch |
| CEntityManager::npc_behavior_stop | server/entity_manager.cpp:1624 | 46 | 1 | 44 (case 5) | m_npc_list[npc_h]->m_action_limit | extract the 44-line case into a named function, rest stays |
| CEntityManager::npc_magic_handler | server/entity_manager.cpp:1786 | 46 | 11 | 4 (case hb::shared::magic::SpUpAr) | m_game->m_magic_config_list[c.type]->m_t | handler table id -> function, one named function per case in the subsystem files (d-090), cases over 15 lines first |
| MiningManager::check_mining_action | server/mining_manager.cpp:301 | 46 | 5 | 10 (case 5) | m_game->dice(1, 5) | leave, or one function per long case (low value) |
| SkillManager::use_skill_handler | server/skill_manager.cpp:425 | 46 | 1 | 44 (case 1) | m_game->m_skill_config_list[v1]->m_value | handler table id -> function, one named function per case in the subsystem files (d-090), cases over 15 lines first |
| CGame::send_notify_msg | server/game.cpp:6689 | 45 | 4 | 19 (case 5) | v1 | leave, or one function per long case (low value) |
| ItemManager::calculate_use_skill_item_effect | server/item_manager.cpp:2394 | 45 | 2 | 39 (case EffectType::get) | m_game->m_skill_config_list[skill_num]-> | leave, or one function per long case (low value) |
| DialogBox_ItemDropAmount::on_draw | client/dialog_box_item_drop_amount.cpp:29 | 44 | 2 | 22 (case mode::input) | m_mode | per-mode functions draw_<mode>() / click_<mode>() in the same dialog file, on_draw/on_click only dispatch |
| DialogBox_SellOrRepair::on_click | client/dialog_box_sell_or_repair.cpp:154 | 44 | 2 | 22 (case mode::sell) | m_mode | per-mode functions draw_<mode>() / click_<mode>() in the same dialog file, on_draw/on_click only dispatch |
| ItemManager::equip_item_handler | server/item_manager.cpp:667 | 44 | 6 | 7 (case 15) | m_game->m_client_list[client_h]->m_item_ | handler table id -> function, one named function per case in the subsystem files (d-090), cases over 15 lines first |
| ItemManager::check_and_convert_plus_weapon_item | server/item_manager.cpp:4856 | 44 | 39 | 3 (case 582) | m_game->m_client_list[client_h]->m_item_ | table (constexpr array or lookup function), cases are short so no per-case functions |
| SFMLWindow::create_native_window | sfml_engine/sfml_window.cpp:260 | 44 | 3 | 32 (case window_mode::exclusive_fu) | m_display.mode | leave, or one function per long case (low value) |
| DialogBox_ItemCreator::build_valid_options | client/dialog_box_item_creator.cpp:128 | 43 | 4 | 15 (case item_category::weapon) | m_category | leave, or one function per long case (low value) |
| DialogBox_ItemCreator::draw_configure_page | client/dialog_box_item_creator.cpp:479 | 43 | 7 | 9 (case dropdown_id::prefix_value) | m_open_dropdown | leave, or one function per long case (low value) |
| CombatManager::effect_damage_spot | server/combat_manager.cpp:486 | 43 | 5 | 10 (case 4) | attr | leave, or one function per long case (low value) |
| CombatManager::effect_damage_spot_damage_move | server/combat_manager.cpp:945 | 43 | 5 | 10 (case 4) | attr | leave, or one function per long case (low value) |
| MagicManager::player_magic_protect | server/magic_manager.cpp:2076 | 43 | 2 | 21 (case hb::shared::owner_class::) | c.owner_type | leave, or one function per long case (low value) |
| WarManager::meteor_strike_msg_handler | server/war_manager.cpp:691 | 43 | 2 | 21 (case 1) | attacker_side | handler table id -> function, one named function per case in the subsystem files (d-090), cases over 15 lines first |
| DialogBox_NpcActionQuery::on_click | client/dialog_box_npc_action_query.cpp:375 | 42 | 5 | 8 (case 69) | m_action_type | leave, or one function per long case (low value) |
| CGame::on_event | client/game.cpp:439 | 42 | 4 | 27 (case hb::shared::render::event) | e.id | leave, or one function per long case (low value) |
| CGame::civil_right_admission_handler | client/game.cpp:3277 | 42 | 2 | 36 (case 1) | result | handler table id -> function, one named function per case in the subsystem files (d-090), cases over 15 lines first |
| CEntityManager::npc_behavior_stop | server/entity_manager.cpp:1626 | 42 | 6 | 11 (case 39) | m_npc_list[npc_h]->m_type | one named function per case of 15+ lines, short cases stay as table rows or inline |
| journal_channel_name | client/agent_journal.h:88 | 41 | 19 | 2 (default) | channel | leave, or one function per long case (low value) |
| CMapData::set_dynamic_object | client/map_data.cpp:2082 | 41 | 5 | 16 (case 0) | type | leave, or one function per long case (low value) |
| CGame::party_operation_result_create | server/game.cpp:11467 | 41 | 2 | 29 (case 1) | result | leave, or one function per long case (low value) |
| HandleParty | client/network_messages_party.cpp:26 | 40 | 4 | 22 (case party_event::create_resul) | pkt->event | leave, or one function per long case (low value) |

