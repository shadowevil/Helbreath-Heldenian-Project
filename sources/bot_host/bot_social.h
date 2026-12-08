// bot_social.h: a bot's social life (HH-0670, B8): what the server says to it about chat, its party and trades (social_inbox, filled by
// the session), and bot_social, which runs chat, party and trade beside its task and keeps what they share (its adverts, the hold).

#pragma once

#include "bot_chat.h"
#include "bot_clock.h"
#include "bot_config.h"
#include "bot_errands.h"
#include "bot_intelligence.h"
#include "bot_knowledge.h"
#include "bot_online.h"
#include "bot_party.h"
#include "bot_trade.h"
#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <utility>

namespace hb::bot_host
{

class bot_session;
class bot_social;
class game_data;

/// <summary>What the server said about chat, the party and trades since the brain last looked; the session feeds it every message.</summary>
/// <tags>social, chat, party, trade, protocol</tags>
struct social_inbox
{
	static constexpr std::size_t max_lines = 32;   // older lines are dropped: a bot reads only what is recent

	std::deque<chat_line> chat;
	std::optional<std::string> whisper_mode;   // WhisperModeOn's name, not yet taken
	party_state party;
	exchange_state exchange;
	online_view online;   // the /online list (HH-0678)

	/// <summary>A CommandChatMsg relay; the bot's own echo (own_id) is dropped.</summary>
	void on_chat(const char* data, std::size_t size, std::uint16_t own_id);
	/// <summary>A Notify: the party's, the trade's, the /online list's and WhisperModeOn; true when it was one of them.</summary>
	bool on_notify(std::uint16_t code, const char* data, std::size_t size, std::string_view own_name);
	void reset();
};

/// <summary>One social tick's view: the session, the settings, the bot's traits and wits, its own random stream, and where it is.</summary>
/// <tags>social</tags>
struct social_tick
{
	bot_session& session;
	bot_social& social;
	const bot_config& config;
	const game_data& data;
	const chat_book& book;
	const personality& traits;
	wits mind;
	std::mt19937& random;
	std::string spot;     // the hunting spot's key while it hunts there; empty otherwise
	bool fighting = false;
	bool leaving = false;
	bot_time now = 0;
	double hunt_danger = 0.0;          // HH-0711: of the spot it hunts (bot_brain::hunt_danger), for its recall target
	invite_board* invites = nullptr;   // the host's, shared by every bot; none on an escape

	const std::string& account() const;
	/// <summary>A delay low..high stretched by the pause trait.</summary>
	bot_time paced(int low_ms, int high_ms);
	/// <summary>A draw: true with chance (held to 0..1).</summary>
	bool chance(double p);
};

/// <summary>The hold's end and the seconds granted within the window (when, seconds), for the cap: a hold only ever extends, only the
/// time it adds is charged, and a release refunds the seconds it cuts, newest grant first.</summary>
/// <tags>social, hold</tags>
class hold_ledger
{
public:
	/// <summary>Extends the hold to now + seconds when that is later, charging the added time; false when the cap (cap_seconds within
	/// window_ms) leaves nothing to add, true when nothing needed adding. A partly refused extension adds what the cap leaves.</summary>
	bool extend(bot_time now, int seconds, int cap_seconds, bot_time window_ms);
	/// <summary>Cuts the hold back to back_to (0, or a time already past, ends it now), refunding the cut seconds; never lengthens it.</summary>
	void release_to(bot_time now, bot_time back_to);
	/// <summary>Ends the hold with no refund (an escape: the time was spent running).</summary>
	void drop() { m_until_ms = 0; }
	void clear();
	bool holding(bot_time now) const { return m_until_ms != 0 && !reached(now, m_until_ms); }
	bot_time until() const { return m_until_ms; }
	/// <summary>The seconds charged within window_ms of now.</summary>
	int charged(bot_time now, bot_time window_ms);

private:
	bot_time m_until_ms = 0;
	std::deque<std::pair<bot_time, int>> m_grants;
};

/// <summary>A bot's social life across one session: chat, party and trade drivers, its sale and purchase adverts (d-172: a shout's
/// promise a trade can keep), and the hold (a player who asked to trade or party: no fight, weapon away, for chat.social_hold_seconds).</summary>
/// <tags>social, bot</tags>
/// <remarks>Its random stream is its own (seeded from the account), so a bot's other draws are what they were before B8. Reset at each
/// login. Every server answer it waits for has a bot-side timeout: the server has none for parties and trades.</remarks>
class bot_social
{
public:
	explicit bot_social(int account_number);

