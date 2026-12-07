// bot_trade.h: bot trades (HH-0670, d-179: gifts and fair deals). The exchange window as the server sends it, what an item is worth to
// a bot, the verdict on a trade, and the driver that adds its side, confirms the offer it valued and cancels the rest.

#pragma once

#include "bot_character.h"
#include "bot_clock.h"
#include "bot_config.h"
#include "bot_errands.h"
#include "bot_intelligence.h"
#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <vector>

namespace hb::bot_host
{

class game_data;
struct social_tick;

/// <summary>One item in a trade window: the sender's bag slot (mine) or 0xFF (theirs), the item and the amount offered.</summary>
struct trade_offer
{
	int slot = -1;
	item_slot item;
	std::uint64_t amount = 0;
};

/// <summary>The trade window as the server told it (item_manager.cpp): OpenExchangeWindow and set_exchange_item (PacketNotifyExchangeOffer,
/// side 0 mine / 1 theirs, each bumping the shared offer revision), cancel_exchange_item and ExchangeItemComplete.</summary>
/// <tags>trade, exchange, protocol</tags>
/// <remarks>A player opens a trade by offering an item: there is no ask. A confirm must carry the revision both sides were shown; any
/// later offer bumps it, so a confirm sent for an older one is refused and the trade cancelled. Offers are frozen after the first confirm
/// (a change cancels). The completed trade's items move by ItemObtained, set_item_count and GiveItemFinEraseItem (character_parser).</remarks>
class exchange_state
{
public:
	/// <summary>Applies a Notify (header included) the trade cares about; the rest are ignored.</summary>
	void on_notify(std::uint16_t code, const char* data, std::size_t size);
	void reset();

	bool open() const { return m_open; }
	const std::string& partner() const { return m_partner; }
	std::uint32_t revision() const { return m_revision; }
	const std::vector<trade_offer>& mine() const { return m_mine; }
	const std::vector<trade_offer>& theirs() const { return m_theirs; }
	/// <summary>Counted since the session began: windows opened, trades completed, trades cancelled (by anyone).</summary>
	int opens() const { return m_opens; }
	int completes() const { return m_completes; }
	int cancels() const { return m_cancels; }

private:
	void on_offer(std::uint16_t code, const char* data, std::size_t size);
	/// <summary>The window closed (cancelled or completed): no offers stand.</summary>
	void close();

