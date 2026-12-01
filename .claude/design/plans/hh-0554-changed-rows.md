# HH-0554: a save writes only the rows that changed

_Proposal 2, 2026-11-30 (server editor), for d-126, with the review's P1 to P9. Nothing is edited. Builds on `hh-0505-failed-save.md` (A and B) and C1 of `hh-0514-linked-saves.md` (rows apart from their transaction, groups); the same code as HH-0514's C2, so one after the other._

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

**1. What is remembered.** `saved_rows`, a member of `CClient`: per table the cells as bound (64-bit), the slot first. A relog, a takeover or a new login starts with none; a parked session keeps its own. *Derived:* about 22 KB with bag and bank at 50; a bank of 2000 is the worst case, about 320 KB, twice that only between `write()` and the commit or failure (P9).

**2. Unknown is the resting state (P1).** `write()` moves the remembered rows out and drops an old pending **before its first statement**. The rows of now are *pending*, tagged with the number of their transaction (`player_db` counts the begins and remembers the last one committed). `note_ended(db)`, called after the COMMIT or its failure, adopts pending if its transaction is the last committed one and frees it otherwise. Who forgets it leaves *unknown*: slower, never wrong.

**3. Remembered rows are trusted only at the version they were stored at (P3, P4).** Read inside the transaction: `PRAGMA data_version` (changes when another connection commits), the number of our connection, and a count of the other writers of these tables. Any difference: unknown. So a hand edit of an online character, from any connection, is found and overwritten by the next save, as today; the earlier "unsupported" is withdrawn. The other writers (`insert_character_*`, `delete_character_data`) call `player_db::mark_rows_unknown()`; the rule stands in `player_store.h`: every writer of the seven tables is in `player_store.cpp` and takes the session or calls it. A replaced session never saves after the new one has loaded; a group refuses one character twice (C1).

**4. Unknown is read, never assumed (P5 to P7).** The save reads the seven tables back in its own transaction, 0.24 ms, every slot, negative ones and those above the limits too. Not through the `load_character_*` functions: they map merged ids (HH-0533), sort out kept rows (HH-0538) and pack the slots. A cell that is no integer (`cell_kind`), or the name in another spelling, cannot be compared: the table is cleared and written anew, with a warning. A read that fails fails the save (its success is not its row count). Two rows of now with one slot: refused as own data, as the primary key does today.

**5. One save**, inside the caller's transaction:
   1. UPDATE of the character row, always, changed or not: exactly one row or the save is refused (HH-0501). It costs 0.007 ms.
   2. The rows of now, kept ones (slots from 100000) among them; per table a merge gives upserts and deletes; deletes first.
   3. **Every batch must change exactly its rows (P2):** `changes()` equals the slots deleted or rows upserted. If not, the memory was wrong: a warning, and once more against what is read, in the same transaction. A second mismatch fails the save.
   4. The first failed step ends the save; the caller rolls back.

**6. The last save of a session compares (P2).** `verify_next()` before the save of a leave, a takeover and a stop (and so before a park): the rows are read even when they are trusted, and a difference between memory and database is a warning ("healed"). No wrong row outlives its session.

**7. Statements.** `INSERT ... VALUES (..),(..) ON CONFLICT(character_name, slot) DO UPDATE SET c = excluded.c, ...`, never `OR REPLACE`; `DELETE ... WHERE character_name = ? COLLATE NOCASE AND slot IN (...)`. Batches of 32, 8 and 1. At most 32 * 21 + 1 = 673 parameters.

**8. The cache (P8).** Schemata's own: `Connection::prepare_cached()`, for every statement of the player connection; the guard object gives a statement back reset on every exit, a failed one is closed. 256 kept, more than there are. Emptied before `set_player_connection` takes another connection or none, and by Schemata before the connection closes. An automatic rollback by SQLite (`RAISE(ROLLBACK)`, full disk) is noticed before the next statement, which is refused: no statement of a save runs outside its transaction.

**9. One description per table** (name, key column, value columns): reader, comparison and writer are one piece of code; 450 lines of binds go. The full rewrite lives in the test driver only (no switch, d-049).

## Files

`db/saved_rows.*` (new; CMakeLists, vcxproj, filters), `db/player_store.*`, `db/player_database.*`, `client.h` (the member), `login_server.cpp` (group commit, takeover), `game.cpp` (one line at the leave), `player_persistence.cpp` (one line at the stop). No schema, protocol, client or shared change.

## Tests

On copies of player.db; a unit driver without `wmain.obj`.

1. Nothing changed: no row of the seven tables written (`sqlite3_changes`, and a trigger per table that would fail).
2. Each kind of change alone (item added, removed, moved, counted, worn, enchanted, position, equip, magic, skill, progress, bank): only its rows.
3. **Random:** 10,000 sequences of changes, good saves, failed saves (trigger, lock, refused COMMIT by a deferred key), groups with one failing member, parks and retries; after every good save the seven tables equal a full rewrite of the same client, value by value, kept rows (one returning to the bag among them) and merged ids included. Seeded. Run again with the checks of P2 and P3 off in a mutant, so that they do not hide a wrong comparison.
4. Foreign rows before the first save and between two (extra, negative and too high slot, text, real, 64-bit values, the name in another letter case): as the full rewrite leaves them.
5. COMMIT reported as failed although it is on disk: the next save reads and ends right. A `RAISE(ROLLBACK)` at each statement: nothing is written outside the transaction. A failure at every statement. A forgotten note: unknown.
6. Kill inside a group between the rows and the COMMIT, and after it.
7. A cached statement after another process' lock, a failed step and a schema change. A remembered row removed behind the memory's back on our own connection: found by `changes()`, or by the last save.
8. Close and reopen of the database: no statement outlives its connection.
9. Today's t_db, t_game, t_stop unchanged.
10. Measure: the table above before and after, groups of 1, 10 and 50; a stop of 1999.
11. Mutants: each clause above left out, a value missing in the comparison and in the DO UPDATE list, batch boundaries, a forgotten group member.

## Known limits (review of 2026-12-01)

- Any other connection's commit to `player.db`, operator tools included, makes every online session read its rows once at its next save (L4).
- Follow-up (L2): a failed read in `read_rows` does not set the write outcome, so a read error alone never makes a down state.
- Follow-up (L3): the "healed" comparison holds the stored order against the order the rows are built in.
- Follow-up (L5): a login name in other letter case rewrites all seven tables once, with a warning each.

## Beyond this ticket (proposals, not planned)

- **The spikes** (p95 to max of a COMMIT) are SQLite's automatic checkpoint, every 1000 pages inside some player's COMMIT (*by reading; the sizes fit*). Fewer pages make it rarer (about 1/8 as many pages for a quiet save, *derived*). Running it from the tick when no save is due would take it out of the saves.
- **The autosave:** 10 min per player, inside the main loop, each in its own commit; players who joined together come due together. Due saves of one pass as one C1 group.
- **synchronous NORMAL** is not proposed: a power cut could then take back commits after a block was lifted.
- `character_item_positions` and `character_item_equips` repeat what `character_items` holds for every filled slot. Dropping them is a schema decision.
