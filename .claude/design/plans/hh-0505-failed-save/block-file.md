# HH-0505: the block file, the operator and the stop

_Sections 8, 9 and 11 of `../hh-0505-failed-save.md`._

## 8. The file

`accounts.unsaved`, in the folder of the opened player database. `.unsaved` goes into deploy's `PROTECTED_SUFFIXES` (read: its server protection does not cover the `db` folder), so it is safe wherever the database is inside `game/server`; a `deploy.py --dry-run` check shows it is neither replaced nor pruned.

**Layout.** A header, then region 1 with 8192 records, then region 2 with the same 8192. The two copies of a slot are half a file apart, so no sector or neighbouring write holds both. Records are 128 bytes (a divisor of 512), and each region starts on a multiple of 4096, so no record crosses a sector and a torn record is unlikely. A record has a magic value that differs for `blocked` and `empty`, the slot number, account, character, level, time of the last good save, kind and a checksum over all of it. An all-zero record has no magic and is *bad*, not empty.

**Creation.** Built at full size as `accounts.unsaved.new` with valid empty records, flushed, then renamed. A leftover `.new` is an unfinished creation: ignored and rebuilt. A half-built file therefore never carries the real name. (The `.new` name is not protected by deploy and need not be.)

**Flush.** The standard library has none: `_commit` on Windows, `fsync` (and the folder's, after the rename) elsewhere. The `#ifdef` stays confined to the flush and open helpers of `unsaved_file.cpp`.

**Writing.** Blocks are collected and written once at the end of the tick, and at a stop: all records into region 1, flush, all into region 2, flush. Two flushes per batch, whatever its size. The in-memory block holds from the moment of parking, so the delay matters only to a process killed inside that tick.
- **Order within the tick:** a save of *another* account first writes and flushes a waiting batch, and only then begins. So no row of B commits while A's block is still only in memory (B holding what A traded away). While down nothing commits, so a mass disconnect is still one batch. If that write fails, the save goes on: the failure is logged, and stopping all saves would lose more.
- A removal is written with the next batch, or after 5 s, and has no flush of its own: a late one fails safe (the account stays blocked).
- A slot is reused only when both its copies are empty on disk and flushed.
- Full, or a failed write: error log with the account, the memory block still holds, and the stop log names every account that is not on disk. A failed write is tried again every 5 s (not before each save). A block without a slot is no failed write: it waits for a freed slot and delays no other.
- A file deleted under the server is written again from memory (looked for every 5 s and before each write), unless something in it was unknown. If that fails and somebody puts a file back, it is not written: it counts as unreadable until it is read again (`discard-bad` or a restart).

**Reading**, before the listeners open:

| Region 1 | Region 2 | Meaning |
|---|---|---|
| blocked A | blocked A | A blocked |
| blocked A | empty | A blocked (a torn block or removal) |
| blocked A | blocked B | both blocked |
| blocked A | bad | A blocked |
| empty | bad | unknown |
| empty | empty | free |
| bad | bad | unknown |

`empty | bad` is unknown, because the bad copy may be the newer block. Rows are symmetric. Counts, slot numbers and names (non-empty, fitting the field; not today's rule for new names, or an older name's block would become an unknown slot and shut everyone out) are checked before use, and escaped in every log line; a record that fails them is bad. A slot of known meaning whose copies differ is rewritten in both regions after reading. When a slot's two copies name one account, the newer is chosen first, and only then compared with that account's other slots. **Never written before `discard-bad`:** an unknown slot, and any part of a file with a bad header or size, removals and second slots included. A refused start writes nothing, at its stop too. Its blocks of this run stay in memory, and the stop log names them as not on disk.

**Unknown** (any such slot, a bad header, a wrong size, an unreadable file): the server starts, loads what it can, logs an error that names the two ways out below, and admits nobody.

**No file:** created. With accounts in `player.db` this is logged as an error, because blocks may have been lost with it; with none (a first start), as a plain line. It does not stop entry: upgrading from a server without the file is the normal case.

**Stale blocks fail safe:** a crash between the commit and the removal, or a restored older `player.db`, leaves a block on good rows. The list shows the stored row beside it, so `accept` is an informed choice.

## 9. The operator

**Console:**
- `unsaved` lists each block with kind, time and level, whether its data is in memory, and the stored row's level and map.
- `unsaved accept <account> confirm` drops the parked data and unblocks with the stored rows; the account also leaves the counted list of section 7. It also frees an owner whom someone with the password and a save bug has blocked.
- `unsaved accept all confirm` does it for every block listed that has **no data in memory** (loaded from the file), after a stop during an outage. A block with data in memory stays: the retry saves it, or `unsaved accept <account> confirm` drops it by name. Refused while the database is down. It prints the count first and logs each account; blocks that arrive later are not covered.
- `unsaved discard-bad confirm` clears the unknown slots, keeps the valid ones and opens entry. The file as it was is kept first as `accounts.bad.unsaved` (`.bad.2`, ...; protected by its suffix); without that copy nothing is replaced. The new file is written first, under a free name; on any failure the names this call created are removed, so a refused start leaves nothing. A file that could not be *read* is read again and its blocks are added; if it still cannot be read, the discard is refused. The log says to clear the cause and restart first.
- Names are printed as they can be typed back: escaped, a space as `\x20`, any letter case; each block as `account:time`.

All are console only and logged on the security channel. There is no retry command; the timer does it.

**Startup option** `--discard-bad-blocks`: the same as `discard-bad`, once, at that start. Needed because the console can be absent: on Linux it reads stdin through `select`/`read` and `ServerConsole::init` fails when `tcgetattr` does (stdin is not a terminal: a service, a pipe, nohup), and on Windows when there is no console input handle; a server started that way has no commands. `wmain.cpp` already reads an option before anything starts (`--write-config-template`). For the same reason `--accept-unsaved <account>:<time>` does what `unsaved accept` does for one block, at the start; the time is the block's, as the log prints it. Left in a service file, neither may work twice: the start is **refused** when no such block exists (account and time), and when `--discard-bad-blocks` finds nothing unknown. Both options may be given together, and `--accept-unsaved` more than once: `--discard-bad-blocks` runs first, every option is checked before anything is changed, and one that matches nothing refuses the start with nothing changed. So does `--discard-bad-blocks` on a file that cannot be read, and `--accept-unsaved` alone on a damaged file (its removal could not be written). A service that restarts by itself then loops on the refused start, on purpose, until the option is taken out of its file.

## 11. The stop

**Layer A** (scheduled stop, Ctrl-C, window close, the auto-reboot):
1. If the database is down, one fresh probe. It works: down is cleared and everyone is saved normally. It fails: the blocks of all who are online are written in one batch, with the parked already there, and nothing more is tried in that save pass. A retry that succeeds later (the 20 s countdown) saves the player and removes the block.
2. Otherwise players are saved one by one. A `database` failure runs the probe. It works: that player's block joins the batch and the loop goes on. It fails: the blocks of that player and of everyone not yet saved are written in one batch, and the loop stops. An own-data failure joins the batch and the loop goes on. The batch is written before the next player's save (the order rule in section 8), and the last one before the databases close.
3. A block is removed when its player is saved. While the database works, each parked session gets one try too, until 2.5 s after the stop's saves began; the block file is written before those tries and after them.
4. The stop line reports saved and failed, and names account, character, level and time since the last good save of each blocked account, and whether the block is on disk.

No wait at a scheduled stop: the 20 s final countdown already runs the retry. The auto-reboot keeps the store (to confirm in A: no parked item points at an item config freed by `game.init`).

**Layer B, the timing:** the blocks of *all* online players are written in one batch first, whatever the state, and then cleared as each is saved (in memory, one removal batch at the end), so a kill at any point leaves blocks and not old rows. A deadline is checked between players: 2.5 s of the 4.5 s that Windows gives, the rest for closing. One more try only if time remains. Layer A looks at its deadline only between retries, so one that starts late into a fresh lock can pass 4.5 s (only removals are lost): B bounds it.

**What A leaves to B:** a kill during slow but successful saves, with no failure yet, leaves the unsaved players unblocked, as today.
