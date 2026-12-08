// bot_social.cpp: the social inbox and the social life beside the task. Notes: bot_social.h.

#include "bot_social.h"
#include "bot_log_channels.h"
#include "bot_session.h"
#include "bot_tasks.h"
#include "bot_wire.h"
#include "log.h"
#include "net_messages.h"
#include "packet/shared_packets.h"
#include <algorithm>
#include <chrono>

namespace hb::bot_host
{

namespace net = hb::shared::net;

void social_inbox::on_chat(const char* data, std::size_t size, std::uint16_t own_id)
{
	auto line = parse_chat_relay(data, size);
	if (!line || line->sender_id == own_id) return;
	chat.push_back(std::move(*line));
	while (chat.size() > max_lines) chat.pop_front();
}

bool social_inbox::on_notify(std::uint16_t code, const char* data, std::size_t size, std::string_view own_name)
{
	switch (code)
	{
	case net::Notify::QueryJoinParty:
	case net::Notify::Party:
	case net::Notify::PartyMember:
		party.on_notify(code, data, size, own_name);
		return true;
	case net::Notify::OpenExchangeWindow:
	case net::Notify::set_exchange_item:
	case net::Notify::cancel_exchange_item:
	case net::Notify::ExchangeItemComplete:
		exchange.on_notify(code, data, size);
		return true;
	case net::Notify::WhisperModeOn:
		if (const auto* notify = hb::net::PacketCast<hb::net::PacketNotifyPlayerNotOnGame>(data, size)) whisper_mode = read_fixed(notify->name);
		return true;
	case net::Notify::OnlineList:
		online.on_list(data, size, now_ms());
		return true;
	case net::Notify::OnlineListDelta:
		online.on_delta(data, size);
		return true;
	default:
		return false;
	}
}

void social_inbox::reset()
{
	*this = social_inbox{};
}

const std::string& social_tick::account() const
{
	return session.account();
}

bot_time social_tick::paced(int low_ms, int high_ms)
{
	const int drawn = random_between(random, low_ms, high_ms);   // bots.json refuses a minimum above its maximum
	return static_cast<bot_time>(drawn * std::max(traits.pause_scale, 0.1));
}

bool social_tick::chance(double p)
{
	return p > 0.0 && (p >= 1.0 || hb::bot_host::chance(random, p));   // a sure answer draws nothing
}

/// <summary>The social stream of an account: its own (so B8 shifts no other draw of the bot), new each run.</summary>
static std::mt19937 social_engine(int account_number)
{
	std::seed_seq seq{0x534F4349u, static_cast<std::uint32_t>(account_number),   // "SOCI"
		static_cast<std::uint32_t>(std::chrono::steady_clock::now().time_since_epoch().count())};
	return std::mt19937(seq);
}

bot_social::bot_social(int account_number)
	: m_random(social_engine(account_number))
{
}

void bot_social::reset()
{
	// The random stream carries on: a relog draws no repeat of the last session's choices
	m_chat.reset();
	m_party.reset();
	m_trade.reset();
	m_online.reset();
	m_sale.reset();
	m_purchase.reset();
	m_hold.clear();
}

supply_targets bot_social::targets_of(const social_tick& tick)
{
	return errand_targets(tick.config.errands, tick.data, tick.session.character(), tick.traits.build, tick.traits.caution, tick.traits.road_stamina_potions,
		tick.hunt_danger);
}

social_tick bot_social::tick_of(bot_session& session, const bot_config& config, const game_data& data, const chat_book& book,
	const personality& traits, const wits& mind, std::string_view spot, bool fighting, bool leaving, bot_time now)
{
	return social_tick{session, *this, config, data, book, traits, mind, m_random, std::string(spot), fighting, leaving, now};
}

void bot_social::update(bot_session& session, const bot_config& config, const game_data& data, const chat_book& book,
	const personality& traits, const wits& mind, std::string_view spot, bool fighting, bool leaving, bot_time now, double hunt_danger, invite_board& invites)
{
	social_tick tick = tick_of(session, config, data, book, traits, mind, spot, fighting, leaving, now);
	tick.hunt_danger = hunt_danger;
	tick.invites = &invites;
	if (!m_hold.holding(now)) m_hold.drop();   // over
	// Held: the weapon stays away (set_combat_mode paces its own toggles and sends nothing once the mode reads off)
	if (holding(now) && !fighting && session.character().combat_mode != false) session.set_combat_mode(false);   // on or unknown
	m_trade.update(tick);
	m_online.update(tick);
	m_party.update(tick);
	m_chat.update(tick);
}

void bot_social::on_escape(bot_session& session, const bot_config& config, const game_data& data, const chat_book& book,
	const personality& traits, const wits& mind, bot_time now)
{
	social_tick tick = tick_of(session, config, data, book, traits, mind, {}, true, false, now);
	m_trade.cancel(tick, "it runs");
	if (m_party.pending()) m_party.leave(tick, "it runs");
	m_hold.drop();
}

const std::optional<trade_ad>& bot_social::sale(const bot_character& character, bot_time now)
{
	if (!m_sale) return m_sale;
	const auto still_there = [&](const item_slot& slot) { return slot.item_id == m_sale->item_id && !slot.equipped && slot.count >= m_sale->count; };
	const bool in_bag = m_sale->slot >= 0 && m_sale->slot < static_cast<int>(character.bag.size());
	if (!in_bag || !still_there(character.bag[static_cast<std::size_t>(m_sale->slot)]) || reached(now, m_sale->until_ms)) m_sale.reset();
	return m_sale;
}

const std::optional<trade_ad>& bot_social::purchase(bot_time now)
{
	if (m_purchase && reached(now, m_purchase->until_ms)) m_purchase.reset();
	return m_purchase;
}

bool bot_social::hold(social_tick& tick, std::string_view why, int want_seconds)
{
	const chat_settings& settings = tick.config.chat;
	if (settings.social_hold_seconds <= 0 || settings.hold_cap_seconds <= 0) return true;   // holds switched off: nothing to refuse
	const bot_time window = static_cast<bot_time>(settings.hold_window_minutes) * 60000;
	const int seconds = want_seconds > 0 ? want_seconds : settings.social_hold_seconds;
	const bool was_holding = holding(tick.now);
	// update puts the weapon away: combat mode refuses both a party ask and a trade
	if (!m_hold.extend(tick.now, seconds, settings.hold_cap_seconds, window))
	{
		hb::logger::log<hb::log_channel::brain>("{}: social: no hold for {} (held {} s in {} min already)", tick.account(), why,
			m_hold.charged(tick.now, window), settings.hold_window_minutes);
		return false;
	}
	if (!was_holding && holding(tick.now))
	{
		hb::logger::log<hb::log_channel::brain>("{}: social: holds still for {} s ({})", tick.account(), (m_hold.until() - tick.now + 999) / 1000, why);
	}
	return true;
}

int hold_ledger::charged(bot_time now, bot_time window_ms)
{
	while (!m_grants.empty() && reached(now, m_grants.front().first + window_ms)) m_grants.pop_front();
	int total = 0;
	for (const auto& grant : m_grants) total += grant.second;
	return total;
}

bool hold_ledger::extend(bot_time now, int seconds, int cap_seconds, bot_time window_ms)
{
	const bot_time current = holding(now) ? m_until_ms : now;
	const bot_time wanted = now + static_cast<bot_time>(seconds) * 1000;
	if (wanted <= current) return true;   // the hold on already lasts past it: nothing to charge
	const int added = std::min(static_cast<int>((wanted - current + 999) / 1000), cap_seconds - charged(now, window_ms));
	if (added <= 0) return false;
	m_grants.emplace_back(now, added);
	m_until_ms = current + static_cast<bot_time>(added) * 1000;
	return true;
}

void hold_ledger::release_to(bot_time now, bot_time back_to)
{
	if (!holding(now)) return;
	const bot_time end = std::max(back_to, now);
	if (end >= m_until_ms) return;   // never lengthens it
	int unused = static_cast<int>((m_until_ms - end) / 1000);
	while (unused > 0 && !m_grants.empty())
	{
		const int back = std::min(unused, m_grants.back().second);
		m_grants.back().second -= back;
		unused -= back;
		if (m_grants.back().second == 0) m_grants.pop_back();
	}
	m_until_ms = end > now ? end : 0;
}

void hold_ledger::clear()
{
	m_until_ms = 0;
	m_grants.clear();
}

} // namespace hb::bot_host
