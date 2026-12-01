# HH-0505: tests

**Operators: never replace `accounts.unsaved` while the server runs; stop it first.** A file swapped within 5 s, or renamed over in one step, is not noticed (accepted limit).

_The Coordinator runs the server, on a copy of player.db; agents run clients. Failures come from SQLite triggers and an outside lock on that copy, with no test hook in the code. A test driver of the units leaves `wmain.obj` out and never starts a server._

**Layer 0**
1. Delete a character while it is online: refused, the player keeps playing and saves. Delete *another* character of the account meanwhile: works.
2. Remove the row of an online character and create the name under another account (SQL): the first session's save fails, the other row is untouched.
3. A new character enters, plays, saves and reloads; a name entered in other letter case saves too.

**Layer A: result, down, gates**
4. Own data: a trigger aborts one name's update. Drop an item, disconnect: that account is refused, the others play. Remove the trigger: saved within a minute, login shows the item gone.
5. Lock held: BEGIN (IMMEDIATE) fails: `database`, not own data. Three disconnects: one stall, three parked, no entry; release: all drain.
6. 50 online, locked: measure the tick during autosave and save all.
7. Bad row: a database-class error for one character, with nobody else parked: the others still enter.
8. 200 sessions failing with a database-class error while one honest player saves: entry stays open. The same with a storage code and nobody else online: it opens again after 60 s.
9. Damage the probe's first row: the second row answers, the server is not down. An empty match is not a success.
10. With nobody online and the file locked: create account marks down; the next requests answer without a wait.
11. Block list only: a trigger on that table parks and later saves it.
12. Bind with an entry record issued before the outage: refused.
13. Duplication: A trades to B, B saves, A disconnects failing: A never loads with the item.
14. Takeover whose second save fails: the new bind is refused.
15. Two queues: 200 own-data sessions parked do not delay one database-kind session beyond its 5 s turn.
16. Reload with a lower level cap while parked: the saved row has the lower level, and nothing is sent to a reused slot.
17. Memory: parked object size, and 200 parked with their sockets released.

**Layer A: file and stop**
18. Every row of the reading table, both ways round, all-zero records, two copies valid and different, a leftover `.new`, wrong size, read-only, full, missing with and without accounts.
19. A kill between the two copies of a batch: blocked after the restart. A kill before a removal is written: still blocked.
20. Unknown slot: nobody enters; `unsaved discard-bad confirm` opens it; on Linux with stdin closed, `--discard-bad-blocks` does.
21. Redeploy over the file, and `deploy.py --dry-run`: neither replaced nor pruned.
22. Stop by `shutdown`, Ctrl-C and window close while down with 50 online, and a kill while parked: all blocked after the restart; `unsaved accept` and `--accept-unsaved` free one each.

23. Stop with one bad row among 20 online (probe works): 19 saved, one blocked. Stop while down with the lock released just before: all saved.
24. An unknown slot, then a run with parks and two restarts without `discard-bad`: still unknown, nothing of it overwritten.
25. `--accept-unsaved X:time` twice, with a wrong time, and `--discard-bad-blocks` with nothing unknown: the start is refused. `unsaved accept all confirm` frees every block loaded from the file and leaves one block with data in memory blocked; while down it is refused. Both options in one start work; with one of them matching nothing, the start is refused and nothing is changed.
26. Kill after B's save committed in the tick that parked A: A is blocked after the restart.
27. Five bad accounts retried past the 60 s: entry stays open; five others close it.
28. The block file fails (read-only, full) while saves of other accounts go on: the failure is logged, the saves continue, the batch is retried every 5 s and not per save, and the stop log names the accounts that are not on disk.

**Layer B**
29. A kill after the block batch, after the k-th commit, around a removal batch and at the end: after the restart each player is saved or blocked, never old and unblocked; blocked with good rows are at most those of the last 100 ms.
30. Deadline passed before the first save, in the middle, during the retries, appearing in mid-loop; none: everyone saved, however long.
31. A lock at the start and at player 10, released in between, with the event's lock wait; the whole stop measured.
32. One bad row among 20; all bad; down at the start and back at the probe.
33. The block file read-only, damaged, missing at the stop: the saves go on, the log names those not on disk. An online account blocked for another character (a put-back file) keeps that block.
34. B5: block, save, fail again: the time is the save's.
35. Measured with 50, 500 and 1999 players, Debug and Release: batch, saves, removals, the pool's stop, the close of the databases.
36. With clients: window close, logoff, Ctrl-C and then close; Linux SIGTERM and kill -9.
37. Mutants: the batch after the first save, a removal before its commit, the deadline ignored, a deadline for Ctrl-C, the lock wait not lowered, B5 reverted.
