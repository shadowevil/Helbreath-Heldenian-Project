# HH-0267 client-authority audit

Researcher, read-only, 2026-11-28. Question: which gameplay decisions does the client make that the server trusts, under-checks or never checks, and which are duplicated on both sides.

Paths are relative to `sources/`. Tags: **verified** = both sides read; **plausible** = one side read. 2.20 = local copy `.claude/scratch/researcher/hh0260/gs_Game.cpp`. Nothing was run; no exploit was live-tested.

**Protocol cost:** unless a row says otherwise, the fix is server-only and needs no `protocol_version` bump. The honest client already sends what the server needs.

## Counts

- By risk: critical 3, high 12, medium 9, low 11 (35 findings). There are also 4 drift items and 7 incidental server faults, listed unrated at the end.
- By area: combat 5, magic 2, movement/teleport 2, items/shop 4, bank/trade 5, gathering/placement 4, social/chat 3, events/rewards 6, stats/skills 1, client-only gates 2, tester 1.

## Tester menu (all builds)

| # | Finding | Client site | Server site | Risk | Proposed move / cost | Tag |
|---|---|---|---|---|---|---|
| C4 | `CommonType::TesterAction`, `TesterCreateItem` and `TesterMapList` run with **no permission check**. The code comment says the menu is "available to all players". It can reset stats, add 100 contribution, majestics or EK, add 1m gold, max all skills, set any level, teleport to any map, and create any item with chosen attributes. `TESTER_ONLY` is defined for Debug and Release in both vcxproj files and both CMakeLists; no build script undefines it. | `dialog_box_tester_menu.*`, `dialog_box_item_creator.*` (`TESTER_ONLY`) | `server/game.cpp:5734-6100`; `server/Server.vcxproj:68,116`; `server/CMakeLists.txt:174` | critical on any shared server (an exploit for every player) | Gate the block on `m_admin_level` (or GM mode), or compile it out of Release/PROD. This may be deliberate test tooling, so it is the user to decide. Server-only. | verified |

## Combat

| # | Finding | Client site | Server site | Risk | Proposed move / cost | Tag |
|---|---|---|---|---|---|---|
| C1 | **The dash swing trusts the client attack type.** For AttackMove, `land_dash_swing` passes `request.type` (the client `attack_type`, request shape `attack`) straight to `client_motion_attack_handler`, with no `check_attack_type` and no `spend_super_attack` (the row has `before` = nullptr). A modified client gets: (a) crit damage on every dash while `m_super_attack_left > 0`, with the count never spent and no mastery needed; (b) type 2 (bow) with any weapon, which skips every range test (`game.cpp:4981` excludes type 2), so a dash swing hits any tile on the map. 2.20 forced `wType = 1` on a dash (gs_Game.cpp:1077). | `client/game.cpp:5854` (execute_dash sends `action_type`) | `server/action/action_handlers.cpp:105-113,155`; `shared/game/action/action_def.h:158` | critical | Run `check_attack_type` and spend the super attack in the dash path, or force type 1 as 2.20 did (the user should decide whether 3.82 dash crits stay). Server-only. | verified |
| C2 | **No melee range limit against a targeted NPC.** When `target_object_id` names the NPC standing on `dX,dY` (`var_AC`), the range test is replaced by `check_fly_space_available(sX,(char)sY,...)`. That function tests the **attacker own tile** (`m_tile + sX + sY*size`), which the attacker always occupies, so in practice it returns 0 and the type is never zeroed (for y >= 256 the `char` wrap probes an unrelated tile). A normal swing then hits any NPC on the map: mobs, crusade structures, Heldenian towers, gates. 2.20 always applied the range test (gs_Game.cpp:11375). The honest client depends on this hole to hit large mobs from 2 tiles (see D1). | `client/game.cpp:5803-5808` (sends `target_id`); `client/action/intent_resolver.cpp:30-33` | `server/game.cpp:4941-4960,4982-5002`; `server/map.cpp:205-218` | critical | Range-check every swing on the server, using a shared reach table (weapon, crit type, large-target 2-tile rule). Server-only. | verified |
| H1 | **Unlisted attack types pass unchecked.** `check_attack_type` handles only 2 and 20-27. Type 30 (StormBlade crit) gets a 5-tile reach with any weapon (`game.cpp:5007`), and crit damage whenever `m_super_attack_left > 0` (`combat_manager.cpp:2402,2834`), with no mastery test. Types 28, 29 and 31+ also count as crits (reach 1). Types 20-24, 26 and 27 check mastery but **not the equipped weapon**: a fencing-100 player sends 22 for a 4-tile crit with any weapon. | `client/combat_system.cpp:36-79` (type chosen by the client) | `server/combat_manager.cpp:1748-1802`; `server/game.cpp:5004-5017` | high | The server derives the type from its own weapon class and mastery; the client sends only "crit wanted". Rejecting unknown types is server-only. Changing what the field means needs a protocol bump (`client/combat_system.cpp`, `server/combat_manager.cpp`, `shared/packet` motion attack). | verified |
| H7 | **Paralysis (HoldObject) blocks only movement on the server.** The client refuses attack and dash while `m_paralyze` is set; the server blocks only moves. A held player with a modified client can still melee and dash-swing. The client allows casting while held, so casting is not a client-only gate. | `client/game.cpp:5707,5828` | `server/game.cpp:1338` (move only); `server/game.cpp:4908-4965` and `server/magic_manager.cpp:458-552` (no HoldObject test); `server/action/action_pipeline.cpp:157-191` (no state gate) | high | Add a HoldObject gate for Attack and AttackMove in the pipeline (a row gate). The user should confirm the intended rule: 2.20 also gated only moves (gs_Game.cpp:1218). Server-only. | verified |
| M1 | **Bow shots (types 2 and 25) have no range limit**, so any tile on the map can be hit. This is the same as 2.20. Limit it to the view rectangle (`MaxCastRangeX/Y`, as for spells). | `client/action/intent_resolver.cpp:36-37` | `server/game.cpp:4981,5013` | medium | Clamp to the view range. Server-only. | verified |

