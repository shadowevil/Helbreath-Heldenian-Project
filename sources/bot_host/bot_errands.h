// bot_errands.h: town errands' pure decisions (HH-0667): the server's shop, repair and bank prices, what a bot keeps, sells or banks,
// what it buys, which weapon is an upgrade, and when an errand is due. No network and no clock of their own: --brain-check runs them
// on made-up characters against the real game data. Every behaviour number comes from bots.json's errands section (d-167).

#pragma once

#include "bot_clock.h"
#include "bot_config.h"
#include "bot_intelligence.h"
#include "bot_knowledge.h"
#include "bot_survival.h"
#include "item/item_enums.h"
#include <cstdint>
#include <limits>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace hb::bot_host
{

class game_data;
struct bot_character;
struct item_info;
struct item_slot;
struct hunting_spot;

/// <summary>The npc_configs ids of the keepers an errand visits (world.db map_npcs: one of each in every gshop, bsmith and wrhus map).</summary>
namespace errand_keeper
{
	constexpr int shop = 56;          // shop_keeper, type 15, shop 1: potions, food, scrolls
	constexpr int blacksmith = 62;    // blacksmith_keeper, type 24, shop 2: weapons, armour, manuals; repairs
	constexpr int warehouse = 58;     // warehouse_keeper, type 20: the bank (never give a shopkeeper anything: it lands on the floor)
}

/// <summary>The building maps of a kind ("gshop", "bsmith", "wrhus") a citizen of town may use: the town's and its farm's
/// (gshop_1, gshop_1f for aresden; _2 for elvine). Empty for any other town.</summary>
/// <tags>errands, buildings</tags>
/// <remarks>The server sells only on a map whose location is the buyer's own town (a traveller anywhere); every one of these maps is
/// located in its town (world.db maps), and buying needs m_is_processing_allowed, which bsmith and gshop maps set (player_modes.cpp).</remarks>
std::vector<std::string> errand_buildings(std::string_view town, std::string_view kind);

/// <summary>What one unit costs (item_manager.cpp req_purchase_item_handler): the price less (CHR - 10) / 4 percent, the discount
/// never below 0 nor at half the price.</summary>
/// <tags>errands, shop, price</tags>
int buy_price(int sell_price, int charisma);

/// <summary>What a shop pays for a bag slot (item_manager.cpp sale_price): half the price times the wear left (half the price for an
/// item that does not wear), times the count, halved for a traveller; 0 when it cannot be sold (gold, no price, broken). Attributes
/// add to the real price; this is the floor.</summary>
/// <tags>errands, shop, sell, price</tags>
int sale_price(const item_info& info, const item_slot& slot, bool traveller);

/// <summary>What the blacksmith asks to repair (item_manager.cpp req_repair_item_handler): half the price when broken, else half the
/// price less the share left of it; -1 for an item that does not wear.</summary>
/// <tags>errands, repair, price</tags>
int repair_price(const item_info& info, int durability);

/// <summary>Whether the server would let the character wear or wield an item (item_manager.cpp equip_item_handler): equipment, level,
/// gender (an unknown gender wears nothing gendered), STR for its weight, and for head, body, arms and boots the stat named by effect
/// value 4 (10 STR .. 15 CHR) at effect value 5.</summary>
/// <tags>errands, equip</tags>
bool can_wear(const item_info& info, const bot_character& character);

/// <summary>Whether something is worn on a place (a full-body robe covers body, arms and legs; a two-hander both hands).</summary>
/// <tags>errands, equip</tags>
bool worn_on(const game_data& data, const bot_character& character, hb::shared::item::EquipPos place);

/// <summary>A weapon's average damage a second for this STR: its dice (value1 x (value2 + 1) / 2 + value3) over the swing time of its
/// attack delay; fists (no item) by fist_damage over the bare swing.</summary>
/// <tags>errands, weapon</tags>
double weapon_rate(const item_info* info, int str);

/// <summary>Whether an item is one of the loot settings' quest items (by its unique name): kept whatever it sells for, banked, never sold.</summary>
/// <tags>errands, loot, special items</tags>
bool is_special_item(const loot_settings& rules, const item_info& info);

/// <summary>Whether an item beats what the character wears (HH-0734), the one rule for judging a drop and for putting a found piece on: a
/// melee weapon it can wield with its skill known whose damage a second beats the wielded one's (or its fists') by weapon_margin, never
/// into a shield's way (a two-hander); armour for body, legs, boots, arms, head or a shield (never under a two-hander) that it can wear
/// and that has more defence than the piece on that place by armour_margin, or fills a bare one. A caster takes no weapon and no shield:
/// its hands are the brain's (HH-0687). A weapon also needs its skill at upgrade_min_skill_share of the wielded weapon's skill or more
/// (a skill-1 axe never replaces a skill-70 sword). Never an item the server refused (refused: bag slots from refused_equips; their item
/// ids are refused wherever found). False when rules.equip_upgrades is off. HH-0764: an item is worth its base times (1 + attribute_bonus),
/// the worn piece the same; candidate is the bag slot being judged (its attributes), nullptr for a plain item (a drop on the ground).</summary>
/// <tags>errands, loot, equip, upgrade</tags>
bool is_gear_upgrade(const game_data& data, const bot_character& character, const item_info& info, const std::vector<int>& refused,
	const loot_settings& rules, bool caster, const item_slot* candidate = nullptr);

/// <summary>What an item's prefix and secondary attribute add to its worth (HH-0764): the sum over both of the loot weight x the real
/// effect (value x the server's multiplier, item_manager.cpp and attribute_*_types). 0 for a plain item. A caster counts no melee
/// attribute (attack ratio, combo, damage, critical, poison, agile, critical chance). HH-0770: Sharp and Ancient add flat damage on the
/// server, so they count as weight x value / info's average damage (a +7 Sharp long sword of 5 average is worth 2.4 times the plain one);
/// with no info (nullptr, or no damage) they count 0.</summary>
/// <tags>errands, loot, attributes</tags>
double attribute_bonus(const item_slot& slot, const loot_settings& rules, bool caster, const item_info* info);

/// <summary>What cast gear in a slot is worth to a caster (HH-0770): casting_value (1 + its mana save percent), plus special_weight x the
/// cast chance its Special prefix adds (value x 3 percent, magic_manager.cpp player_magic_cast_chance). 0 for an item that stops a cast.</summary>
/// <tags>errands, loot, attributes, wand</tags>
double cast_gear_worth(const item_info& info, const item_slot& slot, const loot_settings& rules);

/// <summary>Whether an attributed item is a rare worth keeping (d-202, HH-0770): its items.sell_price reaches keep_rare_armour_min_price for
/// armour and shields, keep_rare_min_price for anything else; never a tool (a hand item of mining, fishing, farming or no skill).</summary>
/// <tags>errands, loot, attributes, d-202</tags>
bool keeps_rare(const loot_settings& rules, const item_info& info);

/// <summary>The bag slot of a piece it carries that is_gear_upgrade and not worn, not broken and not refused by the server; -1 when none.</summary>
/// <tags>errands, loot, equip, upgrade</tags>
int gear_upgrade_slot(const game_data& data, const bot_character& character, const std::vector<int>& refused, const loot_settings& rules,
	bool caster);

/// <summary>How many of each supply a bot carries, from its build and caution (errand settings: base + per_caution x caution).</summary>
/// <tags>errands, supplies</tags>
struct supply_targets
{
	int health = 0;
	int mana = 0;            // mages
	int revitalizing = 0;    // SP potions: stamina and the poison cure
	int food = 0;
	int recall = 0;
	bool recall_by_danger = false;   // HH-0711: the hunt's danger, not caution or level, raised the recall target
	int recall_keep = 0;             // HH-0711: the recall target before the gold cap: what a bot keeps (and never sells), where recall is what it buys
	/// <summary>The target of a use kind; 0 for any other.</summary>
	int of(item_use::type use) const;
	/// <summary>What a bot keeps of a use kind before it sells the surplus: of, and for recall the uncapped target.</summary>
	int keep_of(item_use::type use) const;
};

/// <summary>The supplies a bot of this build and caution carries: base + per_caution x caution of each kind, rounded; mana for a
/// mage only; recall scrolls from recall_min_caution or, however bold, from recall_min_level. A bot that drinks on the road
/// (road_potions, HH-0718) carries road_potion_extra more revitalizing potions.</summary>
/// <remarks>HH-0711: a hunt of danger recall_danger_min or more (hunt_danger, 0..1) carries recall scrolls whatever the caution: recall_danger_base +
/// round(recall_per_danger x danger + recall_per_caution x caution) + level / recall_level_step, at most recall_danger_max and at most danger_cap
/// (the scrolls its gold pays for, errand_targets); the larger of that and the caution and level rule's count is the target.</remarks>
/// <tags>errands, supplies</tags>
supply_targets supply_targets_for(const errand_settings& settings, build_kind build, double caution, int level, bool road_potions = false,
	double hunt_danger = 0.0, int danger_cap = std::numeric_limits<int>::max());

/// <summary>How dangerous a hunting spot is for the recall rule, 0..1 (HH-0711): the larger of the share of its monsters that cast (magic_level above 0)
/// or shoot from recall_ranged_range tiles, the share too strong for the bot (danger_share), and what deaths and hazards (its own and the pool's, as the
/// spot ranking reads them: death_factor and pooled_danger, 1 for none) took off the spot's score.</summary>
/// <tags>errands, supplies, danger</tags>
double hunt_recall_danger(const errand_settings& settings, const game_data& data, const hunting_spot& spot, double danger_share, double death_factor,
	double pooled_danger);

/// <summary>The supplies an errand buys towards now: supply_targets_for plus the food that brings a known hunger up to
/// food_hunger_target (the bot eats it while it shops), by the average effect of the general shop's cheapest food.</summary>
/// <tags>errands, supplies, hunger</tags>
/// <remarks>HH-0711: a hunt_danger raises the recall target as supply_targets_for says, its extra scrolls costing at most recall_gold_share of the gold
/// carried and banked (cheapest_price).</remarks>
supply_targets errand_targets(const errand_settings& settings, const game_data& data, const bot_character& character, build_kind build,
	double caution, bool road_potions = false, double hunt_danger = 0.0);

/// <summary>One purchase: quantity of an item at its unit price; use is the supply kind it fills (none for a weapon or armour).</summary>
struct purchase
{
	int item_id = 0;
	int quantity = 0;
	int unit_price = 0;
	std::optional<item_use::type> use;
};

/// <summary>What a supply plan may spend: the gold and the free slots, and what the top-up past one of each kind leaves of both.</summary>
struct supply_limits
{
	std::int64_t budget = 0;
	int free_slots = 0;
	int keep_slots = 0;           // free_slots_after_buying
	std::int64_t keep_gold = 0;   // supply_keep_gold
};

/// <summary>The supplies to buy from a stock (item ids for sale): first one of each kind it lacks, within the whole budget and every
/// free slot (a poor or laden bot still buys food), then each up to its target less what is held, keeping keep_gold and keep_slots,
/// in the order health, food, revitalizing, mana, recall. The cheapest item of a use, or, when slots are fewer than wanted, the one of
/// the largest effect it can afford (a big potion saves a slot).</summary>
/// <tags>errands, supplies, shop</tags>
std::vector<purchase> plan_supplies(const game_data& data, const bot_character& character, const supply_targets& targets,
	const std::vector<int>& stock, const supply_limits& limits);

/// <summary>A deliberate mistake (HH-0688): every line of some supply kinds dropped from a plan (forgotten restock items), one kind for a
/// bright bot, up to every one it may forget for a new player (wits::count), each drawn at random among those it holds. Never food
/// (hunger is a need: a starving bot that forgot it would only come back for it) and never health potions (the one supply a hunt cannot
/// do without; short_health buys fewer of them instead); a cure, mana or recall may be forgotten. The kinds dropped; empty, with no draw,
/// when the plan holds no other kind.</summary>
/// <tags>errands, supplies, intelligence, mistakes</tags>
std::vector<item_use::type> forget_supplies(std::vector<purchase>& plan, const wits& mind, std::mt19937& random);

/// <summary>A deliberate mistake (HH-0688): each health potion line of a plan cut by share (0..1) of its quantity, rounded down, never to
/// fewer than one, so a hunt never starts without a potion it meant to buy. The potions dropped; 0 at a share of 0.</summary>
/// <tags>errands, supplies, intelligence, mistakes</tags>
int short_health(std::vector<purchase>& plan, double share);

/// <summary>What to do with a bag slot on an errand.</summary>
enum class bag_verdict : std::uint8_t
{
	keep,
	sell,
	bank,
	drop,    // HH-0770: broken and not worth its repair (no shop buys a broken item): dropped at the blacksmith
};

/// <summary>judge_bag's verdict on one bag slot, with the reason the logs show.</summary>
struct bag_entry
{
	int slot = -1;
	bag_verdict verdict = bag_verdict::keep;
	std::string_view reason;
};

/// <summary>A verdict for every bag item but gold: keep what it wears, its supplies (up to keep_supplies_factor x the target), a
/// better weapon to equip, a broken weapon to repair when nothing is wielded, armour for an empty place, a manual it should read, and
/// what cannot be sold; for a caster its best cast gear when it beats what it holds (HH-0687: a wand needs no wand skill to cast, so
/// the weapon rule would sell it; HH-0770: worth cast_gear_worth); gear that beats what it wears (is_gear_upgrade); bank the loot
/// settings' quest items; sell the rest.</summary>
/// <remarks>HH-0770, d-202: an attributed item it does not wear is banked when keeps_rare holds (sold while can_bank does not), else
/// sold. A broken item is kept when its repair is worth it (a rare attributed one, a weapon beating the wielded one, armour it would
/// wear: gear_repair_target), else dropped.</remarks>
/// <tags>errands, bag, sell, bank</tags>
std::vector<bag_entry> judge_bag(const errand_settings& settings, const game_data& data, const bot_character& character,
	const supply_targets& targets, const std::vector<int>& refused, bool caster = false);

/// <summary>A broken unworn bag item worth its repair (HH-0770; judge_bag keeps it for this), slots in skip aside: the first one; -1 for
/// none. The blacksmith repairs it after the weapons (repair_target, spare_repair_target).</summary>
/// <tags>errands, repair</tags>
int gear_repair_target(const errand_settings& settings, const game_data& data, const bot_character& character, const std::vector<int>& refused,
	bool caster, const std::vector<int>& skip);

/// <summary>What every repair gear_repair_target would make costs (HH-0770), less the broken main weapon (the plan counts that itself): the
/// plan's withdrawal covers it.</summary>
/// <tags>errands, repair, budget</tags>
std::int64_t gear_repair_cost(const errand_settings& settings, const game_data& data, const bot_character& character, const std::vector<int>& refused,
	bool caster);

/// <summary>The drops the server refused (HH-0770): of the (bag slot, item) pairs an errand dropped, those whose slot still holds the same
/// item (same_item) once the answers have come. The session remembers them (character.undroppable) and judge_bag keeps them.</summary>
/// <tags>errands, drop</tags>
std::vector<item_slot> drops_refused(const bot_character& character, const std::vector<std::pair<int, item_slot>>& dropped);

/// <summary>How many more items an errand may take out of the bank now (HH-0770): max_withdraw_items less the asked so far, and the free
/// bag slots past withdraw_free_slots; never below 0.</summary>
/// <tags>errands, bank</tags>
int withdraw_room(const errand_settings& settings, const bot_character& character, int asked);

/// <summary>What to take back out of the bank (HH-0770).</summary>
enum class bank_verdict : std::uint8_t
{
	wear,   // it beats what the bot wears (or a caster's cast gear)
	sell,   // an early attributed item (d-202): the bank is no place for it
};

/// <summary>judge_bank's verdict on one bank slot, with the reason the logs show.</summary>
struct bank_entry
{
	int slot = -1;
	bank_verdict verdict = bank_verdict::wear;
	std::string_view reason;
};

/// <summary>The bank items to withdraw (HH-0770), every wear first, then every sell, in bank order: gear that beats what it wears
/// (is_gear_upgrade with its attributes; for a caster cast gear worth more than it holds, cast_gear_worth), and attributed items below
/// the d-202 floor (keeps_rare) that sell. Never gold, a quest item or a broken item. judge_bag gives each the same verdict once it is in
/// the bag (kept, or sold), so nothing withdrawn is banked again. Never to wear an item the server refused to equip this session
/// (character.unequippable). Bank slots shift on every withdrawal: judge again after each.</summary>
/// <tags>errands, bank, d-202</tags>
std::vector<bank_entry> judge_bank(const errand_settings& settings, const game_data& data, const bot_character& character,
	const std::vector<int>& refused, bool caster = false);

/// <summary>Whether this errand may bank an item: max_bank_items above 0 and room in the bank (a capacity not yet told counts as room).
/// Bank verdicts count towards an errand only while this holds, so an item the bank cannot take never sends a bot to town.</summary>
/// <tags>errands, bank</tags>
bool can_bank(const errand_settings& settings, const bot_character& character);

/// <summary>The bag slots judge_bag would empty on an errand: every sell and drop verdict, and the bank verdicts while can_bank holds.</summary>
/// <tags>errands, bag</tags>
int emptiable_slots(const errand_settings& settings, const bot_character& character, const std::vector<bag_entry>& verdicts);

/// <summary>A weapon on offer: the item and its price, and the manual it needs first (0 none) with its price.</summary>
struct weapon_offer
{
	int item_id = 0;
	int price = 0;
	int manual_id = 0;
	int manual_price = 0;
	double rate = 0.0;
	int total() const { return price + manual_price; }
};

/// <summary>The best weapon of a stock ((item id, +N) pairs) the bot could wield, within budget: +0 only, right hand or two hands,
/// an attack weapon, no bow; its skill known, or its manual in the same stock (bought too). An upgrade only when its weapon_rate beats
/// current_rate by upgrade_margin; the highest rate wins, the cheaper on a tie. nullopt when none.</summary>
/// <tags>errands, weapon, upgrade</tags>
std::optional<weapon_offer> choose_weapon(const errand_settings& settings, const game_data& data, const bot_character& character,
	const std::vector<std::pair<int, int>>& stock, std::int64_t budget, double current_rate);

/// <summary>A caster's cast gear on offer in a stock ((item id, +N) pairs), best first (HH-0687): +0 only, cast-allowing (bot_magic.h
/// casting_value) and better than current_value (what the best it holds is worth; 0 for none), one it can wear (the shop's MS0 needs
/// level 30), within budget and its carry limit; the higher value first, the cheaper on a tie. Empty when none. offer.rate holds the
/// casting value; no manual (a wand casts with its skill at 0). The first is the choice, the others a slip's (HH-0688 worse_pick). An
/// item in refused_items (one the server refused to equip, bot_brain::refused_cast_gear) is never offered again.</summary>
/// <tags>errands, wand, magic, upgrade</tags>
std::vector<weapon_offer> cast_gear_offers(const game_data& data, const bot_character& character, const std::vector<std::pair<int, int>>& stock,
	std::int64_t budget, double current_value, const std::vector<int>& refused_items = {});

/// <summary>Which of cast_gear_offers (best first) an errand buys: the first, or by a slip (HH-0688) a worse one it could afford, the
/// runner-up for a bright bot, any of them for a new player (wits::worse_pick). One roll a decision, and only with two or more on offer,
/// so intelligence 1 draws nothing. nullopt for none.</summary>
/// <tags>errands, wand, intelligence, mistakes</tags>
std::optional<std::size_t> pick_cast_gear(const std::vector<weapon_offer>& offers, const wits& wit, std::mt19937& random);

/// <summary>What the best cast gear a character holds is worth (bot_magic.h best_cast_gear, casting_value; with rules, cast_gear_worth,
/// so a Special wand counts its cast chance); 0 for none.</summary>
double current_casting_value(const game_data& data, const bot_character& character, const std::vector<int>& refused,
	const loot_settings* rules = nullptr);

/// <summary>One cheap armour piece for a place it wears nothing on (body, legs, boots, arms, head; a shield unless two_handed): the
/// highest defence it can wear within budget, the cheaper on a tie. 0 when none.</summary>
/// <tags>errands, armour</tags>
int choose_armour(const game_data& data, const bot_character& character, const std::vector<std::pair<int, int>>& stock, std::int64_t budget,
	bool two_handed);

/// <summary>What a bot with this much gold spends on a weapon at most: the gold past the supplies' reserve (supply_reserve), times
/// weapon_budget_share less weapon_budget_greed_cut x greed. The one rule for the errand check, the plan and the counter.</summary>
std::int64_t weapon_budget(const errand_settings& settings, std::int64_t gold, std::int64_t supplies, double greed);

/// <summary>The gold an errand holds back for its supplies (HH-0769): their estimate and, when it buys any, supply_keep_gold, which
/// plan_supplies never spends past the first of each kind. The withdrawal draws it, and the smith and the tower leave it alone, so the
/// general shop (the last stop) can buy them all.</summary>
/// <tags>errands, supplies, budget</tags>
std::int64_t supply_reserve(const errand_settings& settings, std::int64_t supplies);

/// <summary>What the smith may spend on an upgrade now (HH-0769): the plan's weapon budget, within the gold carried past the supplies'
/// reserve and the spell still to pay. A withdrawal that fell short skips or cheapens the upgrade, never the supplies.</summary>
/// <tags>errands, budget, upgrade</tags>
std::int64_t smith_budget(const errand_settings& settings, std::int64_t weapon_budget, std::int64_t carried, std::int64_t supplies, std::int64_t spell_cost);

/// <summary>What the supplies it lacks cost at the general shop's world.db prices, within the limits (plan_supplies summed).</summary>
std::int64_t supply_estimate(const game_data& data, const bot_character& character, const supply_targets& targets, const supply_limits& limits);

/// <summary>The gold kept on hand after an errand: pocket_gold_base + pocket_gold_per_level x level.</summary>
std::int64_t pocket_gold(const errand_settings& settings, int level);
/// <summary>The gold to bank: what is carried past the pocket, when that passes deposit_min_base + deposit_min_thrift x (1 - greed);
/// else 0. A greedy (thrifty) bot banks smaller sums.</summary>
std::int64_t deposit_amount(const errand_settings& settings, std::int64_t carried, int level, double greed);
/// <summary>The gold in the bank, over every gold slot.</summary>
std::uint64_t bank_gold(const bot_character& character);
/// <summary>The bank gold slot to take back for a shortfall: the smallest that covers it, else the largest; -1 when none.</summary>
int bank_gold_slot(const bot_character& character, std::int64_t shortfall);

/// <summary>What an errand-due check reads of the bot.</summary>
struct errand_state
{
	int free_slots = 0;
	double weight_share = 0.0;      // carried over the carry limit
	bool cannot_carry = false;      // a CannotCarryMoreItem since the last errand
	int sellable = 0;               // bag slots an errand would empty (emptiable_slots)
	bool weapon_broken = false;     // nothing wielded and a broken weapon in the bag
	bool spare_weapon = false;      // another weapon it could wield now
	double weapon_wear = 1.0;       // the wielded weapon's durability share
	int fix_price = 0;              // repairing the broken or worn weapon
	bool out_of_supplies = false;   // short of health potions, cures, food or a recall scroll while its targets want some
	bool no_potions = false;        // no health potion at all while its target wants some (HH-0737)
	int health_price = 0;           // the cheapest health potion while it has none, else 0
	bool starving = false;          // no food and hunger at starving_hunger or lower
	bool food_run_failed = false;   // the last errand ended with it starving and no food bought: starving is not urgent again
	std::int64_t gold = 0;          // carried and banked
	std::int64_t supplies = 0;      // what the planned supplies cost (supply_estimate): the gold a worn weapon's repair leaves alone
	int supply_price = 0;           // the cheapest of what it is out of (a health potion or food): the least a supply run costs
	int food_price = 0;             // the cheapest food
	bool upgrade = false;           // an affordable weapon upgrade in the blacksmith's world.db stock
};

/// <summary>Whether an errand just ended with the bot holding no health potion (HH-0737): the brain then backs off errands for
/// errands.failure_backoff_minutes, so an urgent restock it could not finish is not repeated every urgent_spacing_minutes.</summary>
bool errand_left_without_potions(const game_data& data, const bot_character& character);

/// <summary>An errand-due verdict: the score of the strongest reason, whether it is urgent (a hunt is stopped for it) and why.</summary>
struct errand_call
{
	double score = 0.0;
	bool urgent = false;
	std::string_view reason;
	bool supplies = false;   // out of supplies is the reason (HH-0769): errand_may_start gives it supplies_spacing_minutes
};

/// <summary>Why to go to town now, the strongest reason first: the bag full with enough to sell (urgent), the weapon broken with no
/// spare and the fix affordable (urgent), starving with no food and able to buy some (urgent, unless the last errand could buy none:
/// then it waits the normal spacing), out of potions or food and able to buy one, the weapon worn, an affordable upgrade, the bag nearly
/// full. Every reason is one the errand can fix.</summary>
/// <tags>errands, trigger</tags>
errand_call errand_due(const errand_settings& settings, const errand_state& state);

/// <summary>The cheapest price at the general shop of what serves a use, at this character's charisma; 0 when it sells none (HH-0727).</summary>
int cheapest_price(const game_data& data, const bot_character& character, item_use::type use);

/// <summary>Whether an errand may start: its score reaches min_score, no errand failed within failure_backoff_minutes, and the last
/// ended spacing_minutes ago (urgent_spacing_minutes for an urgent one, so an errand that could not fix its cause does not repeat at once).
/// Out of supplies waits supplies_spacing_minutes instead (HH-0769: a recall scroll read a minute after a full restock), unless
/// short_errands, the errands in a row that ended still out of supplies, reached supplies_short_limit: a forgetful slip (HH-0688) or
/// too little gold is not retried at once.</summary>
/// <tags>errands, trigger, back-off</tags>
bool errand_may_start(const errand_settings& settings, const errand_call& call, bot_time now, std::optional<bot_time> last_errand_ms,
	std::optional<bot_time> last_failure_ms, int short_errands);

/// <summary>The errand state of a character now; upgrade is the caller's (choose_weapon on the blacksmith's world.db stock, cast gear
/// for a caster). A caster's melee weapon is only its fallback (HH-0687): its empty hands with a broken one in the bag are no broken weapon.</summary>
errand_state errand_state_of(const errand_settings& settings, const game_data& data, const bot_character& character,
	const supply_targets& targets, const std::vector<int>& refused, bool upgrade, bool caster = false);

/// <summary>The damage a second of the weapon it fights with or soon will: the wielded one, else a broken one it would repair, else
/// the best it could wield (refused slots aside), else its fists. What an upgrade is measured against.</summary>
double current_weapon_rate(const game_data& data, const bot_character& character, const std::vector<int>& refused);

/// <summary>A keeper's world.db stock as (item id, +N) pairs, the shape of the server's shop list (which may hold fewer: seasons).</summary>
std::vector<std::pair<int, int>> world_stock(const game_data& data, int npc_config_id);

/// <summary>What one errand came to, for its summary line, the brain file and the progress CSV.</summary>
struct errand_totals
{
	std::int64_t sold_gold = 0;
	std::int64_t spent_gold = 0;
	std::int64_t banked_gold = 0;   // deposited less withdrawn
	int items_sold = 0;
	int items_bought = 0;
	int food_bought = 0;
	int items_banked = 0;
	int repaired = 0;
	int equipped = 0;
	int skills_read = 0;
};

/// <summary>The bag slot of the weapon an errand would repair: the best broken weapon when nothing is wielded, else the wielded one
/// below share of its durability; -1 for none.</summary>
int repair_target(const game_data& data, const bot_character& character, double share);

/// <summary>True when a weapon in the bag is broken or below errands.repair_urgent_share of its durability: its repair may spend all the
/// gold carried, not only what is left past the supplies (HH-0731).</summary>
/// <tags>errands, repair</tags>
bool past_urgent_wear(const game_data& data, const item_slot& slot, const errand_settings& settings);

/// <summary>Whether a repair of this price is affordable: from all the gold, or when keeps_supplies from the gold past the supplies' cost.
/// The one rule for the errand trigger and the blacksmith counter, so a visit the trigger plans is one the counter will pay for (HH-0731).</summary>
/// <tags>errands, repair</tags>
bool can_afford_repair(std::int64_t gold, int price, std::int64_t supplies, bool keeps_supplies);

/// <summary>A broken spare weapon worth repairing: unequipped, not repair_target's, one it can wield with its skill known and a better
/// weapon_rate than the wielded one's; the best of them, slots in skip aside. -1 for none. A broken item cannot be sold, so a worse
/// broken weapon stays in the bag.</summary>
int spare_repair_target(const game_data& data, const bot_character& character, const std::vector<int>& skip);

} // namespace hb::bot_host
