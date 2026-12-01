# HH-0554: a save writes only the rows that changed

_Proposal 1, 2026-11-30 (server editor), for d-126. Nothing is edited. Builds on `hh-0505-failed-save.md` (A and B) and C1 of `hh-0514-linked-saves.md` (rows apart from their transaction, groups); the same code as HH-0514's C2, so one after the other._

## Measured (Release, Windows, the build slot held, synchronous FULL, scratch database, ms)

| | p50 | p95 | max |
|---|---|---|---|
| Today, one save, bag 50 and bank 50 | 1.37 | 2.49 | 11.6 |
| - the rows (15 prepares 0.04, binds 0.06, the rest SQLite) | 0.75 | 0.95 | 1.3 |
| - COMMIT | 0.64 | 1.32 | 10.7 |
| - COMMIT with synchronous OFF (comparison only) | 0.19 | 0.32 | 1.7 |
| Bank 1000 | 3.07 | 9.79 | 12.9 |
| Only the character row changed: cached UPDATE | 0.007 | 0.010 | 0.03 |
| - its COMMIT (far fewer pages) | 0.32 | 0.44 | 1.5 |
| 50 changed item rows, one upsert per row: prepared / cached | 0.17 / 0.10 | 0.22 / 0.16 | 0.31 / 0.21 |
| - batches of 8 / 32 / 64, cached | 0.083 / 0.077 / 0.099 | 0.14 | 0.16 / 0.21 / 0.17 |
| 100 magic rows, cached: 1 / 8 / 32 / 64 per statement | 0.093 / 0.070 / 0.062 / 0.078 | 0.11 | 0.22 |
| 5 changed item rows, cached, any batch | 0.011 | 0.011 | 0.08 |
| Reading all rows of a character (bag 50, bank 50) | 0.24 | 0.33 | 0.46 |
| Building and comparing 100 items and 320 values in memory | 0.002 | 0.002 | 0.02 |

- A save today: 1 UPDATE of 61 columns, 7 DELETEs, 320 fixed rows inserted again plus bag and bank; 15 statements prepared each time.
- *Derived:* with nothing changed **about 0.35 ms** instead of 1.4, with five changed rows the same; 100 changed item rows add 0.15. What is left is the flush of the commit, which only fewer commits reduce (C1's groups: 0.80 ms per player at 50 today).
- A cached statement gains more than a batch does. Batches above 32 gain nothing.

## Design

**1. What is remembered.** `saved_rows`: per table a sorted vector of (slot, the values as bound, 64-bit). It belongs to the session (`CClient`, a `unique_ptr`), so a relog, a takeover, a new login or another character starts with none, and a parked session keeps its own. *Derived:* about 22 KB with bag and bank at 50; a bank of 2000 about 320 KB.

**2. Unknown is read, never assumed.** A session starts *unknown*: the first save reads the seven tables back (0.24 ms) inside its own transaction and compares with that. Not from the login's load, and not with the `load_character_*` functions: they map merged item ids (HH-0533), sort out kept rows (HH-0538) and pack the slots, so their result is not what is stored. Every failure (a statement, the commit, a rollback of the group, an exception) makes it unknown again, so after a COMMIT whose outcome is doubtful nothing is trusted.

**3. One save.** Inside the caller's transaction (C1's `write_character_rows`):
   1. UPDATE of the character row, always, exactly one row or the save is refused (HH-0501, unchanged).
   2. Build the rows of now, the kept ones (`m_kept_items`, `m_kept_bank_items`, slots from 100000) among them; if unknown, read the stored ones.
   3. Per table: a merge over both sorted lists gives the upserts and the deletes.
   4. Deletes first, then upserts, in batches.
   5. The rows of now are kept as *pending*.

   After the COMMIT, and only then, `note_rows_committed` makes pending the remembered ones. In a group: for every member, at the same place where the blocks are lifted.

**4. The statements.** `INSERT INTO t(...) VALUES (...),(...) ON CONFLICT(character_name, slot) DO UPDATE SET c = excluded.c, ...`, never `INSERT OR REPLACE`. `DELETE FROM t WHERE character_name = ? COLLATE NOCASE AND slot IN (...)`. Batches of 32, 8 and 1, filled from the largest down; the slot column is `magic_index` / `skill_index` for three tables. At most 32 * 21 + 1 = 673 parameters.