Confirmed server-side: the hit chance and damage dice (`server/combat_manager.cpp:2164-2210`), the target taken from the server map owner, the spell target clamped to the view (`server/magic_manager.cpp:404-405`), and mana, INT and mastery at release (`server/magic_manager.cpp:470-482,643-645`).

## Magic

| # | Finding | Client site | Server site | Risk | Proposed move / cost | Tag |
|---|---|---|---|---|---|---|
| H2 | **The spell release is not tied to a precast.** `CommonType::Magic` runs `player_magic_handler` without needing an accepted Magic motion first, or the same `magic_type` as that precast. `m_magic_pause_time` is cleared in `player_magic_admit` but never required. Damage interrupts a cast only while `m_magic_pause_time` is set. Skipping the precast therefore gives uninterruptible casts with no warning to others, one per second (the gate is 1000 ms since `m_recent_attack_time`). A modified client can also show one spell in the precast and release another. Mana, INT, mastery, hands and no-attack zones are checked on the server. | `client/game.cpp:5603-5607` (`send_cast_magic`, independent of the precast); the agent bridge sends a bare release (`client/agent_bridge.cpp:3603`) | `server/game.cpp:5708-5716`; `server/magic_manager.cpp:387-394,458-552`; `server/action/reactions.cpp:45-50`; `server/action/action_handlers.cpp:96-99` | high | Record the precast spell and time in `action_state`. The release must match it, arrive after the cast time, and come within a window. Server-only (the honest client already sends both). | verified |
| M2 | **Spells can be studied anywhere.** The wizard-tower test is commented out ("wizard remove"), a regression from 2.20 that may be deliberate. Gold, INT and gold_cost<0 are checked. | `client/dialog_box_magic_shop.cpp:168` | `server/magic_manager.cpp:2783-2784` | medium | Restore `m_is_inside_wizard_tower` (user decision). Server-only. | verified |

## Movement and teleport (pipeline hardening confirmed)

Confirmed from the code. `handle_motion` (`server/action/action_pipeline.cpp:157-235`) prices every row on the server clock, ignores the client `time_ms` (`server/game.cpp:1209`), and refuses `too_fast`. The move, attack, magic and get-item handlers return `bad_origin` when `x,y` differs from the server position. DamageMove needs a pending knockback (`server/action/action_handlers.cpp:26-42`). Run at 0 SP becomes a walk (`server/action/action_pipeline.cpp:161-164`). Items still open are C1 and H7 above; neither is in the pipeline itself.

