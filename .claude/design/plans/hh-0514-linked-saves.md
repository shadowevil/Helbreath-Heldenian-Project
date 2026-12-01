# HH-0514 and HH-0528: what passed between two players is saved together

_Proposal 1, 2026-11-30 (server editor). By reading unless marked. Nothing is edited. Builds on `hh-0505-failed-save.md`: its Layer A (result types, blocked set, block file, park, probe) and Layer B (stop) come first; this is Layer C._

## Today

- Each player is saved alone, every 10 min, at leave, at a takeover and at stops. `save_character_snapshot` has its own transaction. No transfer saves anyone.
- **HH-0514:** A trades X to B at 12:00, B's autosave commits at 12:01, the server dies at 12:02. A's rows still hold X: two of X. The other order destroys X.
- **HH-0528:** A's saves fail on its own data for hours, B's commit: any crash duplicates.
- **Transfers between players:**
  1. trade, `confirm_exchange_item` (item_manager.cpp 3894), both directions;
  2. give, `give_item_handler` (1132), one direction;
  3. **the ground:** drop, death drop (`penalty_item_drop`), an overflow or a refused give, crafting results that fall, then anyone's pickup. A ground item is memory only, so a crash loses it, but a *picked up* one duplicates exactly like a trade.

  No guild bank or party purse was found (one grep; C2 repeats it). Rewards are computed, not moved; own bank moves are inside one save.
- **Parked sessions make it wider:** HH-0505's retry saves parked A alone. If A holds what B gave and B is unsaved, a crash after the retry duplicates although A was blocked.

## Originals

2.20 `ConfirmExchangeItem` (hg220 Game.cpp 40966) moves the items and saves nobody; saves go per player to the log server as separate messages (autosave 3931, leave 2800). 3.82 (g382.cpp 42153; saves at 2646, 4317) is the same; a map-server change saves the one player (2.20 23369-23512, 3.82 21673-21878), and 3.82 has a GM save command (38911). So this is a fault 2.20 also has, which d-100 covers.

## Design: linked sessions, one transaction

**Rule: a transfer links the two sessions until both are committed, and linked sessions are committed in one transaction or not at all.** A crash then undoes it for both or keeps it for both. HH-0505's blocks cover what cannot be committed.

**1. Links.** New `save_links` (a `CGame` member): an undirected graph over a per-session save id (64-bit counter, never reused; not the slot, not `m_connection_id`, so it survives a park and HH-0465's detach). `link(a, b)` is called at the completion of a trade, at a give, and at the pickup of a ground item that came from a session.

**2. Ground items.** `CItem` gets a transient `m_from_session` and `m_from_commit` (not in the wire or the rows), set at every drop site that takes the item from a player (one helper around those `set_item` calls; monster drops, mining and fishing leave it 0). At pickup: link when that session still exists, online or parked, and has not committed since the drop. If it has committed, its rows already lack the item, so no link. The link is between sessions, so a stack that merges in the bag keeps it.

**3. Saving a group.** `save_player_data(client)` becomes: take the connected component of the client, one `player_begin`, the body of `save_character_snapshot` for each (the body is split from begin and commit, as transactions do not nest), one commit; then all members' links are removed and their save ids' commit counters go up. Without links it is a group of one, the work of today. The autosave timer of every committed member restarts, so a group does not save once per member. Fight-zone players, whom autosave skips (2.20 too), are saved when they are in a group, with the same row a `save all` writes.

**4. A group that cannot be saved** (this is HH-0528). Nothing was committed, so nothing is ahead and nothing is lost yet.
- *The database's failure* (BEGIN, lock, full, down): nothing is written to the block file. **A short lock blocks nobody**, the price the ticket feared. The next save tries the group again.
- *One member's failure* (`own_data`, or a `database` error in its statements while HH-0505's probe works): roll back, set that member aside, try the rest. Only when the rest would commit does the order matter: **(a)** run the rest's statements in a new transaction, up to the commit, **(b)** write and flush the failing member's block (`block_online`), **(c)** commit the rest; if that fails, the block is taken back. The failing one plays on; its next good save removes the block (`note_saved` already does). A crash leaves it blocked, and its old rows cannot be loaded without the operator.
- *The block file cannot be written:* the rest is not committed and stays linked. (Unlike HH-0505 test 28; nothing is ahead yet.)
- A member set aside keeps its links until it commits or is accepted.
- The block of a session that is **online counts as data in memory**: `unsaved accept all` skips it (the scratch code counts only parked ones), and the list says so.
- **Without links nothing changes:** a lone online session's failed save writes no block, its older rows duplicate nothing.

