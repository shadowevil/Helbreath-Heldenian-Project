## 1. Totals

### Client

Snapshot (measured): client/game.cpp sha256[:12] e671ee341b0e, mtime 2026-11-29 19:40:21, 6647 lines; game.h 615 lines.
Function lines (measured, span extended over `///` docs): 6269 in 144 functions; non-function lines 378 (includes, using, anonymous-namespace tables, dead commented code 0, blanks).
Verdict by lines (measured spans, classification mine): KEEP 574, MOVE 5017, NEEDS RULING 678.

| subsystem | functions | lines | keep | move | ruling |
|---|---|---|---|---|---|
| player_commands | 8 | 654 | 0 | 654 | 0 |
| motion | 13 | 578 | 0 | 578 | 0 |
| app | 18 | 574 | 574 | 0 | 0 |
| crusade | 6 | 439 | 0 | 439 | 0 |
| map_names | 3 | 422 | 0 | 422 | 0 |
| items | 7 | 383 | 0 | 383 | 0 |
| net_handlers_map | 4 | 360 | 0 | 360 | 0 |
| entity_updates | 10 | 356 | 0 | 356 | 0 |
| net_dispatch | 1 | 316 | 0 | 0 | 316 |
| config_sync | 7 | 236 | 0 | 236 | 0 |
| net_handlers_quest | 1 | 161 | 0 | 161 | 0 |
| menu_char | 2 | 153 | 0 | 153 | 0 |
| chat | 4 | 144 | 0 | 144 | 0 |
| magic | 4 | 138 | 0 | 138 | 0 |
| sprite_residency | 3 | 134 | 0 | 134 | 0 |
| game_mode | 1 | 116 | 0 | 0 | 116 |
| net_transport | 7 | 108 | 0 | 0 | 108 |
| login | 4 | 98 | 0 | 98 | 0 |
| net_handlers_player | 2 | 86 | 0 | 86 | 0 |
| text_content | 3 | 81 | 0 | 81 | 0 |
| skills | 2 | 68 | 0 | 68 | 0 |
| ui_kit | 6 | 66 | 0 | 47 | 19 |
| aura | 3 | 63 | 0 | 63 | 0 |
| npc_config | 3 | 59 | 0 | 59 | 0 |
| window | 1 | 57 | 0 | 0 | 57 |
| net_handlers_system | 2 | 53 | 0 | 53 | 0 |
| audio | 1 | 53 | 0 | 53 | 0 |
| screenshot | 2 | 52 | 0 | 52 | 0 |
| cursor | 1 | 46 | 0 | 46 | 0 |
| settings | 2 | 45 | 0 | 0 | 45 |
| net_handlers_events | 1 | 34 | 0 | 34 | 0 |
| inventory | 2 | 34 | 0 | 34 | 0 |
| text_util | 1 | 17 | 0 | 0 | 17 |
| hotkeys | 2 | 17 | 0 | 17 | 0 |
| journal | 1 | 15 | 0 | 15 | 0 |
| camera | 1 | 14 | 0 | 14 | 0 |
| teleport | 1 | 14 | 0 | 14 | 0 |
| net_handlers_combat | 1 | 10 | 0 | 10 | 0 |
| top_msg | 1 | 7 | 0 | 7 | 0 |
| event_list | 1 | 4 | 0 | 4 | 0 |
| player_stats | 1 | 4 | 0 | 4 | 0 |

### Server

Snapshot (measured): server/game.cpp sha256[:12] 3360f5749fc6, mtime 2026-11-29 19:37:16, 12933 lines; game.h 862 lines.
Function lines (measured, span extended over `///` docs): 12172 in 188 functions; non-function lines 761 (includes, using, anonymous-namespace tables, dead commented code 320, blanks).
Verdict by lines (measured spans, classification mine): KEEP 536, MOVE 8709, NEEDS RULING 2927.