	bool m_open = false;
	std::string m_partner;
	std::uint32_t m_revision = 0;
	std::vector<trade_offer> m_mine;
	std::vector<trade_offer> m_theirs;
	int m_opens = 0;
	int m_completes = 0;
	int m_cancels = 0;
};

/// <summary>How rare an item is to get, 0..1 (d-179): 0 for gold and anything a shop sells; by rarity_source drops: from the best chance
/// a kill drops it (rarity_common_drop or more 0, rarity_rare_drop or less 1, a log scale between), 0 (neutral) for an item no shop sells
/// and no monster drops (made, quest or event only); shop: 1 for anything no shop sells; none: 0.</summary>
double item_rarity(const trade_settings& settings, const game_data& data, int item_id);

/// <summary>Whether the bot itself would use an item (d-179): a supply it is short of, a weapon better than its own it can wield, armour
/// it can wear for a place it has nothing in.</summary>
bool useful_to_bot(const game_data& data, const bot_character& character, const supply_targets& targets, int item_id,
	const std::vector<int>& refused);

/// <summary>What amount of an item is worth to a bot in gold (d-179): gold at face value; else the items row's price, times the count of a
/// stack or the durability share of gear (0 when broken, as a shop pays), times up to attribute_factor by the attribute's strength, times 1 + rarity_weight x rarity,
/// times own_use_factor when own_use.</summary>
double item_value(const trade_settings& settings, const game_data& data, const item_slot& item, std::uint64_t amount, bool own_use);

/// <summary>What a shop pays for amount of an item, its attributes included (item_manager.cpp sale_price): gold at face value; half for a
/// traveller.</summary>
double shop_pays(const game_data& data, const item_slot& item, std::uint64_t amount, bool traveller);

/// <summary>The least the bot gives an item away for, whatever it thinks (a hard floor, never moved by a slip): what a shop pays a citizen,
/// the most any buyer can sell it for, even when the bot is a traveller (a citizen buyer would sell it on at full price).</summary>
double give_floor(const game_data& data, const item_slot& item, std::uint64_t amount);

/// <summary>What the bot takes is surely worth, at a shop's price, whatever it thinks: gold at face value; of an item a shop sells, the
/// units it would buy there anyway (need, used up) at what a shop asks, by the wear left; every other unit at what a shop pays the bot
/// itself (shop_pays, half for a traveller).</summary>
double take_floor(const game_data& data, const bot_character& character, const item_slot& item, std::uint64_t amount, std::uint64_t& need);

/// <summary>A trade's verdict.</summary>
enum class trade_verdict : std::uint8_t
{
	gift,           // it gives nothing: take it
	fair,           // what it takes is worth fair_ratio times what it gives, or more
	unfair,         // decline
	cannot_carry,   // the weight or the free slots would not take it
	empty,          // nobody offers anything
};

std::string_view verdict_name(trade_verdict verdict);

/// <summary>What a bot sees in a trade: the two sides valued.</summary>
struct trade_view
{
	double theirs = 0.0;   // what it would take, valued with its own use
	double mine = 0.0;     // what it would give: its value, never below give_floor
	double floor = 0.0;    // give_floor of its side
	double take_floor = 0.0;   // take_floor of theirs: a fair deal needs it at floor or more (rarity and own use only add on top)
	int their_items = 0;
	int my_items = 0;
	bool fits = true;      // can_take_trade
};

/// <summary>Whether the bot can take theirs while giving mine: the weight within its carry limit, and free slots for each item that does
/// not join a stack it keeps (the server checks both too).</summary>
bool can_take_trade(const game_data& data, const bot_character& character, const std::vector<trade_offer>& theirs,
	const std::vector<trade_offer>& mine);

/// <summary>Both sides valued (trade_view) by the settings.</summary>
trade_view view_trade(const trade_settings& settings, const game_data& data, const bot_character& character, const supply_targets& targets,
	const std::vector<int>& refused, const std::vector<trade_offer>& theirs, const std::vector<trade_offer>& mine);

/// <summary>The verdict on a valued trade. slip (0..value_slip_share, drawn only after a slip roll) lowers what it thinks its side is worth
/// by that share, a slightly off price; the floor still holds, so a slip never gives an item away below what a shop pays. Two hard floors
/// come first: what it gives at give_floor, and what it takes at take_floor at least that (unfair otherwise).</summary>
trade_verdict judge_trade(const trade_settings& settings, const trade_view& view, double slip = 0.0);

/// <summary>What the swap guard does with the trade's revision now.</summary>
enum class confirm_step : std::uint8_t
{
	revalue,   // an offer came since the verdict (a revision it did not value): value the trade again, the delay starts over
	wait,      // no verdict to confirm yet, its delay is running, or it confirmed already
	confirm,   // send the confirm, with the valued revision
};

/// <summary>The swap guard (HH-0670): a confirm only for the revision the verdict valued, once its delay passed; any other revision
/// means the offers changed (a last-second swap or addition) and the trade is valued again.</summary>
confirm_step confirm_guard(std::uint32_t valued, std::uint32_t current, std::optional<bot_time> confirm_at_ms, bool confirmed, bot_time now);

/// <summary>A sale or purchase a bot advertised (d-172): the item, the bag slot (a sale), the count and the price in gold (a sale: the
/// whole lot; a purchase: each), and until when it stands.</summary>
struct trade_ad
{
	bool sell = true;
	int item_id = 0;
	int slot = -1;
	std::uint64_t count = 0;
	std::int64_t price = 0;
	bot_time until_ms = 0;
};

/// <summary>The item a bot would sell now (d-172, d-179): a slot judge_bag says sell or bank, not worn, of the highest value; nullopt
/// when none. price is its value times sell_price_margin, never below give_floor.</summary>
std::optional<trade_ad> pick_sale(const bot_config& config, const game_data& data, const bot_character& character, build_kind build,
	const supply_targets& targets, const std::vector<int>& refused);

/// <summary>Whether judge_bag still sells or banks the slot: an advert made earlier may name an item the bot now needs (a spare weapon
/// once its own broke).</summary>
bool still_for_sale(const bot_config& config, const game_data& data, const bot_character& character, build_kind build,
	const supply_targets& targets, const std::vector<int>& refused, int slot);

/// <summary>The supply a bot would buy now (d-172): health potions, or mana potions for a mage, when it holds fewer than its target; the
/// cheapest item a shop sells for it, at its value with own use times buy_price_margin, never above the shop's price. nullopt when none
/// is short, or the gold past its pocket would not pay for one.</summary>
std::optional<trade_ad> pick_purchase(const bot_config& config, const game_data& data, const bot_character& character, build_kind build,
	const supply_targets& targets);

/// <summary>A bot's trades for one session (HH-0670): takes gifts, completes an advertised sale when a player offers fair gold (adding
/// the item), pays for an advertised purchase, declines the rest politely, and cancels on a fight, a timeout or too many opens.</summary>
/// <tags>trade, exchange, bot</tags>
/// <remarks>Swap guard: it confirms only the revision it valued, after a delay; any offer since (a revision change) values the trade
/// again and starts the delay over. It adds at most one offer of its own, an advertised one, and never its worn gear.</remarks>
class trade_driver
{
public:
	void reset();
	void update(social_tick& tick);
	/// <summary>Cancels an open trade at once (an escape, a logout).</summary>
	void cancel(social_tick& tick, std::string_view why);
	int completed() const { return m_completed; }

private:
	void on_open(social_tick& tick);
	void on_closed(social_tick& tick, bool completed);
	void evaluate(social_tick& tick);
	/// <summary>Adds its advertised side when the partner's offer calls for it; true when an offer went out (wait for its echo).</summary>
	bool add_own_side(social_tick& tick);
	void decline(social_tick& tick, std::string_view group, std::string_view why);
	/// <summary>Whispers the partner a line from a bot-chat.json group (none when group is empty or chat is off).</summary>
	void tell_partner(social_tick& tick, std::string_view group);

	int m_seen_opens = 0;
	int m_seen_completes = 0;
	int m_seen_cancels = 0;
	bool m_active = false;               // a trade window it is handling
	bot_time m_opened_ms = 0;
	std::string m_partner;
	std::uint32_t m_valued_revision = 0; // the revision the current verdict is for
	std::optional<bot_time> m_confirm_at_ms;
	bool m_confirmed = false;
	bool m_added = false;                // it decided its side (offered an advertised one, or nothing)
	bool m_expect_mine = false;          // its offer is out: no verdict before the server shows it
	bool m_sale_offered = false;
	bool m_purchase_offered = false;
	bool m_cancelling = false;           // it sent a cancel
	trade_verdict m_verdict = trade_verdict::empty;
	trade_view m_view;
	double m_slip = 0.0;                 // this trade's slip, rolled once at its open (d-182)
	bool m_slip_noted = false;
	std::deque<bot_time> m_recent_opens;
	std::map<std::string, bot_time> m_cooldown;   // lowercase partner -> no trade until
	int m_completed = 0;
};

} // namespace hb::bot_host
