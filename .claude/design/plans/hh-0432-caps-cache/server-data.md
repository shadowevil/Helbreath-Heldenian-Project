# Server data to cache (verdict 1)

*Assessed 2026-11-30, HEAD b2ad1acd, read only. Tags V/D/U and path prefixes: see the index.*

## Contents

- Config keys already sent (S1-S9)
- Costs and requirements (S10-S23)
- Formulas and combat data (S24-S31)
- Timings, levels, texts (S32-S39)
- Rows where the server does not re-check

**Columns.** "Source": config = server.json key; const = server constant; table = world.db. "Op/live": can the operator change it, and does it change on a running server. "Re-check": does the server test it itself. Target: L = limits cache, F = Balance formula, R = recipes cache.

## Config keys already sent (S1-S9)

Sent by three writers today: s/login_server.cpp:942-957, s/init_data.cpp:162-164, s/server_config.cpp:830-852; the key table is s/server_config.cpp:131-144.

| Id | Value (default, range) | Client | Server | Op/live | When sides differ | Re-check | To |
|---|---|---|---|---|---|---|---|
| S1 | max_level (180, to 998) | default c/game.cpp:85; use c/dialog_box_tester_menu.cpp:281 | config :135 | yes/yes | tester menu only | yes | L |
| S2 | max_stat_value (200, to 32767) | c/dialog_box_level_up_setting.cpp:69-84,116-118; start 0 c/game.cpp:84 | config :136, but level-up tests CharPointLimit 1000 (s/player_progression.cpp:209-224) and majestic 150-155; clamped on load (s/player_persistence.cpp:478) and on a lowering reload | yes/yes | a modified client exceeds the cap until relog; above 1000 the server refuses what the client offers. V | **no** | L |
| S3 | base_stat_value (10, 1..1000) | c/game.h:376; int8 casts c/screen_create_new_character.cpp:156-161,212-213,287-289 | config :131; check s/login_server.cpp:389-405 through char, wire uint8 | yes/yes | base + creation max above 127 makes creation impossible. D | yes | L |
| S4 | max_creation_stat_value (4, 0..1000) | c/game.h:377 | config :132 | yes/yes | as S3 | yes | L |
| S5 | creation_stat_points (10, 0..1000) | c/game.h:378, captured at open c/screen_create_new_character.cpp:143,163 | config :133 | yes/yes | stale pool: server answers invalid_stats | yes | L |
| S6 | levelup_stat_gain (3, **0**..100) | POINTS_PER_MAJESTIC 3, c/dialog_box_change_stats_majestic.cpp:15; not sent | config :134; `% TotalLevelUpPoint` (3) s/player_progression.cpp:123, price `/ m_levelup_stat_gain` :129 | yes/yes | gain 4 prices 3 points at 0 majestics. Gain 0 divides by zero at :129 (reached by a player with majestic points sending a valid reduction of a multiple of 3; the only tests before it are :101-127). No relation check guards it (s/server_config.cpp:248-254). V, not run | wrong | L |
| S7 | max_bank_items (200, 1..1000; HH-0390: 120, to 2000) | off by one: c/dialog_box_bank.cpp:320, c/dialog_box_npc_action_query.cpp:358, c/screen_on_game.cpp:407; default 200 c/game.cpp:86; scroll literal MaxBankItems - 12, c/network_messages_bank.cpp:38 | s/item_manager.cpp:1638,2353 test MaxBankItems only | yes/yes | modified client fills to the bound. Overlap HH-0390 (tree adds the check; s/game_boot.cpp default still 200) | **no** at HEAD | L |
| S8 | attribute multipliers | fallback tables c/game.cpp:92-100 | attribute types cache | yes/yes | wrong item values until the cache loads | yes | delete fallbacks |
| S9 | max_construction_points (30000, to 1e8), max_war_contribution (200000, to 2e9) | reads int16 (d/packet/packet_notify.h:116-117) | int32; cast s/notify_sender.cpp:982-983 | yes/yes | contribution above 32767 wraps at the default config; construction wraps if raised. D | yes | widen the fields; L only if shown |

## Costs and requirements (S10-S23)

Source is a server constant, not changeable by the operator and not live, unless stated.

