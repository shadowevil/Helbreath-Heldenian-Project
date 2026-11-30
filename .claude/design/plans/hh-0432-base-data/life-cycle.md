# Cache life cycle against the ruling

*Assessed 2026-11-30, HEAD b2ad1acd. L1 was verified by recomputing the hashes of the files in game/client/cache against the last "Config hashes computed" block of game/server/gamelogs/server.log (2026-11-29 18:29; caches written 18:38). Everything else by reading. General cache mechanics: `../hh-0432-caps-cache/current-cache.md`.*

## Contents

- Today, step by step
- Sizes
- Faults
- Transport limits
- Target
- Attack surface

## Today, step by step

1. Login connection: version gate, AccountLogIn; on success balance (1,106), server config (20), palette (164) and the character list go out, no hashes (s/login_server.cpp:209-223). One message per connection, then the server deletes it (s/msg_dispatch.cpp:287).
2. Enter game: another login connection.
3. Game connection: RequestInitPlayer, then RequestInitData with 8 hex hashes (526 B; c/network_messages_player.cpp:172-192).
4. Server answers with ConfigCacheStatus and pushes every mismatch, then character contents, items, positions, init data (s/init_data.cpp:95-299).
5. The client replays the valid ones and **also** requests every mismatch (c/config_sync.cpp:497-526).
6. Payload hashes are checked on replay only. A download is never checked against anything.

Against the ruling: base data is not "sent as cache upon login" (only palette and balance are, unhashed); it is "checked on enter world", but the check fails permanently for half of the caches.

## Sizes

| Cache | Rows | Payload B | Pages | Valid today? |
|---|---|---|---|---|
| items | 545 | 50,236 | 8 | **never** |
| magic | 64 | 3,340 | 1 | yes |
| skills | 24 | 1,116 | 1 | yes |
| npcs | 115 | 2,887 | 1 | yes |
| maps | 78 | 3,288 | 1 | yes |
| balance | | 1,106 | 1 | **never** |
| palette | 38 | 164 | 1 | **never** |
| attribute types | 13 + 13 | 1,742 + 1,313 | 2 | **never** |
| total | | 65,192 | 16 | (65,240 with frames) |

## Faults

| # | Fault | Tag and evidence |
|---|---|---|
| L1 | **The hash is taken over other bytes than those sent.** Items: the hashed copy omits `armorClass` (s/config_distribution.cpp:224-257; sent at s/item_manager.cpp:196). Balance: hashes the bare blob, without the packet header and length prefix (s/config_distribution.cpp:509-520). Palette and attribute types: no length prefix (:580, :725, :747). The client hashes length-prefixed whole packets (c/local_cache_manager.cpp:55-72) | V: stripping the prefix (palette, attributes), or prefix and header (balance), from the client's files reproduces the server's logged hashes exactly; magic, skills, npcs, maps match unmodified. Those four files were also all rewritten at the same login, the other four not since 11-23 to 11-28. Items: V by reading; 105 rows have armor_class set, and the reproduction is masked by L3 |
| L2 | **Every mismatch is sent twice**: the push and the client's request. Steady state per enter: 2 x (50,236 + 1,106 + 164 + 3,055) = 109,122 B, plus 1,290 B at login | V path, D bytes |
| L3 | **Item file truncated.** A page finalizes the file whenever loaded >= total, counting the live list (c/client_items.cpp:87-93), so on the second copy each page saves alone. The file on disk holds 1 page, 20 of 545 rows, page index 7. Fixing L1 alone would not warm it | V file, V cause by reading |
| L4 | Ready check needs any one row of items, magic, skills, npcs, maps (c/config_sync.cpp:244), and ignores palette, balance and attributes | V |
| L5 | Balance and attribute handlers never run the ready check (c/network_message_manager.cpp:533,539). Today it is masked: items always miss and their handler runs it. **Once L1 is repaired, a login where only balance or attributes differ hangs on "Waiting for response"** | D: repair L4 and L5 in the same ticket as L1 |
| L6 | Requests within 30 s are dropped in silence while the client gives up after 10 s and shows connection lost (s/msg_dispatch.cpp:77, c/game.h:354). Retry reset covers r < 4 of 8 (c/screen_on_game.cpp:113) | V |
| L7 | Status handler resets items, magic and skills but not npcs (c/config_sync.cpp:503) | V |
| L8 | Reload (s/cmd_reload.cpp): old list deleted before the load; a failed load leaves it empty with the old hash; formulas cleared on the client first; no maps or shops target; `reload shops` sends an all-zero notice with a "lag" message; item, magic and skill rows are never cleared on the client | V |
| L9 | Pages are tied to nothing: no hash, no expected page, no total bytes. A lost or mixed page is not noticed | V |
| L10 | One file set per client folder, fixed names: two servers, or DEV and TEST, overwrite each other; two clients in one folder race. Writes are in place, not temp-and-rename | V |
| L11 | Three serializers per cache (hash, game send, login send): the cause of L1 | V |

