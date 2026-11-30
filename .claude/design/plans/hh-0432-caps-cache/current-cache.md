# How the cache works today

*Assessed 2026-11-30, HEAD b2ad1acd, verified by reading, not run.*

## Contents

- Wire
- Login and enter world
- Disk
- Reload
- Faults the new cache must not copy

## Wire

- `d/packet/packet_config_cache.h`: eight `char[65]` hashes in `PacketRequestInitDataHashes` (526 bytes, static_assert); eight flags each in `PacketResponseConfigCacheStatus`, `PacketNotifyConfigReload`, `PacketRequestConfigData`; `m_config_hash[8]` and the client's `[8]` arrays. A ninth cache done this way changes four packets: a protocol bump.
- `PacketServerConfigUpdate` carries six caps: max_stats, max_level, max_bank_items, base stat, creation max, creation points. Three of them repeat in `PacketResponsePlayerCharacterContents` (packet_response.h:100-102). Neither is hashed or stored.
- Balance is already one self-describing blob (`formula_engine::serialize`).

## Login and enter world

- Login: s/login_server.cpp:215-217 sends Balance, server config and palette before the login response, unconditionally and with no hash; that connection then closes. c/login_session.cpp:87-109 handles them (and attribute types).
- Enter world: the client sends its eight hashes (c/network_messages_player.cpp:179-188); s/init_data.cpp:80-125 compares, sends the status and pushes the stale caches. The client also requests the missing ones itself (c/config_sync.cpp:497-526), against a 30 s server throttle (s/msg_dispatch.cpp:77) and a 10 s client timeout (c/game.h:354).

## Disk

`cache/{guid}.bin` (c/local_cache_manager.cpp): magic, version 2, type, SHA-256, size, then raw packets with u16 lengths. Replay re-hashes the payload against the header (111-135), and the header's hash goes to the server: edit the payload and the re-hash fails; fix the header too and the server's hash differs.

## Reload

- `reload items|magic|skills|npcs|shops|config|formulas|colors|attributes|all` (s/cmd_reload.cpp). Others notify first (config_reload.cpp:97-115), then push (117-136).
- `reload config` only sends `PacketServerConfigUpdate` to init-complete clients (s/server_config.cpp:830-852,928-959).
- `HandleServerConfigUpdate` (c/network_messages_player.cpp:136-170) clamps pending level-up points: the one open-dialog reaction that exists.

## Faults the new cache must not copy

- Client reload resets accumulators before the refill arrives (c/config_sync.cpp:528-562), and item/magic/skill lists are not cleared, so a removed row stays and "all loaded" can fire early.
- Server reload deletes the old list first; a failed load leaves it empty.
- A missing formula evaluates to 0.
- payloadSize is read from the file and allocated unchecked (local_cache_manager.cpp:125); files are written non-atomically (81-87); replay does not check the type field.
- Maps have no reload; clients on the login or character screens get no push (the enter-world hash covers them).
- `m_config_retry` covers five of the eight.
