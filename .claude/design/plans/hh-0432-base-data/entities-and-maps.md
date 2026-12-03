# Players, NPCs and maps

*Assessed 2026-11-30, HEAD b2ad1acd. Sizes are packed struct sizes; "after" is derived.*

## Contents

- Player body
- NPC body and owner names
- Init data and character contents
- Map names
- Teleports
- Struct lines

## Player body

Sent per player per viewer on appear, state change and outer-ring move, so this is the largest recurring saving.

| Struct | Today | After |
|---|---|---|
| PlayerAppearance (d/entity/appearance.h) | 52 | 32 |
| PlayerStatus | 28 | 27 |
| EntityPlayerBody | 94 | 73 |
| PacketMapDataObjectPlayer | 96 | 75 |
| LogCharacterEntry (character list) | 84 | 64 |

| Field | Bytes | Verdict | Reader |
|---|---|---|---|
| 8 x item_id | 16 | dynamic id | aura set check c/aura_renderer.cpp:57; "is equipped" test |
| 8 x display_id | 16 | base: item cache `displayId`. Filled s/map_data_compose.cpp:26-79, s/login_server.cpp:300-343 | c/equipment_indices.cpp:23-45, c/menu_character_draw.cpp:37-44 |
| is_skirt | 1 | base: pants `isSkirt` | same two |
| hide_armor | 1 | base: body armor's `hideArmor` (set s/item_manager.cpp:830-833, body slot only) | same two |
| 8 x colour | 8 | dynamic, per instance | draw code |
| hair, underwear, skin, walking, effect | 6 | dynamic | draw code |
| weapon_glare, shield_glare | 2 | base: from the item's special effect (s/item_manager.cpp:856-879), but the GM shield and DK override make it mixed: keep | c/render_helpers.cpp |
| sub_type, special_frame | 2 | dead for players; NPC bodies have their own | NPC only |
| PlayerStatus.reserved_slot | 1 | dead | none |

20 B from the appearance and 1 B from the status give 21 B. The client struct keeps the removed values as fields resolved once from the cache when a packet is applied, so draw code does not look up per frame. They must be **resolved again after an item reload** (equipped-and-colours).

Hard-coded ids on the client: `dk_glare` 745 and 746 (c/screen_on_game_draw_objects.cpp:1018). Should be a glare value in the item cache.

## NPC body and owner names

| Field or packet | Today | After | Note |
|---|---|---|---|
| EntityCreatureBody | 23 | 18 | name[5] is the server's instance name, used only as an identity key (c/map_data.cpp:1531,1567,1934,1954; c/entity_updates.cpp:115,178). Key by object_id. Shown name already comes from the NPC cache |
| PacketMapDataObjectNpc | 25 | 20 | same (packet_map.h:42; s/map_data_compose.cpp:183) |
| Killed | 27 | about 10 NPC, 18 player | attacker_name[21]: NPC config id, or a player name |
| EnergySphereGoal, AbaddonKilled | 37, 27 | 27, 17 | a player name held in 21 B; 10 B padding. EnemyKillReward (27) and PKcaptured (29) already use 11-byte names: keep |
| SpawnEvent | 13 | 11 | id already; 2 B padding. Guide icon chosen in client code |
| NPC sub_type, special_frame, status, relationship | | | dynamic, keep |

NPC config entry: 25 x 115 + 12 = 2,887 B; names 1,197 real of 2,415 B. A fishing, merchant or guide role flag there would replace the four names matched in c/network_messages_items.cpp:417-424.

## Init data and character contents

| Packet | Today | After | Verdict |
|---|---|---|---|
| InitDataHeader (packet_response.h:105), sent at enter and on every teleport (s/teleport_handler.cpp:358, s/server_command.cpp:215) | 132 | 88 (87 without discount) | map_name[11] + cur_location[11] to a u16 map id and u16 location id (-18), appearance (-20), status (-1), rating (4, no client reader here), reserved_slot (1), discount (1, always 0; s/init_data.cpp:286, s/teleport_handler.cpp:401): drop it, or fill it (HH-0433, HH-0434) |
| CharacterContents | 97 | 74 | lu_unused[5] no reader; max_stats, max_level, max_bank_items 8 B repeat ServerConfigUpdate (HH-0434); location[11] to a side and hunter flag byte (-10) |
| ChangePlayMode, CivilRight | 19, 17 | 7, 7 | location text parsed with starts_with ("aresden", "arehunter", ...) c/network_messages_player.cpp:99-117,217-235; c/system.cpp:129-147. Send a side and hunter flag |
| InitDataHashes | 526 | 38 | life-cycle |

`rating` in the notify packet is a separate field and is not judged here.

## Map names

Map names travel as 11-byte keys and the client compares them as strings.

| Where | Use |
|---|---|
| InitDataHeader, LockedMap, ApocGateOpen, CrusadeMapPage, GrandMagicReport, character list, teleport entries, CrusadeMap request | key on the wire (-9 each with a u16 id) |
| c/map_names.cpp:36-116 | 79-row hard-coded table with picture index |
| c/audio_manager.cpp:654-690 | music by location name |
| c/network_messages_map.cpp:455; c/crusade.cpp:484,583; c/network_messages_crusade.cpp (grand_magic_result) | text chosen by map name |
| c/dialog_box_commander.cpp, _constructor.cpp, _soldier.cpp | guide map by name |
| map file loading | .amd by name: the cache must keep the key |

Target map cache row: id, key, display name, picture index, music id, side, flags (battle area, hunter zone). The `maps` table has no stable id column (79 rows): a schema decision (tickets, question 3). Today's map cache holds 78 rows, 3,288 B, as names only.

## Teleports

| Packet | Today | After | Verdict |
|---|---|---|---|
| TeleportListEntry | 27 | 4 | index is the id; map_name, x, y, cost are the teleport_destinations row (8 rows). Client shows name and cost, never x and y |
| TeleportListHeader | 10 | 10 | the list of allowed ids is dynamic |
| HeldenianTeleportResponse | 31 | 22 | one destination, server-chosen: map key to id |

## Struct lines

All under d/ at b2ad1acd; the Packet prefix is left out.

- `packet/packet_entity.h`: EntityPlayerBody :101, EntityCreatureBody :110
- `packet/packet_map.h`: MapDataObjectPlayer :27, MapDataObjectNpc :36
- `packet/packet_login_response.h`: LogCharacterEntry :17
- `entity/appearance.h`: PlayerAppearance :26
- `entity/player_status_data.h`: PlayerStatus :46
- `packet/packet_notify.h`: NotifyKilled :415, NotifyEnergySphereGoal :752, NotifyAbaddonKilled :40, NotifySpawnEvent :55, NotifyEnemyKillReward :386, NotifyPKcaptured :394, NotifyChangePlayMode :63, NotifyLockedMap :126, NotifyApocGateOpen :27, NotifyCrusadeMapPage :742, NotifyGrandMagicReport :729
- `packet/packet_response.h`: ResponseInitDataHeader :105, ResponsePlayerCharacterContents :78, ResponseCivilRight :26, ResponseTeleportListEntry :56
- `packet/packet_config_cache.h`: RequestInitDataHashes :16, MapConfigEntry :81
- `packet/packet_crusade.h`: HeldenianTeleportResponse :21
- `packet/packet_npc_config.h`: NpcConfigEntry :14
