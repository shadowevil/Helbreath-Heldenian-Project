// bot_party.h: bot parties (HH-0670, d-179: social, as players do; whoever accepts leads). The party messages as the server sends them,
// and the driver that asks, answers and leaves.

#pragma once

#include "bot_clock.h"
#include "bot_config.h"
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <vector>

namespace hb::bot_host
{

struct social_tick;

/// <summary>The bot's party as the server told it (party_manager.cpp): Party {event, result}, PartyMember {event, result, name} and
/// QueryJoinParty (an ask to join the bot's party, answered with RequestAcceptJoinParty; the answerer leads).</summary>
/// <tags>party, protocol</tags>
/// <remarks>In a party: create_result 1 (it leads), member_joined 1 (it joined, or someone joined it). Out: member_left naming it,
/// disbanded, cleared. already_in_party (7) refuses its own ask (the target is busy, in combat mode, or declined).</remarks>
class party_state
{
public:
	/// <summary>Applies a Notify (header included) the party cares about; the rest are ignored. own is the bot's character name.</summary>
	void on_notify(std::uint16_t code, const char* data, std::size_t size, std::string_view own);
	void reset();

	bool in_party() const { return m_in_party; }
	const std::vector<std::string>& members() const { return m_members; }
	/// <summary>The name of an ask to join the bot's party not yet taken, then cleared.</summary>
	std::optional<std::string> take_query();
	/// <summary>Counted since the session began: refusals of its own asks, joins, leaves.</summary>
	int refusals() const { return m_refusals; }
	int joins() const { return m_joins; }
	int leaves() const { return m_leaves; }

private:
	void on_result(const char* data, std::size_t size);
	void on_member(const char* data, std::size_t size, std::string_view own);
	/// <summary>Out of a party: counts a leave when it was in one.</summary>
	void left();

	bool m_in_party = false;
	std::vector<std::string> m_members;
	std::optional<std::string> m_query;
	int m_refusals = 0;
	int m_joins = 0;
	int m_leaves = 0;
};

/// <summary>The inviter's name in a QueryJoinParty: up to 10 bytes after the header, maybe unterminated (notify_sender.cpp).</summary>
std::string parse_query_name(const char* data, std::size_t size);

/// <summary>The chance a bot accepts an ask: accept_base + accept_per_sociability x sociability, held to 0..1.</summary>
double party_accept_chance(const party_settings& settings, double sociability);

/// <summary>A player a bot may ask at its spot: named, out of combat mode, within ask_radius_tiles, not asked within ask_cooldown_minutes
/// and not in its party.</summary>
struct party_candidate
{
	std::string name;
	int distance = 0;
	bool combat_mode = false;
};

/// <summary>The candidates it may ask now, in the order given; asked maps a lowercase name to when it was last asked.</summary>
std::vector<std::string> party_targets(const party_settings& settings, const std::vector<party_candidate>& seen,
	const std::map<std::string, bot_time>& asked, const std::vector<std::string>& members, bot_time now);

/// <summary>A bot's party for one session (HH-0670): answers every ask (after a human delay; a fight first, then declined after
/// answer_wait_seconds), asks a player at its spot now and then, withdraws an ask unanswered after ask_timeout_seconds, and leaves on a
/// spot change, a long time away from its hunt or a logout.</summary>
/// <tags>party, bot</tags>
class party_driver
{
public:
	void reset();
	void update(social_tick& tick);
	/// <summary>Asks to join name's party (the player leads): false when one is pending, it is in a party, or name was asked lately.</summary>
	bool ask(social_tick& tick, std::string_view name, std::string_view why);
	/// <summary>Leaves the party (or withdraws a pending ask) at once: an escape, a logout.</summary>
	void leave(social_tick& tick, std::string_view why);
	bool pending() const { return m_pending.has_value(); }

private:
	void answer_queries(social_tick& tick);
	void follow_ask(social_tick& tick);
	void maybe_ask(social_tick& tick);
	void maybe_leave(social_tick& tick);

	/// <summary>An ask to answer: who, the answer drawn, when it is due and when it came.</summary>
	struct query
	{
		std::string name;
		bool accept = false;
		bot_time due_ms = 0;
		bot_time came_ms = 0;
	};
	std::optional<query> m_query;
	/// <summary>Its own ask out: who and when.</summary>
	struct ask_out
	{
		std::string name;
		bot_time sent_ms = 0;
		int refusals_before = 0;
	};
	std::optional<ask_out> m_pending;
	std::map<std::string, bot_time> m_asked;   // lowercase name -> last ask (pruned once past ask_cooldown_minutes)
	std::map<std::string, bot_time> m_answered;   // lowercase inviter -> last answer (pruned once past answer_cooldown_seconds)
	bool m_leave_sent = false;                 // a leave is out: no second one until the party or the ask is gone
	bot_time m_next_check_ms = 0;
	bool m_was_in_party = false;
	std::string m_party_spot;                  // the spot key when it joined (empty: not at a spot)
	std::optional<bot_time> m_away_since_ms;   // off that spot since
};

} // namespace hb::bot_host