	void reset();
	/// <summary>Every tick in the game while alive, beside the task; invites is the host's board.</summary>
	void update(bot_session& session, const bot_config& config, const game_data& data, const chat_book& book, const personality& traits,
		const wits& mind, std::string_view spot, bool fighting, bool leaving, bot_time now, double hunt_danger, invite_board& invites);
	/// <summary>An escape or a death: an open trade is cancelled and an unanswered ask withdrawn (the party is kept).</summary>
	void on_escape(bot_session& session, const bot_config& config, const game_data& data, const chat_book& book, const personality& traits,
		const wits& mind, bot_time now);

	chat_driver& chat() { return m_chat; }
	party_driver& party() { return m_party; }
	trade_driver& trade() { return m_trade; }
	online_driver& online() { return m_online; }

	/// <summary>The sale it advertised, while it stands and the item is still in its slot; else cleared.</summary>
	const std::optional<trade_ad>& sale(const bot_character& character, bot_time now);
	/// <summary>The purchase it advertised, while it stands.</summary>
	const std::optional<trade_ad>& purchase(bot_time now);
	void advertise(const trade_ad& ad) { (ad.sell ? m_sale : m_purchase) = ad; }
	/// <summary>The sale is over: sold, or withdrawn because the bot needs the item now.</summary>
	void withdraw_sale() { m_sale.reset(); }
	void bought() { m_purchase.reset(); }

	/// <summary>Starts (or extends) the hold: the hunt starts no fight and its weapon goes away (combat mode blocks a party ask and a trade).
	/// Holds granted within chat.hold_window_minutes add up to chat.hold_cap_seconds at most, so nobody keeps a bot from fighting by asking
	/// again and again; false when the cap refused it (true, holding nothing, when holds are switched off). seconds 0 is
	/// chat.social_hold_seconds. A hold never shortens the one on, and only the time it adds counts towards the cap.</summary>
	bool hold(social_tick& tick, std::string_view why, int seconds = 0);
	/// <summary>Cuts the hold back to back_to, where it stood before the caller's own hold (an invite given up): the cut seconds go back to
	/// the window; with no earlier hold the hunt fights again, and its swing draws the weapon.</summary>
	void release_hold(bot_time now, bot_time back_to) { m_hold.release_to(now, back_to); }
	/// <summary>When the hold ends (0: none); a later hold moves it, so a caller can tell its own hold from another's.</summary>
	bot_time hold_until() const { return m_hold.until(); }
	/// <summary>Whether the hold is on: a hunt starts no new fight while it is.</summary>
	bool holding(bot_time now) const { return m_hold.holding(now); }

	/// <summary>Its supply targets, the errands' own (errand_targets: its gold and hunger, the danger of its hunt), so chat and trade keep and
	/// sell what an errand would.</summary>
	static supply_targets targets_of(const social_tick& tick);

private:
	social_tick tick_of(bot_session& session, const bot_config& config, const game_data& data, const chat_book& book, const personality& traits,
		const wits& mind, std::string_view spot, bool fighting, bool leaving, bot_time now);

	std::mt19937 m_random;
	chat_driver m_chat;
	party_driver m_party;
	trade_driver m_trade;
	online_driver m_online;
	std::optional<trade_ad> m_sale;
	std::optional<trade_ad> m_purchase;
	hold_ledger m_hold;
};

} // namespace hb::bot_host
