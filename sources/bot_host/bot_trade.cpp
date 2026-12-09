// bot_trade.cpp: the exchange window, item values, trade verdicts and the trade driver. Notes: bot_trade.h.

#include "bot_trade.h"
#include "bot_chat.h"
#include "bot_game_data.h"
#include "bot_log_channels.h"
#include "bot_planner.h"
#include "bot_session.h"
#include "bot_social.h"
#include "bot_survival.h"
#include "bot_wire.h"
#include "item/item_enums.h"
#include "bot_thoughts.h"
#include "log.h"
#include "net_messages.h"
#include "packet/shared_packets.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <limits>
#include <map>

namespace hb::bot_host
{

namespace net = hb::shared::net;
namespace item_ids = hb::shared::item;
using item_ids::EquipPos;

constexpr int gold_id = item_ids::ItemId::Gold;
constexpr double max_attribute_value = 13.0;   // the top of the server's attribute price table (item_manager.cpp attribute_sale_price)

void exchange_state::reset()
{
	*this = exchange_state{};
}

void exchange_state::on_notify(std::uint16_t code, const char* data, std::size_t size)
{
	switch (code)
	{
	case net::Notify::OpenExchangeWindow:
	case net::Notify::set_exchange_item:
		on_offer(code, data, size);
		return;
	case net::Notify::cancel_exchange_item:
		if (m_open) ++m_cancels;
		close();
		return;
	case net::Notify::ExchangeItemComplete:
		++m_completes;
		close();
		return;
	default:
		return;
	}
}

void exchange_state::close()
{
	m_open = false;
	m_mine.clear();
	m_theirs.clear();
}

void exchange_state::on_offer(std::uint16_t code, const char* data, std::size_t size)
{
	const auto* offer = hb::net::PacketCast<hb::net::PacketNotifyExchangeOffer>(data, size);
	if (!offer) return;
	if (code == net::Notify::OpenExchangeWindow)
	{
		close();
		m_open = true;
		m_partner.clear();
		++m_opens;
	}
	if (!m_open) return;
	trade_offer entry;
	entry.item = item_slot::from_wire(offer->item);
	entry.amount = offer->amount > 0 ? static_cast<std::uint64_t>(offer->amount) : 0;
	if (offer->side == net::exchange_side::mine)
	{
		entry.slot = offer->item_index;
		m_mine.push_back(entry);
	}
	else
	{
		if (m_partner.empty()) m_partner = read_fixed(offer->owner_name);
		m_theirs.push_back(entry);
	}
	m_revision = offer->offer_revision;
}

double item_rarity(const trade_settings& settings, const game_data& data, int item_id)
{
	if (settings.rarity_source == "none" || item_id == gold_id || data.sold_in_shop(item_id)) return 0.0;
	if (settings.rarity_source == "shop") return 1.0;
	const double chance = data.drop_chance(item_id);
	if (chance <= 0.0) return 0.0;   // made, quest or event only: anyone can craft one, so neutral (adds nothing)
	// bots.json keeps rare below common, so the span is above 0
	const double span = std::log10(settings.rarity_common_drop / settings.rarity_rare_drop);
	return std::clamp(std::log10(settings.rarity_common_drop / chance) / span, 0.0, 1.0);
}

bool useful_to_bot(const game_data& data, const bot_character& character, const supply_targets& targets, int item_id,
	const std::vector<int>& refused)
{
	const item_info* info = data.item(item_id);
	if (!info || item_id == gold_id) return false;
	for (const item_use::type use : {item_use::health, item_use::mana, item_use::stamina, item_use::food})
	{
		if (serves(*info, use)) return count_for(data, character, use) < targets.of(use);
	}
	if (info->equip_pos == 0 || !can_wear(*info, character)) return false;
	const auto pos = static_cast<EquipPos>(info->equip_pos);
	if (pos == EquipPos::RightHand || pos == EquipPos::TwoHand)
	{
		return static_cast<item_ids::ItemEffectType>(info->effect_type) == item_ids::ItemEffectType::Attack
			&& weapon_rate(info, character.stats.str) > current_weapon_rate(data, character, refused);
	}
	return !worn_on(data, character, pos);
}

double item_value(const trade_settings& settings, const game_data& data, const item_slot& item, std::uint64_t amount, bool own_use)
{
	if (item.item_id == gold_id) return static_cast<double>(amount);
	const item_info* info = data.item(item.item_id);
	if (!info || info->sell_price <= 0) return 0.0;
	double value = static_cast<double>(info->sell_price);
	if (info->stackable)
	{
		value *= static_cast<double>(std::max<std::uint64_t>(amount, 1));
	}
	else if (info->durability > 0)
	{
		// Worn down as a shop prices it: by the wear left, and a broken one is worth nothing (sale_price)
		if (item.durability <= 0) return 0.0;
		value *= std::min(static_cast<double>(item.durability) / info->durability, 1.0);
	}
	if (item.prefix_type != 0)
	{
		// By its strength: a weak attribute adds little, the strongest the whole factor
		const double strength = std::clamp(static_cast<double>(item.prefix_value) / max_attribute_value, 0.0, 1.0);
		value *= 1.0 + (settings.attribute_factor - 1.0) * strength;
	}
	value *= 1.0 + settings.rarity_weight * item_rarity(settings, data, item.item_id);
	if (own_use) value *= settings.own_use_factor;
	return value;
}

/// <summary>What an attribute adds to a shop's price (item_manager.cpp attribute_sale_price, mirrored).</summary>
static std::int64_t attribute_sale_price(std::int64_t price, int multiplier, int value)
{
	constexpr std::array<int, 14> percent{0, 10, 20, 30, 35, 40, 50, 100, 200, 300, 400, 500, 700, 900};
	const double base = static_cast<double>(price) * multiplier;
	const double share = value >= 0 && value < static_cast<int>(percent.size()) ? percent[static_cast<std::size_t>(value)] / 100.0 : 0.0;
	const auto added = static_cast<std::int64_t>(base + base * share);
	return added - added / 3;
}

/// <summary>A prefix type's price multiplier (item_manager.cpp prefix_sale_multiplier, mirrored).</summary>
static int prefix_sale_multiplier(int prefix_type)
{
	switch (prefix_type)
	{
	case 6: case 8: return 2;
	case 5: return 3;
	case 1: return 4;
	case 7: return 5;
	case 2: return 6;
	case 3: return 15;
	case 9: return 20;
	default: return 1;
	}
}

/// <summary>A secondary attribute type's price multiplier (item_manager.cpp secondary_sale_multiplier, mirrored).</summary>
static int secondary_sale_multiplier(int secondary_type)
{
	switch (secondary_type)
	{
	case 1: case 12: return 2;
	case 2: case 3: case 4: case 5: case 6: case 7: return 4;
	case 8: case 9: case 10: case 11: return 6;
	default: return 1;
	}
}

double shop_pays(const game_data& data, const item_slot& item, std::uint64_t amount, bool traveller)
{
	if (item.item_id == gold_id) return static_cast<double>(amount);
	const item_info* info = data.item(item.item_id);
	if (!info) return 0.0;
	item_slot lot = item;
	lot.count = std::max<std::uint64_t>(amount, 1);
	const std::int64_t base = sale_price(*info, lot, false);   // half the price by wear, times the count; 0 when it cannot be sold
	if (base <= 0) return 0.0;
	// As item_manager.cpp sale_price: a wearing item's attributes add to it, then a traveller gets half
	std::int64_t price = base;
	if (info->durability > 0)
	{
		if (item.prefix_type != 0) price += attribute_sale_price(base, prefix_sale_multiplier(item.prefix_type), item.prefix_value);
		if (item.secondary_type != 0) price += attribute_sale_price(base, secondary_sale_multiplier(item.secondary_type), item.secondary_value);
	}
	if (traveller) price /= 2;
	return static_cast<double>(std::clamp<std::int64_t>(price, 1, 1000000));
}

double give_floor(const game_data& data, const item_slot& item, std::uint64_t amount)
{
	return shop_pays(data, item, amount, false);   // whoever buys it may be a citizen: never the traveller's half
}

double take_floor(const game_data& data, const bot_character& character, const item_slot& item, std::uint64_t amount, std::uint64_t& need)
{
	if (item.item_id == gold_id) return static_cast<double>(amount);
	const item_info* info = data.item(item.item_id);
	if (!info) return 0.0;
	const bool traveller = character.side() == "none";   // what it takes, it would sell at its own price
	const std::uint64_t units = std::max<std::uint64_t>(amount, 1);
	if (need == 0 || !data.sold_in_shop(item.item_id) || info->sell_price <= 0) return shop_pays(data, item, amount, traveller);
	// Units it would buy at a shop anyway count at the shop's price, by the wear left; the rest at what a shop pays
	const double wear = info->durability > 0 ? std::clamp(static_cast<double>(item.durability) / info->durability, 0.0, 1.0) : 1.0;
	const std::uint64_t wanted = std::min(units, need);
	need -= wanted;
	const double bought = static_cast<double>(buy_price(info->sell_price, character.stats.chr)) * wear * static_cast<double>(wanted);
	return bought + (units > wanted ? shop_pays(data, item, units - wanted, traveller) : 0.0);
}

/// <summary>How many of an item the bot would buy at a shop anyway: a supply's shortfall against its target, 1 of gear it would use, else 0.</summary>
static std::uint64_t units_needed(const game_data& data, const bot_character& character, const supply_targets& targets, int item_id,
	const std::vector<int>& refused)
{
	const item_info* info = data.item(item_id);
	if (!info || !useful_to_bot(data, character, targets, item_id, refused)) return 0;
	for (const item_use::type use : {item_use::health, item_use::mana, item_use::stamina, item_use::food})
	{
		if (serves(*info, use)) return static_cast<std::uint64_t>(std::max(0, targets.of(use) - count_for(data, character, use)));
	}
	return 1;
}

std::string_view verdict_name(trade_verdict verdict)
{
	switch (verdict)
	{
	case trade_verdict::gift:         return "gift";
	case trade_verdict::fair:         return "fair";
	case trade_verdict::unfair:       return "unfair";
	case trade_verdict::cannot_carry: return "cannot carry";
	default:                          return "empty";
	}
}

bool can_take_trade(const game_data& data, const bot_character& character, const std::vector<trade_offer>& theirs,
	const std::vector<trade_offer>& mine)
{
	const auto weight_of = [&data](const trade_offer& offer) -> long long
	{
		const item_info* info = data.item(offer.item.item_id);
		return info ? static_cast<long long>(info->weight) * static_cast<long long>(std::max<std::uint64_t>(offer.amount, 1)) : 0;
	};
	long long weight = carried_weight(data, character);
	for (const trade_offer& offer : theirs) weight += weight_of(offer);
	for (const trade_offer& offer : mine) weight -= weight_of(offer);
	if (weight > static_cast<long long>(character.max_load) * 1000) return false;

	int needed = 0;
	for (const trade_offer& offer : theirs)
	{
		const item_info* info = data.item(offer.item.item_id);
		const bool joins = info && info->stackable && std::any_of(character.bag.begin(), character.bag.end(),
			[&offer](const item_slot& slot) { return slot.item_id == offer.item.item_id; });
		if (!joins) ++needed;
	}
	int vacated = 0;
	for (const trade_offer& offer : mine)
	{
		if (offer.slot < 0 || offer.slot >= static_cast<int>(character.bag.size())) continue;
		if (character.bag[static_cast<std::size_t>(offer.slot)].count <= offer.amount) ++vacated;
	}
	const int free = static_cast<int>(character.bag.size()) - character.bag_used();
	return needed <= free + vacated;
}

trade_view view_trade(const trade_settings& settings, const game_data& data, const bot_character& character, const supply_targets& targets,
	const std::vector<int>& refused, const std::vector<trade_offer>& theirs, const std::vector<trade_offer>& mine)
{
	trade_view view;
	std::map<int, std::uint64_t> need;   // item -> units it would still buy at a shop, used up offer by offer
	for (const trade_offer& offer : theirs)
	{
		auto [left, added] = need.try_emplace(offer.item.item_id, 0);
		if (added) left->second = units_needed(data, character, targets, offer.item.item_id, refused);
		// own_use_factor on the units it needs only: 100 food when it lacks 2 is worth more on 2
		const std::uint64_t units = std::max<std::uint64_t>(offer.amount, 1);
		const std::uint64_t used = std::min(units, left->second);
		const item_info* info = data.item(offer.item.item_id);
		if (info && info->stackable && used > 0 && used < units)
		{
			view.theirs += item_value(settings, data, offer.item, used, true) + item_value(settings, data, offer.item, units - used, false);
		}
		else
		{
			view.theirs += item_value(settings, data, offer.item, offer.amount, used > 0);
		}
		view.take_floor += take_floor(data, character, offer.item, offer.amount, left->second);   // uses up the need
	}
	for (const trade_offer& offer : mine)
	{
		view.mine += item_value(settings, data, offer.item, offer.amount, false);
		view.floor += give_floor(data, offer.item, offer.amount);
	}
	view.mine = std::max(view.mine, view.floor);
	view.their_items = static_cast<int>(theirs.size());
	view.my_items = static_cast<int>(mine.size());
	view.fits = can_take_trade(data, character, theirs, mine);
	return view;
}

trade_verdict judge_trade(const trade_settings& settings, const trade_view& view, double slip)
{
	if (view.their_items == 0 && view.my_items == 0) return trade_verdict::empty;
	if (!view.fits) return trade_verdict::cannot_carry;
	if (view.my_items == 0) return trade_verdict::gift;
	// The second hard floor: what it takes, at a shop's price, pays at least what a shop pays for what it gives. Rarity, attributes and
	// own use only add on top; they never stand in for it
	if (view.take_floor < view.floor) return trade_verdict::unfair;
	const double mine = std::max(view.mine * (1.0 - std::clamp(slip, 0.0, settings.value_slip_share)), view.floor);
	return view.theirs >= mine * settings.fair_ratio ? trade_verdict::fair : trade_verdict::unfair;
}

/// <summary>Whether a judge_bag verdict lets the item go to a player: sold or banked, never kept nor a broken one it drops (HH-0770).</summary>
static bool tradeable(const bag_entry& entry)
{
	return entry.verdict == bag_verdict::sell || entry.verdict == bag_verdict::bank;
}

bool still_for_sale(const bot_config& config, const game_data& data, const bot_character& character, build_kind build,
	const supply_targets& targets, const std::vector<int>& refused, int slot)
{
	const auto entries = judge_bag(config.errands, data, character, targets, refused, build == build_kind::mage);
	return std::any_of(entries.begin(), entries.end(), [slot](const bag_entry& entry) { return entry.slot == slot && tradeable(entry); });
}

std::optional<trade_ad> pick_sale(const bot_config& config, const game_data& data, const bot_character& character, build_kind build,
	const supply_targets& targets, const std::vector<int>& refused)
{
	std::optional<trade_ad> best;
	double best_value = 0.0;
	for (const bag_entry& entry : judge_bag(config.errands, data, character, targets, refused, build == build_kind::mage))
	{
		if (!tradeable(entry) || entry.slot < 0 || entry.slot >= static_cast<int>(character.bag.size())) continue;
		const item_slot& slot = character.bag[static_cast<std::size_t>(entry.slot)];
		if (slot.empty() || slot.equipped || slot.item_id == gold_id) continue;
		const std::uint64_t count = std::max<std::uint64_t>(slot.count, 1);
		const double value = item_value(config.trade, data, slot, count, false);
		if (value <= best_value) continue;
		const double floor = give_floor(data, slot, count);
		const auto price = static_cast<std::int64_t>(std::ceil(std::max(value * config.chat.sell_price_margin, floor)));
		if (price < 1) continue;
		best_value = value;
		best = trade_ad{true, slot.item_id, entry.slot, count, price, 0};
	}
	return best;
}

std::optional<trade_ad> pick_purchase(const bot_config& config, const game_data& data, const bot_character& character, build_kind build,
	const supply_targets& targets)
{
	const std::int64_t spare = static_cast<std::int64_t>(character.gold()) - pocket_gold(config.errands, character.level);
	if (spare <= 0) return std::nullopt;
	std::vector<item_use::type> uses{item_use::health};
	if (build == build_kind::mage) uses.push_back(item_use::mana);
	for (const item_use::type use : uses)
	{
		const int short_by = targets.of(use) - count_for(data, character, use);
		if (short_by <= 0) continue;
		const item_info* cheapest = nullptr;
		for (const auto& [id, info] : data.items())
		{
			if (!serves(info, use) || info.sell_price <= 0 || !data.sold_in_shop(id)) continue;
			if (!cheapest || info.sell_price < cheapest->sell_price) cheapest = &info;
		}
		if (!cheapest) continue;
		item_slot one;
		one.item_id = cheapest->id;
		one.count = 1;
		one.durability = cheapest->durability;   // a new one, at full durability
		const double value = item_value(config.trade, data, one, 1, true);
		const auto unit = std::min<std::int64_t>(static_cast<std::int64_t>(value * config.chat.buy_price_margin),
			buy_price(cheapest->sell_price, character.stats.chr));
		if (unit < 1) continue;
		const std::int64_t count = std::min<std::int64_t>(short_by, spare / unit);
		if (count < 1) continue;
		return trade_ad{false, cheapest->id, -1, static_cast<std::uint64_t>(count), unit, 0};
	}
	return std::nullopt;
}

confirm_step confirm_guard(std::uint32_t valued, std::uint32_t current, std::optional<bot_time> confirm_at_ms, bool confirmed, bot_time now)
{
	if (current != valued) return confirm_step::revalue;
	if (confirmed || !confirm_at_ms || !reached(now, *confirm_at_ms)) return confirm_step::wait;
	return confirm_step::confirm;
}

void trade_driver::reset()
{
	*this = trade_driver{};
}

void trade_driver::update(social_tick& tick)
{
	const exchange_state& exchange = tick.session.social().exchange;
	if (exchange.completes() != m_seen_completes || exchange.cancels() != m_seen_cancels)
	{
		const bool completed = exchange.completes() != m_seen_completes;
		m_seen_completes = exchange.completes();
		m_seen_cancels = exchange.cancels();
		if (m_active)
		{
			m_completed += completed ? 1 : 0;
			on_closed(tick, completed);
		}
	}
	if (exchange.opens() != m_seen_opens)
	{
		m_seen_opens = exchange.opens();
		if (exchange.open()) on_open(tick);
	}
	if (!m_active) return;
	if (!exchange.open())
	{
		m_active = false;   // closed with no notice it understood (it never lingers)
		return;
	}
	if (m_cancelling) return;
	if (reached(tick.now, m_opened_ms + static_cast<bot_time>(tick.config.trade.timeout_seconds) * 1000))
	{
		decline(tick, {}, std::format("still open after {} s", tick.config.trade.timeout_seconds));
		return;
	}
	if (tick.fighting)
	{
		decline(tick, "trade.busy", "a fight");
		return;
	}
	if (confirm_guard(m_valued_revision, exchange.revision(), m_confirm_at_ms, m_confirmed, tick.now) == confirm_step::revalue) evaluate(tick);
	if (!m_cancelling && confirm_guard(m_valued_revision, exchange.revision(), m_confirm_at_ms, m_confirmed, tick.now) == confirm_step::confirm)
	{
		// The swap guard: the revision it valued, never simply the latest
		tick.session.confirm_exchange(m_valued_revision);
		m_confirmed = true;
		think(thought_kind::social, tick.account(), std::format("trade: confirms {}'s trade at revision {} ({}: takes {:.0f}, gives {:.0f})",
			m_partner, m_valued_revision, verdict_name(m_verdict), m_view.theirs, m_view.mine));
	}
}

void trade_driver::on_open(social_tick& tick)
{
	const trade_settings& settings = tick.config.trade;
	m_partner = tick.session.social().exchange.partner();
	const std::string key = ascii_lower(m_partner);
	m_active = true;
	m_opened_ms = tick.now;
	m_valued_revision = 0;
	m_confirm_at_ms.reset();
	m_confirmed = false;
	m_added = false;
	m_expect_mine = false;
	m_cancelling = false;
	m_verdict = trade_verdict::empty;
	m_view = {};
	// One slip roll a trade (d-182): every revision is valued with it, so offering again fishes for nothing
	m_slip = tick.mind.slips(tick.random) ? std::uniform_real_distribution<double>(0.0, settings.value_slip_share)(tick.random) : 0.0;
	m_slip_noted = false;
	std::erase_if(m_cooldown, [&tick](const auto& entry) { return reached(tick.now, entry.second); });
	const bot_time window = static_cast<bot_time>(settings.trade_window_seconds) * 1000;
	while (!m_recent_opens.empty() && reached(tick.now, m_recent_opens.front() + window)) m_recent_opens.pop_front();
	m_recent_opens.push_back(tick.now);
	if (!settings.enabled)
	{
		decline(tick, {}, "trades are off");
		return;
	}
	if (static_cast<int>(m_recent_opens.size()) > settings.max_trades)
	{
		decline(tick, {}, std::format("more than {} trades in {} s", settings.max_trades, settings.trade_window_seconds));
		return;
	}
	if (const auto until = m_cooldown.find(key); until != m_cooldown.end() && !reached(tick.now, until->second))
	{
		decline(tick, {}, "a trade from the same player was just cancelled");
		return;
	}
	if (tick.fighting || tick.leaving)
	{
		decline(tick, "trade.busy", tick.fighting ? "a fight" : "leaving");
		return;
	}
	hb::logger::log<hb::log_channel::brain>("{}: trade: {} opens a trade", tick.account(), m_partner);
}

void trade_driver::on_closed(social_tick& tick, bool completed)
{
	m_active = false;
	if (!completed)
	{
		hb::logger::log<hb::log_channel::brain>("{}: trade: the trade with {} was cancelled{}", tick.account(), m_partner,
			m_cancelling ? " (by the bot)" : "");
		return;
	}
	think(thought_kind::social, tick.account(), std::format("trade: completed with {} ({}: took {:.0f}, gave {:.0f})", m_partner,
		verdict_name(m_verdict), m_view.theirs, m_view.mine));
	if (m_sale_offered) tick.social.withdraw_sale();
	if (m_purchase_offered) tick.social.bought();
	tell_partner(tick, m_verdict == trade_verdict::gift ? "trade.thanks_gift" : "trade.thanks_deal");
}

void trade_driver::tell_partner(social_tick& tick, std::string_view group)
{
	if (group.empty() || !tick.config.chat.enabled) return;
	tick.social.chat().say(tick, group, chat_fill{{"name", m_partner}}, is_valid_whisper_name(m_partner) ? m_partner : std::string());
}

bool trade_driver::add_own_side(social_tick& tick)
{
	m_added = true;   // decided once a trade: an advertised item for gold, or gold for an advertised purchase, or nothing
	m_sale_offered = false;
	m_purchase_offered = false;
	bot_session& session = tick.session;
	const bot_character& character = session.character();
	const auto& theirs = session.social().exchange.theirs();
	const bool gold_offered = std::any_of(theirs.begin(), theirs.end(), [](const trade_offer& offer) { return offer.item.item_id == gold_id; });
	if (gold_offered)
	{
		const auto& sale = tick.social.sale(character, tick.now);
		if (!sale || sale->slot < 0) return false;
		if (!still_for_sale(tick.config, tick.data, character, tick.traits.build, bot_social::targets_of(tick),
			session.refused_equips(), sale->slot))
		{
			const int item_id = sale->item_id;
			tick.social.withdraw_sale();
			// The player came to buy it: taking the gold as a gift would not be what they meant
			decline(tick, "reply.trade_none", std::format("withdrew its advert of {}: it needs it now", item_id));
			return false;
		}
		if (sale->count <= static_cast<std::uint64_t>(std::numeric_limits<int>::max())
			&& session.offer_exchange_item(sale->slot, static_cast<int>(sale->count)))
		{
			m_expect_mine = true;
			m_sale_offered = true;
			hb::logger::log<hb::log_channel::brain>("{}: trade: offers its advertised {} x{} to {}", tick.account(), sale->item_id, sale->count, m_partner);
			return true;
		}
		return false;
	}
	const auto& purchase = tick.social.purchase(tick.now);
	if (!purchase) return false;
	std::uint64_t units = 0;
	for (const trade_offer& offer : theirs)
	{
		if (offer.item.item_id == purchase->item_id) units += offer.amount;
	}
	units = std::min(units, purchase->count);
	if (units == 0) return false;
	std::int64_t amount = static_cast<std::int64_t>(units) * purchase->price;
	amount = std::min(amount, static_cast<std::int64_t>(character.gold()) - pocket_gold(tick.config.errands, character.level));
	int gold_slot = -1;
	for (std::size_t i = 0; i < character.bag.size(); ++i)
	{
		if (character.bag[i].item_id == gold_id && static_cast<std::int64_t>(character.bag[i].count) >= amount)
		{
			gold_slot = static_cast<int>(i);
			break;
		}
	}
	if (amount < 1 || amount > std::numeric_limits<int>::max() || gold_slot < 0 || !session.offer_exchange_item(gold_slot, static_cast<int>(amount)))
	{
		return false;
	}
	m_expect_mine = true;
	m_purchase_offered = true;
	hb::logger::log<hb::log_channel::brain>("{}: trade: offers {} gold for {} x{} from {}", tick.account(), amount, purchase->item_id, units, m_partner);
	return true;
}

void trade_driver::evaluate(social_tick& tick)
{
	bot_session& session = tick.session;
	const exchange_state& exchange = session.social().exchange;
	m_valued_revision = exchange.revision();
	m_confirm_at_ms.reset();
	if (m_confirmed) return;   // an offer after its confirm: the server cancels the trade (offers are frozen)
	if (!m_added && add_own_side(tick)) return;   // its own offer bumps the revision again: values once it is in
	if (m_cancelling) return;                     // add_own_side declined it
	if (m_expect_mine && exchange.mine().empty()) return;
	const trade_settings& settings = tick.config.trade;
	m_view = view_trade(settings, tick.data, session.character(),
		bot_social::targets_of(tick), session.refused_equips(),
		exchange.theirs(), exchange.mine());
	const trade_verdict verdict = judge_trade(settings, m_view, m_slip);
	if (m_slip > 0.0 && !m_slip_noted && verdict != judge_trade(settings, m_view))
	{
		m_slip_noted = true;
		tick.mind.note(tick.account(), "trade", std::format("valued its side {:.0f}% low and took {}'s offer ({:.0f} for {:.0f})", m_slip * 100.0,
			m_partner, m_view.theirs, m_view.mine));
	}
	m_verdict = verdict;
	switch (verdict)
	{
	case trade_verdict::gift:
	case trade_verdict::fair:
		m_confirm_at_ms = tick.now + tick.paced(settings.confirm_delay_min_ms, settings.confirm_delay_max_ms);
		hb::logger::log<hb::log_channel::brain>("{}: trade: {}'s offer at revision {} is {} (takes {:.0f}, gives {:.0f}, floor {:.0f})", tick.account(),
			m_partner, m_valued_revision, verdict_name(verdict), m_view.theirs, m_view.mine, m_view.floor);
		return;
	case trade_verdict::unfair:
		decline(tick, "trade.decline", std::format("unfair: takes {:.0f} for {:.0f}", m_view.theirs, m_view.mine));
		return;
	case trade_verdict::cannot_carry:
		decline(tick, "trade.cannot_carry", "it cannot carry it");
		return;
	default:
		return;   // nothing offered yet
	}
}

void trade_driver::decline(social_tick& tick, std::string_view group, std::string_view why)
{
	tick.session.cancel_exchange();
	m_cancelling = true;
	m_confirm_at_ms.reset();
	m_cooldown[ascii_lower(m_partner)] = tick.now + static_cast<bot_time>(tick.config.trade.partner_cooldown_seconds) * 1000;
	think(thought_kind::social, tick.account(), std::format("trade: declines {}'s trade ({})", m_partner, why));
	tell_partner(tick, group);
}

void trade_driver::cancel(social_tick& tick, std::string_view why)
{
	if (!m_active || m_cancelling || !tick.session.social().exchange.open()) return;
	decline(tick, {}, why);
}

} // namespace hb::bot_host
