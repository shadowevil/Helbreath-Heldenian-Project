// bot_party.cpp: the party messages and the party driver. Notes: bot_party.h.

#include "bot_party.h"
#include "bot_chat.h"
#include "bot_log_channels.h"
#include "bot_session.h"
#include "bot_social.h"
#include "bot_pack.h"
#include "bot_tasks.h"
#include "bot_wire.h"
#include "bot_thoughts.h"
#include "log.h"
#include "net_constants.h"
#include "net_messages.h"
#include "packet/shared_packets.h"
#include <algorithm>
#include <format>
#include <utility>

namespace hb::bot_host
{

namespace net = hb::shared::net;

/// <summary>Whether name (lowercase) was asked within ask_cooldown_minutes.</summary>
static bool asked_lately(const party_settings& settings, const std::map<std::string, bot_time>& asked, const std::string& key, bot_time now)
{
	const auto last = asked.find(key);
	return last != asked.end() && !reached(now, last->second + static_cast<bot_time>(settings.ask_cooldown_minutes) * 60000);
}

/// <summary>Whether name is among the members.</summary>
static bool has_member(const std::vector<std::string>& members, std::string_view name)
{
	return std::any_of(members.begin(), members.end(), [name](const std::string& member) { return same_name(member, name); });
}

std::string parse_query_name(const char* data, std::size_t size)
{
	constexpr std::size_t header = sizeof(hb::net::PacketHeader);
	constexpr std::size_t max_name = hb::shared::limits::CharNameLen - 1;
	if (size <= header) return {};
	const char* name = data + header;
	const char* end = name + std::min(size - header, max_name);
	return std::string(name, std::find(name, end, '\0'));
}

double party_accept_chance(const party_settings& settings, double sociability)
{
	return std::clamp(settings.accept_base + settings.accept_per_sociability * sociability, 0.0, 1.0);
}

bool party_misses::any() const
{
	return checks + no_spot + fighting + busy > 0;
}

std::string party_misses::describe() const
{
	return std::format("{} checks ({} with nobody in view, {} drew no ask); due off a spot {}, mid-fight {}, busy {}; players passed over: "
		"no name {}, GM {}, armed {}, other side {}, too far {}, asked lately {}, in its party {}; asks or invites not sent {}; "
		"invites {} ({} ended with no ask), not invited: armed and fighting {}, it threatened {}, invited by another bot lately {}", checks, nobody, chance, no_spot, fighting, busy, bad_name, gm, armed, other_side,
		too_far, asked, member, refused, invites, invite_ends, armed_fighting, threatened, invite_taken);
}

bool invite_board::free(std::string_view name, bot_time now, bot_time cooldown_ms)
{
	std::erase_if(m_last, [&](const auto& entry) { return reached(now, entry.second + cooldown_ms); });
	return !m_last.contains(ascii_lower(name));
}

void invite_board::claim(std::string_view name, bot_time now)
{
	m_last[ascii_lower(name)] = now;
}

void invite_board::note_bot(std::string_view name)
{
	if (!name.empty()) m_bots.insert(ascii_lower(name));
}

bool invite_board::is_bot(std::string_view name) const
{
	return m_bots.contains(ascii_lower(name));
}

bool asks_first(std::string_view own, std::string_view other)
{
	return ascii_lower(own) < ascii_lower(other);
}

/// <summary>The first reason a candidate cannot be asked, as the counter it adds to; nullptr when it can be.</summary>
static int* pass_over(const party_settings& settings, const party_candidate& candidate, const std::map<std::string, bot_time>& asked,
	const std::vector<std::string>& members, bot_time now, party_misses& misses)
{
	if (!is_valid_whisper_name(candidate.name)) return &misses.bad_name;
	if (candidate.gm) return &misses.gm;
	if (candidate.combat_mode) return &misses.armed;
	if (!candidate.same_side) return &misses.other_side;
	if (candidate.distance > settings.ask_radius_tiles) return &misses.too_far;
	if (asked_lately(settings, asked, ascii_lower(candidate.name), now)) return &misses.asked;
	if (has_member(members, candidate.name)) return &misses.member;
	return nullptr;
}

std::vector<std::string> party_targets(const party_settings& settings, const std::vector<party_candidate>& seen,
	const std::map<std::string, bot_time>& asked, const std::vector<std::string>& members, bot_time now, party_misses* misses)
{
	party_misses scratch;
	party_misses& counts = misses ? *misses : scratch;
	std::vector<std::string> names;
	for (const party_candidate& candidate : seen)
	{
		if (int* reason = pass_over(settings, candidate, asked, members, now, counts))
		{
			++*reason;
			continue;
		}
		names.push_back(candidate.name);
	}
	return names;
}

std::vector<std::string> invite_targets(const party_settings& settings, const std::vector<party_candidate>& seen,
	const std::map<std::string, bot_time>& asked, const std::vector<std::string>& members, bot_time now, party_misses* misses)
{
	std::vector<std::string> names;
	party_misses ignored;
	for (const party_candidate& candidate : seen)
	{
		if (!candidate.combat_mode) continue;
		if (candidate.fighting)
		{
			if (misses) ++misses->armed_fighting;
			continue;
		}
		party_candidate unarmed = candidate;
		unarmed.combat_mode = false;
		if (!pass_over(settings, unarmed, asked, members, now, ignored)) names.push_back(candidate.name);
	}
	return names;
}

invite_step::type next_invite_step(const party_invite& invite, bot_time now, bool sheathed, bool threatened)
{
	if (threatened) return invite_step::aborted;
	if (reached(now, invite.until_ms)) return invite_step::timed_out;
	return sheathed && !invite.said ? invite_step::say : invite_step::wait;
}

/// <summary>Whether it fights, a monster swings at it, or one walks at it (the pack's closing rule): an invite never starts then, and one
/// under way ends. An idle monster beside it (a training dummy) is no threat.</summary>
static bool threatened(const social_tick& tick)
{
	if (tick.fighting || monster_attacks_me(tick.session, tick.now, tick.config.escape.attacker_memory_ms)) return true;
	const navigator& nav = tick.session.navigation();
	const auto npcs = nav.view().npcs();
	return std::any_of(npcs.begin(), npcs.end(),
		[&](const seen_entity* npc) { return closing_in(*npc, nav.position(), tick.now, tick.config.pack); });
}

/// <summary>Whether a player shows a fight sign within memory_ms: their swing at a monster, or a monster's swing at their tile.</summary>
static bool player_fighting(const world_view& view, const seen_entity& player, bot_time now, bot_time memory_ms)
{
	const auto recent = [&](const std::optional<bot_time>& at) { return at && !reached(now, *at + memory_ms); };
	const auto npcs = view.npcs();
	return std::any_of(npcs.begin(), npcs.end(), [&](const seen_entity* npc)
	{
		return (npc->player_id == player.id && recent(npc->player_last_ms)) || (recent(npc->swung_ms) && npc->swung_at == player.tile);
	});
}

void party_state::reset()
{
	*this = party_state{};
}

std::optional<std::string> party_state::take_query()
{
	return std::exchange(m_query, std::nullopt);
}

void party_state::on_notify(std::uint16_t code, const char* data, std::size_t size, std::string_view own)
{
	switch (code)
	{
	case net::Notify::QueryJoinParty:
	{
		std::string name = parse_query_name(data, size);
		if (!name.empty()) m_query = std::move(name);
		return;
	}
	case net::Notify::Party:
		on_result(data, size);
		return;
	case net::Notify::PartyMember:
		on_member(data, size, own);
		return;
	default:
		return;
	}
}

void party_state::left()
{
	if (m_in_party) ++m_leaves;
	m_in_party = false;
	m_members.clear();
}

void party_state::on_result(const char* data, std::size_t size)
{
	const auto* notify = hb::net::PacketCast<hb::net::PacketNotifyPartyResult>(data, size);
	if (!notify) return;
	switch (notify->event)
	{
	case net::party_event::create_result:
		if (notify->result == 1 && !m_in_party)
		{
			m_in_party = true;
			++m_joins;
		}
		return;
	case net::party_event::disbanded:
	case net::party_event::cleared:
		left();
		return;
	case net::party_event::already_in_party:
		++m_refusals;
		return;
	default:
		return;
	}
}

void party_state::on_member(const char* data, std::size_t size, std::string_view own)
{
	const auto* notify = hb::net::PacketCast<hb::net::PacketNotifyPartyMember>(data, size);
	if (!notify) return;
	const std::string name = read_fixed(notify->name);
	const bool self = same_name(name, own);
	if (notify->event == net::party_event::member_joined)
	{
		if (notify->result != 1)
		{
			if (self) ++m_refusals;   // its join failed
			return;
		}
		if (!m_in_party) ++m_joins;
		m_in_party = true;
		if (!self && !has_member(m_members, name)) m_members.push_back(name);
	}
	else if (notify->event == net::party_event::member_left)
	{
		if (self)
		{
			left();
			return;
		}
		std::erase_if(m_members, [&name](const std::string& member) { return same_name(member, name); });
	}
}

void party_driver::reset()
{
	*this = party_driver{};
}

bool party_driver::ask(social_tick& tick, std::string_view name, std::string_view why)
{
	const party_state& party = tick.session.social().party;
	if (!tick.config.party.enabled || m_pending || party.in_party() || !is_valid_whisper_name(name)) return false;
	const std::string key = ascii_lower(name);
	// The player it invited answered in chat: it asks them instead (the cooldown its invite set does not count)
	const bool to_invitee = invited(name);
	if ((!to_invitee && asked_lately(tick.config.party, m_asked, key, tick.now)) || !tick.session.request_party(name)) return false;
	m_asked[key] = tick.now;
	m_pending = ask_out{std::string(name), tick.now, party.refusals(), to_invitee};
	if (to_invitee) m_invite.reset();   // its hold stays on for the ask
	think(thought_kind::social, tick.account(), std::format("party: asks to join {} ({})", name, why));
	return true;
}

bool party_driver::invited(std::string_view name) const
{
	return m_invite && same_name(m_invite->name, name);
}

void party_driver::leave(social_tick& tick, std::string_view why)
{
	const party_state& party = tick.session.social().party;
	if ((!party.in_party() && !m_pending) || m_leave_sent) return;
	tick.session.leave_party();   // also withdraws a pending ask (party_manager.cpp)
	m_leave_sent = party.in_party();   // an ask withdrawn is done at once; a party left waits for the server's word
	think(thought_kind::social, tick.account(), std::format("party: {} ({})", party.in_party() ? "leaves its party" : "withdraws its ask", why));
	m_pending.reset();
}

void party_driver::update(social_tick& tick)
{
	answer_queries(tick);
	follow_ask(tick);
	follow_invite(tick);
	maybe_leave(tick);
	maybe_ask(tick);
}

void party_driver::answer_queries(social_tick& tick)
{
	const party_settings& settings = tick.config.party;
	social_inbox& inbox = tick.session.social();
	if (auto name = inbox.party.take_query())
	{
		// The server has no timeout: every ask gets an answer, a no included (a newer ask replaces an older one, as in the client)
		const bot_time cooldown = static_cast<bot_time>(settings.answer_cooldown_seconds) * 1000;
		std::erase_if(m_answered, [&](const auto& entry) { return reached(tick.now, entry.second + cooldown); });
		const std::string key = ascii_lower(*name);
		if (m_answered.contains(key))
		{
			// Asked again soon after an answer: a no at once and no hold, so asking over and over never keeps it from its hunt
			tick.session.answer_party(false);
			hb::logger::log<hb::log_channel::brain>("{}: party: declines {}'s ask (asked again within {} s)", tick.account(), *name,
				settings.answer_cooldown_seconds);
			if (m_query && same_name(m_query->name, *name)) m_query.reset();   // only the repeat: another player's ask still gets its answer
			return;
		}
		// The player it invited: its own invite answered, so it takes the ask (no roll, and its invite's hold covers it)
		const bool answered_invite = invited(*name);
		if (answered_invite)
		{
			hb::logger::log<hb::log_channel::brain>("{}: party: {} answered its invite", tick.account(), *name);
			m_invite.reset();
		}
		bool accept = settings.enabled && !tick.leaving && (answered_invite || tick.chance(party_accept_chance(settings, tick.traits.sociability)));
		// No hold left in the window: it would not put its weapon away
		if (accept && !answered_invite) accept = tick.social.hold(tick, "a party ask");
		m_query = query{std::move(*name), accept, tick.now + tick.paced(settings.answer_delay_min_ms, settings.answer_delay_max_ms), tick.now};
	}
	if (!m_query || !reached(tick.now, m_query->due_ms)) return;
	bool accept = m_query->accept && !tick.leaving;
	if (accept && tick.fighting)
	{
		if (!reached(tick.now, m_query->came_ms + static_cast<bot_time>(settings.answer_wait_seconds) * 1000)) return;   // after the fight
		accept = false;
	}
	tick.session.answer_party(accept);
	m_answered[ascii_lower(m_query->name)] = tick.now;
	think(thought_kind::social, tick.account(), std::format("party: {} {}'s ask", accept ? "accepts" : "declines", m_query->name));
	if (accept && m_party_spot.empty()) m_party_spot = tick.spot;
	m_query.reset();
}

void party_driver::follow_ask(social_tick& tick)
{
	if (!m_pending) return;
	const party_state& party = tick.session.social().party;
	if (party.in_party())
	{
		think(thought_kind::social, tick.account(), std::format("party: joined {}'s party", m_pending->name));
		m_party_spot = tick.spot;
		m_pending.reset();
		return;
	}
	if (party.refusals() != m_pending->refusals_before)
	{
		hb::logger::log<hb::log_channel::brain>("{}: party: {} did not take its ask", tick.account(), m_pending->name);
		if (m_pending->to_invitee) m_asked.erase(ascii_lower(m_pending->name));   // both asked at once: no cooldown on a race
		m_pending.reset();
		return;
	}
	if (reached(tick.now, m_pending->sent_ms + static_cast<bot_time>(tick.config.party.ask_timeout_seconds) * 1000))
	{
		leave(tick, std::format("{} did not answer in {} s", m_pending->name, tick.config.party.ask_timeout_seconds));
	}
}

void party_driver::maybe_leave(social_tick& tick)
{
	const party_state& party = tick.session.social().party;
	if (party.in_party() && !m_was_in_party && m_party_spot.empty()) m_party_spot = tick.spot;   // joined some other way
	m_was_in_party = party.in_party();
	if (!party.in_party())
	{
		m_party_spot.clear();
		m_away_since_ms.reset();
		m_leave_sent = false;
		return;
	}
	if (tick.leaving)
	{
		leave(tick, "logging out");
		return;
	}
	if (tick.spot == m_party_spot)
	{
		m_away_since_ms.reset();
		return;
	}
	// Another spot: it moved on, so it leaves. Off any spot (an errand, a rest): after the grace
	if (!tick.spot.empty() && !m_party_spot.empty())
	{
		leave(tick, std::format("moved from {} to {}", m_party_spot, tick.spot));
		return;
	}
	if (!m_away_since_ms) m_away_since_ms = tick.now;
	if (reached(tick.now, *m_away_since_ms + static_cast<bot_time>(tick.config.party.leave_grace_seconds) * 1000))
	{
		leave(tick, "away from its party's spot");
	}
}

void party_driver::maybe_ask(social_tick& tick)
{
	const party_settings& settings = tick.config.party;
	if (!settings.enabled) return;
	log_misses(tick);
	if (!reached(tick.now, m_next_check_ms)) return;
	// A check due while it cannot ask waits for a moment it can (most of a hunt is fighting: a check spent mid-fight was lost)
	const party_state& party = tick.session.social().party;
	int* blocked = tick.spot.empty() ? &m_misses.no_spot : tick.fighting ? &m_misses.fighting
		: (tick.leaving || m_pending || m_query || m_invite || party.in_party()) ? &m_misses.busy : nullptr;
	if (blocked)
	{
		if (!std::exchange(m_due_noted, true)) ++*blocked;
		return;
	}
	m_due_noted = false;
	// With an old list it may ask who is on first (as a player opens /online before looking for a party): the check waits a moment for the
	// answer, then goes on with or without it
	// and only with someone in view to ask or invite
	if (!tick.session.navigation().view().players().empty() && tick.social.online().look_before(tick, online_reason::party))
	{
		m_next_check_ms = tick.now + static_cast<bot_time>(tick.config.online.settle_seconds) * 1000;
		return;
	}
	m_next_check_ms = tick.now + static_cast<bot_time>(settings.ask_check_seconds) * 1000;
	++m_misses.checks;
	const bot_time ask_cooldown = static_cast<bot_time>(settings.ask_cooldown_minutes) * 60000;
	std::erase_if(m_asked, [&](const auto& entry) { return reached(tick.now, entry.second + ask_cooldown); });
	const navigator& nav = tick.session.navigation();
	const tile_pos self = nav.position();
	const std::string own_side = tick.session.character().side();
	const bot_time fight_memory = static_cast<bot_time>(settings.invite_fight_memory_seconds) * 1000;
	// A fresh /online list tells a GM from a player; the side stays the one in view (the live truth)
	const online_view& list = tick.session.social().online;
	const bool use_list = tick.config.online.enabled && tick.config.online.use_list
		&& list.fresh(tick.now, static_cast<bot_time>(tick.config.online.fresh_seconds) * 1000);
	std::vector<party_candidate> seen;
	for (const seen_entity* player : nav.view().players())
	{
		const online_player* listed = use_list ? list.find(player->name) : nullptr;
		seen.push_back({player->name, chebyshev(player->tile, self), player->combat_mode, player->side == own_side,
			player_fighting(nav.view(), *player, tick.now, fight_memory), listed && listed->gm_tag});
	}
	if (seen.empty()) ++m_misses.nobody;
	// The chance is drawn only when someone can be asked (or invited), so a check is not spent on a roll with nobody there
	const auto names = party_targets(settings, seen, m_asked, party.members(), tick.now, &m_misses);
	const bool inviting = names.empty();
	std::vector<std::string> invitees;
	if (inviting && settings.invite_enabled && tick.config.chat.enabled)
	{
		invitees = invite_targets(settings, seen, m_asked, party.members(), tick.now, &m_misses);
		const bot_time board_cooldown = static_cast<bot_time>(settings.invite_target_cooldown_seconds) * 1000;
		m_misses.invite_taken += static_cast<int>(std::erase_if(invitees,
			[&](const std::string& name) { return tick.invites && !tick.invites->free(name, tick.now, board_cooldown); }));
		if (!invitees.empty() && threatened(tick))
		{
			++m_misses.threatened;
			return;
		}
	}
	const auto& pool = inviting ? invitees : names;
	if (pool.empty()) return;
	if (!tick.chance(settings.ask_chance * tick.traits.sociability))
	{
		++m_misses.chance;
		return;
	}
	const std::string& name = pool[static_cast<std::size_t>(std::uniform_int_distribution<std::size_t>(0, pool.size() - 1)(tick.random))];
	const bool sent = inviting ? start_invite(tick, name) : ask(tick, name, std::format("hunting {}", tick.spot));
	if (!sent) ++m_misses.refused;
}

bool party_driver::start_invite(social_tick& tick, const std::string& name)
{
	// The hold covers the whole invite: the line's delay (reply delay at the slowest pace, typing a full line), the whisper handshake,
	// then the wait for the ask
	const chat_settings& chat = tick.config.chat;
	const double pace = std::max(tick.traits.pause_scale, 0.1);
	const bot_time line_ms = static_cast<bot_time>(chat.reply_delay_max_ms * pace) + static_cast<bot_time>(max_chat_bytes) * chat.reply_ms_per_char
		+ chat.whisper_answer_ms;
	const bot_time wait_ms = static_cast<bot_time>(tick.config.party.invite_wait_seconds) * 1000;
	const int hold_seconds = static_cast<int>((line_ms + wait_ms + 999) / 1000);
	const bot_time hold_before = tick.social.holding(tick.now) ? tick.social.hold_until() : 0;   // a player's trade hold, say
	if (!tick.social.hold(tick, std::format("its party invite to {}", name), hold_seconds)) return false;
	if (!tick.social.holding(tick.now)) return false;   // holds switched off: it could not keep its weapon away
	m_asked[ascii_lower(name)] = tick.now;   // one invite or ask per player per ask_cooldown_minutes
	if (tick.invites) tick.invites->claim(name, tick.now);   // and one from the whole host per invite_target_cooldown_seconds
	m_invite = party_invite{name, tick.social.hold_until(), false, tick.social.hold_until(), hold_before};
	++m_misses.invites;
	think(thought_kind::social, tick.account(), std::format("party: invites {} (puts its weapon away, waits {} s for their ask)", name,
		tick.config.party.invite_wait_seconds));
	return true;
}

void party_driver::follow_invite(social_tick& tick)
{
	if (!m_invite) return;
	if (tick.session.social().party.in_party())
	{
		m_invite.reset();   // joined some other way
		return;
	}
	const bool sheathed = tick.session.character().combat_mode == false;
	switch (next_invite_step(*m_invite, tick.now, sheathed, threatened(tick)))
	{
	case invite_step::say:
		say_invite(tick);
		return;
	case invite_step::timed_out:
		end_invite(tick, std::format("{} did not ask in {} s", m_invite->name, tick.config.party.invite_wait_seconds));
		return;
	case invite_step::aborted:
		end_invite(tick, "attacked or threatened");
		return;
	case invite_step::wait:
		return;
	}
}

void party_driver::say_invite(social_tick& tick)
{
	const auto due = tick.social.chat().invite(tick, m_invite->name);
	if (!due)
	{
		end_invite(tick, "no party.invite line fills");
		return;
	}
	// The wait runs from when the whisper is out, not from the start (its weapon going away and the typing come first)
	m_invite->said = true;
	m_invite->until_ms = std::min(*due + tick.config.chat.whisper_answer_ms + static_cast<bot_time>(tick.config.party.invite_wait_seconds) * 1000,
		m_invite->hold_until_ms);
}

void party_driver::end_invite(social_tick& tick, std::string_view why)
{
	hb::logger::log<hb::log_channel::brain>("{}: party: gives up its invite to {} ({}); hunts on", tick.account(), m_invite->name, why);
	++m_misses.invite_ends;
	tick.social.chat().drop_whispers_to(m_invite->name);   // a line still queued would draw an ask once it is armed again
	// Only what its own hold added: back to the hold before it, and nothing when a later hold moved the end
	if (tick.social.hold_until() == m_invite->hold_until_ms) tick.social.release_hold(tick.now, m_invite->hold_before_ms);
	m_invite.reset();
}

void party_driver::log_misses(social_tick& tick)
{
	if (!m_misses_since_ms) m_misses_since_ms = tick.now;
	if (!reached(tick.now, *m_misses_since_ms + static_cast<bot_time>(tick.config.party.miss_log_seconds) * 1000)) return;
	if (m_misses.any())
	{
		hb::logger::debug<hb::log_channel::brain>("{}: party: in {} s, {}", tick.account(), (tick.now - *m_misses_since_ms) / 1000,
			m_misses.describe());
	}
	m_misses = party_misses{};
	m_misses_since_ms = tick.now;
}

} // namespace hb::bot_host
