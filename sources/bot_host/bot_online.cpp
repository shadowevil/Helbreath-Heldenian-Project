// bot_online.cpp: the /online list, its gate and the driver that asks. Notes: bot_online.h.

#include "bot_online.h"
#include "bot_chat.h"
#include "bot_log_channels.h"
#include "bot_session.h"
#include "bot_social.h"
#include "bot_thoughts.h"
#include "bot_wire.h"
#include "log.h"
#include "net_messages.h"
#include "packet/shared_packets.h"
#include <algorithm>
#include <format>
#include <utility>

namespace hb::bot_host
{

namespace net = hb::shared::net;

/// <summary>The server's cooldown margin: the client waits its refresh time plus this (dialog_box_online_list.h), the bot a little more.</summary>
static constexpr bot_time server_margin_ms = 1000;

std::string online_side_name(std::uint8_t side)
{
	switch (side)
	{
	case 1: return "aresden";
	case 2: return "elvine";
	default: return "none";
	}
}

/// <summary>The player an entry names.</summary>
static online_player player_of(const hb::net::PacketOnlineListEntry& entry)
{
	online_player player;
	player.name = read_fixed(entry.name);
	player.side = online_side_name(entry.side);
	player.gm_tag = (entry.flags & hb::net::online_entry_flag::gm_tag) != 0;
	player.admin_invisible = (entry.flags & hb::net::online_entry_flag::admin_invisible) != 0;
	return player;
}

bool online_view::on_list(const char* data, std::size_t size, bot_time now)
{
	const auto* head = hb::net::PacketCast<hb::net::PacketNotifyOnlineList>(data, size);
	if (!head) return false;
	const bool detail = (head->flags & hb::net::online_list_flag::detail) != 0;
	const std::size_t stride = detail ? sizeof(hb::net::PacketOnlineListDetailEntry) : sizeof(hb::net::PacketOnlineListEntry);
	const std::size_t count = head->count;
	if (size < sizeof(hb::net::PacketNotifyOnlineList) + count * stride) return false;   // cut: the old list stands

	if ((head->flags & hb::net::online_list_flag::first_page) != 0)
	{
		m_pending.clear();
		m_overflow = false;
	}
	// A list past the limit is dropped whole, its later pages with it: the old list stands
	if (m_overflow || m_pending.size() + count > m_max_entries)
	{
		m_overflow = true;
		m_pending.clear();
		return false;
	}
	const char* cursor = data + sizeof(hb::net::PacketNotifyOnlineList);
	for (std::size_t i = 0; i < count; ++i, cursor += stride)
	{
		// A detail entry starts with the plain one
		const auto* entry = hb::net::PacketCast<hb::net::PacketOnlineListEntry>(cursor, stride);
		if (!entry) return false;
		m_pending.push_back(player_of(*entry));
	}
	if ((head->flags & hb::net::online_list_flag::last_page) == 0) return false;

	m_players = std::move(m_pending);
	m_pending.clear();
	m_has_list = true;
	m_received_ms = now;
	m_refresh_ms = head->refresh_ms;
	++m_lists;
	return true;
}

bool online_view::on_delta(const char* data, std::size_t size)
{
	const auto* delta = hb::net::PacketCast<hb::net::PacketNotifyOnlineListDelta>(data, size);
	if (!delta || !m_has_list) return false;
	if (delta->op != hb::net::online_delta_op::joined && delta->op != hb::net::online_delta_op::left && delta->op != hb::net::online_delta_op::changed)
	{
		return false;   // an op the protocol does not define: never read as a join
	}
	online_player player = player_of(delta->entry);
	const auto found = std::ranges::find_if(m_players, [&](const online_player& listed) { return same_name(listed.name, player.name); });
	if (delta->op == hb::net::online_delta_op::left)
	{
		if (found == m_players.end()) return false;
		m_players.erase(found);
		return true;
	}
	if (found != m_players.end())
	{
		*found = std::move(player);   // joined twice or changed: the side and the flags are new
		return true;
	}
	m_players.push_back(std::move(player));
	return true;
}

void online_view::reset()
{
	*this = online_view{};
}

const online_player* online_view::find(std::string_view name) const
{
	const auto found = std::ranges::find_if(m_players, [&](const online_player& listed) { return same_name(listed.name, name); });
	return found != m_players.end() ? &*found : nullptr;
}

int online_view::others(std::string_view own_name) const
{
	return static_cast<int>(std::ranges::count_if(m_players, [&](const online_player& listed) { return !same_name(listed.name, own_name); }));
}

int online_gate::backoff_seconds(const online_settings& settings) const
{
	if (m_unanswered <= 0) return 0;
	long long seconds = settings.backoff_seconds;
	for (int miss = 1; miss < m_unanswered && seconds < settings.max_backoff_seconds; ++miss) seconds *= 2;
	return static_cast<int>(std::min<long long>(seconds, settings.max_backoff_seconds));
}

online_verdict online_gate::check(const online_settings& settings, bot_time now)
{
	if (m_waiting) return online_verdict::waiting;
	if (!reached(now, m_next_ms)) return online_verdict::cooling;
	const bot_time window = static_cast<bot_time>(settings.window_minutes) * 60000;
	while (!m_recent.empty() && reached(now, m_recent.front() + window)) m_recent.pop_front();
	if (static_cast<int>(m_recent.size()) >= settings.max_per_window) return online_verdict::capped;
	return online_verdict::send;
}

void online_gate::sent(const online_settings& settings, bot_time now)
{
	m_waiting = true;
	m_sent_ms = now;
	m_next_ms = std::max(m_next_ms, now + static_cast<bot_time>(settings.cooldown_seconds) * 1000);
	m_recent.push_back(now);
}

void online_gate::answered(const online_settings& settings, bot_time now, std::uint32_t refresh_ms)
{
	m_waiting = false;
	m_unanswered = 0;
	const bot_time refresh = std::min<bot_time>(refresh_ms, static_cast<bot_time>(settings.max_refresh_seconds) * 1000);
	m_next_ms = std::max(m_next_ms, now + refresh + server_margin_ms);
}

bool online_gate::expire(const online_settings& settings, bot_time now)
{
	if (!m_waiting || !reached(now, m_sent_ms + static_cast<bot_time>(settings.reply_wait_seconds) * 1000)) return false;
	m_waiting = false;
	++m_unanswered;
	m_next_ms = std::max(m_next_ms, now + static_cast<bot_time>(backoff_seconds(settings)) * 1000);
	return true;
}

std::string_view online_reason_name(online_reason::type why)
{
	switch (why)
	{
	case online_reason::party: return "before a party check";
	case online_reason::trade: return "before a trade shout";
	case online_reason::random_look: return "at random";
	}
	return "?";
}

online_look online_look_decision(const online_settings& settings, const online_view& view, online_gate& gate, bot_time now)
{
	if (!settings.enabled) return online_look::skip;
	if (view.fresh(now, static_cast<bot_time>(settings.fresh_seconds) * 1000)) return online_look::skip;
	if (gate.waiting()) return online_look::wait;   // update() ends the wait at reply_wait_seconds
	return gate.check(settings, now) == online_verdict::send ? online_look::maybe : online_look::skip;
}

double online_look_chance(const online_settings& settings, online_reason::type why, double sociability, double chattiness)
{
	switch (why)
	{
	case online_reason::party: return std::clamp(settings.before_party_chance * sociability, 0.0, 1.0);
	case online_reason::trade: return std::clamp(settings.before_trade_chance * chattiness, 0.0, 1.0);
	case online_reason::random_look: return std::clamp(settings.random_chance * sociability, 0.0, 1.0);
	}
	return 0.0;
}

void online_driver::reset()
{
	// The gate keeps its cooldown, cap and back-off across a relog (a relog must not reopen the rate); only the wait for an answer ends
	m_gate.abandon();
	m_seen_received_ms.reset();
	m_next_random_ms.reset();
}

bool online_driver::send(social_tick& tick, online_reason::type why)
{
	const online_settings& settings = tick.config.online;
	if (tick.fighting || tick.leaving || tick.social.chat().busy()) return false;
	if (m_gate.check(settings, tick.now) != online_verdict::send) return false;
	if (!tick.session.send_chat("/online")) return false;
	m_gate.sent(settings, tick.now);
	++m_requests;
	think(thought_kind::social, tick.account(), std::format("online: asks who is on ({})", online_reason_name(why)));
	return true;
}

void online_driver::update(social_tick& tick)
{
	const online_settings& settings = tick.config.online;
	if (!settings.enabled) return;
	online_view& view = tick.session.social().online;
	view.set_limit(static_cast<std::size_t>(settings.max_list_entries));
	if (view.has_list() && m_seen_received_ms != view.received_ms())
	{
		m_seen_received_ms = view.received_ms();
		m_gate.answered(settings, tick.now, view.refresh_ms());
	}
	if (m_gate.expire(settings, tick.now))
	{
		++m_unanswered_total;
		hb::logger::warn<hb::log_channel::brain>("{}: online: no list within {} s (miss {} in a row); backs off {} s", tick.account(),
			settings.reply_wait_seconds, m_gate.unanswered(), m_gate.backoff_seconds(settings));
	}
	const bot_time period = static_cast<bot_time>(settings.random_check_seconds) * 1000;
	if (!m_next_random_ms)
	{
		m_next_random_ms = tick.now + tick.paced(0, static_cast<int>(std::min<bot_time>(period, 2000000000)));   // bots do not all roll at login
	}
	if (!reached(tick.now, *m_next_random_ms)) return;
	m_next_random_ms = tick.now + period;
	const double chance = online_look_chance(settings, online_reason::random_look, tick.traits.sociability, tick.traits.chattiness);
	if (tick.chance(chance)) send(tick, online_reason::random_look);
}

bool online_driver::look_before(social_tick& tick, online_reason::type why)
{
	switch (online_look_decision(tick.config.online, tick.session.social().online, m_gate, tick.now))
	{
	case online_look::wait:
		return true;
	case online_look::maybe:
		return tick.chance(online_look_chance(tick.config.online, why, tick.traits.sociability, tick.traits.chattiness)) && send(tick, why);
	case online_look::skip:
		break;
	}
	return false;
}

} // namespace hb::bot_host
