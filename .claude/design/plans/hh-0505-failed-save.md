# HH-0505: a failed save must not load older rows

_Proposal 4, 2026-11-30 (server editor), after three design reviews. Everything is by reading unless marked._

- `hh-0505-failed-save/block-file.md` - the file that carries the blocks across a restart, the console, the startup option; read before coding or reviewing section 8 or 9.
- `hh-0505-failed-save/stop.md` - the stop and all of Layer B; read before coding or reviewing section 11.
- `hh-0505-failed-save/tests.md` - the tests; read before testing a layer.

## Today

- **Gap:** `delete_client` saves once, ignores the result and frees the character; the rows stay at the last good save (autosave is 10 min), so what was traded away since comes back. HH-0503 covers a takeover's first save only, not the second one inside `delete_client`.
- **Stop:** `shut_down_game` saves once and frees everyone; `save_all_players` counts failures as saved.
- **Cost:** Schemata waits 5 s for a lock by default, on the game thread, for every save caller. A true result means committed: transactions do not nest and a failed commit is rolled back.
- **2.20:** a failed send writes a text file (Game.cpp 2800) it never loads; losing the log server starts a shutdown.

**Decisions:** data not kept across a stop; 1 s busy timeout on the player connection; no entries while the database is down.

## Layer 0 (HH-0501, HH-0453), first and separate

- `save_character_snapshot` becomes `UPDATE characters ... WHERE character_name = ? AND account_name = ?` (both columns are NOCASE). `account_name`, `character_name` and `created_at` are not written. Exactly one changed row, read before the next statement, or the save rolls back and fails as own data.
- **Is the insert half ever needed? No.** `create_new_character` writes the first row and its children in one transaction before the character can be entered. The save's only caller is `local_save_player_data`, which runs for characters loaded from a row. A missing row means a deleted character, and the upsert would bring it back.
- `delete_character` is refused, after the password check, for the character that is in the game (later also: blocked). Others of the account can be deleted. A deletion drops the character's pending entry records.

## Design: park the session, block the account, retry

**1. Result by error type.** The player wrapper stops flattening errors: it carries Schemata's type and `native_code()`. A save returns `saved`, `own_data`, `database` or `skipped`. Own data is only a constraint violation, a failed bind or no matching row; everything else is the database. (Schemata begins with BEGIN IMMEDIATE, so a lock already shows there, as `database`.) The result is the character's, or the block list's when the character was saved; a takeover is refused for either. A *storage failure* is a `database` result whose primary SQLite code (`native_code() & 0xFF`) is FULL, IOERR, READONLY, BUSY, LOCKED or CANTOPEN. CORRUPT is not: it can be one page.

**2. Down.** Any failed player-database write of the database kind (saves, create account, create and delete character, change password, last address, admin tables) runs the probe, at a stop too.
- *Probe:* one transaction that changes `created_at` of one `accounts` row, by key (the account at hand), and puts it back; each UPDATE must change exactly one row. (An UPDATE to the same value writes no WAL frame, measured on SQLite 3.51.1; this one writes one.) A failed BEGIN fails the probe at once, since it is the same for every row. If the row does not answer, the same on a second row (another online account, else the first key of the table). Either one changing exactly one row is a success. It touches no character and needs no schema change. An empty `accounts` table: not down. A full disk can still let it pass (measured with `max_page_count`): only section 7 covers that.
- Probe works: the failure is that session's alone. Not down.
- Probe fails: down. Every save then returns `skipped` at once, autosave and save all included; online players keep playing and lose nothing. Any committed write clears it.
- Entry is refused only after a second failed probe 1 s later. Saves and parking react to the first.
- An outage costs one write and one probe at its start (one lock wait each, 1.1 to 1.9 s measured for the nominal 1 s), then one probe every 5 s. The delays count from the end of a probe.

**3. Park.** When the last save is not `saved`, or the block list was dirty and did not save, `delete_client` keeps the object. Order: the index-bound cleanup (trade, fishing, targets, tile, party, join request, short cut, count) as today, save, `close_async` and release of `m_socket`, clear the slot, drop the account's pending entry records, move the `unique_ptr` to `unsaved_sessions` (a `CGame` member, dies before `G_pIOPool`). The save takes a `CClient&`, because a parked session has no handle. A retry repeats the character and the block list.