| # | Finding | Client site | Server site | Risk | Proposed move / cost | Tag |
|---|---|---|---|---|---|---|
| H9 | **`RequestCityHallTeleport` (0x0EA03202) still has a live handler but no client sender.** A crafted packet teleports a citizen to `dglv2` from **anywhere**, with no city-hall map, NPC, cost or combat test. `request_teleport_handler` case 2 does honour the crusade locked map, and its killed, waiting and apocalypse-recall tests apply (read 8036-8340). That makes it a free escape from PvP. | none (grep of `client/` finds no sender) | `server/game.cpp:5354-5361`; `server/server_messages.h:50` | high | Delete the case, or require the cityhall map and the NPC. Server-only. | verified |
| L11 | **Map level limits live only in `request_teleport_auth_handler`** and a periodic recall sweep. `request_teleport_handler` (the real move) does not check them, so a client that skips Auth stays on a restricted map until the next sweep. The teleport rules are also duplicated in the two handlers (D3). | `client/teleport_manager.cpp:51` | `server/game.cpp:8866-8883` vs `8036-8130`; sweep `3758-3776` | low | Move the limit tests into `request_teleport_handler` and make Auth call the same function. Server-only. | verified |

## Items and shop

| # | Finding | Client site | Server site | Risk | Proposed move / cost | Tag |
|---|---|---|---|---|---|---|
| C3 | **Any priced item can be bought, whatever the shop sells.** `request_purchase_item_handler` takes the client item id (v2) and sells it if `m_sell_price > 0`. It never consults `m_shop_data` / `m_npc_shop_mappings`, which the server already loads (`request_shop_contents_handler`). Measured from the seed SQL: the shops stock 184 item ids, and 18 priced items are stocked nowhere. Examples: Wizard Magic Staff (MS20) 6000, (MS10) 5500, Knight Full-Helm (M/W) 3500, Kite Shield, Saxon Axe +1, Smiths Anvil. Either shop stock can also be bought on any shop map. The only gate is being on a shop map (`m_is_processing_allowed`: gshop, bsmith, gldhall). | `client/dialog_box_shop.cpp:535-551` (sends `item_id` from the client shop list) | `server/item_manager.cpp:917-1063`; shop data `server/game.cpp:10318-10378` | high | Refuse an id that is not in the shop of the map or NPC. Track the open shop per client: set it on `MSGID_REQUEST_SHOP_CONTENTS`, check it on purchase. Server-only. | verified |
| H8 | **No potion or consumable rate limit.** The client allows one use in flight (an item lock plus `m_item_using_status`). The server applies every `ReqUseItem` at once, so a modified client can drink several HP/MP potions in one tick. Probably as in 2.20 (not checked). | `client/screen_on_game_hotkeys.cpp:333-352,366-385`; `client/dialog_box_inventory.cpp:300-308` | `server/item_manager.cpp:1874-2057` | high | Give consumables a server cooldown per effect type (or one at a time, released on the server reply). Server-only. | verified |
| M3 | **The purchase quantity loop has no bound.** `num` (v1) is any int. When the item does not fit or init fails, the loop keeps going, doing new/delete and sending `CannotCarryMoreItem` on every pass. When init fails (any in-range id with no config: `MaxItemTypes` is 5000 and about 545 ids are defined), the loop neither sends nor returns. One packet with a huge `num` therefore spins the game thread for up to 2^31 passes. The cannot-carry branch sends on every pass until the send queue fills. | `client/dialog_box_shop.cpp:547` | `server/item_manager.cpp:965-1062` | high | Clamp `num` (for example 1..50), and return on the first fail. Server-only. | verified |
| L9 | **`temp_price` is `uint16_t`**, so gold charged above 65535 would be truncated. Latent: no item is priced above 65535 today (measured; the maximum is 50000) and count is 1. | n/a | `server/item_manager.cpp:922,1025,1030` | low | Use `uint64_t`. Server-only. | verified |