## Transport limits

| Limit | Value | Effect |
|---|---|---|
| Message buffer / frame size | 60,000 / u16 | no cache in one message as a rule; keep 7,000 B pages |
| Login socket writes | synchronous, non-blocking; the rest goes to m_unsentQueue | `delete_login_client` right after one message destroys the queue: **what the kernel buffer did not take is lost**. 1.3 KB fits; 50 KB may not (U: buffer size) |
| Login socket block queue | 2000 blocks | enough |
| Game socket queues | 5000 frames out, client 2000 packets in | enough |

So sending caches on the login connection requires the server to keep it open until the queue has drained, then close. That is the first piece of work.

## Target

**Cache frame** (one serializer, one sender, one receiver): `cache_id u8, version u32, page u16, page_count u16, total_bytes u32, data`. A cache's bytes are its serialized rows; its hash is SHA-256 of exactly those bytes, independent of pages. The server keeps the bytes and the digest, built once at boot or reload, and all sends copy from there (repairs L1, L11).

**Manifest**: `realm id, count, then per cache: id u8, flags u8 (needed at select / at enter), size u16 pages, digest 32 B`. One combined digest is SHA-256 over the manifest.

1. Login request: after the version gate and AccountLogIn OK (and after a created character), the server sends the manifest, and keeps the connection.
2. The client answers with the ids it lacks, in order: palette, items, limits, balance, then the rest. Warm: an empty list.
3. The server streams those pages, then the character list is sent as soon as palette, items, limits and balance are through; it closes after the queue drained or on a time limit.
4. The client checks bytes against the manifest digest, writes a temp file, renames it, and parses into a **new** table that is swapped in. A wrong digest: discard, ask once more, then show an error.
5. Files are keyed by digest (`cache/<realm>/<id>-<digest>`), so servers and concurrent clients cannot spoil each other; prune old digests.
6. Enter world: RequestInitData carries the combined digest (32 B, request 38 B). Equal: the server goes straight on. Different (a reload happened while at select): the server sends the manifest and the changed caches on the game connection **before** character contents, items and map data.
7. The client enters when every cache marked "at enter" is verified; the ready test is the manifest, not row counts (L4, L5). It never re-requests (L2); a stall ends at one time limit owned by one place (L6). ConfigCacheStatus, RequestConfigData, ConfigReload, the eight positional hashes and all per-type page messages are deleted, not kept beside (d-049).
8. Live reload: load, validate, serialize, and only then replace the server's table; push the manifest entry and pages to clients in the world. The client swaps on the last verified page; until then the old table serves. A failed load changes nothing. Clients at select are covered by step 6; a client past its enter-world check but not yet init-complete must get the push too (today's test, m_is_init_complete, would skip it).
9. Missing colour: untinted. Missing item: see `equipped-and-colours.md`.

A packet carrying an id newer than the client's table can arrive between the server's swap and the client's. TCP order helps only if the pages are queued **before** the first packet that uses the new rows: push in the same tick as the swap.

**First world frame.** With warm caches the target adds no round trip and 38 B, against 526 B + 109,122 B today. With cold caches the download moves to the select screen. Time is U (not run).

**HH-0434** proposes keeping the eight caches in the existing disk format with an id list, and a ninth `limits` blob. Same manifest idea; the difference is the disk format and the single serializer, which L1, L3, L9 and L10 make necessary. Decide once, in one ticket.

## Attack surface

- Nothing before AccountLogIn OK. The login request already passes the version gate and, in Release, the build proof. Drop RequestConfigData (security S4).
- One manifest and one answer per login connection, each id at most once; a second answer closes it. Per address, limit cache bytes as well: d-098 limits failed logins and account creations, not successful logins, so a valid account could loop a 50 KB download.
- Pages come from prebuilt bytes, so a request costs no serialization.
- The connection that drains needs its own time limit, or slow readers hold the 2000 login slots. Suggested 30 s, and a smaller cap of open connections per address.
- Client side: bound page_count and total_bytes before allocating (today payloadSize is read from the file unchecked, c/local_cache_manager.cpp:125).
- Cached data is public by design: no drop rates, server paths, operator settings. Review each new cache for that. The client's copy decides nothing (HH-0433).