| Id | Value | Client | Server | When sides differ | Re-check | To |
|---|---|---|---|---|---|---|
| S10 | Hero items EK/contribution: cape 300/0, helm 150/20, cap 100/20, armour 300/30, robe 200/20, hauberk 100/10, leggings 150/15 | c/dialog_box_city_hall_menu.cpp:224-290; gates :73 and :443; text c/lan_eng.h:799-805 | s/item_manager.cpp:3585,3597-3603 | gate :73 wants contribution 10, though the cape costs 0; :443 tests only EK 100 | yes | L rows |
| S11 | Commander unit costs: 43 1000, 44 2000, 45 3000, 46 2000, 47 3000, 51 1500 | drawn c/dialog_box_commander.cpp:164-248, clicked :549-650; text c/lan_eng.h:1523-1541 | s/game.cpp:415-420 (tree: s/game_boot.cpp), used s/war_manager.cpp:1054,1150 | **Catapult drawn at 5000 (:191,:248), clicked at 1500 (:591,:650)**. V | yes | L rows |
| S12 | Heldenian summon costs 2000/3000/1500/3000/4000/3000 | c/dialog_box_command_hall_menu.cpp:84-124,232-257 | none found | dead UI: clicks send nothing. d-072: units 82-89 stay unsummonable | n/a | remove the literals, no cache row until a cost is ruled |
| S13 | Summon points: CHR x 300, cap | text 12000, c/dialog_box_command_hall_menu.cpp:134 | config max_summon_points 30000 at s/init_data.cpp:408 and s/teleport_handler.cpp:497; hard 12000 at s/war_manager.cpp:1228 | the server contradicts itself. V | yes | L, one value |
| S14 | Occupy flag EK 3 | c/dialog_box_command_hall_menu.cpp:265 | s/war_manager.cpp:1899 | wrong button state | yes | L |
| S15 | Tutelary angel 5 majestic | c/dialog_box_command_hall_menu.cpp:154-166 (> 4), 274-310 (>= 5) | s/item_manager.cpp:6438 | same today, three spellings | yes | L |
| S16 | Majestic upgrade cost v(v+6)/8+2 | c/dialog_box_item_upgrade.cpp:66 | s/item_manager.cpp:5534,5882 | wrong price shown | yes | F |
| S17 | Angelic table 10,11,13,16,20,25,31,38,46,55 and max +10 | c/dialog_box_item_upgrade.cpp:78-87 | s/item_manager.cpp:5469-5478 | wrong price shown | yes | L list |
| S18 | Hero cape upgrade 50 contribution, 50 EK | none | s/item_manager.cpp:6070-6077 | client offers it without the points | yes | L |
| S19 | Necklace contribution 10 | c/dialog_box_manufacture.cpp:681-731; predicted subtraction c/crafting_manager.cpp:18 | s/crafting_manager.cpp:310,375,460 | client's shown contribution drifts | yes | L |
| S20 | Shop price, (CHR-10)/4 percent | c/dialog_box_shop.cpp:112-122,133-143; `m_discount` from the wire, always sent 0 | s/item_manager.cpp:1016-1026 | floors differ by 2; CHR below 10 raises only the client's price; the client rounds the discount per unit and the server on the total, so a multiple purchase can differ at any CHR (D); the floor is reached only at CHR about 210 or more, so when max_stat_value is raised (D) or by bonus stats (U) | yes | F |
| S21 | Pack slots offered when buying: 50, and max count 9999 | c/dialog_box_shop.cpp:385,451,517; c/dialog_box_bank.cpp:226 | MaxItems 50; purchase count 1..MaxItems (s/item_manager.cpp:974) | the selector lets a stackable reach 9999 (:385), then Buy refuses any count above the free slots (:517) and the server any above 50: offered but not buyable. V | yes | no cache; fix the selector, 50 uses B8 |
| S22 | Weapon mastery 100 for a super attack | c/combat_system.cpp:43-102, c/action/intent_resolver.cpp:189, c/hud_panel.cpp:248 | s/combat_manager.cpp:1721 | wrong control state | yes | L |
| S23 | Manufacture/alchemy skill unlocks (mastery 0 refusals) | c/dialog_box_inventory.cpp:196,406,416 | skill checks in handlers | rule, not a number | U | stays; no row in the cache |

## Formulas and combat data (S24-S31)

Source is a server constant or code formula: the operator cannot change it, not live. Exceptions: S31 world.db table, operator-editable, not live (no reload target); S29 a shared header compiled into both sides.