| subsystem | functions | lines | keep | move | ruling |
|---|---|---|---|---|---|
| notify | 7 | 1224 | 0 | 87 | 1137 |
| core | 8 | 971 | 470 | 0 | 501 |
| config_distribution | 12 | 806 | 0 | 806 | 0 |
| client_common | 2 | 744 | 0 | 43 | 701 |
| player_persistence | 7 | 666 | 0 | 666 | 0 |
| teleport | 3 | 632 | 0 | 632 | 0 |
| party | 13 | 620 | 0 | 620 | 0 |
| client_motion | 4 | 492 | 0 | 492 | 0 |
| login | 16 | 467 | 0 | 467 | 0 |
| player_stats | 8 | 444 | 0 | 444 | 0 |
| init_data | 1 | 436 | 0 | 436 | 0 |
| progression | 10 | 424 | 0 | 424 | 0 |
| map_data_compose | 5 | 418 | 0 | 418 | 0 |
| connection_monitor | 2 | 393 | 0 | 393 | 0 |
| server_config | 9 | 387 | 0 | 271 | 116 |
| npc | 8 | 349 | 0 | 349 | 0 |
| player_session | 5 | 338 | 0 | 140 | 198 |
| map | 10 | 274 | 0 | 274 | 0 |
| msg_dispatch | 3 | 266 | 0 | 0 | 266 |
| chat | 2 | 264 | 0 | 264 | 0 |
| event_broadcast | 8 | 218 | 0 | 218 | 0 |
| special_event | 4 | 179 | 0 | 179 | 0 |
| admin | 8 | 166 | 0 | 166 | 0 |
| force_recall | 3 | 150 | 0 | 150 | 0 |
| items_special | 2 | 135 | 0 | 135 | 0 |
| player_modes | 5 | 130 | 0 | 130 | 0 |
| notice | 3 | 130 | 0 | 130 | 0 |
| config_reload | 7 | 116 | 0 | 116 | 0 |
| packet_guard | 5 | 102 | 0 | 102 | 0 |
| init | 1 | 66 | 66 | 0 | 0 |
| world_clock | 2 | 63 | 0 | 63 | 0 |
| shop | 1 | 60 | 0 | 60 | 0 |
| items | 2 | 23 | 0 | 23 | 0 |
| util | 1 | 11 | 0 | 11 | 0 |
| text_util | 1 | 8 | 0 | 0 | 8 |

Header reconciliation (measured by name): client game.h declares `~CGame` (defined `= default`, one line, line 238), inline `ensure_*_configs_loaded`, `game_link`, `login_link`, `get_active_screen_as`, `send_motion` overload and the `set_pending_login_packet` and `send_game_packet` templates, none of which is in the function table. Server game.h declares `request_enchant_upgrade_handler` and `get_required_level_for_upgrade`, defined nowhere (dead declarations, delete). No CGame function is defined in another .cpp except `ItemManager` using `CGame::item_instance_of` (server/item_manager.cpp, 4 uses).

Server game.cpp dead code (measured): 320 lines of commented-out function bodies in 8 blocks (lines 11170-11175, 11177-11182, 11307-11325, 11872-11941, 11994-12084, 12309-12403, 12405-12425, 12427-12438), list for deletion, not for moving.

Types and free templates in the headers that travel with a wave: client `item_draw_ref` (items), `entity_event`, `entity_test_hooks`, `motion_payload` (entity_updates, motion), `NpcConfig` (npc_config), `ConfigRetryLevel` (config_sync), `char_creation_data` (login session), `OverlayType`; server `LoginClient` (login), `pending_game_entry` (game_entry), `DropEntry`/`DropTable`/`ShopData`/`NpcShopMapping` (config distribution, shop), `AdminEntry`/`CommandPermission` (admin), `summon_threshold_entry`, and the free templates `In`, `NotIn`, `push`, `pop` (each includes game.h, `push`/`pop` use C string calls against d-089: move to a packet_buffer.h and modernize).

