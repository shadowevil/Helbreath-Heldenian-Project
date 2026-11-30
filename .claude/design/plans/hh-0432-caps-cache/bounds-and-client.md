# Bounds and client look (verdicts 2 and 3)

*Assessed 2026-11-30, HEAD b2ad1acd, read only. Neither kind goes in the cache.*

## Contents

- Verdict 2: real shared bounds (B1-B18)
- Verdict 3: client look or UI (C1-C15)
- Server-only rates: not sent

## Verdict 2: real shared bounds (B1-B18)

All are in d/net/net_constants.h unless stated. An operator cannot change them; a mismatch is a protocol mismatch. "Clean up" means a literal that should name the bound.

| Id | Bound | Value | Clean up |
|---|---|---|---|
| B1 | MsgBufferSize | 60000 | |
| B2 | ConfigPageSize | 7000 | |
| B3 | ItemNameLen | 42 | |
| B4 | Char/Account/Pass/Map name length | 11 | |
| B5 | NpcNameLen, EmailLen, MapDisplayNameLen | 21, 51, 31 | |
| B6 | MaxMagicType, MaxSkillType | 100, 60 | c/magic_casting_system.cpp:42,93; c/player.h:22-23; c/game_constants.h:15-16 unused copies; packet_notify.h:13-15 |
| B7 | MaxNpcConfigs | 200 | server MaxNpcTypes 200 |
| B8 | MaxItems (pack) | 50 | c/dialog_box_shop.cpp:451,517; c/dialog_box_bank.cpp:226 |
| B9 | MaxBankItems | 1000 (2000 in the HH-0390 tree) | bound of S7 |
| B10 | MaxBuildItems | 300 | |
| B11 | Item config count | 5000 | c/game.h:337, c/config_sync.cpp:143,277, c/item_name_formatter.cpp:20; server MaxItemTypes |
| B12 | MaxPartyMembers | 9 | bound of S30; c/dialog_box_party.cpp loop <= 9 |
| B13 | MaxCharactersPerAccount | 4 | literals in c/screen_select_character.cpp:146,187,195,245,414,532,602,622; server uses the name (s/login_server.cpp:422) |
| B14 | MaxCrusadeStructures, InventoryPos, view::* (cast range) | 300 and others | |
| B15 | Action timing table | d/game/action/action_def.h, action_timing.h | prediction contract with static_asserts; stays (user question Q4) |
| B16 | Exchange slots a side | 4 (s/client.h:240) | client literals in c/dialog_box_exchange.cpp; one shared constexpr |
| B17 | Credential rules | name 1-10, password 8-10 (d/game/credential_rules.h, d-093/d-094) | texts c/lan_eng.h:170,410,455 |
| B18 | Wire shapes: MAX_SHOP_ITEMS 200 (packet_shop.h:40), item enchant 4-bit fields, chat text 91 (s/chat_handler.cpp:44) | | client shop list is 140 (c/game_constants.h:13), shorter than the packet's 200; client ChatMsgMaxLen 64 (c/game.h:322) |

## Verdict 3: client look or UI (C1-C15)

| Id | Item | Where |
|---|---|---|
| C1 | Dialog sizes, rows, scroll steps | dialog_box_*.cpp |
| C2 | Sprite and effect counts | c/game_constants.h |
| C3 | Animation and weather speeds | c/ |
| C4 | Chat send pacing 700 ms | c/screen_on_game.cpp:488 |
| C5 | Held click 750 ms after a cast | c/player_controller.cpp:251 (server minimum 1000 ms between casts is its own) |
| C6 | Potion autorepeat 500 ms | c/screen_on_game_hotkeys.cpp:136 |
| C7 | Upgrade animation 4 s | c/dialog_box_item_upgrade.cpp:209 |
| C8 | Sell list 12 rows | c/game_constants.h:20 (no server limit of 12 found: U) |
| C9 | Hunger message thresholds 40/25/20/15/10 | c/network_messages_player.cpp:35-39 |
| C10 | Low HP warning 20 | c/network_messages_stats.cpp:53 |
| C11 | Commander status refresh 10 s | c/dialog_box_constructor.cpp:33, c/dialog_box_soldier.cpp:32 |
| C12 | Guide map docking, 30 s event blink, place name rectangles | c/dialog_box_guide_map.cpp:57-157 |
| C13 | Spell area overlay shapes | c/spell_aoe.cpp (debug overlay) |
| C14 | Tester menu and item creator ranges | c/dialog_box_tester_menu.cpp:275, c/dialog_box_item_creator.cpp:245 (GM tools) |
| C15 | Creation appearance ranges (hair, skin, colour, underwear, gender) | c/screen_create_new_character.cpp; no range check found in s/login_server.cpp:373-412 (U: HH-0433) |

## Server-only rates: not sent

Regeneration, poison and hunger timers, hit ratios, drop and slate rates, grand magic cost, raid schedule, reputation limits, price cap 1000000 (s/item_manager.cpp:2614,2628,2777,2796), teleport costs (sent per request), shop stock (sent per request). The client computes nothing from them, so no cache.
