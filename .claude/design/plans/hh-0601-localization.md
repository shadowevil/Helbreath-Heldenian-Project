# HH-0601 Localization plan (draft 1)

*Plan for HH-0601 (d-139). Inventories (2026-12-01, measured by grep): `.claude/scratch/researcher/hh0601/client_text_inventory.md`, `server_text_inventory.md`. Status: draft, waiting on the user's answers below.*

Contents: Settled - What exists - Design - Order of work - Open for the user.

## Settled (user, 2026-12-01; quotes on HH-0601)

- Every player-facing text, client and server, is reached by a dotted snake_case key; locale `enUS` only; logging is exempt; whatever is rendered on screen counts (GM, tester and debug screens included).
- The server's text lives only in a database table and reaches the client as cached data at login (d-099); the client's own text is a JSONL shipped with it. **No duplication:** the client holds no copy of server-owned text.
- On the wire the server sends a key plus values, never words. Typed text (chat, names, operator broadcasts) travels as a value, substituted once and never read as a key or a format.
- A missing key shows the key. Chat and similar output are format entries (`{name}: {text}`).

## What exists

| Where | Entries | Notes |
|---|---|---|
| client `lan_eng.h` | 1384 (238 format) | 330 unused: deleted, no keys. Biggest: `DRAW_DIALOGBOX_*` 529, `UPDATE_SCREEN_*` 189, `NOTIFYMSG_*` 131 |
| client literals in draw calls | 143 direct, about 800 other (over-count) | `dialog_box_sys_menu` 68, `item_name_formatter` 32, `network_messages_skills` 31; debug screens 47 |
| client `contents/*.txt` | 59 files + `gamemsglist.txt` (92 tokens) | NPC talk, quests, crusade, help, news cache |
| client draft `client.jsonl` | 69 | crusade, guide, help, magic tower |
| server `NoticeMsg` sends | about 101 sites, about 70 distinct texts, 27 files | GM commands 57, tester 7, block 8, gameplay 28; `%s %d {}` formats |
| server chat-as-system | 3 + operator text | `show_client_msg`, `broadcast_server_message` |
| server tables | items 502, npc 115, magic 64, skills 24, maps 79, recipes 97 + 44, attribute labels 26 | already cached to the client by id |

Formats today are positional `{}` (`std::format`); none are named. Fragments that fix English word order: name plates (`screen_on_game_draw_objects.cpp` 795-915), modifier lists, item creator, `item_name_formatter`, crusade 5-part messages, label-plus-value pairs; sentences split over consecutive `lan_eng.h` or `gamemsglist.txt` entries.

## Design (proposed)

**Keys.** `<area>.<thing>.<field>`, snake_case: `ui.login.title`, `dialog.bank.withdraw`, `notice.gm.teleport_denied`, `item.dagger.name`. Placeholders are named, `{name}`, `{count}`; a value is never re-parsed.

**Client (`general/localization/client.jsonl` in `general.hba`).** `{"key": ..., "enUS": ...}` per line, loaded by `asset_library` at start, before any screen. A small `hb::client::text` lookup: `tr(key)` and `tr(key, {{"name", v}, ...})`. Holds: UI, dialogs, the client's own messages, help, everything before the cache (login, refusals, connection overlays, character select and create). The few startup errors that fire before the archives open keep a fixed English text (they cannot be looked up).

**Server (`localization` table, Schemata model, `.data.sql` sidecar).** Columns `key`, `enUS` (named by locale, user), primary key `key`. Holds: the server's own sentences (the NoticeMsg texts, GM and tester replies, NPC talk and quest text now in client `contents/`), and the display names of items, NPCs, magic, skills, maps, recipes and attribute labels, moved out of their tables' `name` columns into keys. Sent at login as a ninth config cache set, `Localization`, same hash and page mechanism.

**Wire.** `NoticeMsg` carries a key and named values; server chat lines likewise. Name fields carry ids. The config entry structs lose their name strings. The cache status and request structs grow from 8 to 9 sets. This is a protocol change: `protocol_version` 7 to 8, the user's decision, both sides rebuilt.

**Removed from the client (duplicates).** The 79-row map name table and 76 `GET_OFFICIAL_MAP_NAME`, the NPC and quest `contents/` files, the server notice texts mirrored in `lan_eng.h`, the 15 unused world names.

**Check.** A build step that fails on a missing key (every key the code uses exists in the client file or the server table) and on a new literal passed to a drawing call; it runs in the build and in review.

## Order of work

1. Client loader and lookup, `client.jsonl` moved under the new scheme; one screen converted end to end (login) to prove it.
2. Client UI text: `lan_eng.h` and literals by area (screens, dialogs, overlays, debug), fragments rewritten as whole sentences; `lan_eng.h` removed at the end.
3. Server table and the ninth cache set; client resolves cached keys; protocol bump (with the user's OK).
4. Server sends keys: NoticeMsg, chat lines, name fields to ids; NPC talk and quest text moved server-side; client duplicates removed.
5. The check binding; review.

Each step: build both sides, separate review, a live look, commit; one ticket per step under HH-0601.

## Open for the user

1. Decided 2026-12-01: keys from names ("From names").
2. Decided 2026-12-01: a ninth cache set, protocol 7 to 8 at step 3 ("Yes, bump at step 3").
3. Decided 2026-12-01: code-alone status messages stay client keys ("These are perfectly fine client side versions": exchange cancelled, attack mode, spell effect on, low HP). A server event that carries values (an item eaten, a spell not learned and why) is a key plus values from the server, with its text in the server table and cache ("I am leaning on the server sending a key and the value(s) and the server cache being the look up"). The client also keeps the text it decides itself (UI, local warnings).
4. Decided 2026-12-01: every sentence with a count has `.one` and `.other` entries, chosen by `{count}` ("You can go with your recommendation"); sentences without a number stay one entry.