**5. HH-0505's calls.**
- `delete_client` saves the group; if it fails, only the leaving session is parked, the others stay online and linked to it.
- The retry of a parked session saves its component (online members included), so the hole above closes.
- `unsaved accept` drops the parked data and its links: the operator takes the rows as they are, and may thereby accept a duplicate, as today. The console names those it was linked to.
- **No linked session may be freed unsaved.** `delete_client(save = false)` on an init-complete session (init_data.cpp 201, 221) and the `m_is_on_server_change` branch are audited; a linked one is saved or parked.
- A takeover's save that commits only the group without the old session (it was set aside) is a failed takeover, refused as HH-0503.
- Layer B's stop: all blocks are written first as designed, then players are saved by group and each group's blocks are cleared together. The deadline never splits a group.

**6. Size.** Links live until the next committed save of any member. A war can chain many players through the ground: one commit instead of many, but in one stall. Splitting a group would break the rule, so there is no cap; above 50 members or 100 ms it is logged, and *measured before shipping* (test 12). If too long: save a growing group earlier.

**What a player notices:** nothing. No transfer is refused, delayed or limited (d-100).

**Why not simpler.** *Save both at the trade only:* the ground stays open. *Block at the first failed save (the ticket's idea):* decision 2; it does nothing for HH-0514. *Refuse transfers with a session whose save failed:* reaches honest play.

**For C, from A/B:** eight points and the stop, `hh-0514-linked-saves/from-a-b.md`; read before coding or reviewing C2 or C3.

## Layers and files

| Layer | What | Files |
|---|---|---|
| 0 (committed), A, B | HH-0505, unchanged | - |
| C1 | split the save body from its transaction; no behaviour change | `db/player_store.*`, `login_server.*` |
| C2 | links, ground origin, group save, set aside and block | new `save_links.*` (CMakeLists, Server.vcxproj and filters); `login_server.*`, `game.*`, `client.h/.cpp`, `item.h`, `item_manager.*`, `loot_manager.cpp`, `crafting_manager.cpp`, `magic_manager.cpp`, `status_effect_manager.cpp` (drop sites), `connection_monitor.cpp`, `unsaved_sessions.*` (retry, accept) |
| C3 | the stop, the save-all paths, the unsaved deletes | `wmain.cpp`, `player_persistence.*`, `unsaved_*`, `init_data.cpp` |

C1 to C3 ship together; each is reviewed (Opus). No client, protocol, shared or database change. HH-0465 touches `game.*`, `client.*`, `login_server.*` and `init_data.cpp` too: one after the other.

## Tests

On a copy of player.db; the Coordinator runs and kills the server, agents run clients. "Kill" is a hard kill. Items are counted over all bags and banks.

1. Trade, then force one side's autosave, kill: both rows have the trade. Both orders. Kill before any save: neither has it.
2. Kill inside the group's transaction: neither.
3. Give, drop and pickup, death drop, refused give that falls, crafting result that falls, gold and arrows split and merged: as 1.
4. A drops, A saves, B picks up: no link. A drops, B picks up, A logs out: B is saved with A.
5. Chain A-B-C: any save commits all three.
6. Trigger on A's row (HH-0528): trade to B, B saves: A is in the block file before B's commit (kill between (b) and (c): A blocked, B old; after (c): A blocked, B new). Remove the trigger, A autosaves: unblocked.
7. Outside lock during a group autosave: nobody blocked, saved at the next. Kill during the lock: nobody blocked, rows consistent.
8. Trigger on A, block file read-only: B is not committed; B leaves: parked.
9. A receives from B, A leaves failing (parked), B plays on unsaved; the trigger goes away: the retry commits A and B together; kill: one item.
10. `unsaved accept` of a linked parked session; a takeover of a linked session; `shutdown` with three groups, one failing.
11. Failed save of a session without links: no block.
12. Measure: one save alone, groups of 2, 20, 200, 2000 (a unit driver without `wmain.obj`), Debug and Release. Unmeasured today.
13. Mutants, each must fail a test: link missing at trade, give, pickup; links cleared before commit; block after commit; retry without the component. Windows and Linux.

## Decisions (the user's)

1. **Close the ground too, or only trade and give?** *Recommended:* the ground too; otherwise the exploit moves there.
2. **HH-0528: a block only when a linked player would be committed without it?** *Recommended:* yes. A block at every failed online save blocks players for a lock and a crash and protects nothing more.
3. **When the block file cannot be written: hold back the linked players' saves, or commit them?** *Recommended:* hold back. Committing risks the duplicate; holding risks losing the outage's play on a crash, for both alike.
4. **Also save both at once when a trade completes?** *Recommended:* no, for now. It would make a completed trade survive a crash, which the originals do not, at one commit per trade; decide again with test 12's numbers.
