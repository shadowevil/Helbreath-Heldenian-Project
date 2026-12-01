# HH-0514, section 7: trades save both, at most 3 in 10 s

_Section 7 of `../hh-0514-linked-saves.md` (d-120). Part of Layer C2._

When `confirm_exchange_item` has completed a trade, the two are linked and saved at once through the group save of section 3, with everyone linked to them. A failed save undoes nothing: the trade stays in memory, linked (section 4).

**The refusal.** The fourth completed trade of either player within 10 s is refused. The test stands at **one place**: in `confirm_exchange_item`, after both have confirmed and after the offer, weight and slot checks, directly before the loop that makes the first item. Nothing has been created, counted or moved there, so nothing can be half done, and it ends like the checks above it: `clear_exchange_status` for both, which unlocks every offered item and closes both windows. It is not tested when the window opens: the count may have expired by the time both confirm.

**Both are told,** by the existing `Notify::NoticeMsg` (free text, so protocol 6 stays), sent before the windows close. The player over the limit: "You have traded too fast. Try again in N seconds." The other: "<name> has traded too fast. Try again in N seconds." If both are over, each gets the first text. N is the longer of the two waits, rounded up. The client then shows its usual trade-cancelled lines.

**The count** is per player: the steady-clock times of the last completed trades, kept in `CClient`. Only completed trades count; a cancelled or refused one does not, so a refusal never extends itself. A takeover copies the times to the new session, or a forced relog would reset them. Gives, drops and pickups are not counted: they save nobody at once.

**Settings** (ruled): `trade.limit_count` (3) and `trade.limit_seconds` (10) in the server config, applied on reload, clamped to 1-100 and 1-600.

**d-100:** the one refusal here that honest play can meet, by the user's ruling: a player handing out items to more than three people in a row waits a few seconds. The offers return to their owners.

**Files (C2):** `item_manager.*`, `client.h`, `login_server.cpp` (takeover copy), `server_config.*` and its template.

**Tests:** three trades in 10 s complete and both sides are in the database after each (kill the server directly after each); the fourth is refused for either side, all items unlocked and unchanged on both, both texts seen; it succeeds N seconds later; cancelled trades do not count; a relog does not reset it; both over the limit; a reload changes it; a failed save at completion leaves the trade linked.
