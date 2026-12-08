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
#include <set>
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

/// <summary>A player a bot may ask at its spot: named, out of combat mode, of its own side, within ask_radius_tiles, not asked within
/// ask_cooldown_minutes and not in its party.</summary>
struct party_candidate
{
	std::string name;
	int distance = 0;
	bool combat_mode = false;
	bool same_side = true;   // the server refuses an ask across sides (party_manager.cpp, reason 3)
	bool fighting = false;   // a fight sign within party.invite_fight_memory_seconds: never invited mid-fight
	bool gm = false;         // the /online list tags it a GM (HH-0678): a bot never asks or invites one
};

/// <summary>Why a bot's party checks asked no one, counted per reason for the miss_log_seconds debug line. A check due while the bot
/// cannot ask counts its first reason once and waits for a moment it can; each player passed over counts its first reason.</summary>
/// <tags>party, bot, diagnostics</tags>
struct party_misses
{
	int checks = 0;        // checks that looked at the players in view
	int no_spot = 0;       // due off a hunting spot (travel, an errand, a rest)
	int fighting = 0;      // due mid-fight
	int busy = 0;          // due while leaving, with an ask out or to answer, or in a party
	int nobody = 0;        // checks with no player in view
	int bad_name = 0;      // players passed over: no name yet, or not one a request can carry
	int armed = 0;         // ... in combat mode
	int gm = 0;            // ... tagged a GM by the /online list
	int other_side = 0;    // ... of the other side
	int too_far = 0;       // ... past ask_radius_tiles
	int asked = 0;         // ... asked within ask_cooldown_minutes
	int member = 0;        // ... already in its party
	int chance = 0;        // checks that found someone but drew no ask (or invite)
	int refused = 0;       // asks the session would not send
	int armed_fighting = 0;   // players in combat mode passed over for an invite: fighting
	int threatened = 0;    // checks with no invite because something attacked it or walked at it
	int invite_taken = 0;  // players passed over for an invite: another bot invited them lately
	int invites = 0;       // invites whispered
	int invite_ends = 0;   // invites that ended with no ask: timed out, cut short, or never sent

	bool any() const;
	/// <summary>One line of the counts, for the debug log.</summary>
	std::string describe() const;
};

/// <summary>The candidates it may ask now, in the order given; asked maps a lowercase name to when it was last asked. Each one passed over
/// counts its first reason in misses, when given.</summary>
std::vector<std::string> party_targets(const party_settings& settings, const std::vector<party_candidate>& seen,
	const std::map<std::string, bot_time>& asked, const std::vector<std::string>& members, bot_time now, party_misses* misses = nullptr);

/// <summary>The players it may invite now: those passed over only for their combat mode (an ask would be refused) and not fighting.</summary>
std::vector<std::string> invite_targets(const party_settings& settings, const std::vector<party_candidate>& seen,
	const std::map<std::string, bot_time>& asked, const std::vector<std::string>& members, bot_time now, party_misses* misses = nullptr);

/// <summary>An invite out: whom, until when it waits, and whether the line went out (it goes once the weapon is away).</summary>
struct party_invite
{
	std::string name;
	bot_time until_ms = 0;      // until the line is queued: the hold's end; then the line's due time + chat.whisper_answer_ms + the wait
	bool said = false;
	bot_time hold_until_ms = 0;   // its own hold's end: a hold granted later (a player's ask) is never released with the invite
	bot_time hold_before_ms = 0;  // the hold's end before the invite (0: none): giving up cuts back to it, never past it
};

namespace invite_step
{
enum type
{
	wait,        // the line is out, or the weapon is not away yet
	say,         // the weapon is away: whisper the line now
	timed_out,   // no ask within party.invite_wait_seconds
	aborted,     // threatened or fighting: it stops waiting
};
}

/// <summary>The host's invites by target, shared by every bot: one invite per player per party.invite_target_cooldown_seconds, so a few
/// bots near one player never each whisper them.</summary>
/// <tags>party, bot, population</tags>
class invite_board
{
public:
	/// <summary>Whether no bot invited name within cooldown_ms (old entries are pruned here).</summary>
	bool free(std::string_view name, bot_time now, bot_time cooldown_ms);
	void claim(std::string_view name, bot_time now);
	/// <summary>Notes one of the host's own characters (at its entry into the game): the asks_first rule is for bots only.</summary>
	void note_bot(std::string_view name);
	bool is_bot(std::string_view name) const;

private:
	std::map<std::string, bot_time, std::less<>> m_last;   // lowercase name -> last invite
	std::set<std::string, std::less<>> m_bots;             // lowercase character names of the host's bots
};

/// <summary>Of two bots inviting each other, whether this one asks (the lower name, any case): the other waits for its ask.</summary>
bool asks_first(std::string_view own, std::string_view other);

/// <summary>An invite's next step (the ask coming back ends it elsewhere): aborted when threatened, timed out at until_ms, say once
/// sheathed and not yet said, else wait.</summary>
invite_step::type next_invite_step(const party_invite& invite, bot_time now, bool sheathed, bool threatened);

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
	/// <summary>Whether its invite to name is out.</summary>
	bool invited(std::string_view name) const;

private:
	void answer_queries(social_tick& tick);
	void follow_ask(social_tick& tick);
	void maybe_ask(social_tick& tick);
	void maybe_leave(social_tick& tick);
	/// <summary>Writes the miss counts as one debug line once miss_log_seconds passed since the last, and starts them again.</summary>
	void log_misses(social_tick& tick);
	/// <summary>Starts an invite to name: a hold of invite_wait_seconds (the weapon goes away) and the cooldown; false when refused.</summary>
	bool start_invite(social_tick& tick, const std::string& name);
	/// <summary>Moves the invite on: the line once sheathed, the end when it timed out or the bot is threatened.</summary>
	void follow_invite(social_tick& tick);
	/// <summary>Queues the invite line and starts the wait from when it is due out.</summary>
	void say_invite(social_tick& tick);
	/// <summary>Ends the invite with no ask: a line still queued is dropped and its own hold ends, so it hunts on.</summary>
	void end_invite(social_tick& tick, std::string_view why);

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
		bool to_invitee = false;   // the player it invited: a refusal (both asking at once) sets no cooldown
	};
	std::optional<ask_out> m_pending;
	std::optional<party_invite> m_invite;
	std::map<std::string, bot_time> m_asked;   // lowercase name -> last ask (pruned once past ask_cooldown_minutes)
	std::map<std::string, bot_time> m_answered;   // lowercase inviter -> last answer (pruned once past answer_cooldown_seconds)
	bool m_leave_sent = false;                 // a leave is out: no second one until the party or the ask is gone
	bot_time m_next_check_ms = 0;
	bool m_due_noted = false;                  // a check due while it cannot ask has counted its reason
	party_misses m_misses;
	std::optional<bot_time> m_misses_since_ms;
	bool m_was_in_party = false;
	std::string m_party_spot;                  // the spot key when it joined (empty: not at a spot)
	std::optional<bot_time> m_away_since_ms;   // off that spot since
};

} // namespace hb::bot_host
