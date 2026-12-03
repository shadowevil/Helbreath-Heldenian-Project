# Limits cache design

*Assessed 2026-11-30 (HH-0434). Proposal; nothing here is built. Rests on d-099, d-049, d-097.*

## Contents

1. Shape: named entries, typed reads
2. Carrier
3. Disk and validation
4. Live reload
5. Open dialogs
6. Before any cache
7. Bounds
8. Versioning
9. Tampering
10. What it removes
11. The eight existing caches

## 1. Shape: named entries, typed reads

On the wire and disk: entries keyed by a stable dotted name (`character.max_level`), each tagged integer (int64), integer list, or record list (column names, rows). In code: a plain `game_limits` struct with typed members. One shared constexpr registry holds, per entry: name, member, kind, low, high. Writer, reader and bounds checks all run from it, so a value is declared once, and no consumer looks up a string. Placement: `hb::shared::limits_cache` in its own header (d-090); the existing `hb::shared::limits` stays for bounds.

Alternatives rejected: **numeric ids** (two people pick the same one; unreadable dumps), **a packed struct** (every new field is a protocol bump, the PacketServerConfigUpdate problem again).

Formulas go to the Balance cache and are evaluated by both sides with the same engine. Tables are record lists in limits.

## 2. Carrier

| Option | For | Against |
|---|---|---|
| A. Generic cache messages: {cache id, hash} lists, data {cache id, part, parts, bytes} | later caches cost no bump; HH-0435 can use it; separate hash per cache | one bump, four packets change |
| B. Put limits in the Balance blob | smallest change | `reload formulas` and `reload config` share a hash; one parse failure loses both; Balance has a formula grammar, not tables |
| C. Ninth positional field | copies existing code | a bump now and one for each later cache |

**Recommend A**, once, with HH-0435. Parts are collected whole, then parsed. Protocol note: the HH-0390 tree already has the 5 to 6 bump; sharing it or taking 7 is Q1.

## 3. Disk and validation

- Same folder and file header as today, payload = the blob (no raw packets). Write to a temporary name, then rename; check the type field; refuse a size above a fixed maximum or the real file size.
- **Login (Q6):** the brief says hash at login; d-099 says sent upon login. Recommended: limits sent whole, without a hash exchange. The server pushes before the login response today and the estimate is 1-2 KB (D), so a hash round trip saves nothing. d-099: "sent as cache upon login".
- **Enter world:** the hash goes in the list request; a mismatch resends before init data completes. This covers a reload between login and enter world.
- The server computes the hash from the serialized blob; the client recomputes it on receive.

Under that choice the limits file saves no traffic; it stays because d-099 asks for a cache file and it keeps one mechanism. The alternative is a hash exchange on the login connection, sending on mismatch only. The list messages must therefore be valid on **both** connections (login and game): HH-0435 needs items and colours at login, where the item cache is too big to send whole each time. If they were game-only, items at login would cost a second bump.

## 4. Live reload

Server: read config and tables -> build a new `game_limits` -> validate bounds and relations -> serialize -> hash. Any failure: keep the old one, report the fault, change nothing. If the hash changed: swap, run the existing enforce_* passes, push the blob to every connected game client.

- Clients not yet init-complete are covered by the enter-world hash, but a reload after their hash check must reach them: push to any client past its hash check, not only init-complete ones.
- `reload config`, `formulas` and `all` share this one function.
- Order for a lowering: enforce first, then blob, then the changed stats, so a client never shows stats against the old cap.

Client: collect parts -> check hash -> parse to a new struct -> validate -> swap whole -> `on_limits_changed(old, new)`. On any failure keep the old table and request again once. Never clear first.

## 5. Open dialogs

Rule: draw and click code reads the table at that moment, and the same named test serves both (the Catapult fault came from two copies). Only holders of a derived value react:

| Holder | Reaction in on_limits_changed |
|---|---|
| Level-up pending points | clamp to the new cap, return the surplus (exists today) |
| Majestic reduction | reset the pending reduction |
| Character creation | not connected, so no push; server answers invalid_stats and the client takes new limits at the next login or with that reply |
| Shop quantity | recompute the total; clamp the count |
| Bank | nothing held; a list above a lowered cap stays shown, withdraw still works, deposit refused |
| Upgrade, manufacture | recompute the cost, disable when short |
| Hero, commander, angel, flag buttons | none (redraw) |
| Cooldown already running | keeps its end time |
| In-flight request | no client action; the server's refusal is the answer |

`on_limits_changed` only dispatches, one named function per holder (d-091).

## 6. Before any cache

| Screen | Needs | Source |
|---|---|---|
| Login, account creation | name and password lengths | credential_rules (B17), compiled |
| Character select | 4 slots | B13, compiled |
| Character creation | S3-S5 | reached only after login, so the blob has arrived |
| In game | all | enter world is refused by the client without a valid table |

There are no compiled defaults for gameplay values (d-049). Without a valid table the creation button and enter world report a connection error.

## 7. Bounds

- A compiled bound stays constexpr. The registry's high is that constant, and the server key's high reads the same constant: precedent is the static_asserts tying key-table limits to array sizes (s/server_config.cpp:905-906).
- Operator sets a cap above the bound: the key table refuses the file at boot, or the reload is refused and the running value kept. Nothing is silently clamped.
- Client receives a value outside its own bound (a build mismatch): refuses the blob, keeps the old table, and will not enter world.
- Ranges wrong today: S2 (32767 against 1000), S3-S5 (1000 against int8/uint8), S6 (low 0), S9 (int16 fields).
- Bank: bound B9 2000, cap range 1..2000, default 120 (d-097).

## 8. Versioning

| Change | Bump? |
|---|---|
| Introduce list-form cache messages and limits | once |
| New entry the old client never reads | no: unknown names are skipped |
| New entry a new client requires, old server lacks it | no; the new client refuses enter world naming the entry |
| Entry removed | no, once no supported client requires it |
| Meaning or unit changes | never under the same name: use a new name |
| New client behaviour needed to use it | the normal rule: bump if the client needs code to talk to the server |
| New cache id | no: unknown ids are ignored |

The blob carries a format number for the encoding itself; changing that is a bump. A skipped entry is not a fallback: the old client never used it, and the server still enforces it.

## 9. Tampering

- An edited file fails its own hash, or the server's on enter world, and is replaced.
- A patched client can show anything, but gains nothing where the server tests its own struct. The server never reads a limit from a client.
- **Not true today** for S2, S6, S7 and S30. Ticket 1 closes them before any cap moves. A limit joins the registry only with its server check cited in the ticket.

## 10. What it removes

- `PacketServerConfigUpdate`, its MsgId, `send_server_config`, `send_server_config_update`, `HandleServerConfigUpdate` (its clamp moves).
- `max_stats`, `max_level`, `max_bank_items` (packet_response.h:100-102) and `discount` (:121, always 0).
- Client defaults c/game.cpp:84-100 and c/game.h:373-378; `m_discount`, `m_contribution_price`.
- Duplicate numbers in S10-S35 on the client, and their lan_eng text copies.
- `MaxPartyMember` 100 and `TotalLevelUpPoint` on the server.
- With the recipe cache: bitemcfg.txt, its loader and gen_client_recipes.py (extract_databases.py mentions it too).

## 11. The eight existing caches

They stay, with the same contents. Only their envelope (hash list, status, reload and request messages) changes. Their reload faults (current-cache.md) are separate tickets.