Equip/unequip requirements (level, gender, weight, stat), drop amount and pickup position, sell and repair prices, and the sell/repair shop gate (`m_is_processing_allowed`) are all decided on the server (`server/item_manager.cpp:334-499,625-870,2579-3085`).

## Bank, give and exchange

| # | Finding | Client site | Server site | Risk | Proposed move / cost | Tag |
|---|---|---|---|---|---|---|
| H3 | **Exchange array overflow.** `set_exchange_item` refuses only `exchange_count > 4`, so a 5th item writes index [4] of the 4-element `m_exchange_item_id/index/amount` arrays. `id[4]` overwrites `m_exchange_item_index[0..1]` and `amount[4]` lands on `m_is_exchange_confirm`; where `index[4]` lands depends on padding (layout at `server/client.h:247-256`), and confirm then loops over 5 entries. It is memory corruption reachable from one crafted packet, and could be used to skew which slots are transferred. | set_exchange sender not opened | `server/item_manager.cpp:4045,4066-4071,4110-4157` | high | Make the test `>= 4`. Server-only. | plausible |
| H4 | **The offered item can be swapped during an exchange.** Confirm checks only that each offered slot still holds the same `m_id_num`. Drop, pickup and give never test `m_is_exchange_mode`. A trader can drop the attributed item shown to the partner and pick up a plain item of the same id into the freed slot before both confirm. | client UI presumably blocks this (not traced) | `server/item_manager.cpp:4110-4125`; drop `334-343`; pickup `431-441`; give `1065-1077` | high | While in exchange mode, lock the offered slots: refuse drop, give, use, sell, bank or equip of them, or cancel the exchange on any inventory change. Server-only. | plausible |
| H5 | **The bank works anywhere.** The warehouse tests are commented out ("wh remove") in retrieve and in both deposit paths, so items can come out of the bank mid-dungeon. This is a 2.20 regression (gs_Game.cpp:27633), possibly deliberate. | `client/dialog_box_bank.cpp:222` | `server/item_manager.cpp:1508-1509,1660,2449` | high | Restore `m_is_inside_warehouse` (user decision). Server-only. | verified |
| M6 | **Give has no range.** `dX,dY` can be any tile on the map, including the warehouse keeper (a deposit from a distance) and any player. | give sender not opened | `server/item_manager.cpp:1098,1129-1196,1209-1330` | medium | Require Chebyshev distance <= 1 (or 2) from the server position. Server-only. | plausible |
| L3 | **An exchange can start at any distance** (`dX,dY` is not range-checked). | not opened | `server/item_manager.cpp:3972` | low | Range-check it. Server-only. | plausible |

## Crafting, gathering and placement

Potion, crafting and manufacture recipes are matched on the server from the inventory slots sent, and the skill rolls are server dice (`server/crafting_manager.cpp:53-229,232+`; `server/item_manager.cpp:4397-4530`). Majestic and level-up stats are fully validated (`server/game.cpp:8696-8776,8895-8993`).

| # | Finding | Client site | Server site | Risk | Proposed move / cost | Tag |
|---|---|---|---|---|---|---|
| M7 | **Mining at range.** A swing at an empty tile calls `check_mining_action(dX,dY)` with no distance test (the axe and walking tests only). | `client/game.cpp:5803` | `server/game.cpp:5129`; `server/mining_manager.cpp:122-148` | medium | Require distance <= 1. Server-only. | verified |
| M8 | **Remote placement.** Occupy flags, construction kits and seed bags are placed at the client `dX,dY` with no distance test. Construction kits also accept a crafted duty 2 (see M10). | use-item senders | `server/item_manager.cpp:3626-3720,6327-6360`; `server/war_manager.cpp:491-510,1991-2015` | medium | Require distance <= 1 or 2. Server-only. | plausible |
| M9 | **Fishing at range.** A rod use accepts any water tile; fish engagement is measured from `dX,dY`, not from the player. | not opened | `server/item_manager.cpp:2399-2436,2524`; `server/fishing_manager.cpp:125-163` | medium | Require the water tile within N tiles of the player. Server-only. | plausible |
| L1 | **The client chooses when to pull the fish** (`ReqGetFishThisTime`). The chance and the outcome are server-side. This is design; there is nothing to move. | dialog_box_fishing | `server/fishing_manager.cpp:202-242` | low | None. | plausible |

