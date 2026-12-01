# HH-0514: for C, from A/B

_What Layers A and B of HH-0505, as built, ask of Layer C. Added 2026-11-30 (server editor). By reading. The user's decisions (d-120) change none of them._

1. **Data in memory means parked or online.** `accept_all` takes every block without a parked session, so it would take an online one's. In A and B that is unreachable or harmless: `block_online` runs at the stop only, after the console; a put-back file can name an online account, whose next good save lifts the block. In C the block of a member set aside is all that stands between its partner's rows and a duplicate. The list, its wording and the count printed follow the same rule.
2. **`unsaved accept <account>` is refused while the account is online** (ruled 2026-11-30: C's rule): "online, its next good save lifts it". This replaces section 5's "drops its links" for online members: dropping them would let the partner commit with no block on disk, which is HH-0528.
3. **A failed group counts once** in the storage-failure count (section 7 of HH-0505). Counting each member would close entry for everyone after one failed group of five.
4. **No probe inside the group's transaction:** BEGIN IMMEDIATE does not nest. Roll back, then probe, then set aside. One commit has one write outcome, and every member gets its own time of the last good save.
5. **`before_save` runs once per group**, before its BEGIN, and does not count waiting blocks of its own members. The flush between (a) and (c) of section 4 holds the write lock for one file flush (8-28 ms mean, 63 ms worst, measured on 1 to 1000 blocks), so another writer of the player database waits that long, of its 1 s.
6. **The block list stays its own transaction**, outside the group. When only it fails, the member has committed: it is parked as today and gets no links back.
7. **A player who leaves while the group fails for a lock** is parked and blocked by A, although nothing was committed. Safe; section 4's "a short lock blocks nobody" holds for those who stay.
8. **The time of the last good save must survive an unblock while online** (B5, done in B). In C it decides which copy of a block is newer, and the operator reads it.

**The stop** (`../hh-0505-failed-save/stop.md`): B's loop runs over units, and C's unit is a group: the blocks of all its members are cleared together after its commit, and the deadline is looked at between groups only. A kill inside a group rolls it back and all its members stay blocked.

**To measure with test 12:** one transaction for many unlinked players at a stop, falling back to one by one after a failure. One flush instead of one per player; left out of B.
