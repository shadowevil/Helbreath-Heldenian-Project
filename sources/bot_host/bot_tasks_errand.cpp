// bot_tasks_errand.cpp: the town errand. Notes: bot_tasks_errand.h.

#include "bot_tasks_errand.h"
#include "bot_brain.h"
#include "bot_game_data.h"
#include "bot_log_channels.h"
#include "bot_planner.h"
#include "game/balance_constants.h"
#include "item/item_enums.h"
#include "bot_thoughts.h"
#include "log.h"
#include <algorithm>
#include <format>
#include <utility>

namespace hb::bot_host
{

namespace item_ids = hb::shared::item;

constexpr int max_sell_entries = 12;           // RequestSellItemList carries 12 (dialog_box_sell_list.h)
constexpr int max_purchase_quantity = 50;      // the server's limit for one ReqPurchaseItem
constexpr int deposit_reach = 8;               // the client gives to the warehouse keeper within 8 tiles (dialog_box_bank)

/// <summary>Whether judge_bag banks anything the bank can take on this errand (can_bank).</summary>
static bool any_bankable(const errand_settings& settings, const bot_character& character, const std::vector<bag_entry>& verdicts)
{
	return can_bank(settings, character)
		&& std::any_of(verdicts.begin(), verdicts.end(), [](const bag_entry& e) { return e.verdict == bag_verdict::bank; });
}

/// <summary>Whether the bot fights by spell (bot_magic.h is_caster): its hands hold a wand or nothing (HH-0687).</summary>
static bool caster_bot(const task_context& context)
{
	return is_caster(context.data, context.session.character(), context.brain.build());
}

/// <summary>The cast gear an errand buys (bot_errands.h pick_cast_gear), a slip's worse wand noted. nullopt for none.</summary>
static std::optional<weapon_offer> buy_cast_gear(task_context& context, const std::vector<weapon_offer>& offers)
{
	const wits wit = context.brain.mind();
	const auto pick = pick_cast_gear(offers, wit, context.random);
	if (!pick) return std::nullopt;
	if (*pick != 0)
	{
		const auto name = [&context](const weapon_offer& offer) -> std::string
		{
			const item_info* info = context.data.item(offer.item_id);
			return info ? info->name : "?";
		};
		const weapon_offer& taken = offers[*pick];
		wit.note(context.session.account(), "cast_gear", std::format("buys {} (value {:.0f}, {} gold) instead of {} (value {:.0f}, {} gold)",
			name(taken), taken.rate, taken.total(), name(offers.front()), offers.front().rate, offers.front().total()));
	}
	return offers[*pick];
}

errand_task::errand_task(task_context& context, std::string reason)
	: m_reason(std::move(reason))
	, m_seen_deaths(context.session.deaths())
{
	m_hits.reset(context.session);
}

std::string_view errand_task::phase_name() const
{
	switch (m_phase)
	{
	case phase::starting:    return "starting";
	case phase::travel:      return "travel";
	case phase::find_keeper: return "find keeper";
	case phase::approach:    return "approach";
	case phase::pause:       return "pause";
	case phase::waiting:     return "waiting";
	}
	return "unknown";
}

std::string_view errand_task::stop_name(stop s) const
{
	switch (s)
	{
	case stop::withdraw:   return "warehouse (withdraw)";
	case stop::blacksmith: return "blacksmith";
	case stop::tower:      return "wizard tower";
	case stop::shop:       return "general shop";
	case stop::deposit:    return "warehouse (deposit)";
	}
	return "?";
}

std::string_view errand_task::request_name(request r) const
{
	switch (r)
	{
	case request::none:           return "none";
	case request::sell:           return "sell list";
	case request::shop_list:      return "shop list";
	case request::buy:            return "purchase";
	case request::read_manual:    return "manual";
	case request::repair_quote:   return "repair quote";
	case request::repair_confirm: return "repair";
	case request::retrieve:       return "withdrawal";
	case request::retrieve_item:  return "item withdrawal";
	case request::deposit:        return "deposit";
	case request::study:          return "spell";
	}
	return "?";
}

task_result errand_task::update(task_context& context, bot_time now)
{
	bot_session& session = context.session;
	if (session.dead()) return task_result::running;
	if (m_phase == phase::starting && m_stops.empty())
	{
		m_started_ms = now;
		plan(context);
		if (m_stops.empty()) return finish(context, true, "nothing to do in town");
		begin_stop(context);
		if (stops_over()) return end_of_stops(context);
	}
	if (reached(now, m_started_ms + static_cast<bot_time>(context.config.errands.task_timeout_minutes) * 60000))
	{
		return finish(context, false, std::format("timed out after {} min", context.config.errands.task_timeout_minutes));
	}
	if (m_phase == phase::waiting)
	{
		update_waiting(context, now);
		return task_result::running;
	}
	switch (m_hits.update(context, name(), now))
	{
	case hit_answer::result::defending: return task_result::running;
	case hit_answer::result::done:
		begin_stop(context);   // the stop again from wherever the defence left it
		return stops_over() ? end_of_stops(context) : task_result::running;
	case hit_answer::result::none: break;
	}
	navigator& nav = session.navigation();
	if (m_stop_requested && !nav.busy())
	{
		if (nav.status() == task_status::running) nav.cancel();
		return finish(context, true, "asked to stop");   // as civil_right_task: a stop is no failure (no back-off)
	}
	if (session.deaths() != m_seen_deaths)
	{
		m_seen_deaths = session.deaths();
		begin_stop(context);
		if (stops_over()) return end_of_stops(context);
	}

	switch (m_phase)
	{
	case phase::starting:    begin_stop(context); break;
	case phase::travel:      update_travel(context, now); break;
	case phase::find_keeper: update_find_keeper(context, now); break;
	case phase::approach:    update_approach(context, now); break;
	case phase::pause:       update_pause(context, now); break;
	case phase::waiting:     break;
	}
	return stops_over() ? end_of_stops(context) : task_result::running;
}

task_result errand_task::end_of_stops(task_context& context)
{
	// A deposit skipped for want of anything to bank is no failure
	const bool ok = m_done_stops > 0 || m_failed_stops == 0;
	return finish(context, ok, ok ? "done" : "no stop could be made");
}

supply_targets errand_task::targets(const task_context& context) const
{
	return errand_targets(context.config.errands, context.data, context.session.character(), context.brain.build(),
		context.brain.knowledge().traits().caution, context.brain.knowledge().traits().road_stamina_potions, context.brain.hunt_danger());
}

void errand_task::update_approach(task_context& context, bot_time now)
{
	if (context.session.navigation().status() == task_status::running) return;
	pause(context, now, context.config.errands.browse_min_ms, context.config.errands.browse_max_ms);
}

void errand_task::update_pause(task_context& context, bot_time now)
{
	if (!reached(now, m_until_ms) || context.session.navigation().busy()) return;
	switch (act(context, now))
	{
	case step::sent:   m_phase = phase::waiting; break;
	case step::again:  break;
	case step::paused: pause(context, now, context.config.errands.action_min_ms, context.config.errands.action_max_ms); break;
	case step::done:
		++m_done_stops;
		next_stop(context);
		break;
	}
}

void errand_task::plan(task_context& context)
{
	const errand_settings& settings = context.config.errands;
	const bot_character& character = context.session.character();
	const personality& traits = context.brain.knowledge().traits();
	const supply_targets wanted = targets(context);
	const std::vector<int> refused = context.session.refused_equips();
	const bool caster = caster_bot(context);
	const auto verdicts = judge_bag(settings, context.data, character, wanted, refused, caster);
	const int sells = static_cast<int>(std::count_if(verdicts.begin(), verdicts.end(), [](const bag_entry& e) { return e.verdict == bag_verdict::sell; }));
	const std::int64_t carried = static_cast<std::int64_t>(character.gold());
	const std::int64_t banked = static_cast<std::int64_t>(bank_gold(character));

	const int free_slots = static_cast<int>(character.bag.size()) - character.bag_used();
	// The slots as errand_state_of counts them (sold, or banked while the bank has room), so the plan and the brain's check judge alike
	const int emptiable = emptiable_slots(settings, character, verdicts);
	m_supply_estimate = supply_estimate(context.data, character, wanted,
		{carried + banked, free_slots + emptiable, settings.free_slots_after_buying, settings.supply_keep_gold});

	const int repair_slot = repair_target(context.data, character, settings.repair_opportunistic_share);
	std::int64_t repair_cost = 0;
	if (repair_slot >= 0)
	{
		const item_slot& slot = character.bag[static_cast<std::size_t>(repair_slot)];
		if (const item_info* info = context.data.item(slot.item_id)) repair_cost = std::max(0, repair_price(*info, slot.durability));
	}
	// The spell due first: the blacksmith comes before the tower, so its price is kept out of what the weapon may cost (HH-0687)
	const std::optional<int> study_id = context.brain.spell_to_learn(context.session, context.home_town);
	const magic_info* spell = study_id ? context.data.magic(*study_id) : nullptr;
	const std::int64_t spell_cost = spell ? spell->gold_cost + context.config.magic.learn_gold_reserve : 0;
	m_weapon_budget = weapon_budget(settings, carried + banked - spell_cost, m_supply_estimate, traits.greed);
	// A caster's melee weapon is its fallback: repaired, never upgraded (HH-0668); its upgrade is better cast gear (HH-0687)
	const auto stock = world_stock(context.data, errand_keeper::blacksmith);
	std::optional<weapon_offer> offer;
	if (caster)
	{
		const auto gear = cast_gear_offers(context.data, character, stock, m_weapon_budget, current_casting_value(context.data, character, refused, &settings.loot),
			context.brain.refused_cast_gear());
		if (!gear.empty()) offer = gear.front();
	}
	else
	{
		offer = choose_weapon(settings, context.data, character, stock, m_weapon_budget, current_weapon_rate(context.data, character, refused));
	}
	// The supplies first (HH-0769): the withdrawal draws their reserve with the weapon work, the gear's repairs (HH-0770) and the spell
	const std::int64_t gear_cost = gear_repair_cost(settings, context.data, character, refused, caster);
	const std::int64_t planned = supply_reserve(settings, m_supply_estimate) + (offer ? offer->total() : repair_cost) + gear_cost + spell_cost;
	m_planned_spend = planned;
	if (wanted.recall_by_danger && count_for(context.data, character, item_use::recall) < wanted.recall && m_supply_estimate > 0)
	{
		think(thought_kind::errand, context.session.account(), std::format("errand: {} recall scrolls for the danger of its hunt (danger {:.2f})", wanted.recall,
			context.brain.hunt_danger()));
	}

	// HH-0770: the bank read back, when the bag has room for it; an item taken out to sell sends it to the blacksmith too
	const auto from_bank = withdraw_room(settings, character, 0) > 0 ? judge_bank(settings, context.data, character, refused, caster) : std::vector<bank_entry>{};
	const bool bank_sells = std::any_of(from_bank.begin(), from_bank.end(), [](const bank_entry& e) { return e.verdict == bank_verdict::sell; });
	const bool drops = std::any_of(verdicts.begin(), verdicts.end(), [](const bag_entry& e) { return e.verdict == bag_verdict::drop; });
	const bool gear_repair = gear_cost > 0 || gear_repair_target(settings, context.data, character, refused, caster, {}) >= 0;
	if ((planned > carried && banked > 0) || !from_bank.empty()) m_stops.push_back(stop::withdraw);
	const bool smith = repair_slot >= 0 || offer || sells > 0 || bank_sells || drops || gear_repair;
	if (smith) m_stops.push_back(stop::blacksmith);
	if (spell) m_stops.push_back(stop::tower);
	if (m_supply_estimate > 0) m_stops.push_back(stop::shop);
	if (!m_stops.empty() || any_bankable(settings, character, verdicts) || deposit_amount(settings, carried, character.level, traits.greed) > 0) m_stops.push_back(stop::deposit);

	std::string stops;
	for (const stop s : m_stops) stops += std::format("{}{}", stops.empty() ? "" : ", ", stop_name(s));
	think(thought_kind::errand, context.session.account(), std::format("errand ({}): {}; {} to sell, {} from the bank, supplies ~{} gold, {}{}, gold {} carried + {} banked",
		m_reason, stops.empty() ? "no stops" : stops, sells, from_bank.size(), m_supply_estimate,
		offer ? std::format("upgrade {} ~{} gold{}", context.data.item(offer->item_id)->name, offer->total(), offer->manual_id ? " with its manual" : "")
			: repair_slot >= 0 ? std::format("repair ~{} gold", repair_cost) : std::string("no weapon work"),
		spell ? std::format(", spell {} {} gold", spell->name, spell->gold_cost) : std::string(), carried, banked));
}

void errand_task::begin_stop(task_context& context)
{
	m_request = request::none;
	m_keeper_tries = 0;
	m_keeper_wait_ms = 0;
	if (m_stop_index >= m_stops.size()) return;
	const bot_character& character = context.session.character();
	const std::string side = character.side();
	const std::string town = side != "none" ? side : context.home_town;
	const stop current = m_stops[m_stop_index];
	if (current == stop::deposit)
	{
		// Decided now, after the shopping: no trip when there is nothing to bank
		const errand_settings& settings = context.config.errands;
		const auto verdicts = judge_bag(settings, context.data, character, targets(context), context.session.refused_equips(), caster_bot(context));
		if (!any_bankable(settings, character, verdicts) && deposit_amount(settings, static_cast<std::int64_t>(character.gold()), character.level,
			context.brain.knowledge().traits().greed) <= 0)
		{
			++m_stop_index;
			if (m_stop_index < m_stops.size()) begin_stop(context);
			return;
		}
	}
	const std::string_view kind = current == stop::blacksmith ? "bsmith" : current == stop::shop ? "gshop" : current == stop::tower ? "wzdtwr" : "wrhus";
	// The nearest building of the kind by doors (the farm's when it hunts there); the town has one wizard tower
	const navigator& nav = context.session.navigation();
	std::optional<std::size_t> best_doors;
	m_building.clear();
	const std::vector<std::string> buildings = current == stop::tower ? std::vector<std::string>{std::string(tower_of(town))} : errand_buildings(town, kind);
	for (const std::string& building : buildings)
	{
		const auto route = find_map_route(context.data.world(), context.config.travel, nav.map_name(), building, std::max(character.level, 1));
		if (route && (!best_doors || route->size() < *best_doors))
		{
			best_doors = route->size();
			m_building = building;
		}
	}
	if (m_building.empty())
	{
		hb::logger::log<hb::log_channel::brain>("{}: errand: no {} of {} can be reached from {}", context.session.account(), kind, town, nav.map_name());
		++m_failed_stops;
		++m_stop_index;
		if (m_stop_index < m_stops.size()) begin_stop(context);
		return;
	}
	m_route.start(m_building);
	m_phase = phase::travel;
}

void errand_task::next_stop(task_context& context)
{
	settle(context.session.character());
	++m_stop_index;
	m_sell_batches = 0;
	m_listed = false;
	m_list_failed = false;
	m_queue.clear();
	m_supplies_planned = false;
	m_armour_done = false;
	m_armour_id = 0;
	m_armour_slot = -1;
	m_repairs_tried.clear();
	m_repair_slot = -1;
	m_repair_spare = false;
	m_repair_keeps_supplies = false;
	m_rewield_slot = -1;
	// HH-0770: a drop whose slot still holds the item once the stop is over was refused; never dropped again this session
	for (const item_slot& item : drops_refused(context.session.character(), m_dropped)) context.session.note_refused_drop(item);
	m_dropped.clear();
	if (!stops_over()) begin_stop(context);
}

void errand_task::update_travel(task_context& context, bot_time now)
{
	bot_session& session = context.session;
	const auto& mode = session.character().combat_mode;
	if (!mode || *mode) session.set_combat_mode(false);   // nobody walks into a shop with a drawn sword
	switch (m_route.update(session.navigation(), context.world.world, context.config.travel, session.level(), now, &context.brain.shared()))
	{
	case route_walker::result::running: return;
	case route_walker::result::failed:
		hb::logger::log<hb::log_channel::brain>("{}: errand: cannot reach {}: {}", session.account(), m_building, m_route.failure());
		++m_failed_stops;
		next_stop(context);
		return;
	case route_walker::result::arrived: break;
	}
	m_phase = phase::find_keeper;
	m_keeper_wait_ms = now + context.config.errands.keeper_wait_ms;
}

const seen_entity* errand_task::keeper(task_context& context) const
{
	if (stops_over()) return nullptr;
	const stop current = m_stops[m_stop_index];
	const int config = current == stop::blacksmith ? errand_keeper::blacksmith : current == stop::shop ? errand_keeper::shop
		: current == stop::tower ? tower_keeper : errand_keeper::warehouse;
	for (const seen_entity* npc : context.session.navigation().view().npcs())
	{
		if (npc->config_id == config) return npc;
	}
	return nullptr;
}

bool errand_task::approach_keeper(task_context& context, const seen_entity& npc)
{
	navigator& nav = context.session.navigation();
	const map_grid* grid = context.world.maps.get(nav.map_name());
	if (!grid) return false;
	const errand_settings& settings = context.config.errands;
	const tile_pos from = nav.position();
	std::vector<tile_pos> tiles;
	for (int dy = -settings.approach_max_tiles; dy <= settings.approach_max_tiles; ++dy)
	{
		for (int dx = -settings.approach_max_tiles; dx <= settings.approach_max_tiles; ++dx)
		{
			const tile_pos tile{npc.tile.x + dx, npc.tile.y + dy};
			const int distance = chebyshev(npc.tile, tile);
			if (distance >= settings.approach_min_tiles && (tile == from || standable(*grid, nav, from, tile))) tiles.push_back(tile);
		}
	}
	if (tiles.empty()) return false;
	if (std::find(tiles.begin(), tiles.end(), from) != tiles.end()) return true;   // already there
	const tile_pos tile = pick_one(context.random, tiles);
	return nav.walk_to(nav.map_name(), tile.x, tile.y, travel_pace::arrive);
}

void errand_task::update_find_keeper(task_context& context, bot_time now)
{
	navigator& nav = context.session.navigation();
	if (nav.busy() || nav.status() == task_status::running) return;
	if (const seen_entity* npc = keeper(context))
	{
		if (approach_keeper(context, *npc))
		{
			m_phase = phase::approach;
			return;
		}
	}
	if (!reached(now, m_keeper_wait_ms)) return;
	if (m_keeper_tries >= context.config.errands.keeper_search_tries)
	{
		hb::logger::log<hb::log_channel::brain>("{}: errand: no keeper found in {}", context.session.account(), m_building);
		++m_failed_stops;
		next_stop(context);
		return;
	}
	// Further in, as a player looks round the room
	const errand_settings& settings = context.config.errands;
	++m_keeper_tries;
	m_keeper_wait_ms = now + settings.keeper_wait_ms;
	const map_grid* grid = context.world.maps.get(nav.map_name());
	if (!grid) return;
	const tile_pos from = nav.position();
	std::vector<tile_pos> tiles;
	for (int dy = -settings.walk_in_max_tiles; dy <= settings.walk_in_max_tiles; ++dy)
	{
		for (int dx = -settings.walk_in_max_tiles; dx <= settings.walk_in_max_tiles; ++dx)
		{
			const tile_pos tile{from.x + dx, from.y + dy};
			if (chebyshev(from, tile) >= settings.walk_in_min_tiles && standable(*grid, nav, from, tile)) tiles.push_back(tile);
		}
	}
	if (!tiles.empty())
	{
		const tile_pos tile = pick_one(context.random, tiles);
		nav.walk_to(nav.map_name(), tile.x, tile.y, travel_pace::stroll);
	}
}

void errand_task::pause(task_context& context, bot_time now, int low_ms, int high_ms)
{
	const double scale = std::clamp(context.brain.knowledge().traits().pause_scale, 0.1, 10.0);
	m_until_ms = now + static_cast<bot_time>(random_between(context.random, low_ms, high_ms) * scale);
	m_phase = phase::pause;
}

void errand_task::sent(task_context& context, request what, bot_time now, int expected)
{
	const bot_character& c = context.session.character();
	m_base = {c.items_sold, c.cannot_sell, c.items_bought, c.not_enough_gold, c.cannot_carry, c.shop_replies, c.repair_quotes, c.cannot_repair,
		c.items_repaired, c.skills_trained, c.items_banked, c.retrieves, c.retrieves_refused, c.study_failed, static_cast<std::int64_t>(c.gold())};
	m_request = what;
	m_last = what;
	m_expected = expected;
	m_sent_ms = now;
}

bool errand_task::answered(const bot_character& c) const
{
	switch (m_request)
	{
	case request::none:           return true;
	case request::sell:           return c.items_sold + c.cannot_sell - m_base.items_sold - m_base.cannot_sell >= m_expected;
	case request::shop_list:      return c.shop_replies > m_base.shop_replies;
	case request::buy:
		return c.items_bought - m_base.items_bought >= m_expected || c.not_enough_gold > m_base.not_enough_gold || c.cannot_carry > m_base.cannot_carry;
	case request::read_manual:    return c.skills_trained > m_base.skills_trained;
	case request::repair_quote:   return c.repair_quotes > m_base.repair_quotes || c.cannot_repair > m_base.cannot_repair;
	case request::repair_confirm:
		return c.items_repaired > m_base.items_repaired || c.not_enough_gold > m_base.not_enough_gold || c.cannot_repair > m_base.cannot_repair;
	case request::retrieve:
	case request::retrieve_item:
		return c.retrieves > m_base.retrieves || c.retrieves_refused > m_base.retrieves_refused || c.cannot_carry > m_base.cannot_carry;
	case request::deposit:        return c.items_banked > m_base.items_banked;
	case request::study:          return knows_spell(c, m_study_id) || c.study_failed > m_base.study_failed;
	}
	return true;
}

void errand_task::update_waiting(task_context& context, bot_time now)
{
	const bot_character& c = context.session.character();
	const errand_settings& settings = context.config.errands;
	const bool done = answered(c);
	if (!done && !reached(now, m_sent_ms + settings.answer_timeout_ms)) return;
	const std::string_view account = context.session.account();
	if (!done)
	{
		hb::logger::log<hb::log_channel::brain>("{}: errand: no answer to its {} in {} ms; not asked again", account, request_name(m_request),
			settings.answer_timeout_ms);
	}
	switch (m_request)
	{
	case request::sell:
		m_totals.items_sold += c.items_sold - m_base.items_sold;
		break;
	case request::shop_list:
		m_listed = done;
		m_list_failed = !done;
		if (done) hb::logger::log<hb::log_channel::brain>("{}: errand: {} lists {} items", account, m_building, c.shop_items.size());
		break;
	case request::buy:
		m_totals.items_bought += c.items_bought - m_base.items_bought;
		if (const item_info* info = context.data.item(m_buying_id); info && serves(*info, item_use::food))
		{
			m_totals.food_bought += c.items_bought - m_base.items_bought;
		}
		note_bought_slot(c);
		if (c.not_enough_gold > m_base.not_enough_gold || c.cannot_carry > m_base.cannot_carry || !done) m_queue.clear();   // the rest would fail alike
		break;
	case request::read_manual:
		m_manual_read = true;
		m_totals.skills_read += c.skills_trained - m_base.skills_trained;
		break;
	case request::repair_quote:
	{
		// A spare, or a weapon not yet near breaking, is repaired only from the gold past the supplies; a broken or nearly broken one
		// from all it carries
		if (c.repair_quotes > m_base.repair_quotes && c.repair_quote_slot == m_repair_slot
			&& can_afford_repair(static_cast<std::int64_t>(c.gold()), c.repair_quote_price, m_supply_estimate, m_repair_keeps_supplies)
			&& context.session.repair_confirm(m_repair_slot))
		{
			hb::logger::log<hb::log_channel::brain>("{}: errand: repairs {}slot {} for {} gold", account, m_repair_spare ? "a spare in " : "",
				m_repair_slot, c.repair_quote_price);
			sent(context, request::repair_confirm, now);
			return;
		}
		break;
	}
	case request::repair_confirm:
		m_totals.repaired += c.items_repaired - m_base.items_repaired;
		if (c.items_repaired > m_base.items_repaired)
		{
			// A broken one stays off once repaired (HandleItemRepaired)
			m_rewield_slot = m_repair_slot;
			m_rewield_id = c.bag[static_cast<std::size_t>(m_repair_slot)].item_id;
		}
		break;
	case request::retrieve:
		// Taken: the next slot may still be wanted (act_withdraw checks the shortfall); refused or unanswered: no more
		if (!done || c.retrieves_refused > m_base.retrieves_refused || c.cannot_carry > m_base.cannot_carry) m_withdrawn = true;
		break;
	case request::retrieve_item:
		if (!done || c.retrieves_refused > m_base.retrieves_refused || c.cannot_carry > m_base.cannot_carry) m_item_withdraw_failed = true;
		else ++m_items_withdrawn;
		break;
	case request::deposit:
		if (!done) m_deposit_failed = true;
		else m_totals.items_banked += c.items_banked - m_base.items_banked;
		break;
	case request::study:
	{
		const bool learned = knows_spell(c, m_study_id);
		m_study_refused = !learned;
		context.brain.note_spell_study(learned, m_study_id, now);
		break;
	}
	case request::none:
		break;
	}
	m_request = request::none;
	pause(context, now, settings.action_min_ms, settings.action_max_ms);
}

void errand_task::settle(const bot_character& character)
{
	if (m_last == request::none) return;
	const std::int64_t delta = static_cast<std::int64_t>(character.gold()) - m_base.gold;
	switch (m_last)
	{
	case request::sell:           m_totals.sold_gold += std::max<std::int64_t>(delta, 0); break;
	case request::buy:
	case request::study:
	case request::repair_quote:
	case request::repair_confirm: m_totals.spent_gold += std::max<std::int64_t>(-delta, 0); break;
	case request::retrieve:       m_totals.banked_gold -= std::max<std::int64_t>(delta, 0); break;
	case request::deposit:        m_totals.banked_gold += std::max<std::int64_t>(-delta, 0); break;
	default: break;
	}
	m_last = request::none;
}

errand_task::step errand_task::act(task_context& context, bot_time now)
{
	settle(context.session.character());
	if (stops_over()) return step::done;
	switch (m_stops[m_stop_index])
	{
	case stop::withdraw:   return act_withdraw(context);
	case stop::blacksmith: return act_blacksmith(context, now);
	case stop::tower:      return act_tower(context, now);
	case stop::shop:       return act_shop(context, now);
	case stop::deposit:    return act_deposit(context, now);
	}
	return step::done;
}

errand_task::step errand_task::sell(task_context& context)
{
	const errand_settings& settings = context.config.errands;
	if (m_sell_batches >= settings.max_sell_batches) return step::done;
	const bot_character& character = context.session.character();
	std::vector<std::pair<int, int>> entries;
	for (const bag_entry& entry : judge_bag(settings, context.data, character, targets(context), context.session.refused_equips(), caster_bot(context)))
	{
		if (entry.verdict != bag_verdict::sell || static_cast<int>(entries.size()) >= max_sell_entries) continue;
		if (bought_for_weapon(character, entry.slot)) continue;   // a manual that could not be read leaves its weapon unwielded: kept
		const item_slot& slot = character.bag[static_cast<std::size_t>(entry.slot)];
		entries.emplace_back(entry.slot, static_cast<int>(std::max<std::uint64_t>(slot.count, 1)));
	}
	if (entries.empty() || !context.session.sell_items(entries)) return step::done;
	++m_sell_batches;
	hb::logger::log<hb::log_channel::brain>("{}: errand: sells {} items in {}", context.session.account(), entries.size(), m_building);
	sent(context, request::sell, now_ms(), static_cast<int>(entries.size()));
	return step::sent;
}

errand_task::step errand_task::buy_next(task_context& context)
{
	const seen_entity* npc = keeper(context);
	if (m_queue.empty() || !npc) return step::done;
	const purchase next = m_queue.front();
	m_queue.erase(m_queue.begin());
	const int quantity = std::clamp(next.quantity, 1, max_purchase_quantity);
	const bot_character& character = context.session.character();
	if (!context.session.purchase_item(next.item_id, quantity, 0, npc->id)) return step::paused;
	const item_info* info = context.data.item(next.item_id);
	hb::logger::log<hb::log_channel::brain>("{}: errand: buys {} x {} at {} gold", context.session.account(), quantity, info ? info->name : "?",
		next.unit_price);
	m_buying_id = next.item_id;
	m_bag_before.clear();
	for (const item_slot& slot : character.bag) m_bag_before.push_back(slot.empty() ? 0 : slot.item_id);
	sent(context, request::buy, now_ms(), quantity);
	return step::sent;
}

void errand_task::note_bought_slot(const bot_character& character)
{
	int bought = -1;
	for (std::size_t i = 0; i < character.bag.size() && i < m_bag_before.size(); ++i)
	{
		if (!character.bag[i].empty() && character.bag[i].item_id == m_buying_id && m_bag_before[i] != m_buying_id)
		{
			bought = static_cast<int>(i);
			break;
		}
	}
	if (bought < 0) return;
	if (m_offer && m_buying_id == m_offer->item_id) m_offer_slot = bought;
	else if (m_offer && m_buying_id == m_offer->manual_id) m_manual_slot = bought;
	else if (m_buying_id == m_armour_id) m_armour_slot = bought;
}

bool errand_task::bought_for_weapon(const bot_character& character, int slot) const
{
	if (!m_offer || slot < 0 || static_cast<std::size_t>(slot) >= character.bag.size()) return false;
	const int id = character.bag[static_cast<std::size_t>(slot)].item_id;
	return (slot == m_offer_slot && id == m_offer->item_id) || (slot == m_manual_slot && id == m_offer->manual_id);
}

errand_task::step errand_task::equip(task_context& context, int slot, int item_id)
{
	const bot_character& character = context.session.character();
	if (slot < 0 || static_cast<std::size_t>(slot) >= character.bag.size()) return step::done;
	const item_slot& item = character.bag[static_cast<std::size_t>(slot)];
	const item_info* info = item.empty() || item.item_id != item_id ? nullptr : context.data.item(item.item_id);
	if (!info || item.equipped || (info->durability > 0 && item.durability <= 0)) return step::done;
	if (!context.session.equip_item(slot)) return step::paused;
	++m_totals.equipped;
	hb::logger::log<hb::log_channel::brain>("{}: errand: equips {}{} (slot {})", context.session.account(), info->name, attribute_note(item), slot);
	return step::paused;
}

int errand_task::next_repair(task_context& context) const
{
	const bot_character& character = context.session.character();
	const auto tried = [this](int slot) { return std::find(m_repairs_tried.begin(), m_repairs_tried.end(), slot) != m_repairs_tried.end(); };
	if (!m_offer)
	{
		const int main = repair_target(context.data, character, context.config.errands.repair_opportunistic_share);
		if (main >= 0 && !tried(main)) return main;
	}
	if (const int spare = spare_repair_target(context.data, character, m_repairs_tried); spare >= 0) return spare;
	return gear_repair_target(context.config.errands, context.data, character, context.session.refused_equips(), caster_bot(context), m_repairs_tried);
}

/// <summary>The gold the spell due still costs at the tower, which comes after the smith (its price and magic.learn_gold_reserve); 0
/// with none due.</summary>
static std::int64_t spell_cost_due(task_context& context)
{
	const std::optional<int> study_id = context.brain.spell_to_learn(context.session, context.home_town);
	const magic_info* spell = study_id ? context.data.magic(*study_id) : nullptr;
	return spell ? spell->gold_cost + context.config.magic.learn_gold_reserve : 0;
}

errand_task::step errand_task::act_blacksmith(task_context& context, bot_time now)
{
	bot_session& session = context.session;
	const bot_character& character = session.character();
	const errand_settings& settings = context.config.errands;
	const seen_entity* npc = keeper(context);
	if (m_sell_batches == 0 && sell(context) == step::sent) return step::sent;
	if (!m_listed && !m_list_failed && npc)
	{
		if (!session.request_shop_contents(errand_keeper::blacksmith)) return step::done;
		sent(context, request::shop_list, now);
		return step::sent;
	}
	const bool list_ok = m_listed && character.shop_npc == errand_keeper::blacksmith;
	// A caster: its melee weapon repaired only, better cast gear bought, no shield (HH-0668, HH-0687)
	const bool caster = caster_bot(context);
	if (!m_weapon_decided && list_ok)
	{
		m_weapon_decided = true;
		// The plan's budget (all its gold, the bank's included), within what it carries now past the supplies and the spell
		const std::int64_t budget = smith_budget(settings, m_weapon_budget, static_cast<std::int64_t>(character.gold()), m_supply_estimate,
			spell_cost_due(context));
		const std::vector<int> refused = session.refused_equips();
		m_offer = caster ? buy_cast_gear(context, cast_gear_offers(context.data, character, character.shop_items, budget,
				current_casting_value(context.data, character, refused, &settings.loot), context.brain.refused_cast_gear()))
			: choose_weapon(settings, context.data, character, character.shop_items, budget, current_weapon_rate(context.data, character, refused));
		if (m_offer)
		{
			if (m_offer->manual_id != 0) m_queue.push_back({m_offer->manual_id, 1, m_offer->manual_price, item_use::manual});
			m_queue.push_back({m_offer->item_id, 1, m_offer->price, std::nullopt});
		}
	}
	if (!m_queue.empty()) return buy_next(context);
	// Not bought (refused, no gold or room): the old weapon's repair is still to do
	if (m_offer && m_offer_slot < 0) m_offer.reset();
	if (m_offer)
	{
		// The manual first (a skill at 0 never trains), on the potions' channel, then the weapon
		if (m_offer->manual_id != 0 && !m_manual_read)
		{
			if (!bought_for_weapon(character, m_manual_slot)) m_manual_read = true;
			else if (context.brain.survival().busy(now)) return step::again;
			else if (context.brain.survival().use_manual(session, m_manual_slot, now))
			{
				sent(context, request::read_manual, now);
				return step::sent;
			}
			else m_manual_read = true;
		}
		if (!m_weapon_equipped)
		{
			// Only with its skill above 0 (a skill at 0 never trains): an unread manual leaves the new weapon in the bag. A caster's new
			// wand is the brain's to take out (bot_brain::update_loadout)
			m_weapon_equipped = true;
			const item_info* weapon = context.data.item(m_offer->item_id);
			if (!caster && weapon && knows_weapon_skill(character, *weapon) && equip(context, m_offer_slot, m_offer->item_id) == step::paused) return step::paused;
		}
	}
	if (m_rewield_slot >= 0 && caster) m_rewield_slot = -1;   // a caster's repaired fallback stays in the bag
	if (m_rewield_slot >= 0)
	{
		// A repaired weapon that beats the one in hand (or a repaired broken one with nothing in hand) is wielded
		const int slot = std::exchange(m_rewield_slot, -1);
		const item_info* repaired = context.data.item(character.bag[static_cast<std::size_t>(slot)].item_id);
		const auto pos = repaired ? static_cast<item_ids::EquipPos>(repaired->equip_pos) : item_ids::EquipPos::None;
		const bool weapon = pos == item_ids::EquipPos::RightHand || pos == item_ids::EquipPos::TwoHand;   // repaired armour goes on as an upgrade (the hunt's)
		const double wielded = weapon_rate(context.data.item(equipped_weapon(context.data, character)), character.stats.str);
		if (weapon && weapon_rate(repaired, character.stats.str) > wielded && equip(context, slot, m_rewield_id) == step::paused)
		{
			return step::paused;
		}
	}
	if (npc)
	{
		if (const int slot = next_repair(context); slot >= 0)
		{
			m_repairs_tried.push_back(slot);
			m_repair_slot = slot;
			m_repair_spare = m_offer || slot != repair_target(context.data, character, settings.repair_opportunistic_share);
			m_repair_keeps_supplies = m_repair_spare || !past_urgent_wear(context.data, character.bag[static_cast<std::size_t>(slot)], settings);
			if (session.repair_quote(slot, npc->id))
			{
				sent(context, request::repair_quote, now);
				return step::sent;
			}
			return step::paused;
		}
	}
	if (!m_armour_done && list_ok)
	{
		m_armour_done = true;
		const std::int64_t spare = static_cast<std::int64_t>(character.gold()) - supply_reserve(settings, m_supply_estimate) - spell_cost_due(context)
			- pocket_gold(settings, character.level);
		// Two hands taken (or a caster's kept free) means no shield
		const bool two_handed = caster || [&]
		{
			const item_info* weapon = context.data.item(equipped_weapon(context.data, character));
			return weapon && static_cast<item_ids::EquipPos>(weapon->equip_pos) == item_ids::EquipPos::TwoHand;
		}();
		m_armour_id = choose_armour(context.data, character, character.shop_items,
			static_cast<std::int64_t>(static_cast<double>(std::max<std::int64_t>(spare, 0)) * settings.armour_budget_share), two_handed);
		if (m_armour_id != 0)
		{
			m_queue.push_back({m_armour_id, 1, buy_price(context.data.item(m_armour_id)->sell_price, character.stats.chr), std::nullopt});
			return buy_next(context);
		}
	}
	if (m_armour_slot >= 0)
	{
		if (equip(context, std::exchange(m_armour_slot, -1), std::exchange(m_armour_id, 0)) == step::paused) return step::paused;
	}
	// The broken items the repairs left (HH-0770), then what the new weapon made spare
	if (drop_broken(context) == step::paused) return step::paused;
	return sell(context);
}

errand_task::step errand_task::drop_broken(task_context& context)
{
	bot_session& session = context.session;
	const bot_character& character = session.character();
	for (const bag_entry& entry : judge_bag(context.config.errands, context.data, character, targets(context), session.refused_equips(), caster_bot(context)))
	{
		const auto asked = [&entry](const std::pair<int, item_slot>& d) { return d.first == entry.slot; };
		if (entry.verdict != bag_verdict::drop || std::any_of(m_dropped.begin(), m_dropped.end(), asked)) continue;
		const item_slot item = character.bag[static_cast<std::size_t>(entry.slot)];
		const item_info* info = context.data.item(item.item_id);
		if (!session.drop_item(entry.slot)) return step::done;
		m_dropped.emplace_back(entry.slot, item);
		++m_items_dropped;
		hb::logger::log<hb::log_channel::brain>("{}: errand: drops {} (slot {}, {})", session.account(), info ? info->name : "?", entry.slot, entry.reason);
		return step::paused;
	}
	return step::done;
}

errand_task::step errand_task::act_shop(task_context& context, bot_time now)
{
	bot_session& session = context.session;
	const bot_character& character = session.character();
	const errand_settings& settings = context.config.errands;
	if (m_sell_batches == 0 && sell(context) == step::sent) return step::sent;
	if (!m_listed && !m_list_failed && keeper(context))
	{
		if (!session.request_shop_contents(errand_keeper::shop)) return step::done;
		sent(context, request::shop_list, now);
		return step::sent;
	}
	if (!m_supplies_planned && m_listed && character.shop_npc == errand_keeper::shop)
	{
		m_supplies_planned = true;
		std::vector<int> stock;
		for (const auto& [id, plus] : character.shop_items)
		{
			if (plus == 0) stock.push_back(id);
		}
		const int free_slots = static_cast<int>(character.bag.size()) - character.bag_used();
		m_queue = plan_supplies(context.data, character, targets(context), stock,
			{static_cast<std::int64_t>(character.gold()), free_slots, settings.free_slots_after_buying, settings.supply_keep_gold});
		// A slip forgets supplies (HH-0688): one kind for a bright bot, up to all it may forget for a new player, who also buys up to half
		// fewer health potions; it hunts short of them until the next errand
		const wits wit = context.brain.mind();
		if (wit.slips(context.random))
		{
			std::string forgot;
			for (const item_use::type kind : forget_supplies(m_queue, wit, context.random))
			{
				forgot += std::format("{}the {}s", forgot.empty() ? "" : ", ", item_use_name(kind));
			}
			const int fewer = short_health(m_queue, wit.grow(settings.restock_slip_mild, settings.restock_slip_gross));
			if (!forgot.empty() || fewer > 0)
			{
				wit.note(session.account(), "restock", std::format("forgets {}; {} fewer health potions", forgot.empty() ? "nothing" : forgot, fewer));
			}
		}
	}
	return buy_next(context);
}

errand_task::step errand_task::act_tower(task_context& context, bot_time now)
{
	if (m_study_refused || !keeper(context)) return step::done;
	bot_session& session = context.session;
	const bot_character& character = session.character();
	const std::optional<int> id = context.brain.spell_to_learn(session, context.home_town);
	const magic_info* spell = id ? context.data.magic(*id) : nullptr;
	// From the gold it carries (the tower takes none from the bank), the supplies still to buy kept back
	const std::int64_t spare = static_cast<std::int64_t>(character.gold()) - supply_reserve(context.config.errands, m_supply_estimate);
	if (!spell || *id == m_study_id || !can_afford_spell(context.config.magic, *spell, spare) || !session.study_magic(*id)) return step::done;
	m_study_id = *id;
	hb::logger::log<hb::log_channel::brain>("{}: errand: asks the sorcerer for {} ({} gold, INT {})", session.account(), spell->name, spell->gold_cost,
		spell->int_limit);
	sent(context, request::study, now);
	return step::sent;
}

errand_task::step errand_task::act_withdraw(task_context& context)
{
	bot_session& session = context.session;
	const bot_character& character = session.character();
	if (!m_withdrawn)
	{
		// One gold slot at a time until the plan is covered (deposits never merge, so the bank holds several)
		const std::int64_t shortfall = m_planned_spend - static_cast<std::int64_t>(character.gold());
		const int slot = shortfall > 0 ? bank_gold_slot(character, shortfall) : -1;
		if (slot >= 0 && session.retrieve_item(slot))
		{
			hb::logger::log<hb::log_channel::brain>("{}: errand: takes {} gold from the bank", session.account(), character.bank[static_cast<std::size_t>(slot)].count);
			sent(context, request::retrieve, now_ms());
			return step::sent;
		}
		m_withdrawn = true;
	}
	// HH-0770: what it took back to wear goes on here (a caster's wand is the brain's to take out, bot_brain::update_loadout)
	const errand_settings& settings = context.config.errands;
	const std::vector<int> refused = session.refused_equips();
	const bool caster = caster_bot(context);
	if (!caster)
	{
		const int better = gear_upgrade_slot(context.data, character, refused, settings.loot, false);
		if (better >= 0 && equip(context, better, character.bag[static_cast<std::size_t>(better)].item_id) == step::paused) return step::paused;
	}
	// Then the next item judge_bank takes out, judged afresh (the bank's slots close up after each), while the bag keeps its room
	if (m_item_withdraw_failed || withdraw_room(settings, character, static_cast<int>(m_withdrawn_ids.size())) <= 0) return step::done;
	const long long limit = static_cast<long long>(character.max_load) * hb::shared::balance::weight_units_per_stone;
	const long long carried = carried_weight(context.data, character);
	for (const bank_entry& entry : judge_bank(settings, context.data, character, refused, caster))
	{
		const item_slot& slot = character.bank[static_cast<std::size_t>(entry.slot)];
		const item_info* info = context.data.item(slot.item_id);
		if (!info || (limit > 0 && carried + info->weight > limit)) continue;   // too heavy now: the server would refuse it
		if (!session.retrieve_item(entry.slot)) return step::done;
		m_withdrawn_ids.push_back(slot.item_id);
		hb::logger::log<hb::log_channel::brain>("{}: errand: takes {}{} from the bank ({})", session.account(), info->name, attribute_note(slot), entry.reason);
		sent(context, request::retrieve_item, now_ms());
		return step::sent;
	}
	return step::done;
}

errand_task::step errand_task::act_deposit(task_context& context, bot_time now)
{
	bot_session& session = context.session;
	const bot_character& character = session.character();
	const errand_settings& settings = context.config.errands;
	const seen_entity* npc = keeper(context);
	if (!npc || m_deposit_failed) return step::done;
	if (chebyshev(npc->tile, session.navigation().position()) > deposit_reach)
	{
		if (approach_keeper(context, *npc))
		{
			m_phase = phase::approach;
			return step::again;
		}
		return step::done;
	}
	const bool room = character.max_bank_items <= 0 || character.bank_used() < character.max_bank_items;
	if (!room) return step::done;
	if (!m_gold_deposited)
	{
		m_gold_deposited = true;
		const std::int64_t amount = deposit_amount(settings, static_cast<std::int64_t>(character.gold()), character.level,
			context.brain.knowledge().traits().greed);
		const auto gold_slot = std::find_if(character.bag.begin(), character.bag.end(), [](const item_slot& s) { return s.item_id == item_ids::ItemId::Gold; });
		if (amount > 0 && gold_slot != character.bag.end()
			&& session.give_item(static_cast<int>(gold_slot - character.bag.begin()), static_cast<int>(std::min<std::int64_t>(amount, 2000000000)), npc->id))
		{
			hb::logger::log<hb::log_channel::brain>("{}: errand: banks {} gold", session.account(), amount);
			sent(context, request::deposit, now);
			return step::sent;
		}
	}
	if (m_items_deposited >= settings.max_bank_items) return step::done;
	for (const bag_entry& entry : judge_bag(settings, context.data, character, targets(context), session.refused_equips(), caster_bot(context)))
	{
		if (entry.verdict != bag_verdict::bank) continue;
		const item_slot& slot = character.bag[static_cast<std::size_t>(entry.slot)];
		if (std::find(m_withdrawn_ids.begin(), m_withdrawn_ids.end(), slot.item_id) != m_withdrawn_ids.end()) continue;   // taken out this errand (HH-0770)
		if (!session.give_item(entry.slot, static_cast<int>(std::max<std::uint64_t>(slot.count, 1)), npc->id)) return step::done;
		++m_items_deposited;
		const item_info* info = context.data.item(slot.item_id);
		hb::logger::log<hb::log_channel::brain>("{}: errand: banks {}{} ({})", session.account(), info ? info->name : "?", attribute_note(slot), entry.reason);
		sent(context, request::deposit, now);
		return step::sent;
	}
	return step::done;
}

task_result errand_task::finish(task_context& context, bool ok, std::string_view why)
{
	const bot_character& character = context.session.character();
	settle(character);
	const item_info* weapon = context.data.item(equipped_weapon(context.data, character));
	// HH-0770: the wear of what it wears and of anything broken it still carries
	std::string wear;
	for (const item_slot& slot : character.bag)
	{
		const item_info* info = slot.empty() ? nullptr : context.data.item(slot.item_id);
		if (!info || info->durability <= 0 || (!slot.equipped && slot.durability > 0)) continue;
		wear += std::format("{}{}{} {}/{}{}", wear.empty() ? "" : ", ", info->name, attribute_note(slot), slot.durability, info->durability,
			slot.equipped ? "" : " broken");
	}
	think(thought_kind::errand, context.session.account(), std::format("errand {} ({}): sold {} items for {} gold, bought {} for {} gold, banked {} "
		"gold and {} items, took back {} items, dropped {}, repaired {}, equipped {}, manuals {}; {} of {} stops failed; gold {}, weapon {}; wear: {}",
		ok ? "done" : "failed", why, m_totals.items_sold, m_totals.sold_gold, m_totals.items_bought, m_totals.spent_gold, m_totals.banked_gold,
		m_totals.items_banked, m_items_withdrawn, m_items_dropped, m_totals.repaired, m_totals.equipped, m_totals.skills_read, m_failed_stops,
		m_stops.size(), character.gold(), weapon ? weapon->name : "fists", wear.empty() ? "none" : wear));
	context.brain.note_errand(ok, m_totals, context.session, now_ms());
	if (ok) return task_result::finished;
	m_failure = std::format("errand: {}", why);
	return task_result::failed;
}

} // namespace hb::bot_host