## Social and chat

| # | Finding | Client site | Server site | Risk | Proposed move / cost | Tag |
|---|---|---|---|---|---|---|
| M4 | **Chat names can be spoofed.** The sender name must only *start with* the real name (`strnicmp` over the length of the real name). The packet is then relayed unchanged, and receivers display `pkt->name`. "Al" can therefore speak as "Alice" or "Al[GM]". `x,y` are also relayed as sent. | `client/game.cpp:2494-2526` | `server/game.cpp:4659-4662,4806-4870` | medium | Overwrite `name` (and `x,y`) with the server values before relaying. Server-only. | verified |
| M5 | **Chat rate is limited only on the client** (700 ms); the server has none (shout costs SP only). | `client/screen_on_game.cpp:487` | `server/game.cpp:4631-4880` | medium | Add a server token bucket per client. Server-only. | verified |
| L2 | **Party invites go by name, to anyone on the server, at any rate.** Popup spam is possible. | dialog_box_party | `server/game.cpp:10382-10441` | low | Rate-limit, and optionally require the same map. Server-only. | plausible |

Whisper and block lists are server-side (`is_blocked_by`). Chat commands are gated by `m_admin_level` and GM mode (`server/game_chat_command.cpp:76-90`). Guild chat is removed (send_mode 1 is dead).

## Events and rewards

| # | Finding | Client site | Server site | Risk | Proposed move / cost | Tag |
|---|---|---|---|---|---|---|
| M10 | **Crusade duty (known, HH-0264 / d-071, still open).** Any duty int is accepted at any time, with no crusade test and no guild-master test. Re-selecting duty 3 resets the construction points to 3000 for as long as `m_crusade_guid == 0`. Duty 2 unlocks construction kits (M8). Summons are now crusade-only (`war_manager.cpp:1001`). | `client/dialog_box_crusade_job.cpp:110` | `server/war_manager.cpp:370-382` | medium | At minimum: crusade mode only, duty in {1,2,3}, points granted once per crusade. The guild-master rule waits for the guild rebuild. Server-only. | verified |
| L4 | **Quest talk by NPC type id from anywhere.** `TalkToNpc` v1 is an NPC kind, not an instance, so quests can be accepted remotely. | dialog_box_npc_talk | `server/quest_manager.cpp:38-80`; `server/game.cpp:5611-5615` | low | Pass the NPC object id and range-check it. This needs a protocol bump (the `TalkToNpc` field meaning). | plausible |
| L5 | **Hero items:** no NPC or location test, and EK is deducted *before* the contribution test fails, so the EK is lost on refusal. Side and gender are corrected on the server. | `client/dialog_box_city_hall_menu.cpp:767` | `server/item_manager.cpp:3736-3800` | low | Check both costs before deducting anything; require cityhall. Server-only. | verified |
| L6 | **Angel pendants:** 5 majestics are deducted before the add, and are lost when the add fails. No NPC test. | not opened | `server/game.cpp:13047-13105` | low | Deduct after a successful add. Server-only. | plausible |
| L7 | **Citizenship (civil right)** is taken from the current map location name anywhere, not in the cityhall. | not opened | `server/game.cpp:9011-9030` | low | Require cityhall (2.20 had no test either). Server-only. | plausible |
| L10 | **Reward gold and occupy flags (EK >= 3) can be claimed anywhere.** The amounts are server-side. | not opened | `server/loot_manager.cpp:354-400`; `server/war_manager.cpp:1880-1958` | low | Require the NPC map. Server-only. | plausible |

Known, still open: the guild construct location is a stub (`server/war_manager.cpp:1133`; d-071, HH-0263).

## Stats and skills

| # | Finding | Client site | Server site | Risk | Proposed move / cost | Tag |
|---|---|---|---|---|---|---|
| L8 | **A failed `ReqUseSkill` roll has no cooldown**, so a client can resend at once to reroll (the only active skill effect is the Pretend corpse). Mastery gain is server-side. | not opened | `server/skill_manager.cpp:403-488` | low | Add a short server cooldown after a fail. Server-only. | plausible |

