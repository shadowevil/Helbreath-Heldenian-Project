// bot_online.h: a bot's /online (HH-0678, d-175): the list the server answers with (online_view), the gate that keeps a bot from
// asking too often (online_gate) and the driver that asks as a player would, before it looks for a party or a trade partner and now and
// then at random. The pure parts are checked by --brain-check.

#pragma once

#include "bot_clock.h"
#include "bot_config.h"
#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace hb::bot_host
{

struct social_tick;

/// <summary>One player of the /online list: the name, the side as the host names it ("aresden", "elvine" or "none") and the GM tag.</summary>
/// <tags>online list, protocol</tags>
struct online_player
{
	std::string name;
	std::string side = "none";
	bool gm_tag = false;            // a GM in GM mode: a bot never asks one to party
	bool admin_invisible = false;
};

/// <summary>The host's name of a wire side (0 Traveller, 1 Aresden, 2 Elvine); anything else reads as "none".</summary>
std::string online_side_name(std::uint8_t side);

/// <summary>The /online list as the server last sent it, kept live by the deltas that follow a snapshot (the client's own rules, dialog_box_online_list.cpp).</summary>
/// <tags>online list, protocol, bot</tags>
/// <remarks>A list is complete at its last page: a first page starts a new one, a page without its last leaves the old list in place.</remarks>
class online_view
{
public:
	/// <summary>A Notify::OnlineList page (header included); true when it completed the list. Short or cut pages are ignored.</summary>
	bool on_list(const char* data, std::size_t size, bot_time now);
	/// <summary>A Notify::OnlineListDelta (header included); true when it changed the list. Ignored before the first list.</summary>
	bool on_delta(const char* data, std::size_t size);
	void reset();
	/// <summary>Sets the most entries a list under construction may hold (online.max_list_entries): past it the list is dropped, pages and all.</summary>
	void set_limit(std::size_t max_entries) { m_max_entries = max_entries; }

	bool has_list() const { return m_has_list; }
	/// <summary>Whether a list arrived and is younger than max_age_ms.</summary>
	bool fresh(bot_time now, bot_time max_age_ms) const { return m_has_list && !reached(now, m_received_ms + max_age_ms); }
	const std::vector<online_player>& players() const { return m_players; }
	/// <summary>The player of that name (any case), or nullptr.</summary>
	const online_player* find(std::string_view name) const;
	/// <summary>Players listed other than own_name.</summary>
	int others(std::string_view own_name) const;
	/// <summary>When the last complete list arrived (0 with none), and the server's cooldown it carried.</summary>
	bot_time received_ms() const { return m_received_ms; }
	std::uint32_t refresh_ms() const { return m_refresh_ms; }
	/// <summary>Lists completed since the session began.</summary>
	int lists() const { return m_lists; }

private:
	std::vector<online_player> m_players;
	std::vector<online_player> m_pending;
	std::size_t m_max_entries = 20000;
	bool m_overflow = false;   // the list being built passed the limit: its remaining pages are dropped, the old list stands
	bool m_has_list = false;
	bot_time m_received_ms = 0;
	std::uint32_t m_refresh_ms = 0;
	int m_lists = 0;
};

/// <summary>What the gate says about a /online now.</summary>
enum class online_verdict : std::uint8_t
{
	send,
	cooling,   // the cooldown, the server's refresh time or a back-off is not over
	capped,    // online.max_per_window sent within online.window_minutes
	waiting,   // one is out and unanswered
};

/// <summary>The bot-side limits on /online: a per-bot cooldown (never under the server's own, which silently drops an early one), a rate cap
/// within a window, one request out at a time, and a back-off that doubles with each request the server left unanswered.</summary>
/// <tags>online list, rate limit, back-off</tags>
/// <remarks>The server never refuses /online: a call inside its cooldown is dropped without a word (game_cmd_online.cpp). So "refused" means
/// no complete list within online.reply_wait_seconds: noted, backed off, never resent in a loop. The state outlives a relog (the process clock).</remarks>
class online_gate
{
public:
	online_verdict check(const online_settings& settings, bot_time now);
	/// <summary>A /online went out: it waits for the answer, and the cooldown starts.</summary>
	void sent(const online_settings& settings, bot_time now);
	/// <summary>A complete list arrived (the server's refresh_ms with it): the next may go no sooner than the server's cooldown, which is
	/// held to online.max_refresh_seconds so a forged value cannot silence the bot.</summary>
	void answered(const online_settings& settings, bot_time now, std::uint32_t refresh_ms);
	/// <summary>Gives up on an answer that took past online.reply_wait_seconds and backs off; true the once it does.</summary>
	bool expire(const online_settings& settings, bot_time now);
	/// <summary>Stops waiting (a relog: the answer will not come).</summary>
	void abandon() { m_waiting = false; }

	bool waiting() const { return m_waiting; }
	int unanswered() const { return m_unanswered; }
	/// <summary>No /online before this time.</summary>
	bot_time next_ms() const { return m_next_ms; }
	/// <summary>The seconds the back-off after the current run of unanswered requests lasts.</summary>
	int backoff_seconds(const online_settings& settings) const;

private:
	bool m_waiting = false;
	bot_time m_sent_ms = 0;
	bot_time m_next_ms = 0;
	int m_unanswered = 0;
	std::deque<bot_time> m_recent;   // sends within the window
};

/// <summary>Why a bot looks at the list.</summary>
namespace online_reason
{
enum type : std::uint8_t
{
	party,
	trade,
	random_look,
};
}

std::string_view online_reason_name(online_reason::type why);

/// <summary>What a check about to look for a party or a trade partner does about the list.</summary>
enum class online_look : std::uint8_t
{
	skip,    // switched off, the list is fresh, or the gate says no: the check goes on as it is
	wait,    // a request is out: the check waits for the answer
	maybe,   // the list is old and the gate allows a request: the bot draws its chance
};

/// <summary>The list-and-gate half of look_before: whether a bot at a party check or a trade shout skips the list, waits for an answer or may ask.</summary>
online_look online_look_decision(const online_settings& settings, const online_view& view, online_gate& gate, bot_time now);

/// <summary>The chance a bot asks at an old list: before_party_chance x sociability for a party, before_trade_chance x chattiness for a
/// trade, the random look's own chance x sociability (held to 0..1).</summary>
double online_look_chance(const online_settings& settings, online_reason::type why, double sociability, double chattiness);

/// <summary>A bot's use of /online across one session: it asks before it looks for a party or a trade partner when its list is old, and now
/// and then at random, within its gate.</summary>
/// <tags>online list, bot, social</tags>
class online_driver
{
public:
	void reset();
	/// <summary>Every tick in the game: notes the answer or its absence, and the random look.</summary>
	void update(social_tick& tick);
	/// <summary>Before a party check or a trade shout: when the list is old it may ask now (chance by sociability or chattiness, within the gate);
	/// true while the caller should hold its check for online.settle_seconds, so it reads the answer. Never true with a fresh list, a gate that
	/// says no, or switched off: a missing list never stalls the check beyond one settle.</summary>
	bool look_before(social_tick& tick, online_reason::type why);

	const online_gate& gate() const { return m_gate; }
	int requests() const { return m_requests; }
	int unanswered_total() const { return m_unanswered_total; }

private:
	/// <summary>Sends /online when the gate allows and the bot is free to type; false otherwise.</summary>
	bool send(social_tick& tick, online_reason::type why);

	online_gate m_gate;
	std::optional<bot_time> m_seen_received_ms;   // the arrival the gate was told of
	std::optional<bot_time> m_next_random_ms;   // none until the first tick after a login: then a random share of random_check_seconds away
	int m_requests = 0;
	int m_unanswered_total = 0;
};

} // namespace hb::bot_host