**5. The cache.** `player_db::prepare_cached(sql)`: one statement per text, reset after each use (an open one would hold the transaction), used by the save only. Dropped in `set_player_connection(nullptr)`, before the connection closes. At most 7 tables x 2 kinds x 3 sizes + 1 = 43. Schemata prepares with `sqlite3_prepare_v2` (symbol in both libraries), so a schema change re-prepares by itself.

**6. One table description.** The seven tables are seven data rows (name, key column, value columns), so the diff, the reader and the writer are one piece of code each; the 450 lines of binds go. A function per item table turns a `CItem` into its values.

**7. Full rewrite stays as the test's reference only** (no switch in the product, d-049).

## What cannot go wrong, and why

- **A stale memory:** only `write_character_rows` writes the seven tables while the server runs (grep: `player_store.cpp`, and the insert of a new character in `login_server.cpp`; the config clamps update `characters` only). Deleting a character is refused while it is online or blocked.
- **A commit that fails, or succeeds but reports an error:** unknown, so the next save reads.
- **A group rolled back:** every member unknown.
- **A parked session, its retry, an accept:** same session object, same rule.
- **A kill:** nothing is remembered across processes.
- **An operator who edits these rows of an online character by hand:** today the next save overwrites it all; from then on only rows that also change in memory are. The edit survives until the player logs in again, and may then show. *To decide:* unsupported (recommended, the server must be stopped for edits), or compare with the database at each leave (+0.24 ms).

## Files

`db/player_store.*` (writer), new `db/saved_rows.*` (rows, diff; CMakeLists, vcxproj, filters), `db/player_database.*` (cache), `client.h/.cpp` (the member), `login_server.*` (commit point, single and group). No schema, protocol, client or shared change. `client.*` and `login_server.*` are other work's files too: ask first.

## Tests

On copies of player.db; a unit driver without `wmain.obj`.

1. Nothing changed: no row of the seven tables written (`sqlite3_changes`, and a trigger per table that would fail).
2. Each kind of change alone (item added, removed, moved, counted, worn, enchanted, position, equip, magic, skill, progress, bank): only its rows.
3. **Random:** 10,000 sequences of changes, good saves, failed saves (trigger, lock, refused COMMIT by a deferred key), groups with one failing member, parks and retries; after every good save the seven tables equal a full rewrite of the same client, value by value, kept rows and merged ids included. Seeded, on both platforms.
4. Foreign rows put in by hand before the first save (bad slot, extra slot, NULL, text in an integer column, a name in another letter case): gone or repaired after it.
5. COMMIT reported as failed although it is on disk: the next save reads and ends right.
6. Kill inside a group between the rows and the COMMIT, and after it.
7. A statement of the cache after `BEGIN IMMEDIATE` of another process, after a failed step, after VACUUM and after a schema change.
8. Close and reopen of the database: no statement outlives its connection.
9. Today's t_db, t_game, t_stop unchanged.
10. Measure: the table above before and after, groups of 1, 10 and 50; a stop of 1999.
11. Mutants: pending taken before the commit; unknown not set after a rollback, after a refused commit; a delete missing; a value missing in the comparison and in the DO UPDATE list, per column; a batch boundary off by one; a cached statement not reset.

## Beyond this ticket (proposals, not planned)

- **The spikes** (p95 to max of a COMMIT) are SQLite's automatic checkpoint, every 1000 pages inside some player's COMMIT (*by reading; the sizes fit*). Fewer pages make it rarer (about 1/8 as many pages for a quiet save, *derived*). Running it from the tick when no save is due would take it out of the saves.
- **The autosave:** 10 min per player, inside the main loop, each in its own commit; players who joined together come due together. Due saves of one pass as one C1 group.
- **synchronous NORMAL** is not proposed: a power cut could then take back commits after a block was lifted.
- `character_item_positions` and `character_item_equips` repeat what `character_items` holds for every filled slot. Dropping them is a schema decision.

## Decisions wanted

1. Operator edits of an online character: unsupported (recommended) or compared at each leave.
2. Order: before HH-0514's C2 (recommended: C2 then builds on the smaller writer) or after.