## Client-only gates (the server never enforces them)

| # | Finding | Client site | Server site | Risk | Proposed move / cost | Tag |
|---|---|---|---|---|---|---|
| H6 | **Recall and teleport scrolls in combat.** The client message says scrolls are blocked for 10 s after damage, but the check tests `ItemEffectType::ShowLocation` (the map, 10), not `Magic` (11; in the seed SQL the Recall Scroll, id 114, has effect type 11), so even the honest client does not apply it. The server has no damage timer at all. | `client/dialog_box_inventory.cpp:286-297`; text `client/lan_eng.h:440` | `server/item_manager.cpp:2099-2112` (`Magic` case 1 -> recall) | high | Keep a server `m_last_damaged_time`. Refuse `Magic` scrolls for 10 s after damage, and fix the client test to `Magic`. Server-only. | verified |
| H10 | **The logout countdown exists only on the client** (11 ticks, cancelled by attacking). Closing the socket removes the character at once, so a player can escape combat by disconnecting. | `client/dialog_box_sys_menu.cpp:245-252`; `client/game.cpp:5791-5795` | `server/game.cpp:3173-3200` (delete_client; the socket-close path to it not traced) | high | Keep a disconnected player in the world for N s after recent combat. Server-only. | plausible |

Also client-only, already listed above: paralysis (H7), potion lock (H8) and chat rate (M5).

## Duplicated logic that can drift (unrated)

- **D1. Swing reach table.** Client `client/action/intent_resolver.cpp:24-51` vs server `server/game.cpp:4981-5017`. StormBringer normal reach is 3 on the client and 4 on the server. The client lets any weapon hit Wyvern, FireWyvern, Abaddon or Gate from 2 tiles; the server has no such rule and only allows it through hole C2. Fix: one constexpr reach table in `shared/` used by both sides. Server use alone needs no bump.
- **D2. Attack type selection.** Client `client/combat_system.cpp:36-104` vs server `server/combat_manager.cpp:1748-1802`. See H1.
- **D3. Teleport rules.** `request_teleport_auth_handler` vs `request_teleport_handler` (`server/game.cpp:8778-8887` vs `8036+`). See L11.
- **D4. Sell price formula.** Copied twice on the server (`server/item_manager.cpp:2618-2746` vs `2787-2926`): the quote and the confirm can drift. Extract one function.

## Incidental server faults found on the way (memory safety, unrated)

- `give_item_handler`: `m_item_list[item_index]` is read before the bounds test (`server/item_manager.cpp:1075-1076`). (The item index travels in the packet dir field, `server/game.cpp:5690`; that is the wire convention, not a fault.)
- `get_hero_mantle_handler`: `m_item_config_list[item_id]` with a client int and no bounds test (`server/item_manager.cpp:3745`).
- `req_create_slate_handler`: a negative or out-of-range index is read before the test (`server/item_manager.cpp:5236`).
- `build_item_handler`: `> MaxItems` should be `>=`, so `item_count[50]` is written out of bounds (`server/item_manager.cpp:4452,4488`).
- `set_occupy_flag`: the tile is read before the bounds test (`server/war_manager.cpp:2005-2009`).
- `check_fly_space_available`: the `(char)sY` truncation, and it tests and *writes* the attacker tile, not the target tile (`server/map.cpp:205-217`; call `server/game.cpp:4999`).
- `player_magic_admit`: writes through `m_client_list[...]` before its null test (`server/magic_manager.cpp:389-391`).

## Not examined

- **Combat:** NPC-vs-player, `calculate_attack_effect` beyond the attacker and target stages, arrow consumption, and the no-attack-area tiles.
- **Items:** `request_item_upgrade_handler` after the routing, repair-all, `request_sell_item_list_handler`, `set_item_pos`, the lottery, and the dye items.
- **Events:** the Heldenian teleport follow-up message from the client (the list is server-built), apocalypse gates, `quest_accepted_handler` and quest completion, and `fightzone` tickets.
- **Client:** the release and give senders, the bank-open conditions, and the build-item and crafting client checks. All are marked plausible where they matter.
