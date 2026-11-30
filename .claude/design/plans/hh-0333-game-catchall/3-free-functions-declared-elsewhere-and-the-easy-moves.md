## 3. Free functions declared elsewhere, and the easy moves

Measured: one function in either game.cpp is a qualified free function declared in another header: `hb::client::journal_note_packet` (declared client/agent_journal.h:474 inside DEF_CLAUDE_TESTING, defined game.cpp 890-901). Its definition moves to agent_journal.cpp unchanged, no caller changes: the first move. Also `LoginClient::~LoginClient` (server) is declared in game.h with its type and moves with it. The anonymous-namespace helpers are not declared anywhere and follow their callers (section 8).

The larger easy set is functions that need no CGame data member and call no CGame member. Client:

Free functions with a qualified name defined in game.cpp (measured): journal_note_packet (887-901)

MOVE functions that touch no CGame data member and call no CGame member (measured by identifier match, so a local that shares a member name would hide a hit; strict, so a call to a CGame function that itself moves counts as a hit): 14 functions, 527 lines.

| function | lines | target | ext caller files (est) |
|---|---|---|---|
| get_hardcoded_map_index | 371 | map_names.h/.cpp (new) | 0 |
| map_data_fits | 28 | network_messages_map.cpp (existing) | 0 |
| CalcHumanEquipment | 28 | menu_character_draw.h/.cpp (new) | 0 |
| journal_reconcile | 17 | action/reconcile.cpp (existing) | 0 |
| play_bump_sound | 17 | action/reconcile.cpp (existing) | 0 |
| journal_note_packet | 15 | agent_journal.cpp (existing, declared agent_journal.h:474) | 1 |
| motion_reply_kind | 11 | action/reconcile.cpp (existing) | 0 |
| action_timing | 10 | action/reconcile.cpp (existing) | 0 |
| action_of | 7 | entity_updates.h/.cpp (new) | 0 |
| baked_button_of | 6 | panel_kit.cpp (existing) | 0 |
| handle_key_up | 5 | hotkey_manager.cpp (existing) | 3 |
| add_event_list | 4 | event_list_manager.cpp (existing) | 41 |
| check_local_chat_command | 4 | chat_command_manager.cpp (existing) | 0 |
| wants_run | 4 | action/intent_resolver.cpp (existing) | 0 |

Server:

Free functions with a qualified name defined in game.cpp (measured): ~LoginClient (9696-9700)

MOVE functions that touch no CGame data member and call no CGame member (measured by identifier match, so a local that shares a member name would hide a hit; strict, so a call to a CGame function that itself moves counts as a hit): 16 functions, 227 lines.

| function | lines | target | ext caller files (est) |
|---|---|---|---|
| claim_spell_release | 43 | client_common_handler.h/.cpp (new) | 0 |
| get_map_location_side | 31 | map.cpp (existing) | 0 |
| claim_teleport_approval | 28 | teleport_handler.h/.cpp (new) | 0 |
| restore_merien_upgrade_durability | 17 | player_persistence.h/.cpp (new) | 0 |
| restore_loaded_item_durability | 15 | player_persistence.h/.cpp (new) | 0 |
| allowed_before_init_data | 14 | login_server.cpp (existing) | 0 |
| item_instance_of | 12 | item_manager.cpp (existing, static member of CGame) | 1 |
| game_entry_hash_key | 11 | login_server.cpp (existing) | 0 |
| NormalizeItemName | 11 | item_manager.cpp (existing) | 1 |
| dice | 11 | random_util.h/.cpp (new) | 15 |
| lowercase_copy | 7 | login_server.cpp (existing) | 0 |
| digests_equal | 7 | login_server.cpp (existing) | 0 |
| within_view | 6 | packet_guard.h/.cpp (new) | 0 |
| hash_entry_password | 5 | login_server.cpp (existing) | 0 |
| ~LoginClient | 5 | login_server.cpp (existing, LoginClient type moves too) | 0 |
| entry_expired | 4 | login_server.cpp (existing) | 0 |

