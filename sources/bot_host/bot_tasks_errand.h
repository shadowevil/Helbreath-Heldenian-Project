// bot_tasks_errand.h: the town errand (HH-0667): to the warehouse, the blacksmith and the general shop, selling, repairing, buying,
// equipping and banking as a player does, then back to hunting.

#pragma once

#include "bot_errands.h"
#include "bot_tasks.h"
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace hb::bot_host
{

/// <summary>One trip to town (HH-0667): the stops it needs, in order, then it finishes and the brain picks the next task (a hunt).</summary>
/// <tags>bot task, errands, shop, bank</tags>
/// <remarks>
/// - Stops: the warehouse first only when the plan costs more than it carries and the bank holds gold (it takes back one gold slot);
///   the blacksmith when it has loot to sell, a weapon to repair or an upgrade within reach (world.db stock); the general shop for
///   supplies; last the warehouse again when its gold passes the pocket by the deposit minimum or it carries attributed items the
///   bank can take (can_bank). Each stop goes to the nearest building of its kind of the bot's town (town or farm) by doors.
/// - The wizard tower (HH-0668) after the blacksmith, when the brain has a spell to learn (bot_brain::spell_to_learn): its price is in
///   the withdrawal; at the sorcerer it buys spell after spell (ReqStudyMagic) while it carries the price past the supplies. An answer is
///   the spell in its mastery list or a refusal notice (the server sends no MagicStudyFail); a caster never buys a weapon upgrade, nor a
///   shield (its hands stay free for casting).
/// - The weapon it buys and its manual are kept from every sell to the end of the errand, even when the manual could not be read. A
///   broken spare that beats the wielded weapon is repaired (from the gold past the supplies) and wielded.
/// - At a stop: it finds the keeper in view (walking further in up to keeper_search_tries), walks up to it, stands a moment (browse),
///   then one request at a time with a pause between: sell lists, the shop list, purchases, a manual it bought (read on the potions'
///   channel), the equip, a repair quote and its confirm, a withdrawal or deposits. Decisions are made on the server's own shop list,
///   never on world.db alone (stock is seasonal).
/// - Every request waits for its answer (counted messages) or answer_timeout_ms; a request that fails is never sent again on this errand.
/// - A monster that hits it is answered first (hit_answer), not while a request is out. A death sends it back to the current stop's
///   building. A stop request ends it between requests. Past task_timeout_minutes it fails.
/// - Logged on the brain log: the plan, each request and its answer, and a summary; the totals go to the brain (note_errand).
/// </remarks>
class errand_task : public bot_task
{
public:
	errand_task(task_context& context, std::string reason);

	std::string_view name() const override { return "errand"; }
	std::string_view phase_name() const override;
	task_result update(task_context& context, bot_time now) override;
	bool busy_fighting() const override { return m_hits.active(); }
	bool awaiting_reply() const override { return m_phase == phase::waiting; }

private:
	enum class stop : std::uint8_t
	{
		withdraw,     // the warehouse, for gold
		blacksmith,
		tower,        // the wizard tower: spells (HH-0668)
		shop,
		deposit,      // the warehouse, for the surplus (decided on the way)
	};

	enum class phase : std::uint8_t
	{
		starting,     // plans the stops
		travel,       // to the current stop's building
		find_keeper,
		approach,
		pause,        // browsing or between requests
		waiting,      // a request is out
	};

	enum class request : std::uint8_t
	{
		none,
		sell,
		shop_list,
		buy,
		read_manual,
		repair_quote,
		repair_confirm,
		retrieve,
		retrieve_item,   // HH-0770: an item out of the bank (judge_bank)
		deposit,
		study,        // a spell at the wizard tower
	};

	/// <summary>What a stop's next action did.</summary>
	enum class step : std::uint8_t
	{
		sent,         // a request is out
		again,        // nothing sent now; ask again next tick (the potions' channel is busy)
		paused,       // nothing to wait for (an equip): pause, then the next
		done,         // the stop has nothing more to do
	};

	/// <summary>The counters a request's answer moves, taken when it is sent.</summary>
	struct baseline
	{
		int items_sold = 0;
		int cannot_sell = 0;
		int items_bought = 0;
		int not_enough_gold = 0;
		int cannot_carry = 0;
		int shop_replies = 0;
		int repair_quotes = 0;
		int cannot_repair = 0;
		int items_repaired = 0;
		int skills_trained = 0;
		int items_banked = 0;
		int retrieves = 0;
		int retrieves_refused = 0;
		int study_failed = 0;
		std::int64_t gold = 0;
	};

	void plan(task_context& context);
	/// <summary>Sets out for the current stop's building; skips a deposit with nothing to bank and a stop with no building in reach,
	/// so the stops may be over when it returns (stops_over).</summary>
	void begin_stop(task_context& context);
	/// <summary>Counts the last request's gold, clears the stop's progress and goes on to the next stop.</summary>
	void next_stop(task_context& context);
	/// <summary>Whether every stop is done or skipped: nothing may read m_stops[m_stop_index] then.</summary>
	bool stops_over() const { return m_stop_index >= m_stops.size(); }
	/// <summary>Finishes after the last stop: a failure only when a stop failed and none was made.</summary>
	task_result end_of_stops(task_context& context);
	/// <summary>The supplies this errand buys towards (errand_targets of its build, caution and hunger).</summary>
	supply_targets targets(const task_context& context) const;
	void update_travel(task_context& context, bot_time now);
	void update_find_keeper(task_context& context, bot_time now);
	/// <summary>Walking up to the keeper: once there, it browses a moment.</summary>
	void update_approach(task_context& context, bot_time now);
	/// <summary>Browsing or between requests: when the pause is over, the stop's next action.</summary>
	void update_pause(task_context& context, bot_time now);
	void update_waiting(task_context& context, bot_time now);
	/// <summary>Notes the bag slot a purchase landed in (the slot that now holds m_buying_id and did not before it was sent).</summary>
	void note_bought_slot(const bot_character& character);
	/// <summary>The next item to quote a repair for at this stop: the main weapon (no upgrade bought), else a better broken spare, else
	/// broken gear worth its repair (gear_repair_target, HH-0770); -1 none.</summary>
	int next_repair(task_context& context) const;
	/// <summary>Whether a slot holds the weapon this errand bought or its manual: never sold on this errand.</summary>
	bool bought_for_weapon(const bot_character& character, int slot) const;
	/// <summary>The next action at the current stop.</summary>
	step act(task_context& context, bot_time now);
	step act_blacksmith(task_context& context, bot_time now);
	step act_shop(task_context& context, bot_time now);
	/// <summary>At the warehouse first: the gold the plan lacks, one slot at a time; then (HH-0770) what judge_bank takes back, up to
	/// max_withdraw_items while the bag keeps withdraw_free_slots, putting on each piece that beats what it wears.</summary>
	step act_withdraw(task_context& context);
	/// <summary>Drops one broken bag item judge_bag will not repair (HH-0770); done when there is none.</summary>
	step drop_broken(task_context& context);
	step act_deposit(task_context& context, bot_time now);
	/// <summary>At the wizard tower: buys the next spell (bot_brain::spell_to_learn) while it carries its price past the supplies; one
	/// refusal ends the stop.</summary>
	step act_tower(task_context& context, bot_time now);
	/// <summary>Sends a sell list of the slots judge_bag sells (12 at most), the bought weapon and its manual aside; done when there are none.</summary>
	step sell(task_context& context);
	/// <summary>Buys the front of the purchase queue.</summary>
	step buy_next(task_context& context);
	/// <summary>Equips the item in a bag slot when the slot still holds item_id, unequipped and not broken; paused when it did.</summary>
	step equip(task_context& context, int slot, int item_id);
	/// <summary>Whether the request out has its answer.</summary>
	bool answered(const bot_character& character) const;
	/// <summary>Takes the counters and marks request out.</summary>
	void sent(task_context& context, request what, bot_time now, int expected = 1);
	/// <summary>Counts the gold the last request moved into the totals (its answers have come by the next action).</summary>
	void settle(const bot_character& character);
	/// <summary>Stands a while: low..high ms stretched by the pause trait.</summary>
	void pause(task_context& context, bot_time now, int low_ms, int high_ms);
	/// <summary>The keeper of the current stop in view; nullptr when not seen.</summary>
	const seen_entity* keeper(task_context& context) const;
	/// <summary>Walks to a tile a few steps from the keeper; false when none can be walked to.</summary>
	bool approach_keeper(task_context& context, const seen_entity& npc);
	task_result finish(task_context& context, bool ok, std::string_view why);
	std::string_view stop_name(stop s) const;
	std::string_view request_name(request r) const;

	std::string m_reason;
	phase m_phase = phase::starting;
	std::vector<stop> m_stops;
	std::size_t m_stop_index = 0;
	route_walker m_route;
	std::string m_building;
	int m_seen_deaths = 0;
	bot_time m_started_ms = 0;
	bot_time m_until_ms = 0;
	int m_keeper_tries = 0;
	bot_time m_keeper_wait_ms = 0;
	hit_answer m_hits;

	// The request out
	request m_request = request::none;
	request m_last = request::none;    // the last request, until settle counts its gold
	baseline m_base;
	int m_expected = 1;
	bot_time m_sent_ms = 0;

	int m_buying_id = 0;                // the purchase out
	std::vector<int> m_bag_before;      // the bag's item ids when it was sent

	// The current stop's progress (reset at each stop)
	int m_sell_batches = 0;
	bool m_listed = false;
	bool m_list_failed = false;
	std::vector<int> m_repairs_tried;   // slots quoted at this stop
	int m_repair_slot = -1;             // the slot quoted now
	bool m_repair_spare = false;        // a spare: paid only from the gold past the supplies
	bool m_repair_keeps_supplies = false;   // the quoted weapon is paid only from the gold past the supplies (a spare, or not yet near breaking)
	int m_rewield_slot = -1;            // a repaired weapon to wield when it beats the wielded one
	int m_rewield_id = 0;               // and the item it held when repaired
	bool m_armour_done = false;
	int m_armour_id = 0;
	int m_armour_slot = -1;
	bool m_supplies_planned = false;
	std::vector<purchase> m_queue;
	bool m_withdrawn = false;
	bool m_item_withdraw_failed = false;   // HH-0770: an item withdrawal refused, unanswered or too heavy: no more this errand
	std::vector<std::pair<int, item_slot>> m_dropped;   // HH-0770: (slot, item) dropped at this stop; still there at its end = refused
	bool m_gold_deposited = false;
	int m_items_deposited = 0;
	bool m_deposit_failed = false;

	// The weapon upgrade (once an errand, at the blacksmith; its slots are kept from every sell to the end)
	bool m_weapon_decided = false;
	std::optional<weapon_offer> m_offer;
	int m_offer_slot = -1;
	int m_manual_slot = -1;
	bool m_manual_read = false;
	bool m_weapon_equipped = false;

	// The wizard tower (HH-0668)
	int m_study_id = -1;                  // the spell asked for
	bool m_study_refused = false;

	// Across the errand
	std::int64_t m_supply_estimate = 0;   // what the planned supplies cost (world.db prices)
	std::int64_t m_planned_spend = 0;     // supplies and the weapon (or its repair): what a withdrawal covers
	std::int64_t m_weapon_budget = 0;     // weapon_budget of all its gold at the start: the counter spends no more
	std::vector<int> m_withdrawn_ids;     // HH-0770: items asked of the bank this errand (at most max_withdraw_items), never banked again on it
	int m_items_withdrawn = 0;            // ... of which the server handed over
	int m_items_dropped = 0;
	int m_failed_stops = 0;
	int m_done_stops = 0;
	errand_totals m_totals;
};

} // namespace hb::bot_host