| Id | Value | Client | Server | When sides differ | Re-check | To |
|---|---|---|---|---|---|---|
| S24 | Mana cost: x1.4 safe mode, save cap 80 | c/magic_casting_system.cpp:72-75, blocks the cast at :107 | s/magic_manager.cpp:598-604; cap s/item_manager.cpp:3197,3223 | client has no fight-zone test: shows and refuses the dearer cost there. V. Rounding of 140/100 against +1/2-1/10 may differ by 1. D | yes | F (fight zone becomes an input the client must be told) |
| S25 | Cast chance tables, INT and weather divisors | c/dialog_box_magic.cpp:151-209 | s/magic_manager.cpp:49-50,549-591 | display only; client adds SP and caps 100 | yes | F + L lists |
| S26 | Reach: long sword super 3, storm 5 crit and 3 normal, fencing 4, axe/hammer/wand 2 | c/action/intent_resolver.cpp:36-63 | s/combat_manager.cpp:1799-1823 | **storm blade normal: client 3, server 4**: the client names it type 5 (c/action/intent_resolver.h:39), the server's type 5 reaches 4 (:1810 with case 5). V. Type 22 (fencing super) is 4 on both | yes | L rows by attack type |
| S27 | Large-target owner types (reach 2) | c/action/intent_resolver.cpp:28-31 | `is_large_target` | melee refused on a new large NPC | yes | NPC config flag (HH-0435) |
| S28 | Equip weight rule (STR + angelic) x 1000 | c/inventory_manager.cpp:206-208 divides first; shop compares without angelic (c/dialog_box_shop.cpp:242,256,338) | s/item_manager.cpp:682,915 | client allows up to 999 units over. V | yes | fix: one shared function; number is L |
| S29 | Weight and swing balance: swing_str_divisor 13, weight_units_per_stone 1000, equip_str_threshold 11000 | d/game/balance_constants.h (tooltips c/screen_on_game.cpp:972-977) | same header | same build, so equal; not live | yes | L; timing parts need the action rule (B15) |
| S30 | Party size 9 | d/ MaxPartyMembers; c/dialog_box_party.cpp:140,398 | s/party_manager.h:11 MaxPartyMember 100, add_member s/party_manager.cpp:96; m_party_info has 9 slots | 10th member gets no slot and no share. Overlap HH-0429, files dirty | **no** | L, bounded by B12 |
| S31 | Manufacture recipes | staged contents/bitemcfg.txt read at c/build_item_manager.cpp:33; generator sources/build_tools/gen_client_recipes.py is run by hand ("Not wired into the build or deploy") | world.db builditem_configs, s/db/world_loaders.cpp:804; no reload target | client lists stale recipes | yes (skill, s/item_manager.cpp:4195) | R (HH-0435) |

## Timings, levels, texts (S32-S39)

Source is a server constant: the operator cannot change it, not live. Exceptions: in S36 the dungeon level range is in the world.db maps table, and S38 is map data; both operator-editable, neither live (maps have no reload).

| Id | Value | Client | Server | When sides differ | Re-check | To |
|---|---|---|---|---|---|---|
| S32 | Item use gap: 110 ms over 100 ms (d-076) | c/screen_on_game.h:126 | s/item_manager.cpp:1849 | raising the server's drops uses | yes | L; client adds its own margin |
| S33 | Recall lock after damage 10000 ms | c/dialog_box_inventory.cpp:306; text c/lan_eng.h:434 | s/item_manager.cpp:2049 | false refusal or a dropped use | yes | L |
| S34 | Special ability cooldown 1200 s | c/network_messages_skills.cpp:442; text c/lan_eng.h:337 | s/client.h:33 | wrong countdown | yes | L |
| S35 | Change play mode level 100 | c/dialog_box_city_hall_menu.cpp:102 (below 100) and :462 (above 100) | s/player_modes.cpp:59 (below 100) | level 100 exactly: client's two tests differ | yes | L |
| S36 | Traveler level 19/20; beginner dungeon 30-80; character delete level 50 | texts c/lan_eng.h:369,1497,258-259 | s/player_progression.cpp:51,280, s/connection_monitor.cpp:235; maps table; none found | stale text | U for the last two | L and templated text |
| S37 | Chat channel level and SP | help text only | s/chat_handler.cpp:81-135 | stale text | yes | L when the text is templated |
| S38 | Crusade map 524 x 524, clamp 30 | c/dialog_box_commander.cpp:338,422-425,493-503; constructor.cpp:178-179,248-251; soldier.cpp:127-128,185-188 | map size | marks misplaced if middleland changes | U | map config (HH-0435) |
| S39 | Help values: bank 120, slots 50, CHR, 700 skill total, 300 cape; guild 300 exp / 1500 gold / 50 tickets | staged contents10.txt, 902, 905, 907, 912; c/lan_eng.h:884-892 | s/game.h:76 MaxSkillPoints 700 etc. | stale text; guild values wait for d-071 | n/a | template from L, else reword |

## Rows where the server does not re-check

The claim "a tampered cache is harmless" holds only after these close. They overlap HH-0433 and are reported, not inventoried further.

| Row | Hole |
|---|---|
| S2 | stat cap not enforced on level-up |
| S6 | majestic price and test use different numbers; gain 0 crashes |
| S7 | bank cap (HH-0390 in the tree) |
| S30 | party bound 100 against 9 |
| S36 (delete level, dungeon), S38 | not established (U) |

Client-chosen ids corrected by the server (hero items 400-426, c/dialog_box_city_hall_menu.cpp:567-646), and id lists (stones 656/657, slates 868-871, anvil 236, bowl 227, vessel 1107, NPC types, 79 hard-coded maps c/map_names.cpp:34) are base data: HH-0435.
