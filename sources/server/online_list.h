#pragma once

class CGame;

/// <summary>The /online list (HH-0676): the snapshot a caller asks for, and the live join, leave and change updates sent to
/// the viewers whose list is open.</summary>
/// <remarks>Who a viewer sees is one rule for both: every player whose login is complete, bots included; an admin-invisible
/// GM only for a viewer of GameMaster or above, who also gets its admin_invisible flag. The GM detail (map, position,
/// vitals, level, stats) is in the snapshot alone, for a GM in GM mode.
///
/// A viewer is subscribed from the moment a snapshot is sent to it until online_cooldown_ms - online_delta_quiet_ms later
/// (28 s by default): the open dialog asks for the next snapshot online_cooldown_ms after the last, so a delta in the last
/// quiet window would only repeat what that snapshot brings. A closed dialog stops asking, so its subscription lapses on its
/// own; a logout ends it with the session.</remarks>
namespace hb::server::online_list
{
	/// <summary>Sends the caller the snapshot, as OnlineList pages of at most online_list_page_entries, and subscribes it to
	/// the updates. A failed send ends the snapshot. The page count is the number of entries sent, so a hidden GM cannot be
	/// inferred from it. refresh marks a snapshot the server pushed (viewer_changed): the client updates its list with it
	/// and never opens the dialog for it. Returns true when every page was sent (the caller then restarts the cooldown).</summary>
	/// <tags>online list, snapshot, paging, game master</tags>
	bool send_snapshot(CGame& game, int viewer_h, bool refresh = false);

	/// <summary>A player's login completed: subscribed viewers that may see it get "joined".</summary>
	/// <tags>online list, delta, login</tags>
	void player_joined(CGame& game, int client_h);

	/// <summary>A player is leaving: subscribed viewers that saw it get "left", and its own subscription ends.</summary>
	/// <tags>online list, delta, logout</tags>
	void player_left(CGame& game, int client_h);

	/// <summary>A player's side, GM mode or admin invisibility changed; was_invisible is its admin invisibility before the
	/// change. Each subscribed viewer gets "changed" when it saw the player before and after, "joined" or "left" when the
	/// change made it visible or hidden to that viewer, and nothing when it sees it neither time.</summary>
	/// <tags>online list, delta, side, gm mode, admin invisible</tags>
	void player_changed(CGame& game, int client_h, bool was_invisible);

	/// <summary>The viewer's own GM mode or admin invisibility changed, which changes what its list shows (the GM detail,
	/// its tag): when it was sent a list within the cooldown (and a short grace), it is pushed a fresh refresh snapshot at
	/// once, past the cooldown, and the cooldown starts again from it (only when the snapshot was sent whole). At most one
	/// push a second per viewer, a change in that second waiting for the next refresh, unless force (a lost privilege,
	/// which must never wait).</summary>
	/// <tags>online list, snapshot, gm mode, admin invisible</tags>
	void viewer_changed(CGame& game, int viewer_h, bool force = false);
}
