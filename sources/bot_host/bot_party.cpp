// bot_party.cpp: the party messages and the party driver. Notes: bot_party.h.

#include "bot_party.h"
#include "bot_chat.h"
#include "bot_log_channels.h"
#include "bot_session.h"
#include "bot_social.h"
#include "bot_tasks.h"
#include "bot_wire.h"
#include "log.h"
#include "net_constants.h"
#include "net_messages.h"
#include "packet/shared_packets.h"
#include <algorithm>
#include <format>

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

std::vector<std::string> party_targets(const party_settings& settings, const std::vector<party_candidate>& seen,
	const std::map<std::string, bot_time>& asked, const std::vector<std::string>& members, bot_time now)
{
	std::vector<std::string> names;
	for (const party_candidate& candidate : seen)
	{
		if (!is_valid_whisper_name(candidate.name) || candidate.combat_mode || candidate.distance > settings.ask_radius_tiles) continue;
		if (asked_lately(settings, asked, ascii_lower(candidate.name), now) || has_member(members, candidate.name)) continue;
		names.push_back(candidate.name);
	}
	return names;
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
	if (asked_lately(tick.config.party, m_asked, key, tick.now) || !tick.session.request_party(name)) return false;
	m_asked[key] = tick.now;
	m_pending = ask_out{std::string(name), tick.now, party.refusals()};
	hb::logger::log<hb::log_channel::brain>("{}: party: asks to join {} ({})", tick.account(), name, why);
	return true;
}

void party_driver::leave(social_tick& tick, std::string_view why)
{
	const party_state& party = tick.session.social().party;
	if ((!party.in_party() && !m_pending) || m_leave_sent) return;
	tick.session.leave_party();   // also withdraws a pending ask (party_manager.cpp)
	m_leave_sent = party.in_party();   // an ask withdrawn is done at once; a party left waits for the server's word
	hb::logger::log<hb::log_channel::brain>("{}: party: {} ({})", tick.account(), party.in_party() ? "leaves its party" : "withdraws its ask", why);
	m_pending.reset();
}

void party_driver::update(social_tick& tick)
{
	answer_queries(tick);
	follow_ask(tick);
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
		bool accept = settings.enabled && !tick.leaving && tick.chance(party_accept_chance(settings, tick.traits.sociability));
		if (accept) accept = tick.social.hold(tick, "a party ask");   // no hold left in the window: it would not put its weapon away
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
	hb::logger::log<hb::log_channel::brain>("{}: party: {} {}'s ask", tick.account(), accept ? "accepts" : "declines", m_query->name);
	if (accept && m_party_spot.empty()) m_party_spot = tick.spot;
	m_query.reset();
}

void party_driver::follow_ask(social_tick& tick)
{
	if (!m_pending) return;
	const party_state& party = tick.session.social().party;
	if (party.in_party())
	{
		hb::logger::log<hb::log_channel::brain>("{}: party: joined {}'s party", tick.account(), m_pending->name);
		m_party_spot = tick.spot;
		m_pending.reset();
		return;
	}
	if (party.refusals() != m_pending->refusals_before)
	{
		hb::logger::log<hb::log_channel::brain>("{}: party: {} did not take its ask", tick.account(), m_pending->name);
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
	if (!settings.enabled || !reached(tick.now, m_next_check_ms)) return;
	m_next_check_ms = tick.now + static_cast<bot_time>(settings.ask_check_seconds) * 1000;
	const bot_time ask_cooldown = static_cast<bot_time>(settings.ask_cooldown_minutes) * 60000;
	std::erase_if(m_asked, [&](const auto& entry) { return reached(tick.now, entry.second + ask_cooldown); });
	const party_state& party = tick.session.social().party;
	if (tick.spot.empty() || tick.fighting || tick.leaving || m_pending || m_query || party.in_party()) return;
	if (!tick.chance(settings.ask_chance * tick.traits.sociability)) return;
	const tile_pos self = tick.session.navigation().position();
	std::vector<party_candidate> seen;
	for (const seen_entity* player : tick.session.navigation().view().players())
	{
		seen.push_back({player->name, chebyshev(player->tile, self), player->combat_mode});
	}
	const auto names = party_targets(settings, seen, m_asked, party.members(), tick.now);
	if (names.empty()) return;
	const std::string& name = names[static_cast<std::size_t>(std::uniform_int_distribution<std::size_t>(0, names.size() - 1)(tick.random))];
	ask(tick, name, std::format("hunting {}", tick.spot));
}

} // namespace hb::bot_host