**4. One blocked set, mirrored to a file.** The gate reads one in-memory set of accounts (account, character, level, time of the last good save, kind), loaded from the file at boot. Parked objects are only retry data.

**5. Gates.**
- *Down* (or closed, section 7): `request_enter_game`, create, delete and change password, before any query. The writes (create account, create and delete character, change password) are refused from the *first* failed probe and report their own outcome to section 2; the entry from the second. (Accepted, d-100 considered: a lock that clears right after the first probe refuses such a write for about a second; nothing is lost.) `request_init_player_handler` again, since an entry record lives 60 s.
- *Blocked*: after the password check (an unauthenticated peer learns nothing), before any takeover; after the takeover loop in `request_init_player_handler` (the takeover can park); and in `load_player_data_from_db` as the last line.

**6. Retry, two queues.** Database kind: one session every 5 s in rotation; a success drains up to 20 a second until the first failure. Own data: one session a minute in rotation, whenever no database retry is due at that moment (a database session that stays bad is due only every 5 s, so it never starves this queue). A retry that fails with the other kind moves the session to the other queue. No backoff and no retry command.

**7. No count of sessions closes entry.** For a disk that is nearly full and lets the probe pass, storage failures of *consecutive* saves from *different* accounts are counted, each account once until it saves. At 5, entry closes. Any committed save resets the count and opens it. It also opens 60 s after the last account was newly counted, so bad accounts that stay bad cannot hold it shut with nobody else online. On reopening the count goes to zero and the list of counted accounts is kept: only accounts not on it can close entry again. An account leaves the list when a save of it commits, and when its block is accepted (section 9). A crowd of bad sessions cannot keep the count while one honest player saves. 200 parked is only a log threshold (an error line every minute).
- Bounds: nothing is dropped. Parked sessions are at most those online when the database went down, plus one per account with a failure of its own. Size of one: measured in layer A.

**8. The file**, **9. the operator:** `hh-0505-failed-save/block-file.md`; **11. the stop:** `hh-0505-failed-save/stop.md`. In short: each block is written twice in different regions, flushed between; either copy means blocked; a batch of a tick or a stop is one write per copy, on disk before another account's save commits; both copies bad means nobody is admitted until an operator says so.

**10. Config clamps** run after `apply_server_config`, so refusing them would leave the limits live and the rows unclamped. The clamp becomes a function of a `CClient&` that never sends (the online caller sends afterwards through its index) and is applied to the parked too. The SQL clamps cover the accounts blocked from the file. No reload is refused.

**Player:** nothing at disconnect. At login, the existing failure reply with `server_error`; no protocol change (its text is checked in A).

**Log:** error on going down (with the database's message and code) and when it ends with the duration; error on each park; warn per retry through the limiter; success with the time parked; error every 10 min while anything is parked; refused entries on the security channel through the limiter.

`msg_dispatch.cpp:61` needs no change: its session usually stays, and its data is in memory for the next save. **Not covered:** a failed save of a session that stays online writes no block, so a crash before its next good save loads its older rows (HH-0528, accepted limit); a crash between two players' saves with no failed save (ticketed).

## Files

- **Layer 0:** `db/player_store.cpp`, `login_server.cpp/.h`.
- **Layer A:** new `unsaved_sessions.*`, `unsaved_file.*`, `unsaved_retry.*`, `db/player_health.*`, `cmd_unsaved.*` with CMakeLists.txt and both vcxproj files; `db/player_database.*` (error type, codes), `db/database_set.cpp` (timeout), `db/player_store.*`, `login_server.*`, `game.cpp/.h`, `player_persistence.*`, `game_timer.cpp`, `wmain.cpp`, `server_config.cpp`, both save-all commands, `cmd_shutdown.cpp`, the console command list, `build_tools/deploy.py`.
- **Layer B:** `wmain.cpp`, `player_persistence.*`, `unsaved_*`, `db/player_database.*`.

Order: 0, A (file and set, then the save result and down, then park and gates), B. Each is reviewed.
