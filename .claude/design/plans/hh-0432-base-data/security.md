# Defects found on the way

*Assessed 2026-11-30, HEAD b2ad1acd, by reading; none was exercised live. All fixes are server-only and need no protocol bump. Overlaps HH-0433 (authority).*

## Contents

- Security
- Correctness

## Security

| # | Defect | Evidence | Fix |
|---|---|---|---|
| S1 | **Password leak in trades.** `GiveItemFinEraseItem` copies 42 bytes from the name pointer it is given. Exchange passes the other trader's `m_char_name[11]`, which is followed in CClient by `m_account_name[11]` and `m_account_password[11]`, so 31 further bytes go out: account name, password, and 9 bytes of what follows. Runs once per non-stackable item, in both directions | V: s/item_manager.cpp:3980,3998; s/notify_sender.cpp:714-722; s/client.h:64-66; password filled at s/login_server.cpp:1394 | Bounded copy. Also: do not keep the plaintext password in CClient |
| S2 | `EnergySphereGoalIn` copies 21 bytes from `m_char_name[11]` to every player in the loop: the scorer's account name (10 bytes) goes out | V: s/war_manager.cpp:1807,1830,1859,1882; s/notify_sender.cpp:1030-1037 | Bounded copy |
| S3 | `GiveItemFin*` and `CannotGiveItem` copy 42 bytes from the 21-byte local `char_name`: 21 bytes of server stack | V: s/item_manager.cpp:1138,1189,1214,1236; s/notify_sender.cpp:696,706,720 | Bounded copy |
| S4 | **Caches without login.** `allowed_before_init_data` admits `RequestConfigData`, whose handler has no login check. 14 bytes in, up to 65,192 bytes of payload out. The 30 s limit is per connection and starts at 0, so a reconnect resets it | V: s/login_server.cpp:1284-1297; s/msg_dispatch.cpp:73-87; s/client.h:368 | Remove it from the list. The honest client asks only after ResponseConfigCacheStatus, by when the server has handled RequestInitData (D). Delete the message in the cache rework |
| S5 | `EventFishMode` copies the NPC-length name from a 42-byte item name with no guaranteed terminator | V: s/fishing_manager.cpp:84-93 | Send the item id (items.md) |

S1 to S3 share one cause: `send_notify_msg` carries a bare `char*` and each case copies its own wire width. The repair that lasts is a `std::string_view` parameter and one bounded writer (d-089); review every `memcpy(pkt.<text>, string, sizeof(...))` in s/notify_sender.cpp in that ticket.

## Correctness

| # | Defect | Evidence |
|---|---|---|
| R1 | `send_client_item_configs`, palette and attribute senders call `delete_client` and then `delete m_client_list[h]`; `request_init_data` ignores the result and goes on using the slot | V: s/item_manager.cpp:208-218; s/config_distribution.cpp:629-639; s/init_data.cpp:120-127 |
| R2 | Hair dye: `m_hair_color++`, then `> 15` resets to 0. Creation uses 32-47, so one potion always gives 0 | V: s/item_manager.cpp:2126-2130; c/screen_create_new_character.cpp:154,206 |
| R3 | Max durability of custom and Merien items is per instance (special_effect_value1) and is sent, but the client shows the base value | V: s/player_persistence.cpp:61-77; s/item_manager.cpp:4303-4306; c/network_messages_items.cpp:661 |
| R4 | `PacketMapDataItem` lacks special_effect_value2, `EventGroundItem` has it: the same item on the ground formats differently by which packet brought it | V: d/packet/packet_map.h:45; d/packet/packet_event.h:56 |
| R5 | Exchange slot drops special_effect_value2 from `item_data` | V: c/network_messages_items.cpp:666-672 |
| R6 | NPC names over 20 characters are cut on the wire (the data reaches 23) | V: npc_configs rows; NpcNameLen 21 |
| R7 | 'Blonde Bar' names more than one item, so the fishing lookup by name is ambiguous | V: items rows; c/client_items.cpp:154 |
