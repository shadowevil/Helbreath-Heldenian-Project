# HH-0505: the stop

_Section 11 of `../hh-0505-failed-save.md`._

**Layer A** (scheduled stop, Ctrl-C, window close, the auto-reboot):
1. If the database is down, one fresh probe. It works: down is cleared and everyone is saved normally. It fails: the blocks of all who are online are written in one batch, with the parked already there, and nothing more is tried in that save pass. A retry that succeeds later (the 20 s countdown) saves the player and removes the block.
2. Otherwise players are saved one by one. A `database` failure runs the probe. It works: that player's block joins the batch and the loop goes on. It fails: the blocks of that player and of everyone not yet saved are written in one batch, and the loop stops. An own-data failure joins the batch and the loop goes on. The batch is written before the next player's save (the order rule in section 8), and the last one before the databases close.
3. A block is removed when its player is saved. While the database works, each parked session gets one try too, until 2.5 s after the stop's saves began; the block file is written before those tries and after them.
4. The stop line reports saved and failed, and names account, character, level and time since the last good save of each blocked account, and whether the block is on disk.

No wait at a scheduled stop: the 20 s final countdown already runs the retry. The auto-reboot keeps the store (to confirm in A: no parked item points at an item config freed by `game.init`).

**What A leaves to B:** a kill during slow but successful saves leaves the unsaved players unblocked. A's 2.5 s covers the retries only, starts with the saves and not with the event, and is looked at between retries only. One save that meets a fresh lock takes 2.3-3.8 s (measured).

## Layer B (rulings B1-B5 accepted, 2026-11-30)

- **B1. A deadline only for the window close, logoff and OS shutdown events of Windows**, 3.0 s of its 4.5 s (closing took 30-50 ms, measured), counted from the event and read before each unit (the window can be closed during a stop that is already saving). Ctrl-C, SIGTERM and the console stop have no limit of their own, so they have no deadline, for the retries either: it would block honest players on a slow disk for nothing.
- **B2. Under the deadline the player connection waits 250 ms for a lock**, not 1 s, from the moment the event is seen. This bounds the saves and retries that begin after the event was seen; one that already waits for a lock keeps its 1 s. A main loop pass that stalls before the stop begins, and the batch, count against the 4.5 s too.
- **B3. Removals are written every 100 ms during the saves, unflushed**, and flushed once at the end. What was written survives a process kill, so at most those of the last 100 ms stay blocked with good rows. A removal follows its commit, which is on disk when it returns.
- **B4.** The unblocking of a stop's own blocks logs no line per player.
- **B5.** `unblock` keeps the time of the last good save of an account that is still online; only leaving drops it.

**Sequence:**
1. Collect everyone who is init-complete.
2. Block them all in memory and write one batch (two flushes). An account that is blocked already for another character keeps that block, which is logged with both names. If anything of it is not on disk, one line says so and the saves go on.
3. One probe if the database is down.
4. Unit by unit (one player; a group in HH-0514's C): stop at the deadline or when the database is down; save; a saved player's block is cleared in memory, removals as B3. A failed one keeps its block; nothing has to be written then.
5. The parked get one try each until the deadline.
6. What waits and the removals, flushed; the summary; the blocked by name.

**Not covered:** a stop saves everyone where they stand: what a leaving body gets (the relocation of `delete_client`, HH-0465's penalty) is not applied, nothing is lost or doubled by it; after a killed stop, saved and old characters are mixed, so items they traded may exist twice or be gone (`unsaved` and `unsaved accept all` say so; HH-0514); an uncaught exception or a crash (no stop runs). A scheduled shutdown disconnects the players before it.

**Files:** `wmain.cpp` (the time of the event), `player_persistence.*` (the sequence), `unsaved_sessions.*`, `unsaved_file.*` (a flushed removal batch), `db/player_database.*` (the lock wait). Order: helpers and B5; the sequence; the event. Before HH-0465.
