# HH-0505: a failed save must not load older rows

_Proposal, 2026-11-30 (server editor). No code. The ticket keeps the ask. Everything is by reading unless marked._

## Today

- **Gap:** `delete_client` saves once, ignores the result and frees the character. The rows stay at the last good save (autosave is 10 min), so anything traded away since comes back. Every disconnect, timeout and kick goes through it (about 80 callers). HH-0503 covers only its first save: if the takeover's second save (inside `delete_client`, after relocating) fails, the new login loads the first one.
- **Stop:** a scheduled stop disconnects 15 players per 2 s through `delete_client`. Ctrl-C and window close run `save_all_players` once, then `~CGame` frees everyone. `save_all_players` counts a failed save as saved.
- **A save is all or nothing:** one transaction. Schemata refuses nested transactions and rolls back a failed commit, so `true` means committed. Safe to retry: it replaces the character's rows.
- **Cost of a failure:** Schemata's busy timeout is 5 s by default and `database_set` sets none, on the game thread. If `player.db` is locked, 100 disconnects would stall the server for over 8 minutes, and one save outlasts the 4.5 s that Windows gives a closing window.
- **2.20:** a failed send to the log server writes the character to a text file (`LocalSavePlayerData`, Game.cpp 2800, 38736), and losing the log server starts a shutdown (4179-4190). Game.cpp calls nothing that loads that file. So 2.20 keeps the data for an operator and stops admitting players. The design keeps both ideas and adds the block.

## Design: park the session, block the account, retry

1. **Park.** When `delete_client`'s save fails, the `CClient` is not freed: its slot is cleared and its socket closed as today, and the object moves to `unsaved_sessions` as a `unique_ptr`. It is already relocated and out of its party, so the retry repeats only the save. No copy, no second serializer.
2. **Block the account** (not only the character, because the block list is the account's). Refused while parked: enter game (before any takeover), delete character, and `request_init_player_handler` after its takeover loop; `load_player_data_from_db` refuses as the last line. The account can still see its character list and change its password. The result goes away by itself when the save succeeds.
3. **Retry** from the 1 s timer: one parked session per try, oldest first; on failure wait 1, 2, 4 ... up to 60 s. On success drain up to 20 a second.
4. **Database down.** After a failed save whose error is not that character's own data (begin, commit, busy, no connection), later disconnects park without trying, so one stall of 5 s is the cost of an outage and not one per player. A failure that the next session does not share is that character's own: it goes to the back and cannot hold up the others. While down, no new game entry is admitted (reason `server_error`).
5. **Bounds.** Nothing is ever dropped. While down nobody enters, so the parked are at most the players who were online, plus one per own-data failure; enter game also stops at 200 parked. Hard ceiling: `MaxClients` (2000) + 200 objects. Size per object: to be measured.
6. **Survive a restart.** A small file `db/unsaved_accounts.dat`, created at full size at boot so a full disk cannot stop a write in place, gets the account, character and time at parking and loses them at success. At boot it is read before the listeners open: those accounts are blocked with no data in memory. If it cannot be read or created, the server refuses to start. This covers a crash, a kill and a stop with the same block.
7. **Stop.** Scheduled stop: after the last disconnect it waits up to 30 s for the parked, then stops. Ctrl-C and close: save all, park the failures (first failure = the rest parked untried), one more try, within 3 s total; the retry needs a shorter busy timeout (proposed 1 s for this connection). What is still parked is logged and stays in the file. The auto-reboot (`game.init`) keeps the store. Its in-memory data is lost at exit; see question 1.
8. **Operator:** console `unsaved` lists them, `unsaved retry`, and `unsaved accept <account> confirm` gives up the parked data and unblocks with the stored rows. Logged on the security channel. It is the only way out for a block whose data died with the process.
9. **Config clamps** (`enforce_max_level`, `enforce_max_stat_value` and the base-stat reset) update offline rows in SQL, which a later parked save would overwrite. They are refused while anything is parked.

**What the player sees:** nothing at disconnect. At login, the existing failure reply with reason `server_error` (no protocol change). If that text is wrong for enter game, a new reason needs a protocol decision.

**What the log says:** error on park (account, character, database error), warn on each retry up to a limiter, log on success with the time parked, error every 10 min while anything is parked, warn (security) per refused login through the limiter, and error at stop with every name left. `saveall` and the stop line report saved and failed separately.

**Rejected:** a login block with no data kept (always loses the session); retry inside `delete_client` (stalls the game); keeping the player in the world (attackable, holds a slot, and the timeout fires again).

**Not covered:** a crash between two players' saves with no failed save (the autosave gap). A trade is not saved for both sides at once. Separate ticket.

## Files

New `unsaved_sessions.h/.cpp` and `cmd_unsaved.h/.cpp`, plus CMakeLists.txt and both vcxproj files. Changed: `game.cpp/.h` (delete_client, member), `login_server.cpp` (two entry gates, delete), `player_persistence.cpp/.h` (load gate, saved and failed counts), `game_timer.cpp` (retry, stop wait), `wmain.cpp` (boot read, stop), `db/player_store.cpp/.h` (the failed stage: the database or this character), `server_config.cpp` (clamps), `cmd_save_all.cpp`, `game_cmd_save_all.cpp`, the console command list. `msg_dispatch.cpp:61` needs no change (its session ends in `delete_client`). `login_server.*` waits for HH-0372.

Two layers, each reviewed: (A) steps 1-5 and 9, (B) steps 6-8. A alone closes the hole while the process lives; HH-0505 is done only with B.

## Test (Coordinator runs the server, agents the clients; no test hook in the code)

A script on a copy of the player database, opened by the test server:

1. Own-data failure: a trigger on `characters` that raises ABORT for one name. Drop an item, disconnect: entry refused, the other accounts play. Remove the trigger: saved within 60 s, login shows the item gone.
2. Database down: a second process holds `BEGIN IMMEDIATE`. Disconnect three clients: one stall, three parked, no entry. Release: all three drain.
3. Duplication: A trades an item to B, B autosaves, A disconnects while failing. A never gets in with the item.
4. Takeover whose second save fails (trigger that passes one update, then aborts).
5. Stop by `shutdown`, Ctrl-C and window close, and a kill while parked: the accounts are blocked after the restart, `unsaved accept` frees one.
6. Delete character and the config clamps while parked: refused.

## Questions

1. **Keep the data across a stop?** Proposed no: the block holds and the operator accepts the older rows. Yes means a serializer for the whole character (a rescue database fails with the same disk and the same constraints), roughly doubling layer B.
2. **Busy timeout** of the player connection: 1 s proposed, 5 s today.
3. **Refuse all entries while the database is down:** proposed yes, as 2.20 stopped admitting.
